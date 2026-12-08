/*
 * GameInstance.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "GameInstance.h"

#include "CPlayerInterface.h"
#include "ClientLibraries.h"
#include "CMT.h"
#include "CServerHandler.h"
#include "GameEngine.h"
#include "Translator.h"
#include "adventureMap/AdventureMapInterface.h"
#include "gui/WindowHandler.h"
#include "mapView/mapHandler.h"
#include "globalLobby/GlobalLobbyClient.h"
#include "mainmenu/CMainMenu.h"
#include "gui/CursorHandler.h"
#include "media/IMusicPlayer.h"
#include "render/Graphics.h"
#include "render/IRenderHandler.h"
#include "windows/CMessage.h"
#include "windows/InfoWindows.h"

#include "../lib/CConfigHandler.h"
#include "../lib/AsyncRunner.h"
#include "../lib/CStopWatch.h"
#include "../lib/GameLibrary.h"
#include "../lib/modding/CModHandler.h"
#include "../lib/modding/ModDescription.h"
#include "../lib/modding/ModManager.h"
#include "../lib/texts/MetaString.h"
#include "../lib/LoadMemoryTrace.h"
#include "../lib/callback/CCallback.h"
#include "../lib/filesystem/SavegamePath.h"
#include "../lib/memory/MemoryBudget.h"
#include "../lib/battle/BattleTrace.h"
#include "../lib/texts/CGeneralTextHandler.h"

std::unique_ptr<GameInstance> GAME = nullptr;

GameInstance::GameInstance(std::unique_ptr<ModManager> modManager)
	: librariesInstance(std::make_unique<ClientLibraries>(std::move(modManager)))
	, translatorInstance(std::make_unique<CompositeTranslator>())
	, serverInstance(std::make_unique<CServerHandler>())
	, interfaceInstance(nullptr)
{
}

GameInstance::~GameInstance() = default;

ClientLibraries & GameInstance::libraries()
{
	return *librariesInstance;
}

CServerHandler & GameInstance::server()
{
	if (!serverInstance)
		throw std::runtime_error("Invalid access to GameInstance::server");

	return *serverInstance;
}

ITranslator & GameInstance::translator()
{
	return *translatorInstance;
}

CMapHandler & GameInstance::map()
{
	if (!mapInstance)
		throw std::runtime_error("Invalid access to GameInstance::map");

	return *mapInstance;
}

std::shared_ptr<CMainMenu> GameInstance::mainmenu()
{
	if(settings["session"]["headless"].Bool())
		return nullptr;

	if (!mainMenuInstance)
	{
		loadMemoryTrace::checkpoint(logGlobal, "client.main-menu.begin");
		mainMenuInstance = std::make_shared<CMainMenu>();
		loadMemoryTrace::checkpoint(logGlobal, "client.main-menu.end");
	}

	return mainMenuInstance;
}

void GameInstance::createLibraryClientState()
{
	if (!ENGINE)
		return;

	CStopWatch timer;
	ENGINE->initAudio();
	loadMemoryTrace::checkpoint(logGlobal, "client.audio.ready");
	graphics = new Graphics(); // should be before curh
	ENGINE->renderHandler().onLibraryLoadingFinished(LIBRARY);
	loadMemoryTrace::checkpoint(logGlobal, "client.graphics.ready");

	CMessage::init();
	logGlobal->info("Message handler: %d ms", timer.getDiff());

	ENGINE->cursor().init();
	ENGINE->cursor().show();
}

void GameInstance::releaseLibraryClientState()
{
	server().onLibraryUnloading();

	if (!ENGINE)
		return;

	ENGINE->windows().clear();
	mainMenuInstance.reset();
	mainMenuConfigInstance.reset();
	ENGINE->music().stopMusic(0);

	// asset tasks hold images of current library
	ENGINE->async().wait();

	CMessage::dispose();
	delete graphics;
	graphics = nullptr;
	ENGINE->renderHandler().onLibraryUnloading();
}

void GameInstance::checkForModLoadingFailure()
{
	const auto & brokenMods = LIBRARY->modh->getModsWithFailedRequests();
	if (brokenMods.empty())
		return;

	MetaString messageText;
	messageText.appendTextID("vcmi.client.errors.modLoadingFailure");

	for (const auto & modID : brokenMods)
	{
		messageText.appendRawString(LIBRARY->modh->getModInfo(modID).getName());
		messageText.appendEOL();
	}
	CInfoWindow::showInfoDialog(messageText.toString(&translator()), {});
}

const CMainMenuConfig & GameInstance::mainMenuConfig()
{
	if (!mainMenuConfigInstance)
		mainMenuConfigInstance = std::make_unique<CMainMenuConfig>();

	return *mainMenuConfigInstance;
}

CPlayerInterface * GameInstance::interface()
{
	return interfaceInstance;
}

void GameInstance::setServerInstance(std::unique_ptr<CServerHandler> ptr)
{
	serverInstance = std::move(ptr);
}

void GameInstance::setMapInstance(std::unique_ptr<CMapHandler> ptr)
{
	mapInstance = std::move(ptr);
}

std::unique_ptr<CMapHandler> GameInstance::swapMapInstance(std::unique_ptr<CMapHandler> ptr)
{
	std::swap(mapInstance, ptr);
	return ptr;
}

void GameInstance::setInterfaceInstance(CPlayerInterface * ptr)
{
	interfaceInstance = ptr;
}

void GameInstance::onGlobalLobbyInterfaceActivated()
{
	if(frameRenderingSuspended() || ENGINE->isDemoData())
		return;

	server().getGlobalLobby().activateInterface();
}

void GameInstance::onUpdate()
{
	server().pollLowMemoryRecovery(deferredShutdown.value_or(true));
	if(frameRenderingSuspended())
		return;
	if(deferredShutdown)
	{
		const bool ask = *deferredShutdown;
		deferredShutdown.reset();
		onShutdownRequested(ask);
		return;
	}

#ifdef VCMI_IOS
	const auto now = LowMemoryRecoveryPolicy::Clock::now();
	if(now >= nextMemoryRecoverySample)
	{
		nextMemoryRecoverySample = now + std::chrono::milliseconds(250);
		auto & budget = MemoryBudget::instance();
		const auto memory = budget.observe();
		const auto headroom = memory.state == MemorySampleState::Valid
			? memory.sample.headroom.bytes : std::nullopt;
		const auto battleReserve = CPlayerInterface::battleInt && memory.calibratedLimitBytes ? memory.reserveBytes : 0;
		if(lowMemoryRecovery.needsRecovery(headroom, now, battleReserve) && server().canRecoverFromLowMemory())
		{
			// A routine scan can be cooling down or have run before the last GPU releases.
			const auto requested = memory.reserveBytes > *headroom ? memory.reserveBytes - *headroom : 0;
			const auto released = ENGINE->renderHandler().reclaimProcessMemory(requested);
			const auto after = budget.observe();
			const auto remaining = after.state == MemorySampleState::Valid
				? after.sample.headroom.bytes : std::nullopt;
			const bool stillLow = lowMemoryRecovery.needsRecovery(remaining, LowMemoryRecoveryPolicy::Clock::now(), battleReserve);
			battleTrace::write(logGlobal, "[low-memory] stage=emergency-reclaim before=%llu after=%lld footprint=%llu reserve=%llu pending=%llu released=%llu source=%d recovery_required=%d",
				static_cast<unsigned long long>(*headroom), remaining ? static_cast<long long>(*remaining) : -1LL,
				static_cast<unsigned long long>(after.sample.footprint.bytes.value_or(0)),
				static_cast<unsigned long long>(after.reserveBytes), static_cast<unsigned long long>(after.pendingBytes),
				static_cast<unsigned long long>(released), static_cast<int>(after.sample.headroom.source),
				static_cast<int>(stillLow));
			if(stillLow && server().requestLowMemoryRecovery())
			{
				lowMemoryRecovery.recoveryStarted();
				return;
			}
		}
	}
#endif

	// main menu with nothing above it: lobby, game, epilogue and their message windows are gone
	if (librariesInstance->isReturnRequested() && mainMenuInstance && ENGINE->windows().isTopWindow(mainMenuInstance->menu) && !serverInstance->logicConnection)
		returnToHomeLibrary();

	if (interfaceInstance)
		interfaceInstance->update();
}

bool GameInstance::capturedAllEvents()
{
	if(frameRenderingSuspended())
		return true;
	// a replay animates constantly, which would otherwise swallow every event and make the
	// abort button unreachable. Nothing can be disturbed - the replayed game is a throw-away copy.
	if (serverInstance && serverInstance->isReplayActive())
		return false;

	if (interfaceInstance)
		return interfaceInstance->capturedAllEvents();
	else
		return false;
}

bool GameInstance::frameRenderingSuspended() const
{
	return serverInstance && serverInstance->isLowMemoryRecoveryActive();
}

bool GameInstance::wantsFrameRendered()
{
	// Only the plain adventure map may skip a frame: a battle or a window above it animates on
	// its own, and the hero keeps counting as moving while they are up.
	if (CPlayerInterface::battleInt)
		return true;

	if (!adventureInt || !ENGINE->windows().isTopWindow(adventureInt))
		return true;

	// between two steps of a walking hero nothing moves, and rendering it only delays the
	// netpacks that would start the next step
	if (interfaceInstance && mapInstance && interfaceInstance->isHeroMoving())
		return mapInstance->hasOngoingAnimations();

	return true;
}

void GameInstance::returnToHomeLibrary()
{
	const size_t tab = mainMenuInstance->menu->getActiveTab();
	librariesInstance->returnToHomeLibrary([this, tab](bool success)
	{
		serverInstance->showMainMenu();
		mainmenu()->menu->switchToTab(tab);
	});
}

void GameInstance::onShutdownRequested(bool ask)
{
	if(frameRenderingSuspended())
	{
		deferredShutdown = deferredShutdown.value_or(true) && ask;
		return;
	}
	if(!ENGINE)
	{
		if(server().client)
			server().endGameplay();
		server().stopNetwork();
		return;
	}

	auto doQuit = [this]()
	{
		if(frameRenderingSuspended())
		{
			deferredShutdown = false;
			return;
		}
		throw GameShutdownException();
	};

	if(!ask)
		doQuit();
	else
	{
		if (interface())
			interface()->showYesNoDialog(LIBRARY->generaltexth->allTexts[69], doQuit, nullptr);
		else
			CInfoWindow::showYesNoDialog(LIBRARY->generaltexth->allTexts[69], {}, doQuit, {}, PlayerColor(1));
	}
}

void GameInstance::onAppPaused()
{
	pauseAutoSave();
}

void GameInstance::pauseAutoSave()
{
	if(frameRenderingSuspended())
		return;
	logGlobal->info("Received pause save game request");
	if(!GAME->interface() || !GAME->interface()->cb)
	{
		logGlobal->info("... but no active player interface found!");
		return;
	}

	if (!GAME->server().logicConnection)
	{
		logGlobal->info("... but no active connection found!");
		return;
	}

	if(!GAME->interface()->cb->getActiveBattles().empty())
	{
		logGlobal->info("... but player is in battle, skipping autosave!");
		return;
	}

	const std::string autosavePath = SavegamePath::getPath(
		*GAME->interface()->cb->getStartInfo(),
		*GAME->interface()->cb->getMapHeader(),
		"PauseAutosave"
	);
	GAME->interface()->cb->save(autosavePath, false);
}
