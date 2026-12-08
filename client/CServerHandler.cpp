/*
 * CServerHandler.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "../lib/LoadMemoryTrace.h"
#include "CServerHandler.h"

#include "CPlayerInterface.h"
#include "Client.h"
#include "GameChatHandler.h"
#include "GameEngine.h"
#include "ClientLibraries.h"
#include "GameInstance.h"
#include "LobbyClientNetPackVisitors.h"
#include "ServerRunner.h"
#include "Discord.h"

#include "globalLobby/GlobalLobbyClient.h"
#include "globalLobby/GlobalLobbyRoomWindow.h"
#include "globalLobby/GlobalLobbyWindow.h"

#include "gui/WindowHandler.h"

#include "lobby/CSelectionBase.h"
#include "lobby/CLobbyScreen.h"
#include "lobby/CBonusSelection.h"

#include "adventureMap/AdventureMapInterface.h"

#include "netlag/NetworkLagCompensator.h"
#include "replay/GameplayReplayer.h"

#include "render/SDL_Extensions.h"

#include "media/CMusicHandler.h"
#include "media/IVideoPlayer.h"

#include "mainmenu/CMainMenu.h"
#include "mainmenu/CPrologEpilogVideo.h"
#include "mainmenu/CHighScoreScreen.h"

#include "windows/InfoWindows.h"
#include "windows/GUIClasses.h"

#include "../lib/CConfigHandler.h"
#include "../lib/GameLibrary.h"
#include "../lib/texts/CGeneralTextHandler.h"
#include "../lib/ConditionalWait.h"
#include "../lib/CThreadHelper.h"
#include "../lib/StartInfo.h"
#include "../lib/TurnTimerInfo.h"
#include "../lib/VCMIDirs.h"
#include "../lib/campaign/CampaignState.h"
#include "../lib/gameState/CGameState.h"
#include "../lib/gameState/HighScore.h"
#include "../lib/CPlayerState.h"
#include "../lib/mapping/CMap.h"
#include "../lib/mapping/CMapInfo.h"
#include "../lib/mapObjects/CGTownInstance.h"
#include "../lib/mapObjects/MiscObjects.h"
#include "../lib/modding/ModIncompatibility.h"
#include "../lib/modding/ModSnapshot.h"
#include "../lib/modding/ModManager.h"
#include "../lib/rmg/CMapGenOptions.h"
#include "../lib/serializer/GameConnection.h"
#include "../lib/UnlockGuard.h"

#include <boost/uuid/uuid.hpp>
#include <boost/uuid/uuid_io.hpp>
#include <boost/uuid/uuid_generators.hpp>

#include <vcmi/events/EventBus.h>

namespace
{
	class GameplayPackCallbackGuard
	{
		std::atomic<unsigned int> & activeCallbacks;
		std::condition_variable & callbacksCondition;

	public:
		GameplayPackCallbackGuard(std::atomic<unsigned int> & activeCallbacks_, std::condition_variable & callbacksCondition_)
			: activeCallbacks(activeCallbacks_), callbacksCondition(callbacksCondition_)
		{
			activeCallbacks.fetch_add(1, std::memory_order_acq_rel);
		}

		~GameplayPackCallbackGuard()
		{
			if (activeCallbacks.fetch_sub(1, std::memory_order_acq_rel) == 1)
				callbacksCondition.notify_all();
		}
	};
}


CServerHandler::~CServerHandler()
{
	libraryReloadWait.requestTermination();
	std::unique_lock<std::mutex> interfaceLock;
	if (ENGINE)
		interfaceLock = std::unique_lock<std::mutex>(ENGINE->interfaceMutex);

	if (client && getState() == EClientState::GAMEPLAY)
		gameplayRetiring = true;
	setState(EClientState::DISCONNECTING);
	if (gameplayReplayer)
		gameplayReplayer->requestStop();
	if (client)
		client->finishGameplay();
	closeConnection();
	if (interfaceLock.owns_lock())
		interfaceLock.unlock();

	if (serverRunner)
		serverRunner->shutdown();
	stopNetwork();

	if (serverRunner)
		serverRunner->wait();
	serverRunner.reset();
	waitForNetworkThread(false);

	if (gameplayReplayer)
	{
		gameplayReplayer->waitForFinish();
		gameplayReplayer.reset();
	}
}

void CServerHandler::stopNetwork()
{
	networkHandler->stop();
}

void CServerHandler::waitForNetworkThread(bool interfaceMutexHeld)
{
	if (threadNetwork.joinable())
	{
		if(threadNetwork.get_id() == std::this_thread::get_id())
			return;

		//ENGINE->interfaceMutex must have been locked by the current thread, otherwise an unlock will cause undefined behavior
		if(ENGINE && interfaceMutexHeld)
		{
			auto unlockInterface = vstd::makeUnlockGuard(ENGINE->interfaceMutex);
			threadNetwork.join();
		}
		else
		{
			threadNetwork.join();
		}
	}
}

void CServerHandler::endNetwork()
{
	if (client)
		client->endNetwork();
	stopNetwork();
	// network thread may wait for a library reload that will never finish, since main loop is over
	libraryReloadWait.requestTermination();
	waitForNetworkThread();
}

CServerHandler::CServerHandler()
	: networkHandler(INetworkHandler::createHandler())
	, lobbyClient(std::make_unique<GlobalLobbyClient>())
	, gameChat(std::make_unique<GameChatHandler>())
	, threadNetwork(&CServerHandler::threadRunNetwork, this)
	, state(EClientState::NONE)
	, serverPort(0)
	, screenType(ESelectionScreen::unknown)
	, serverMode(EServerMode::NONE)
	, loadMode(ELoadMode::NONE)
	, hotseatMode(false)
	, battleMode(false)
	, client(nullptr)
{
	uuid = boost::uuids::to_string(boost::uuids::random_generator()());
}

void CServerHandler::onLibraryUnloading()
{
	assert(!client);
	lobbyTextOverlays.clear();
	si = std::make_shared<StartInfo>();
	mi.reset();
	if(lobbyClient)
		lobbyClient->releaseLobbyWindow();
}

void CServerHandler::reloadLibrary(const LobbyReloadMods & pack)
{
	const ModSnapshot snapshot = GAME->libraries().mods().createSnapshot(pack.mods, pack.exact);
	fileToSelectAfterReload = pack.selectedFile;
	libraryReloadWait.setBusy();

	const auto onFinished = [this](bool success)
	{
		if(serverRunner)
			serverRunner->onLibraryReloaded(success);

		// reload has closed all windows
		showMainMenu();

		if(success || (serverRunner && serverRunner->sharesLibrary()))
		{
			// new lobby screen loads its list on the first state, as for a client that has just connected
			hostClientId = GameConnectionID::INVALID;
			openLobbyScreen();
		}
		else
			sendClientDisconnecting(); // server has its new library, so the lobby can not continue with the previous one
		libraryReloadWait.setFree();
	};

	if(!ENGINE)
	{
		GAME->libraries().reloadLibrary(snapshot, onFinished);
		return;
	}

	ENGINE->dispatchMainThread([snapshot, onFinished]()
	{
		GAME->libraries().reloadLibrary(snapshot, onFinished);
	});

	auto unlockInterface = vstd::makeUnlockGuard(ENGINE->interfaceMutex);
	libraryReloadWait.waitWhileBusy();
}

void CServerHandler::openLobbyScreen()
{
	if(!ENGINE || settings["session"]["headless"].Bool())
		return;

	// if global lobby is open, pop all dialogs on top of it as well as lobby itself
	while(!ENGINE->windows().findWindows<GlobalLobbyWindow>().empty())
		ENGINE->windows().popWindows(1);

	ENGINE->windows().createAndPushWindow<CLobbyScreen>(screenType, campaignToStart.has_value());
}

void CServerHandler::threadRunNetwork()
{
	setThreadName("runNetwork");
	logGlobal->info("Starting network thread");
	try {
		networkHandler->run();
	}
	catch (const TerminationRequestedException &)
	{
		// VCMI can run SDL methods on network thread, leading to usage of thread-local storage by SDL
		// Such storage needs to be cleaned up manually for threads that were not created by SDL
		CSDL_Ext::cleanupThreadLocalStorage();
		logGlobal->info("Terminating network thread");
		return;
	}
	CSDL_Ext::cleanupThreadLocalStorage();
	logGlobal->info("Ending network thread");
}

void CServerHandler::resetStateForLobby(EStartMode mode, ESelectionScreen screen, EServerMode newServerMode, const std::vector<std::string> & playerNames)
{
	gameplayRetiring = false;
	hostClientId = GameConnectionID::INVALID;
	setState(EClientState::NONE);
	serverMode = newServerMode;
	loadMode = ELoadMode::NONE;
	scenarioToStart.reset();
	campaignToStart.reset();
	// si is replaced below - texts of the previous lobby must not shadow those of the next one
	lobbyTextOverlays.clear();
	hotseatMode = false;
	battleMode = false;
	th = std::make_unique<CStopWatch>();
	closeConnection();
	si = std::make_shared<StartInfo>();
	mi.reset();
	localPlayerNames.clear();
	si->difficulty = 1;
	si->mode = mode;
	screenType = screen;
	localPlayerNames.clear();
	if(!playerNames.empty()) //if have custom set of player names - use it
		localPlayerNames = playerNames;
	else
	{
		std::string playerName = settings["general"]["playerName"].String();
		if(playerName == "Player")
			playerName = LIBRARY->generaltexth->translate("core.genrltxt.434");
		localPlayerNames.push_back(playerName);
	}

	gameChat->resetMatchState();
	lobbyClient->resetMatchState();
}

GameChatHandler & CServerHandler::getGameChat()
{
	return *gameChat;
}

GlobalLobbyClient & CServerHandler::getGlobalLobby()
{
	return *lobbyClient;
}

void CServerHandler::postGameplayTask(std::function<void(std::unique_lock<std::mutex> &)> task)
{
	if (!client || gameplayRetiring)
		return;

	std::weak_ptr<CGameState> session = client->gameStatePtr();
	networkHandler->post([this, session, task = std::move(task)]()
	{
		std::unique_lock interfaceLock(ENGINE->interfaceMutex);
		const auto current = session.lock();
		if (gameplayRetiring || !client || !current || current != client->gameStatePtr())
			return;

		// The AI releases the interface mutex while it thinks. Keep this session alive until it returns.
		GameplayPackCallbackGuard callbackGuard(activeGameplayPackCallbacks, gameplayPackCallbacksCondition);
		// Cancelling one game's AI must not stop the persistent network loop.
		try
		{
			task(interfaceLock);
		}
		catch (const TerminationRequestedException &)
		{
			logGlobal->debug("Gameplay task stopped with gameplay");
		}
		catch (const std::exception & e)
		{
			logGlobal->error("Gameplay task failed: %s", e.what());
		}
		catch (...)
		{
			logGlobal->error("Gameplay task failed with an unknown exception");
		}
	});
}

INetworkHandler & CServerHandler::getNetworkHandler()
{
	return *networkHandler;
}

void CServerHandler::startLocalServerAndConnect(bool connectToLobby)
{
	logNetwork->trace("\tLocal server startup has been requested");
#ifdef VCMI_MOBILE
	// mobile apps can't spawn separate processes - only thread mode is available
	serverRunner.reset(new ServerThreadRunner());
#else
	if (settings["server"]["useProcess"].Bool())
		serverRunner.reset(new ServerProcessRunner());
	else
		serverRunner.reset(new ServerThreadRunner());
#endif

	auto si = std::make_shared<StartInfo>();

	if (loadMode == ELoadMode::TUTORIAL)
		si->difficulty = static_cast<ui8>(EMapDifficulty::EASY);
	else
		si->difficulty = settings["general"]["lastDifficulty"].Integer();

	logNetwork->trace("\tStarting local server");
	serverRunner->start(loadMode == ELoadMode::MULTI, connectToLobby, si);
	logNetwork->trace("\tConnecting to local server");
	connectToServer(getLocalHostname(), getLocalPort());
	logNetwork->trace("\tWaiting for connection");
}

void CServerHandler::connectToServer(const std::string & addr, const ui16 port)
{
	setState(EClientState::CONNECTING);
	serverHostname = addr;
	serverPort = port;

	if (!isServerLocal())
	{
		Settings remoteAddress = settings.write["server"]["remoteHostname"];
		remoteAddress->String() = addr;

		Settings remotePort = settings.write["server"]["remotePort"];
		remotePort->Integer() = port;

		networkHandler->connectToRemote(*this, addr, port);
	}
	else
	{
		serverRunner->connect(*networkHandler, *this);
	}
}

void CServerHandler::onConnectionFailed(const std::string & errorMessage)
{
	std::unique_lock<std::mutex> interfaceLock;
	if(ENGINE)
		interfaceLock = std::unique_lock<std::mutex>(ENGINE->interfaceMutex);
	if (getState() != EClientState::CONNECTING)
		return;

	if (isServerLocal())
	{
		// retry - local server might be still starting up
		logNetwork->debug("\nCannot establish connection. %s. Retrying...", errorMessage);
		networkHandler->createTimer(*this, std::chrono::milliseconds(100));
	}
	else
	{
		// remote server refused connection - show error message
		setState(EClientState::NONE);

		if(settings["session"]["headless"].Bool())
		{
			// headless client has no windows and only waits for the network thread, so ending the thread exits the client
			logNetwork->error("Cannot connect to server: %s", errorMessage);
			stopNetwork();
			return;
		}

		CInfoWindow::showInfoDialog(LIBRARY->generaltexth->translate("vcmi.mainMenu.serverConnectionFailed"), {});
	}
}

void CServerHandler::onTimer()
{
	std::unique_lock<std::mutex> interfaceLock;
	if(ENGINE)
		interfaceLock = std::unique_lock<std::mutex>(ENGINE->interfaceMutex);

	if(getState() == EClientState::CONNECTION_CANCELLED)
	{
		logNetwork->info("Connection aborted by player!");
		serverRunner->wait();
		serverRunner.reset();
		if (ENGINE && ENGINE->windows().topWindow<CSimpleJoinScreen>() != nullptr)
			ENGINE->windows().popWindows(1);
		return;
	}
	if (getState() != EClientState::CONNECTING)
		return;

	assert(isServerLocal());
	serverRunner->connect(*networkHandler, *this);
}

void CServerHandler::onConnectionEstablished(const NetworkConnectionPtr & netConnection)
{
	std::unique_lock<std::mutex> interfaceLock;
	if(ENGINE)
		interfaceLock = std::unique_lock<std::mutex>(ENGINE->interfaceMutex);
	if (getState() != EClientState::CONNECTING)
	{
		netConnection->close();
		return;
	}

	if(getState() == EClientState::CONNECTION_CANCELLED)
	{
		logNetwork->info("Connection aborted by player!");
		netConnection->close();
		waitForServerShutdown();
		return;
	}

	assert(getState() == EClientState::CONNECTING);
	networkConnection = netConnection;

	logNetwork->info("Connection established");

	if (serverMode == EServerMode::LOBBY_GUEST)
	{
		// say hello to lobby to switch connection to proxy mode
		getGlobalLobby().sendProxyConnectionLogin(netConnection);
	}

	logicConnection = std::make_shared<GameConnection>(netConnection);
	logicConnection->uuid = uuid;
	logicConnection->enterLobbyConnectionMode();

	if(lobbyPreviewMode)
	{
		LobbyQueryState lqs;
		sendLobbyPack(lqs);
	}
	else
	{
		sendClientConnecting();
	}
}

void CServerHandler::applyPackOnLobbyScreen(CPackForLobby & pack)
{
	ApplyOnLobbyScreenNetPackVisitor visitor(*this, dynamic_cast<CLobbyScreen *>(SEL));
	pack.visit(visitor);
	ENGINE->windows().totalRedraw();
}

std::set<PlayerColor> CServerHandler::getHumanColors()
{
	return clientHumanColors(logicConnection->connectionID);
}

PlayerColor CServerHandler::myFirstColor() const
{
	return clientFirstColor(logicConnection->connectionID);
}

bool CServerHandler::isMyColor(PlayerColor color) const
{
	return isClientColor(logicConnection->connectionID, color);
}

PlayerConnectionID CServerHandler::myFirstId() const
{
	return clientFirstId(logicConnection->connectionID);
}

EClientState CServerHandler::getState() const
{
	return state;
}

void CServerHandler::setState(EClientState newState)
{
	if (newState == EClientState::CONNECTION_CANCELLED && serverRunner != nullptr)
		serverRunner->shutdown();

	state = newState;
}

bool CServerHandler::isServerLocal() const
{
	return serverRunner != nullptr;
}

bool CServerHandler::isHost() const
{
	return logicConnection && hostClientId == logicConnection->connectionID;
}

bool CServerHandler::isGuest() const
{
	return !logicConnection || hostClientId != logicConnection->connectionID;
}

bool CServerHandler::hasRemoteClientInLobby() const
{
	for(const auto & playerEntry : playerNames)
	{
		const auto connectionId = playerEntry.second.connection;
		if(connectionId != GameConnectionID::INVALID && connectionId != hostClientId)
			return true;
	}

	return false;
}

const std::string & CServerHandler::getLocalHostname() const
{
	return settings["server"]["localHostname"].String();
}

ui16 CServerHandler::getLocalPort() const
{
	return settings["server"]["localPort"].Integer();
}

const std::string & CServerHandler::getRemoteHostname() const
{
	return settings["server"]["remoteHostname"].String();
}

ui16 CServerHandler::getRemotePort() const
{
	return settings["server"]["remotePort"].Integer();
}

const std::string & CServerHandler::getCurrentHostname() const
{
	return serverHostname;
}

ui16 CServerHandler::getCurrentPort() const
{
	return serverPort;
}

void CServerHandler::sendClientConnecting() const
{
	LobbyClientConnected lcc;
	lcc.uuid = uuid;
	lcc.names = localPlayerNames;
	lcc.mode = si->mode;
	sendLobbyPack(lcc);
}

void CServerHandler::sendClientDisconnecting()
{
	if (getState() == EClientState::DISCONNECTING && !lowMemoryRecoveryActive)
	{
		assert(0);
		return;
	}

	setState(EClientState::DISCONNECTING);
	scenarioToStart.reset();
	LobbyClientDisconnected lcd;
	lcd.clientId = logicConnection->connectionID;
	logNetwork->info("Connection has been requested to be closed.");
	if(isServerLocal())
	{
		lcd.shutdownServer = true;
		logNetwork->info("Sent closing signal to the server");
	}
	else
	{
		logNetwork->info("Sent leaving signal to the server");
	}
	sendLobbyPack(lcd);
	auto connection = std::move(networkConnection);
	networkConnection.reset();
	logicConnection.reset();
	if (connection)
		connection->close();
	waitForServerShutdown();
	GAME->libraries().requestReturnToHomeLibrary();
}

void CServerHandler::startCampaign(const std::string & fileURI, const std::string & campaignSet) const
{
	LobbySetCampaign lsc;
	lsc.fileURI = fileURI;
	lsc.campaignSet = campaignSet;
	sendLobbyPack(lsc);
}

void CServerHandler::setCampaignMap(CampaignScenarioID mapId) const
{
	if(getState() == EClientState::GAMEPLAY) // FIXME: UI shouldn't sent commands in first place
		return;

	LobbySetCampaignMap lscm;
	lscm.mapId = mapId;
	sendLobbyPack(lscm);
}

void CServerHandler::setCampaignBonus(int bonusId) const
{
	if(getState() == EClientState::GAMEPLAY) // FIXME: UI shouldn't sent commands in first place
		return;

	LobbySetCampaignBonus lscb;
	lscb.bonusId = bonusId;
	sendLobbyPack(lscb);
}

void CServerHandler::setBattleOnlyModeStartInfo(std::shared_ptr<BattleOnlyModeStartInfo> startInfo) const
{
	LobbySetBattleOnlyModeStartInfo lsbomsui;
	lsbomsui.startInfo = startInfo;
	sendLobbyPack(lsbomsui);
}

void CServerHandler::selectScenario(const ScenarioSelection & selection, std::shared_ptr<CMapGenOptions> mapGenOpts, bool reloadMods) const
{
	LobbySetMap lsm;
	lsm.selection = selection;
	lsm.mapGenOpts = mapGenOpts;
	lsm.reloadMods = reloadMods;
	sendLobbyPack(lsm);
}

void CServerHandler::setPlayer(PlayerColor color) const
{
	LobbySetPlayer lsp;
	lsp.clickedColor = color;
	sendLobbyPack(lsp);
}

void CServerHandler::setPlayerName(PlayerColor color, const std::string & name) const
{
	LobbySetPlayerName lspn;
	lspn.color = color;
	lspn.name = name;
	sendLobbyPack(lspn);
}

void CServerHandler::setPlayerHandicap(PlayerColor color, Handicap handicap) const
{
	LobbySetPlayerHandicap lsph;
	lsph.color = color;
	lsph.handicap = handicap;
	sendLobbyPack(lsph);
}

void CServerHandler::setPlayerOption(ui8 what, int32_t value, PlayerColor player) const
{
	LobbyChangePlayerOption lcpo;
	lcpo.what = what;
	lcpo.value = value;
	lcpo.color = player;
	sendLobbyPack(lcpo);
}

void CServerHandler::setDifficulty(int to) const
{
	LobbySetDifficulty lsd;
	lsd.difficulty = to;
	sendLobbyPack(lsd);
}

void CServerHandler::setSimturnsInfo(const SimturnsInfo & info) const
{
	LobbySetSimturns pack;
	pack.simturnsInfo = info;
	sendLobbyPack(pack);
}

void CServerHandler::setTurnTimerInfo(const TurnTimerInfo & info) const
{
	LobbySetTurnTime lstt;
	lstt.turnTimerInfo = info;
	sendLobbyPack(lstt);
}

void CServerHandler::setExtraOptionsInfo(const ExtraOptionsInfo & info) const
{
	LobbySetExtraOptions lseo;
	lseo.extraOptionsInfo = info;
	sendLobbyPack(lseo);
}

void CServerHandler::sendMessage(const std::string & txt) const
{
	std::istringstream readed;
	readed.str(txt);
	std::string command;
	readed >> command;
	if(command == "!forcep")
	{
		std::string connectedId;
		std::string playerColorId;
		readed >> connectedId;
		readed >> playerColorId;
		if(connectedId.length() && playerColorId.length())
		{
			auto connected = static_cast<PlayerConnectionID>(std::stoi(connectedId));
			auto color = PlayerColor(std::stoi(playerColorId));
			if(color.isValidPlayer() && playerNames.find(connected) != playerNames.end())
			{
				LobbyForceSetPlayer lfsp;
				lfsp.targetConnectedPlayer = connected;
				lfsp.targetPlayerColor = color;
				sendLobbyPack(lfsp);
			}
		}
	}
	else
	{
		gameChat->sendMessageLobby(playerNames.find(myFirstId())->second.name, txt);
	}
}

void CServerHandler::sendGuiAction(ui8 action) const
{
	LobbyGuiAction lga;
	lga.action = static_cast<LobbyGuiAction::EAction>(action);
	sendLobbyPack(lga);
}

void CServerHandler::sendRestartGame() const
{
	if(si->campState && !si->campState->getCampaign().getLoadingBackground().empty())
		ENGINE->windows().createAndPushWindow<CLoadingScreen>(si->campState->getCampaign().getLoadingBackground());
	else
		ENGINE->windows().createAndPushWindow<CLoadingScreen>();
	
	LobbyRestartGame endGame;
	sendLobbyPack(endGame);
}

bool CServerHandler::validateGameStart(bool allowOnlyAI) const
{
	try
	{
		verifyStateBeforeStart(allowOnlyAI ? true : settings["session"]["onlyai"].Bool());
	}
	catch(ModIncompatibility & e)
	{
		logGlobal->warn("Incompatibility exception during start scenario: %s", e.what());

		showServerError(e.getFullErrorMsg());
		return false;
	}
	catch(std::exception & e)
	{
		logGlobal->error("Exception during startScenario: %s", e.what());
		MetaString message;
		message.appendTextID("vcmi.lobby.system.unableStartMap");
		message.appendRawString("\n");
		message.appendTextID("vcmi.lobby.system.reason");
		message.replaceRawString(e.what());
		showServerError(message.toString(&GAME->translator()));
		return false;
	}

	return true;
}

void CServerHandler::sendStartGame(bool allowOnlyAI, bool verify) const
{
	loadMemoryTrace::checkpoint(logGlobal, "client.start-game.begin");
	if(verify)
		verifyStateBeforeStart(allowOnlyAI ? true : settings["session"]["onlyai"].Bool());

	// sent first, so that the server prepares the game while loading screen is constructed
	LobbyPrepareStartGame lpsg;
	sendLobbyPack(lpsg);

	LobbyStartGame lsg;
	sendLobbyPack(lsg);

	if(!settings["session"]["headless"].Bool())
	{
		loadMemoryTrace::checkpoint(logGlobal, "client.loading-screen.begin");
		if(si->campState && !si->campState->getCampaign().getLoadingBackground().empty())
			ENGINE->windows().createAndPushWindow<CLoadingScreen>(si->campState->getCampaign().getLoadingBackground());
		else
			ENGINE->windows().createAndPushWindow<CLoadingScreen>();
		loadMemoryTrace::checkpoint(logGlobal, "client.loading-screen.end");
	}
}

std::string CServerHandler::takeFileToSelectAfterReload()
{
	return std::exchange(fileToSelectAfterReload, {});
}

void CServerHandler::startScenarioAfterConnection(const ScenarioSelection & selection, bool reloadMods)
{
	scenarioToStart = selection;
	reloadModsForScenarioToStart = reloadMods;
}

void CServerHandler::installLobbyTexts()
{
	lobbyTextOverlays.clear();

	if(mi && mi->mapHeader)
		lobbyTextOverlays.emplace_back(mi->mapHeader->texts);
	if(mi && mi->campaign)
		lobbyTextOverlays.emplace_back(mi->campaign->getTexts());
	if(si && si->campState)
		lobbyTextOverlays.emplace_back(si->campState->getCampaign().getTexts());
}

void CServerHandler::startGameplay(std::shared_ptr<CGameState> gameState)
{
	gameplayRetiring = false;
	if(GAME->mainmenu())
		GAME->mainmenu()->disable();

	// map and campaign texts are inert data - the client is what makes them resolvable.
	// Campaign overlays of earlier scenarios stay installed, so heroes transferred from
	// them keep their names in later scenarios
	gameplayTextOverlays.emplace_back(gameState->getMap().texts);
	if(si->campState)
	{
		gameplayTextOverlays.emplace_back(si->campState->getCampaign().getTexts());
		for(const auto & scenarioTexts : si->campState->getScenarioTexts())
			gameplayTextOverlays.emplace_back(scenarioTexts.second);
	}

	gameplayReplayer = std::make_unique<GameplayReplayer>();

	if (isGuest())
		networkLagCompensator = std::make_unique<NetworkLagCompensator>(getNetworkHandler(), gameState);

	switch(si->mode)
	{
	case EStartMode::NEW_GAME:
		client->newGame(gameState);
		break;
	case EStartMode::CAMPAIGN:
		client->newGame(gameState);
		break;
	case EStartMode::LOAD_GAME:
		client->loadGame(gameState);
		break;
	default:
		throw std::runtime_error("Invalid mode");
	}

	if(ENGINE)
		ENGINE->discord().setPlayingStatus(si, &gameState->getMap(), howManyPlayerInterfaces());

	// After everything initialized we can accept CPackToClient netpacks
	setState(EClientState::GAMEPLAY);

	// lobby packs are not sent while starting
	quickSaveAvailable = false;
	if(isHost())
	{
		LobbyRequestQuickLoadInfo request;
		sendLobbyPack(request);
	}
}

void CServerHandler::showHighScoresAndEndGameplay(PlayerColor player, bool victory, const StatisticDataSet & statistic)
{
	if(victory && client->gameState().getStartInfo()->campState)
	{
		startCampaignScenario(client->gameState().getStartInfo()->campState, statistic);
	}
	else
	{
		HighScoreCalculation scenarioHighScores;
		scenarioHighScores.parameters.push_back(HighScore::prepareHighScores(&client->gameState(), player, victory));
		scenarioHighScores.isCampaign = false;

		endGameplay();
		GAME->mainmenu()->menu->switchToTab("main");
		if(!ENGINE->isDemoData())
			ENGINE->windows().createAndPushWindow<CHighScoreInputScreen>(victory, scenarioHighScores, statistic);
	}
}

void CServerHandler::stopGameplay()
{
	gameplayRetiring = true;
	if (client)
	{
		client->endNetwork();
		client->finishGameplay();
	}

	// a running replay holds the live session hostage - it has to be gone before anything is torn down.
	// Every caller of this method owns the interface mutex, which the replay thread needs to finish.
	if(gameplayReplayer)
	{
		gameplayReplayer->requestStop();

		if(ENGINE)
		{
			auto unlockInterface = vstd::makeUnlockGuard(ENGINE->interfaceMutex);
			gameplayReplayer->waitForFinish();
		}
		else
		{
			gameplayReplayer->waitForFinish();
		}

		gameplayReplayer.reset();
	}

	waitForGameplayPackCallbacks();

	// nothing renders this map's texts any more, and the next game must not see them
	gameplayTextOverlays.clear();
}

void CServerHandler::waitForGameplayPackCallbacks()
{
	if (threadNetwork.joinable() && threadNetwork.get_id() == std::this_thread::get_id())
		return;

	auto wait = [this]()
	{
		std::unique_lock lock(gameplayPackCallbacksMutex);
		while (activeGameplayPackCallbacks.load(std::memory_order_acquire) != 0)
			gameplayPackCallbacksCondition.wait_for(lock, std::chrono::milliseconds(10));
	};

	if (ENGINE)
	{
		auto unlockInterface = vstd::makeUnlockGuard(ENGINE->interfaceMutex);
		wait();
	}
	else
	{
		wait();
	}
}

bool CServerHandler::canRecoverFromLowMemory()
{
	if (lowMemoryRecoveryActive.load(std::memory_order_acquire) || !client || !client->gameStatePtr())
		return false;

	if (getState() != EClientState::GAMEPLAY || serverMode != EServerMode::LOCAL || !isServerLocal() || !logicConnection || !networkConnection)
		return false;

	const auto mode = getLoadMode();
	return mode == ELoadMode::SINGLE || mode == ELoadMode::CAMPAIGN || mode == ELoadMode::TUTORIAL;
}

bool CServerHandler::requestLowMemoryRecovery()
{
	if (!canRecoverFromLowMemory())
		return false;

	recoveryLoadMode = getLoadMode();
	lowMemoryRecoveryActive = true;
	gameplayRetiring = true;
	setState(EClientState::DISCONNECTING);
	client->endNetwork();
	client->finishGameplay();
	if (gameplayReplayer)
		gameplayReplayer->requestStop();

	logGlobal->warn("Low memory: retiring the current game to the load selection; no save will be changed or loaded automatically");
	return true;
}

bool CServerHandler::isLowMemoryRecoveryActive() const
{
	return lowMemoryRecoveryActive.load(std::memory_order_acquire);
}

bool CServerHandler::pollLowMemoryRecovery(bool openLoadScreen)
{
	if (!isLowMemoryRecoveryActive())
		return false;

	if (activeGameplayPackCallbacks.load(std::memory_order_acquire) != 0)
		return true;
	if (gameplayReplayer && gameplayReplayer->isActive())
		return true;

	completeLowMemoryRecovery(openLoadScreen);
	return false;
}

void CServerHandler::completeLowMemoryRecovery(bool openLoadScreen)
{
	stopGameplay();
	sendClientDisconnecting();
	destroyGameplay();

	lowMemoryRecoveryActive = false;
	if (openLoadScreen)
	{
		showMainMenu();
		CMainMenu::openLobby(ESelectionScreen::loadGame, true, {}, recoveryLoadMode, false);
	}
	logGlobal->info("Low-memory recovery retired gameplay; waiting for the player to choose a save");
}

void CServerHandler::drainLowMemoryRecoveryForShutdown()
{
	while (pollLowMemoryRecovery(false))
	{
		if (ENGINE)
		{
			auto unlockInterface = vstd::makeUnlockGuard(ENGINE->interfaceMutex);
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}
		else
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}
	}
}

void CServerHandler::destroyGameplay()
{
	client->endGame();
	client.reset();
}

void CServerHandler::showMainMenu()
{
	if (GAME->mainmenu())
	{
		GAME->mainmenu()->enable();
		GAME->mainmenu()->playMusic();
		GAME->mainmenu()->makeActiveInterface();
	}

	if(ENGINE)
		ENGINE->discord().setStatus("", "", {0, 0});
}

void CServerHandler::endGameplay()
{
	stopGameplay();

	// Game is ending
	// Tell the network thread to reach a stable state
	sendClientDisconnecting();
	logNetwork->info("Closed connection.");

	destroyGameplay();
	showMainMenu();
}

void CServerHandler::endCampaignScenario()
{
	// the connection stays open for the lobby of the next scenario
	setState(EClientState::CAMPAIGN_SCENARIO_WON);
	stopGameplay();
	destroyGameplay();
	// Accept the next scenario lobby reply on the existing connection.
	gameplayRetiring = false;
	showMainMenu();
}

bool CServerHandler::hasQuickSave() const
{
	return quickSaveAvailable;
}

void CServerHandler::onQuickSaveWritten()
{
	quickSaveAvailable = true;
	if(adventureInt)
		adventureInt->updateActiveState();
}

void CServerHandler::quickLoadGame() const
{
	LobbyQuickLoadGame pack;
	sendLobbyPack(pack);
}

void CServerHandler::restartGameplay()
{
	// Before the windows are destroyed, so that they do not send actions for the game being discarded
	setState(EClientState::LOBBY);
	stopGameplay();
	destroyGameplay();

	logicConnection->enterLobbyConnectionMode();
	gameplayRetiring = false;
}

void CServerHandler::sendNextCampaignScenario() const
{
	LobbyNextCampaignScenario pack;
	sendLobbyPack(pack);
}

void CServerHandler::openNextCampaignScenarioLobby()
{
	gameplayRetiring = false;
	logicConnection->enterLobbyConnectionMode();

	// the lobby of the next scenario is set up as for a client that has just connected
	hostClientId = GameConnectionID::INVALID;
	si = std::make_shared<StartInfo>();
	mi.reset();
	lobbyTextOverlays.clear();
	setState(EClientState::LOBBY);

	if(!settings["session"]["headless"].Bool())
		ENGINE->windows().createAndPushWindow<CLobbyScreen>(ESelectionScreen::campaignList, true);
}

void CServerHandler::startCampaignScenario(std::shared_ptr<CampaignState> ourCampaign, const StatisticDataSet & statistic)
{
	auto campaignScoreCalculator = std::make_shared<HighScoreCalculation>();
	campaignScoreCalculator->isCampaign = true;
	campaignScoreCalculator->parameters = ourCampaign->highscoreParameters;
	for(auto & param : campaignScoreCalculator->parameters)
		param.campaignName = ourCampaign->getCampaign().getNameTranslated(&GAME->translator());

	if(ourCampaign->isCampaignFinished())
		endGameplay();
	else
		endCampaignScenario();

	// the game just took its campaign texts down with it, but the epilogue still has to render
	// them - this keeps them up until the transition hands over to the next lobby
	auto campaignTexts = std::make_shared<TranslatorOverlay>(ourCampaign->getCampaign().getTexts());

	auto & epilogue = ourCampaign->getCampaign().scenario(*ourCampaign->lastScenario()).epilog;
	auto finisher = [ourCampaign, campaignScoreCalculator, statistic, campaignTexts]()
	{
		if(ourCampaign->campaignSet != "" && ourCampaign->isCampaignFinished())
		{
			Settings entry = persistentStorage.write["completedCampaigns"][ourCampaign->getCampaign().getFilename()];
			entry->Bool() = true;
		}

		if(!ourCampaign->isCampaignFinished())
		{
			// otherwise connection was lost during the epilogue, and the error is already shown
			if(GAME->server().getState() == EClientState::CAMPAIGN_SCENARIO_WON)
				GAME->server().sendNextCampaignScenario();
		}
		else
		{
			GAME->mainmenu()->openCampaignScreen(ourCampaign->campaignSet);
			if(!ourCampaign->getCampaign().getOutroVideo().empty() && ENGINE->video().open(ourCampaign->getCampaign().getOutroVideo(), 1))
			{
				ENGINE->music().stopMusic();
				auto rim = ourCampaign->getCampaign().getVideoRim().empty() ? ImagePath::builtin("INTRORIM") : ourCampaign->getCampaign().getVideoRim();
				if(ourCampaign->getCampaign().getVideoRim() == ImagePath::builtin("NONE"))
					rim = ImagePath();
				ENGINE->windows().createAndPushWindow<VideoWindow>(ourCampaign->getCampaign().getOutroVideo(), rim, false, 1, [campaignScoreCalculator, statistic](bool skipped){
					ENGINE->windows().createAndPushWindow<CHighScoreInputScreen>(true, *campaignScoreCalculator, statistic);
				});
			}
			else
				ENGINE->windows().createAndPushWindow<CHighScoreInputScreen>(true, *campaignScoreCalculator, statistic);
		}
	};

	if(epilogue.hasPrologEpilog)
	{
		ENGINE->windows().createAndPushWindow<CPrologEpilogVideo>(epilogue, finisher);
	}
	else
	{
		finisher();
	}
}

void CServerHandler::showServerError(const std::string & txt) const
{
	if(auto w = ENGINE->windows().topWindow<CLoadingScreen>())
		ENGINE->windows().popWindow(w);
	
	CInfoWindow::showInfoDialog(txt, {});
}

int CServerHandler::howManyPlayerInterfaces()
{
	int playerInts = 0;
	for(auto pint : client->playerint)
	{
		if(dynamic_cast<CPlayerInterface *>(pint.second.get()))
			playerInts++;
	}

	return playerInts;
}

ELoadMode CServerHandler::getLoadMode()
{
	if(loadMode != ELoadMode::TUTORIAL && getState() == EClientState::GAMEPLAY)
	{
		if(si->campState)
			return ELoadMode::CAMPAIGN;
		for(auto pn : playerNames)
		{
			if(pn.second.connection != logicConnection->connectionID)
				return ELoadMode::MULTI;
		}
		if(howManyPlayerInterfaces() > 1)  //this condition will work for hotseat mode OR multiplayer with allowed more than 1 color per player to control
			return ELoadMode::MULTI;

		return ELoadMode::SINGLE;
	}
	return loadMode;
}

void CServerHandler::debugStartTest(std::string filename, bool save)
{
	logGlobal->info("Starting debug test with file: %s", filename);
	ScenarioSelection selection;
	selection.fileURI = filename;
	if(save)
	{
		resetStateForLobby(EStartMode::LOAD_GAME, ESelectionScreen::loadGame, EServerMode::LOCAL, {});
		selection.type = ScenarioSelection::EType::SAVE;
	}
	else
	{
		resetStateForLobby(EStartMode::NEW_GAME, ESelectionScreen::newGame, EServerMode::LOCAL, {});
		selection.type = ScenarioSelection::EType::MAP;
	}
	startScenarioAfterConnection(selection, true);

	if(settings["session"]["donotstartserver"].Bool())
		connectToServer(getLocalHostname(), getLocalPort());
	else
		startLocalServerAndConnect(false);
}

class ServerHandlerCPackVisitor : public ::ICPackVisitor
{
private:
	CServerHandler & handler;

public:
	ServerHandlerCPackVisitor(CServerHandler & handler)
			:handler(handler)
	{
	}

	bool callTyped() override { return false; }

	void visitForLobby(CPackForLobby & lobbyPack) override
	{
		handler.visitForLobby(lobbyPack);
	}

	void visitForClient(CPackForClient & clientPack) override
	{
		handler.visitForClient(clientPack);
	}
};

void CServerHandler::onPacketReceived(const std::shared_ptr<INetworkConnection> & connection, const std::vector<std::byte> & message)
{
	std::unique_lock<std::mutex> interfaceLock;
	if(ENGINE)
		interfaceLock = std::unique_lock<std::mutex>(ENGINE->interfaceMutex);

	if (connection != networkConnection || getState() == EClientState::DISCONNECTING || gameplayRetiring)
		return;
	GameplayPackCallbackGuard callbackGuard(activeGameplayPackCallbacks, gameplayPackCallbacksCondition);

	auto pack = logicConnection->retrievePack(message);
	ServerHandlerCPackVisitor visitor(*this);
	pack->visit(visitor);
}

void CServerHandler::onDisconnected(const std::shared_ptr<INetworkConnection> & connection, const std::string & errorMessage)
{
	std::unique_lock<std::mutex> interfaceLock;
	if(ENGINE)
		interfaceLock = std::unique_lock<std::mutex>(ENGINE->interfaceMutex);

	if (connection != networkConnection)
	{
		// ServerHandler already closed this connection on its own
		// This is the final call from network thread that informs serverHandler that connection has died
		// ignore it since serverHandler have already shut down this connection (and possibly started a new one)
		return;
	}

	waitForServerShutdown();

	if(getState() == EClientState::DISCONNECTING)
	{
		// Note: this branch can be reached on app shutdown, when main thread holds mutex till destruction
		logNetwork->info("Successfully closed connection to server!");
		return;
	}

	logNetwork->error("Lost connection to server! Connection has been closed");
	GAME->libraries().requestReturnToHomeLibrary();

	if(getState() == EClientState::CAMPAIGN_SCENARIO_WON)
	{
		// main menu is already shown under the epilogue
		setState(EClientState::NONE);
		showServerError(LIBRARY->generaltexth->translate("vcmi.server.errors.disconnected"));
	}
	else if(client)
	{
		endGameplay();
		GAME->mainmenu()->menu->switchToTab("main");
		showServerError(LIBRARY->generaltexth->translate("vcmi.server.errors.disconnected"));
	}
	else
	{
		LobbyClientDisconnected lcd;
		lcd.clientId = logicConnection->connectionID;
		applyPackOnLobbyScreen(lcd);
	}

	networkConnection.reset();
}

void CServerHandler::closeConnection()
{
	auto connection = std::move(networkConnection);
	networkConnection.reset();
	logicConnection.reset();
	if(connection)
		connection->close();
}

void CServerHandler::cancelConnection()
{
	setState(EClientState::CONNECTION_CANCELLED);
	lobbyPreviewMode = false;

	const bool established = networkConnection != nullptr;
	closeConnection();

	// server of a pending local connection is shut down in onTimer or onConnectionEstablished instead
	if(established)
		waitForServerShutdown();
}

void CServerHandler::waitForServerShutdown()
{
	if (!serverRunner)
		return; // may not exist for guest in MP

	{
		// Release interfaceMutex while waiting for server thread to finish
		// to avoid blocking the GUI thread (same pattern as endNetwork())
		if(ENGINE)
		{
			auto unlockInterface = vstd::makeUnlockGuard(ENGINE->interfaceMutex);
			serverRunner->wait();
		}
		else
		{
			serverRunner->wait();
		}
	}
	int exitCode = serverRunner->exitCode();
	serverRunner.reset();

	if (exitCode == 0)
	{
		logNetwork->info("Server closed correctly");
	}
	else
	{
		if (getState() == EClientState::CONNECTING)
		{
			showServerError(LIBRARY->generaltexth->translate("vcmi.server.errors.existingProcess"));
			setState(EClientState::CONNECTION_CANCELLED); // stop attempts to reconnect
		}
		logNetwork->error("Error: server failed to close correctly or crashed!");
		logNetwork->error("Check log file for more info");
	}

	serverRunner.reset();
}

void CServerHandler::visitForLobby(CPackForLobby & lobbyPack)
{
	ApplyOnLobbyHandlerNetPackVisitor visitor(*this);
	lobbyPack.visit(visitor);

	if(visitor.getResult())
	{
		if(!settings["session"]["headless"].Bool())
			applyPackOnLobbyScreen(lobbyPack);
	}
}

void CServerHandler::visitForClient(CPackForClient & clientPack)
{
	// the server still announces the end of the game to other players of a won campaign scenario
	if(getState() == EClientState::CAMPAIGN_SCENARIO_WON)
		return;

	if(gameplayReplayer && gameplayReplayer->isActive())
	{
		// a replay has taken the client over, so the live gamestate is not there to receive this pack.
		// Holding the network thread here keeps packs in order and applies them to the live session
		// once the replay is over - the player can end a replay at any time from its overlay
		auto unlockInterface = vstd::makeUnlockGuard(ENGINE->interfaceMutex);
		gameplayReplayer->waitForFinish();
	}
	if (gameplayRetiring || getState() == EClientState::DISCONNECTING)
		return;

	// not done in CGameState::apply() - lag compensation applies predictions and rollbacks there
	if(client)
		client->gameState().replayLog.recordPack(clientPack, client->gameState());

	if (networkLagCompensator && networkLagCompensator->verifyReply(clientPack))
		return;

	client->handlePack(clientPack);
}

GameplayReplayer & CServerHandler::replayer()
{
	assert(gameplayReplayer);
	return *gameplayReplayer;
}

bool CServerHandler::isReplayActive() const
{
	return gameplayReplayer && gameplayReplayer->isActive();
}

void CServerHandler::sendLobbyPack(const CPackForLobby & pack) const
{
	if(getState() != EClientState::STARTING)
		logicConnection->sendPack(pack);
}

bool CServerHandler::inLobbyRoom() const
{
	return serverMode == EServerMode::LOBBY_HOST || serverMode == EServerMode::LOBBY_GUEST;
}

bool CServerHandler::inGame() const
{
	return logicConnection != nullptr;
}

void CServerHandler::sendGamePack(const CPackForServer & pack) const
{
	if (gameplayRetiring || getState() == EClientState::DISCONNECTING)
		return;

	if (networkLagCompensator)
		networkLagCompensator->tryPredictReply(pack);

	logicConnection->sendPack(pack);
}

void CServerHandler::startLobbyPreview(const std::string & addr, ui16 port, std::function<void()> onJoin)
{
	lobbyPreviewMode = true;
	onLobbyPreviewJoin = std::move(onJoin);
	connectToServer(addr, port);
}

void CServerHandler::onLobbyPreviewResponse(LobbyModsCheck & pack)
{
	lobbyPreviewMode = false;

	// Close the temporary query connection
	if(networkConnection)
	{
		networkConnection->close();
		networkConnection.reset();
	}
	logicConnection.reset();

	GlobalLobbyRoom roomDescription;
	roomDescription.gameVersion = pack.vcmiVersion;
	roomDescription.statusID = "open";
	roomDescription.playerLimit = 8;
	roomDescription.modList = pack.mods;
	roomDescription.hostAccountDisplayName = pack.hostAccountDisplayName;
	roomDescription.description = "";

	for(const auto & name : pack.participantNames)
	{
		GlobalLobbyAccount account;
		account.displayName = name;
		roomDescription.participants.push_back(account);
	}

	ENGINE->windows().createAndPushWindow<GlobalLobbyRoomWindow>(
		roomDescription,
		[this]()
		{
			ENGINE->windows().popWindows(1);
			if(onLobbyPreviewJoin)
				onLobbyPreviewJoin();
		},
		[]()
		{
			ENGINE->windows().popWindows(1);
			// Also close the CSimpleJoinScreen that was underneath the preview
			if(auto w = ENGINE->windows().topWindow<CSimpleJoinScreen>())
				ENGINE->windows().popWindows(1);
		});
}
