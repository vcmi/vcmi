/*
 * NetPacksLobbyClient.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "LobbyClientNetPackVisitors.h"
#include "lobby/CSelectionBase.h"
#include "lobby/CLobbyScreen.h"
#include "lobby/CSavingScreen.h"

#include "lobby/OptionsTab.h"
#include "lobby/OpponentPicker.h"
#include "lobby/RandomMapTab.h"
#include "lobby/TurnOptionsTab.h"
#include "lobby/ExtraOptionsTab.h"
#include "lobby/SelectionTab.h"
#include "lobby/CBonusSelection.h"
#include "lobby/BattleOnlyModeTab.h"
#include "adventureMap/AdventureMapInterface.h"
#include "globalLobby/GlobalLobbyWindow.h"
#include "globalLobby/GlobalLobbyServerSetup.h"
#include "globalLobby/GlobalLobbyClient.h"

#include "CMT.h"
#include "CServerHandler.h"
#include "GameChatHandler.h"
#include "Client.h"
#include "GameEngine.h"
#include "render/IScreenHandler.h"
#include "GameInstance.h"
#include "gui/WindowHandler.h"
#include "widgets/Buttons.h"
#include "widgets/TextControls.h"
#include "media/CMusicHandler.h"
#include "media/IVideoPlayer.h"
#include "windows/GUIClasses.h"
#include "windows/InfoWindows.h"

#include "../lib/CConfigHandler.h"
#include "../lib/GameLibrary.h"
#include "../lib/campaign/CampaignState.h"
#include "../lib/serializer/GameConnection.h"
#include "../lib/texts/CGeneralTextHandler.h"

void ApplyOnLobbyHandlerNetPackVisitor::visitLobbyQuickLoadGame(LobbyQuickLoadGame & pack)
{
	assert(handler.getState() == EClientState::GAMEPLAY);

	handler.restartGameplay();
	handler.sendStartGame();
}

void ApplyOnLobbyHandlerNetPackVisitor::visitLobbyNextCampaignScenario(LobbyNextCampaignScenario & pack)
{
	if(handler.getState() != EClientState::CAMPAIGN_SCENARIO_WON)
		throw std::runtime_error("Received next campaign scenario while not in finished campaign scenario!");

	handler.openNextCampaignScenarioLobby();
}

void ApplyOnLobbyHandlerNetPackVisitor::visitLobbyQuickLoadInfo(LobbyQuickLoadInfo & pack)
{
	if(!pack.error.empty())
		logGlobal->debug("Quick save can not be loaded: %s", pack.error);

	handler.quickSaveAvailable = pack.error.empty();
	if(adventureInt)
		adventureInt->updateActiveState();
}

void ApplyOnLobbyHandlerNetPackVisitor::visitLobbyClientConnected(LobbyClientConnected & pack)
{
	const bool isLocalClient = pack.uuid == handler.logicConnection->uuid;
	result = !isLocalClient;

	// Check if it's LobbyClientConnected for our client
	if(isLocalClient)
	{
		handler.logicConnection->setSerializationVersion(pack.version);
		handler.logicConnection->connectionID = pack.clientId;

		// server of an older version does not reject clients of newer versions
		if(pack.version < ESerializationVersion::MINIMAL_LOBBY)
		{
			handler.showServerError(LIBRARY->generaltexth->translate("vcmi.server.errors.incompatibleVersion"));
			handler.sendClientDisconnecting();
			return;
		}

		if(handler.scenarioToStart)
		{
			if(handler.battleToStart)
			{
				handler.setBattleOnlyModeStartInfo(handler.battleToStart);
				handler.battleToStart.reset();
			}
			handler.selectScenario(*handler.scenarioToStart);
		}
		else if(!settings["session"]["headless"].Bool())
		{
			if (ENGINE->windows().topWindow<CSimpleJoinScreen>())
				ENGINE->windows().popWindows(1);

			if (!ENGINE->windows().findWindows<GlobalLobbyServerSetup>().empty())
			{
				assert(handler.serverMode == EServerMode::LOBBY_HOST);
				// announce opened game room
				// TODO: find better approach?
				int roomType = settings["lobby"]["roomType"].Integer();
				int roomPlayerLimit = settings["lobby"]["roomPlayerLimit"].Integer();

				if (roomType != 0)
					handler.getGlobalLobby().sendOpenRoom("private", roomPlayerLimit);
				else
					handler.getGlobalLobby().sendOpenRoom("public", roomPlayerLimit);
			}

			while (!ENGINE->windows().findWindows<GlobalLobbyWindow>().empty())
			{
				// if global lobby is open, pop all dialogs on top of it as well as lobby itself
				ENGINE->windows().popWindows(1);
			}

			ENGINE->windows().createAndPushWindow<CLobbyScreen>(handler.screenType, handler.campaignToStart.has_value());
		}
		handler.setState(EClientState::LOBBY);
	}
}

void ApplyOnLobbyHandlerNetPackVisitor::visitLobbyClientDisconnected(LobbyClientDisconnected &)
{
}

void ApplyOnLobbyScreenNetPackVisitor::visitLobbyClientConnected(LobbyClientConnected & pack)
{
	if(!lobby || pack.clientId == handler.logicConnection->connectionID)
		return;

	lobby->onRemoteClientLobbyStateChanged();
}

void ApplyOnLobbyScreenNetPackVisitor::visitLobbyClientDisconnected(LobbyClientDisconnected & pack)
{
	if(pack.clientId == handler.logicConnection->connectionID)
	{
		if(!ENGINE->windows().findWindows<CLobbyScreen>().empty())
		{
			// pop lobby screen together with all dialogs and loading screen on top of it
			while(!ENGINE->windows().findWindows<CLobbyScreen>().empty())
				ENGINE->windows().popWindows(1);
			return;
		}

		if(auto w = ENGINE->windows().topWindow<CLoadingScreen>())
			ENGINE->windows().popWindow(w);
		
		if(ENGINE->windows().count() > 0)
			ENGINE->windows().popWindows(1);
		return;
	}

	if(lobby)
		lobby->onRemoteClientLobbyStateChanged();
}

void ApplyOnLobbyScreenNetPackVisitor::visitLobbyChatMessage(LobbyChatMessage & pack)
{
	handler.getGameChat().onNewLobbyMessageReceived(pack.playerName, pack.message.toString(&GAME->translator()));
}

void ApplyOnLobbyScreenNetPackVisitor::visitLobbyGuiAction(LobbyGuiAction & pack)
{
	if(!lobby || !handler.isGuest())
		return;

	switch(pack.action)
	{
	case LobbyGuiAction::NO_TAB:
		lobby->toggleTab(lobby->curTab);
		break;
	case LobbyGuiAction::OPEN_OPTIONS:
		lobby->toggleTab(lobby->tabOpt);
		break;
	case LobbyGuiAction::OPEN_SCENARIO_LIST:
		lobby->toggleTab(lobby->tabSel);
		break;
	case LobbyGuiAction::OPEN_RANDOM_MAP_OPTIONS:
		lobby->toggleTab(lobby->tabRand);
		break;
	case LobbyGuiAction::OPEN_TURN_OPTIONS:
		lobby->toggleTab(lobby->tabTurnOptions);
		break;
	case LobbyGuiAction::OPEN_EXTRA_OPTIONS:
		lobby->toggleTab(lobby->tabExtraOptions);
		break;
	case LobbyGuiAction::BATTLE_MODE:
		lobby->toggleTab(lobby->tabBattleOnlyMode);
		break;
	}
}

void ApplyOnLobbyHandlerNetPackVisitor::visitLobbyRestartGame(LobbyRestartGame & pack)
{
	assert(handler.getState() == EClientState::GAMEPLAY);

	handler.restartGameplay();
	handler.sendStartGame();
}

void ApplyOnLobbyHandlerNetPackVisitor::visitLobbyPrepareStartGame(LobbyPrepareStartGame & pack)
{
	handler.logicConnection->enterLobbyConnectionMode();
}

void ApplyOnLobbyHandlerNetPackVisitor::visitLobbyStartGame(LobbyStartGame & pack)
{
	handler.setState(EClientState::STARTING);
	// lobby state is not updated on restart or quick load, so StartInfo of client may be from the previous game
	handler.si = pack.initializedStartInfo;
	handler.client = std::make_unique<CClient>();
	handler.startGameplay(pack.initializedGameState);
}

void ApplyOnLobbyScreenNetPackVisitor::visitLobbyStartGame(LobbyStartGame & pack)
{
	if(auto w = ENGINE->windows().topWindow<CLoadingScreen>())
	{
		w->finish();
		w->tick(0);
		w->redraw();
	}
}

void ApplyOnLobbyScreenNetPackVisitor::visitLobbyLoadProgress(LobbyLoadProgress & pack)
{
	if(auto w = ENGINE->windows().topWindow<CLoadingScreen>())
	{
		w->set(pack.progress);
		w->tick(0);
		w->redraw();
	}
}

void ApplyOnLobbyHandlerNetPackVisitor::visitLobbyModsCheck(LobbyModsCheck & pack)
{
	handler.onLobbyPreviewResponse(pack);
}

void ApplyOnLobbyHandlerNetPackVisitor::visitLobbyUpdateState(LobbyUpdateState & pack)
{
	pack.firstState = handler.hostClientId == GameConnectionID::INVALID;
	static_cast<LobbyState &>(handler) = pack.state;
	if(handler.getState() == EClientState::LOBBY && handler.si->mode == EStartMode::CAMPAIGN && handler.si->campState)
	{
		handler.setState(EClientState::LOBBY_CAMPAIGN);
		handler.campaignToStart.reset();
	}
	// the campaign state the previous texts came from is gone now
	handler.installLobbyTexts();
	// --opponent preselects computer slots in the lobby too, then the last choices per colour
	if(!handler.scenarioToStart)
	{
		handler.applyCommandLineOpponents();
		handler.applyRememberedOpponents();
	}
	// --lobby-map: select the map once, then show the options tab
	const std::string lobbyMap = settings["session"]["lobbyMap"].String();
	if(!lobbyMap.empty() && handler.isHost() && handler.getState() == EClientState::LOBBY)
	{
		static int mapRequests = 0;
		static bool optionsShown = false;
		// the lobby restores its last selected map after the first update, so ask until it shows ours
		const bool ourMap = boost::algorithm::iequals(handler.si->mapname, lobbyMap);
		if(!ourMap && mapRequests < 5)
		{
			++mapRequests;
			ScenarioSelection selection;
			selection.fileURI = lobbyMap;
			selection.type = ScenarioSelection::EType::MAP;
			handler.selectScenario(selection, nullptr);
		}
		else if(ourMap && !optionsShown && handler.mi && handler.mi->mapHeader)
		{
			optionsShown = true;
			if(auto lobby = ENGINE->windows().topWindow<CLobbyScreen>())
				lobby->toggleTab(lobby->tabOpt);

			// VCMI_LOBBY_SCREENSHOTS=<colour>: screenshots of the lobby and of that colour's opponent
			// picker (in the user data folder's extracted/screenshots), for checking the layout
			if(const char * pickerColor = std::getenv("VCMI_LOBBY_SCREENSHOTS"))
			{
				// "tan" or "tan:blue": the picker of the first colour, the details of the second slot
				std::vector<std::string> colors;
				boost::split(colors, std::string(pickerColor), boost::is_any_of(":"));
				const PlayerColor color(PlayerColor::decode(colors.front()));
				const PlayerColor detailsColor(PlayerColor::decode(colors.back()));
				std::thread([color, detailsColor]()
				{
					auto onMain = [](std::function<void()> f){ if(ENGINE) ENGINE->dispatchMainThread(f); };
					std::this_thread::sleep_for(std::chrono::seconds(5));
					onMain([](){ ENGINE->screenHandler().screenShot(); });
					std::this_thread::sleep_for(std::chrono::seconds(2));
					onMain([color](){ OpponentPickerWindow::open(color, ""); });
					std::this_thread::sleep_for(std::chrono::seconds(2));
					onMain([](){ ENGINE->screenHandler().screenShot(); });
					std::this_thread::sleep_for(std::chrono::seconds(2));
					onMain([detailsColor]()
					{
						for(const auto & window : ENGINE->windows().findWindows<OpponentPickerWindow>())
							window->close();
						std::string current;
						if(GAME->server().si && GAME->server().si->playerInfos.count(detailsColor))
							current = GAME->server().si->playerInfos.at(detailsColor).opponent;
						CRClickPopup::createAndPush(OpponentCatalog::get().describe(current));
					});
					std::this_thread::sleep_for(std::chrono::seconds(2));
					onMain([](){ ENGINE->screenHandler().screenShot(); });
				}).detach();
			}
		}
	}
	// VCMI_BATTLE_LAB_SCREENSHOT=1: open battle-only tab and save a screenshot for layout checks
	if(const char * shot = std::getenv("VCMI_BATTLE_LAB_SCREENSHOT"); shot && std::string(shot) == "1" && handler.isHost() && handler.getState() == EClientState::LOBBY)
	{
		static bool battleLabShotStarted = false;
		if(!battleLabShotStarted && ENGINE)
		{
			if(auto lobby = ENGINE->windows().topWindow<CLobbyScreen>())
			{
				battleLabShotStarted = true;
				std::thread([]()
				{
					auto onMain = [](std::function<void()> f){ if(ENGINE) ENGINE->dispatchMainThread(f); };
					std::this_thread::sleep_for(std::chrono::seconds(2));
					onMain([]()
					{
						if(auto lobby = ENGINE->windows().topWindow<CLobbyScreen>())
						{
							lobby->updateAfterStateChange();
							if(lobby->tabBattleOnlyMode)
								lobby->toggleTab(lobby->tabBattleOnlyMode);
						}
					});
					std::this_thread::sleep_for(std::chrono::seconds(2));
					onMain([](){ ENGINE->screenHandler().screenShot(); });
					std::this_thread::sleep_for(std::chrono::seconds(1));
					onMain([](){ GAME->onShutdownRequested(false); });
				}).detach();
			}
		}
	}
	if(handler.scenarioToStart && handler.mi)
	{
		// debug test games are played by AI only, so the player of this client leaves its color first
		if(settings["session"]["onlyai"].Bool() && handler.myFirstColor() != PlayerColor::CANNOT_DETERMINE)
		{
			handler.setPlayer(handler.myFirstColor());
			return;
		}
		// --opponent: wait for the state that has them before starting
		if(handler.applyCommandLineOpponents())
			return;

		handler.scenarioToStart.reset();
		handler.sendStartGame(settings["session"]["onlyai"].Bool());
	}
}

void ApplyOnLobbyHandlerNetPackVisitor::visitLobbyUpdateMapInfo(LobbyUpdateMapInfo & pack)
{
	handler.mi = pack.mapInfo;
	// the map info the previous texts came from is gone now
	handler.installLobbyTexts();
}

void ApplyOnLobbyHandlerNetPackVisitor::visitLobbyShowMessage(LobbyShowMessage & pack)
{
	// game started from command line has no lobby screen, so the error that blocks the start can not be resolved
	if(settings["session"]["testmap"].isNull() && settings["session"]["testsave"].isNull() && settings["session"]["battle"].isNull())
		return;

	const std::string message = pack.message.toString(&GAME->translator());
	if(ENGINE)
	{
		ENGINE->dispatchMainThread([message](){ handleFatalError(message, false); });
	}
	else
	{
		logGlobal->error("Failed to start game: %s", message);
		GAME->onShutdownRequested(false);
	}
	result = false;
}

void ApplyOnLobbyScreenNetPackVisitor::visitLobbyUpdateState(LobbyUpdateState & pack)
{
	if(!lobby) //stub: ignore message for game mode
		return;
		
	if(!lobby->bonusSel && handler.si->campState && handler.getState() == EClientState::LOBBY_CAMPAIGN)
	{
		auto bonusSel = std::make_shared<CBonusSelection>();
		lobby->bonusSel = bonusSel;
		if(!handler.si->campState->conqueredScenarios().size() && !handler.si->campState->getCampaign().getIntroVideo().empty() && ENGINE->video().open(handler.si->campState->getCampaign().getIntroVideo(), 1))
		{
			ENGINE->music().stopMusic();
			auto rim = handler.si->campState->getCampaign().getVideoRim().empty() ? ImagePath::builtin("INTRORIM") : handler.si->campState->getCampaign().getVideoRim();
			if(handler.si->campState->getCampaign().getVideoRim() == ImagePath::builtin("NONE"))
				rim = ImagePath();
			ENGINE->windows().createAndPushWindow<VideoWindow>(handler.si->campState->getCampaign().getIntroVideo(), rim, false, 1, [bonusSel](bool skipped){
				if(!GAME->server().si->campState->getCampaign().getMusic().empty())
					ENGINE->music().playMusic(GAME->server().si->campState->getCampaign().getMusic(), true, false);
				ENGINE->windows().pushWindow(bonusSel);
			});
		}
		else
			ENGINE->windows().pushWindow(bonusSel);
	}

	if(lobby->bonusSel)
		lobby->bonusSel->updateAfterStateChange();
	else
		lobby->updateAfterStateChange();

	if(pack.firstState)
		lobby->toggleMode(handler.isHost());

	if(pack.firstState && handler.campaignToStart)
		handler.startCampaign(handler.campaignToStart->fileURI, handler.campaignToStart->campaignSet);
}

void ApplyOnLobbyScreenNetPackVisitor::visitLobbyScenarioList(LobbyScenarioList & pack)
{
	// in-game save screen lists saves too, but it is not a lobby screen
	auto * screen = dynamic_cast<CSelectionBase *>(SEL);
	if(screen && screen->tabSel)
		screen->tabSel->onScenarioListReceived(pack);
}

void ApplyOnLobbyScreenNetPackVisitor::visitLobbyScenarioInfo(LobbyScenarioInfo & pack)
{
	auto * screen = dynamic_cast<CSavingScreen *>(SEL);
	if(screen)
		screen->onScenarioInfoReceived(pack);
}

void ApplyOnLobbyScreenNetPackVisitor::visitLobbyShowMessage(LobbyShowMessage & pack)
{
	if(!lobby) //stub: ignore message for game mode
		return;

	if(handler.campaignToStart)
	{
		// campaign started outside of the list was rejected, and its lobby is hidden
		handler.sendClientDisconnecting();
		lobby->close();
	}
	else
	{
		lobby->buttonStart->block(false);
	}
	handler.showServerError(pack.message.toString(&GAME->translator()));
}

void ApplyOnLobbyScreenNetPackVisitor::visitLobbySetBattleOnlyModeStartInfo(LobbySetBattleOnlyModeStartInfo & pack)
{
	if(lobby && lobby->tabBattleOnlyMode)
		lobby->tabBattleOnlyMode->applyStartInfo(pack.startInfo);
}
