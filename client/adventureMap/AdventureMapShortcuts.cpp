/*
 * AdventureMapShortcuts.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "AdventureMapShortcuts.h"

#include "../CMT.h"
#include "../CPlayerInterface.h"
#include "../CServerHandler.h"
#include "../PlayerLocalState.h"
#include "../GameEngine.h"
#include "../GameInstance.h"
#include "../gui/Shortcut.h"
#include "../gui/WindowHandler.h"
#include "../lobby/CSavingScreen.h"
#include "../mapView/mapHandler.h"
#include "../windows/CKingdomInterface.h"
#include "../windows/CSpellWindow.h"
#include "../windows/CMarketWindow.h"
#include "../windows/GUIClasses.h"
#include "../windows/InfoWindows.h"
#include "../windows/wiki/WikiWindow.h"
#include "../windows/settings/SettingsMainWindow.h"
#include "AdventureMapInterface.h"
#include "AdventureOptions.h"
#include "AdventureState.h"

#include "../replay/GameplayReplayer.h"
#include "../replay/ReplaySelectionWindow.h"

#include "../../lib/CConfigHandler.h"
#include "../../lib/CPlayerState.h"
#include "../../lib/callback/CCallback.h"
#include "../../lib/gameState/QuestInfo.h"
#include "../../lib/texts/CGeneralTextHandler.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/CGTownInstance.h"
#include "../../lib/mapObjects/MiscObjects.h"
#include "../../lib/mapping/CMap.h"
#include "../../lib/pathfinder/CGPathNode.h"
#include "../../lib/mapObjectConstructors/CObjectClassesHandler.h"

AdventureMapShortcuts::AdventureMapShortcuts(AdventureMapInterface & owner)
	: owner(owner)
	, state(EAdventureState::NOT_INITIALIZED)
	, mapLevel(0)
	, searchLast("")
{}

void AdventureMapShortcuts::setState(EAdventureState newState)
{
	state = newState;
}

EAdventureState AdventureMapShortcuts::getState() const
{
	return state;
}

void AdventureMapShortcuts::onMapViewMoved(const Rect & visibleArea, int newMapLevel)
{
	mapLevel = newMapLevel;
}

std::vector<AdventureMapShortcutState> AdventureMapShortcuts::getShortcuts()
{
	std::vector<AdventureMapShortcutState> result = {
		{ EShortcut::ADVENTURE_KINGDOM_OVERVIEW, optionInMapView(),      [this]() { this->showOverview(); } },
		{ EShortcut::ADVENTURE_EXIT_WORLD_VIEW,  optionInWorldView(),    [this]() { this->worldViewBack(); } },
		{ EShortcut::GLOBAL_CANCEL,              true,                   [this]() { this->cancel(); } },
		{ EShortcut::ADVENTURE_VIEW_WORLD,       optionInMapView(),      [this]() { this->worldViewScale1x(); } },
		{ EShortcut::ADVENTURE_VIEW_WORLD_X1,    optionInWorldView(),    [this]() { this->worldViewScale1x(); } },
		{ EShortcut::ADVENTURE_VIEW_WORLD_X2,    optionInWorldView(),    [this]() { this->worldViewScale2x(); } },
		{ EShortcut::ADVENTURE_VIEW_WORLD_X4,    optionInWorldView(),    [this]() { this->worldViewScale4x(); } },
		{ EShortcut::ADVENTURE_VIEW_STATISTIC,   optionViewStatistic(),  [this]() { this->viewStatistic(); } },
		{ EShortcut::ADVENTURE_TOGGLE_MAP_LEVEL, optionCanToggleLevel(), [this]() { this->switchMapLevel(); } },
		{ EShortcut::ADVENTURE_QUEST_LOG,        optionCanViewJournal(), [this]() { this->showJournal(); } },
		{ EShortcut::ADVENTURE_TOGGLE_SLEEP,     optionHeroSelected(),   [this]() { this->toggleSleepWake(); } },
		{ EShortcut::ADVENTURE_TOGGLE_GRID,      optionInMapView(),      [this]() { this->toggleGrid(); } },
		{ EShortcut::ADVENTURE_TOGGLE_VISITABLE, optionInMapView(),      [this]() { this->toggleVisitable(); } },
		{ EShortcut::ADVENTURE_TOGGLE_BLOCKED,   optionInMapView(),      [this]() { this->toggleBlocked(); } },
		{ EShortcut::ADVENTURE_SCREENSHOT_WHOLE_MAP, optionInMapView(),   [this]() { this->screenshotWholeMap(); } },
		{ EShortcut::ADVENTURE_TRACK_HERO,       optionInMapView(),      [this]() { this->toggleTrackHero(); } },
		{ EShortcut::ADVENTURE_SET_HERO_ASLEEP,  optionHeroAwake(),      [this]() { this->setHeroSleeping(); } },
		{ EShortcut::ADVENTURE_SET_HERO_AWAKE,   optionHeroSleeping(),   [this]() { this->setHeroAwake(); } },
		{ EShortcut::ADVENTURE_MOVE_HERO,        optionHeroCanMove(),    [this]() { this->moveHeroAlongPath(); } },
		{ EShortcut::ADVENTURE_CAST_SPELL,       optionHeroCanCastSpells(), [this]() { this->showSpellbook(); } },
		{ EShortcut::ADVENTURE_GAME_OPTIONS,     optionInMapView(),      [this]() { this->adventureOptions(); } },
		{ EShortcut::GLOBAL_OPTIONS,             optionInMapView(),      [this]() { this->systemOptions(); } },
		{ EShortcut::ADVENTURE_FIRST_HERO,       optionInMapView(),      [this]() { this->firstHero(); } },
		{ EShortcut::ADVENTURE_NEXT_HERO,        optionHasNextHero(),    [this]() { this->nextHero(); } },
		{ EShortcut::ADVENTURE_END_TURN,         optionCanEndTurn(),     [this]() { this->endTurn(); } },
		{ EShortcut::ADVENTURE_THIEVES_GUILD,    optionInMapView(),      [this]() { this->showThievesGuild(); } },
		{ EShortcut::ADVENTURE_VIEW_SCENARIO,    optionInMapView(),      [this]() { this->showScenarioInfo(); } },
		{ EShortcut::ADVENTURE_QUIT_GAME,        optionInMapView(),      [this]() { this->quitGame(); } },
		{ EShortcut::ADVENTURE_TO_MAIN_MENU,     optionInMapView(),      [this]() { this->toMainMenu(); } },
		{ EShortcut::ADVENTURE_SAVE_GAME,        optionInMapView() && !GAME->server().isGuest(), [this]() { this->saveGame(); } },
		{ EShortcut::ADVENTURE_NEW_GAME,         optionInMapView(),      [this]() { this->newGame(); } },
		{ EShortcut::ADVENTURE_LOAD_GAME,        optionInMapView(),      [this]() { this->loadGame(); } },
		{ EShortcut::ADVENTURE_QUICK_SAVE,       optionIsLocal(),        [this]() { this->quickSaveGame(); } },
		{ EShortcut::ADVENTURE_QUICK_LOAD,       optionQuickSaveLoad(),  [this]() { this->quickLoadGame(); } },
		{ EShortcut::ADVENTURE_RESTART_GAME,     optionInMapView(),      [this]() { this->restartGame(); } },
		{ EShortcut::ADVENTURE_DIG_GRAIL,        optionHeroDig(),        [this]() { this->digGrail(); } },
		{ EShortcut::ADVENTURE_REPLAY_TURN,      optionReplayTurn(),     [this]() { this->replayTurn(); } },
		{ EShortcut::ADVENTURE_VIEW_PUZZLE,      optionSidePanelActive(),[this]() { this->viewPuzzleMap(); } },
		{ EShortcut::ADVENTURE_VISIT_OBJECT,     optionCanVisitObject(), [this]() { this->visitObject(); } },
		{ EShortcut::ADVENTURE_VIEW_SELECTED,    optionInMapView(),      [this]() { this->openObject(); } },
		{ EShortcut::ADVENTURE_MARKETPLACE,      optionMarketplace(),    [this]() { this->showMarketplace(); } },
		{ EShortcut::ADVENTURE_ZOOM_IN,          optionSidePanelActive(),[this]() { this->zoom(+10); } },
		{ EShortcut::ADVENTURE_ZOOM_OUT,         optionSidePanelActive(),[this]() { this->zoom(-10); } },
		{ EShortcut::ADVENTURE_ZOOM_RESET,       optionSidePanelActive(),[this]() { this->zoom( 0); } },
		{ EShortcut::ADVENTURE_FIRST_TOWN,       optionInMapView(),      [this]() { this->firstTown(); } },
		{ EShortcut::ADVENTURE_NEXT_TOWN,        optionInMapView(),      [this]() { this->nextTown(); } },
		{ EShortcut::ADVENTURE_NEXT_OBJECT,      optionInMapView(),      [this]() { this->nextObject(); } },
		{ EShortcut::ADVENTURE_MOVE_HERO_SW,     optionHeroSelected(),   [this]() { this->moveHeroDirectional({-1, +1}); } },
		{ EShortcut::ADVENTURE_MOVE_HERO_SS,     optionHeroSelected(),   [this]() { this->moveHeroDirectional({ 0, +1}); } },
		{ EShortcut::ADVENTURE_MOVE_HERO_SE,     optionHeroSelected(),   [this]() { this->moveHeroDirectional({+1, +1}); } },
		{ EShortcut::ADVENTURE_MOVE_HERO_WW,     optionHeroSelected(),   [this]() { this->moveHeroDirectional({-1,  0}); } },
		{ EShortcut::ADVENTURE_MOVE_HERO_EE,     optionHeroSelected(),   [this]() { this->moveHeroDirectional({+1,  0}); } },
		{ EShortcut::ADVENTURE_MOVE_HERO_NW,     optionHeroSelected(),   [this]() { this->moveHeroDirectional({-1, -1}); } },
		{ EShortcut::ADVENTURE_MOVE_HERO_NN,     optionHeroSelected(),   [this]() { this->moveHeroDirectional({ 0, -1}); } },
		{ EShortcut::ADVENTURE_MOVE_HERO_NE,     optionHeroSelected(),   [this]() { this->moveHeroDirectional({+1, -1}); } },
		{ EShortcut::ADVENTURE_SEARCH,           optionSidePanelActive(),[this]() { this->search(false); } },
		{ EShortcut::ADVENTURE_SEARCH_CONTINUE,  optionSidePanelActive(),[this]() { this->search(true); } },
		{ EShortcut::ADVENTURE_DISEMBARK,        optionCanDisembark(),   [this]() { this->enterDisembarkMode(); } },
		{ EShortcut::ADVENTURE_OPEN_WIKI,        optionInMapView(),      [this]() { this->showWiki(); } },
		{ EShortcut::MAIN_MENU_LOBBY,            optionLobbyActive(),    [    ]() { ENGINE->user().onGlobalLobbyInterfaceActivated(); } }
	};
	return result;
}

void AdventureMapShortcuts::showOverview()
{
	ENGINE->windows().createAndPushWindow<CKingdomInterface>();
}

// single handler for every use of cancel, so one press cannot both leave a mode and open the menu
void AdventureMapShortcuts::cancel()
{
	switch(state)
	{
		case EAdventureState::CASTING_SPELL:
			owner.hotkeyAbortCastingMode();
			break;
		case EAdventureState::DISEMBARKING:
			owner.exitDisembarkMode();
			break;
		case EAdventureState::WORLD_VIEW:
			worldViewBack();
			break;
		case EAdventureState::MAKING_TURN:
			systemOptions();
			break;
		default:
			break;
	}
}

void AdventureMapShortcuts::worldViewBack()
{
	owner.hotkeyExitWorldView();

	auto hero = GAME->interface()->localState->getCurrentHero();
	if (hero)
		owner.centerOnObject(hero);
}

void AdventureMapShortcuts::worldViewScale1x()
{
	// TODO set corresponding scale button to "selected" mode
	owner.openWorldView(7);
}

void AdventureMapShortcuts::worldViewScale2x()
{
	owner.openWorldView(11);
}

void AdventureMapShortcuts::worldViewScale4x()
{
	owner.openWorldView(16);
}

void AdventureMapShortcuts::viewStatistic()
{
	GAME->interface()->cb->requestStatistic();
}

void AdventureMapShortcuts::switchMapLevel()
{
	owner.hotkeySwitchMapLevel();
}

void AdventureMapShortcuts::showJournal()
{
	GAME->interface()->showJournal();
}

void AdventureMapShortcuts::showWiki()
{
	ENGINE->windows().createAndPushWindow<WikiWindow>();
}

void AdventureMapShortcuts::toggleTrackHero()
{
	Settings s = settings.write["session"];
	s["adventureTrackHero"].Bool() = !settings["session"]["adventureTrackHero"].Bool();
}

void AdventureMapShortcuts::toggleGrid()
{
	Settings s = settings.write["gameTweaks"];
	s["showGrid"].Bool() = !settings["gameTweaks"]["showGrid"].Bool();
}

void AdventureMapShortcuts::toggleVisitable()
{
	Settings s = settings.write["session"];
	s["showVisitable"].Bool() = !settings["session"]["showVisitable"].Bool();
}

void AdventureMapShortcuts::toggleBlocked()
{
	Settings s = settings.write["session"];
	s["showBlocked"].Bool() = !settings["session"]["showBlocked"].Bool();
}

void AdventureMapShortcuts::screenshotWholeMap()
{
	owner.hotkeyScreenshotWholeMap();
}

void AdventureMapShortcuts::toggleSleepWake()
{
	if (!optionHeroSelected())
		return;

	if (optionHeroAwake())
		setHeroSleeping();
	else
		setHeroAwake();
}

void AdventureMapShortcuts::setHeroSleeping()
{
	const CGHeroInstance *h = GAME->interface()->localState->getCurrentHero();
	if (h)
	{
		GAME->interface()->localState->setHeroAsleep(h);
		owner.onHeroChanged(h);
		nextHero();
	}
}

void AdventureMapShortcuts::setHeroAwake()
{
	const CGHeroInstance *h = GAME->interface()->localState->getCurrentHero();
	if (h)
	{
		GAME->interface()->localState->setHeroAwaken(h);
		owner.onHeroChanged(h);
	}
}

void AdventureMapShortcuts::moveHeroAlongPath()
{
	const CGHeroInstance *h = GAME->interface()->localState->getCurrentHero();
	if (!h || !GAME->interface()->localState->hasPath(h))
		return;

	GAME->interface()->moveHero(h, GAME->interface()->localState->getPath(h));
}

void AdventureMapShortcuts::showSpellbook()
{
	if (!GAME->interface()->localState->getCurrentHero())
		return;

	owner.centerOnObject(GAME->interface()->localState->getCurrentHero());

	ENGINE->windows().createAndPushWindow<CSpellWindow>(GAME->interface()->localState->getCurrentHero(), GAME->interface(), false);
}

void AdventureMapShortcuts::adventureOptions()
{
	ENGINE->windows().createAndPushWindow<AdventureOptions>();
}

void AdventureMapShortcuts::systemOptions()
{
	ENGINE->windows().createAndPushWindow<SettingsMainWindow>();
}

void AdventureMapShortcuts::firstHero()
{
	if (!GAME->interface()->localState->getWanderingHeroes().empty())
	{
		const auto * hero = GAME->interface()->localState->getWanderingHero(0);
		GAME->interface()->localState->setSelection(hero);
		owner.centerOnObject(hero);
	}
}

void AdventureMapShortcuts::nextHero()
{
	const auto * currHero = GAME->interface()->localState->getCurrentHero();
	const auto * nextHero = GAME->interface()->localState->getNextWanderingHero(currHero);

	if (nextHero)
	{
		GAME->interface()->localState->setSelection(nextHero);
		owner.centerOnObject(nextHero);
	}
}

void AdventureMapShortcuts::endTurn()
{
	if(!GAME->interface()->makingTurn)
		return;

	auto showMoveReminderDialog = [this]()
	{
		GAME->interface()->showYesNoDialog(
			LIBRARY->generaltexth->allTexts[55],
			[this](){ owner.hotkeyEndingTurn(); },
			nullptr
		);
	};

	if(settings["adventure"]["heroReminder"].Bool())
	{
		for(const auto hero : GAME->interface()->localState->getWanderingHeroes())
		{
			if(!GAME->interface()->localState->isHeroSleeping(hero) && hero->movementPointsRemaining() > 0)
			{
				GAME->interface()->localState->verifyPath(hero);

				// Only show hero reminder if conditions are met:
				// - There are still movement points
				// - Hero doesn't have a path or there are enough points for the first step on path
				if(!GAME->interface()->localState->hasPath(hero))
				{
					showMoveReminderDialog();
					return;
				}

				const auto path = GAME->interface()->localState->getPath(hero);
				if (!path.hasNextNode() || path.nextNode().turns == 0)
				{
					showMoveReminderDialog();
					return;
				}
			}
		}
	}
	owner.hotkeyEndingTurn();
}

void AdventureMapShortcuts::showThievesGuild()
{
	//find first town with tavern
	auto itr = std::ranges::find_if(GAME->interface()->localState->getOwnedTowns(), [](const CGTownInstance * town)
	{
		return town->hasBuilt(BuildingID::TAVERN);
	});

	if(itr != GAME->interface()->localState->getOwnedTowns().end())
		GAME->interface()->showThievesGuildWindow(*itr);
	else
		GAME->interface()->showInfoDialog(LIBRARY->generaltexth->translate("vcmi.adventureMap.noTownWithTavern"));
}

void AdventureMapShortcuts::showScenarioInfo()
{
	AdventureOptions::showScenarioInfo();
}

void AdventureMapShortcuts::toMainMenu()
{
	GAME->interface()->showYesNoDialog(
		LIBRARY->generaltexth->allTexts[578],
		[]()
		{
			GAME->server().endGameplay();
			GAME->mainmenu()->menu->switchToTab("main");
		},
		0
		);
}

void AdventureMapShortcuts::newGame()
{
	GAME->interface()->showYesNoDialog(
		LIBRARY->generaltexth->allTexts[578],
		[]()
		{
			GAME->server().endGameplay();
			GAME->mainmenu()->menu->switchToTab("new");
		},
		nullptr
		);
}

void AdventureMapShortcuts::quitGame()
{
	GAME->interface()->showYesNoDialog(
		LIBRARY->generaltexth->allTexts[578],
		[](){ GAME->onShutdownRequested(false);},
		nullptr
		);
}

void AdventureMapShortcuts::saveGame()
{
	ENGINE->windows().createAndPushWindow<CSavingScreen>();
}

void AdventureMapShortcuts::loadGame()
{
	GAME->interface()->proposeLoadingGame();
}

void AdventureMapShortcuts::quickSaveGame()
{
	GAME->interface()->quickSaveGame();
}

void AdventureMapShortcuts::quickLoadGame()
{
	GAME->interface()->proposeQuickLoadingGame();
}

void AdventureMapShortcuts::digGrail()
{
	const CGHeroInstance *h = GAME->interface()->localState->getCurrentHero();

	if(h && GAME->interface()->makingTurn)
		GAME->interface()->tryDigging(h);
}

void AdventureMapShortcuts::replayTurn()
{
	// while a replay is running the very same shortcut ends it again
	if(GAME->server().isReplayActive())
	{
		GAME->server().replayer().requestStop();
		return;
	}

	ReplaySelection::showSelectionDialog();
}

void AdventureMapShortcuts::viewPuzzleMap()
{
	GAME->interface()->showPuzzleMap();
}

void AdventureMapShortcuts::restartGame()
{
	GAME->interface()->showYesNoDialog(
		LIBRARY->generaltexth->translate("vcmi.adventureMap.confirmRestartGame"),
		[]()
		{
			ENGINE->dispatchMainThread(
				[]()
				{
					GAME->server().sendRestartGame();
				}
			);
		},
		nullptr
	);
}

void AdventureMapShortcuts::visitObject()
{
	const CGHeroInstance *h = GAME->interface()->localState->getCurrentHero();

	if(h)
		GAME->interface()->cb->moveHero(h, h->pos, false);
}

void AdventureMapShortcuts::enterDisembarkMode()
{
	owner.enterDisembarkMode();
}

void AdventureMapShortcuts::openObject()
{
	const CGHeroInstance *h = GAME->interface()->localState->getCurrentHero();
	const CGTownInstance *t = GAME->interface()->localState->getCurrentTown();
	if(h)
		GAME->interface()->openHeroWindow(h);

	if(t)
		GAME->interface()->openTownWindow(t);
}

void AdventureMapShortcuts::showMarketplace()
{
	//check if we have any marketplace
	const CGTownInstance *townWithMarket = nullptr;
	for(const CGTownInstance *t : GAME->interface()->cb->getTownsInfo())
	{
		if(t->hasBuilt(BuildingID::MARKETPLACE))
		{
			townWithMarket = t;
			break;
		}
	}

	if(townWithMarket) //if any town has marketplace, open window
		ENGINE->windows().createAndPushWindow<CMarketWindow>(townWithMarket, nullptr, nullptr, EMarketMode::RESOURCE_RESOURCE);
	else //if not - complain
		GAME->interface()->showInfoDialog(LIBRARY->generaltexth->translate("vcmi.adventureMap.noTownWithMarket"));
}

void AdventureMapShortcuts::firstTown()
{
	if (!GAME->interface()->localState->getOwnedTowns().empty())
	{
		const auto * town = GAME->interface()->localState->getOwnedTown(0);
		GAME->interface()->localState->setSelection(town);
		owner.centerOnObject(town);
	}
}

void AdventureMapShortcuts::nextTown()
{
	owner.hotkeyNextTown();
}

void AdventureMapShortcuts::zoom( int distance)
{
	owner.hotkeyZoom(distance, false);
}

void AdventureMapShortcuts::search(bool next)
{
	auto getColor = [](MapObjectID id ){
		switch (id)
		{
		case MapObjectID::HERO:
			return ColorRGBA{ 0, 192, 0};
		case MapObjectID::MONSTER:
			return ColorRGBA{ 255, 0, 0};
		case MapObjectID::TOWN:
			return ColorRGBA{ 100, 100, 255};
		case MapObjectID::MINE:
			return ColorRGBA{ 255, 153, 204};
		case MapObjectID::RESOURCE:
			return ColorRGBA{ 255, 51, 255};
		case MapObjectID::ARTIFACT:
			return ColorRGBA{ 192, 255, 0};
		default:
			return Colors::WHITE;
		}
	};

	// count of elements for each group (map is already sorted)
	std::map<std::pair<std::string, ColorRGBA>, int> mapObjCount;
	for(auto & obj : GAME->interface()->cb->getAllVisitableObjs())
		mapObjCount[{GAME->interface()->cb->getObjInstance(obj->id)->getObjectName().toString(&GAME->translator()), getColor(obj->ID)}]++;

	// convert to vector for indexed access
	std::vector<std::pair<std::pair<std::string, ColorRGBA>, int>> textCountList;
	for (auto itr = mapObjCount.begin(); itr != mapObjCount.end(); ++itr)
		textCountList.push_back({(*itr).first, (*itr).second});

	// get pos of last selection
	int lastSel = 0;
	for(int i = 0; i < textCountList.size(); i++)
		if(textCountList[i].first.first == searchLast)
			lastSel = i;

	// create texts
	std::vector<std::string> texts;
	for(auto & obj : textCountList)
		texts.push_back("{" + Colors::colorToHexString(obj.first.second) + "|" + obj.first.first + "}" + " (" + std::to_string(obj.second) + ")");

	// function to center element from list on map
	auto selectObjOnMap = [this, textCountList](int index)
		{
			auto selObj = textCountList[index].first;

			// filter for matching objects
			std::vector<const CGObjectInstance *> selVisitableObjInstances;
			for(auto & obj : GAME->interface()->cb->getAllVisitableObjs())
				if(selObj.first == GAME->interface()->cb->getObjInstance(obj->id)->getObjectName().toString(&GAME->translator()))
					selVisitableObjInstances.push_back(obj);
			if(selVisitableObjInstances.empty())
				return;

			const auto * currentHero = GAME->interface()->localState->getCurrentHero();
			if(currentHero)
			{
				const int3 searchOrigin = currentHero->visitablePos();
				if(searchHeroID != currentHero->id || searchHeroPosition != searchOrigin)
					searchVisitedObjects.clear();
				searchHeroID = currentHero->id;
				searchHeroPosition = searchOrigin;

				std::ranges::sort(selVisitableObjInstances, [&searchOrigin](const auto * lhs, const auto * rhs)
				{
					const auto lhsKey = std::make_tuple(lhs->visitablePos().z != searchOrigin.z, lhs->visitablePos().dist2dSQ(searchOrigin), lhs->id);
					const auto rhsKey = std::make_tuple(rhs->visitablePos().z != searchOrigin.z, rhs->visitablePos().dist2dSQ(searchOrigin), rhs->id);
					return lhsKey < rhsKey;
				});
			}
			else if(searchHeroID != ObjectInstanceID::NONE)
			{
				searchVisitedObjects.clear();
				searchHeroID = ObjectInstanceID::NONE;
				searchHeroPosition.reset();
			}

			if(searchLast != selObj.first)
				searchVisitedObjects.clear();

			auto nextObject = std::ranges::find_if(selVisitableObjInstances, [this](const auto * object)
			{
				return !searchVisitedObjects.contains(object->id);
			});

			if(nextObject == selVisitableObjInstances.end())
			{
				searchVisitedObjects.clear();
				nextObject = selVisitableObjInstances.begin();
			}

			auto objInst = *nextObject;
			owner.centerOnObject(objInst);
			searchLast = objInst->getObjectName().toString(&GAME->translator());
			searchVisitedObjects.insert(objInst->id);
		};
	auto openObjMap = [textCountList](int index)
		{
			auto selObj = textCountList[index].first;

			// filter for matching objects
			std::vector<const CGObjectInstance *> selVisitableObjInstances;
			for(auto & obj : GAME->interface()->cb->getAllVisitableObjs())
				if(selObj.first == GAME->interface()->cb->getObjInstance(obj->id)->getObjectName().toString(&GAME->translator()))
					selVisitableObjInstances.push_back(obj);

			ENGINE->windows().createAndPushWindow<SearchPopup>(selVisitableObjInstances);
		};

	if(next)
		selectObjOnMap(lastSel);
	else
	{
		auto window = std::make_shared<CObjectListWindow>(texts, nullptr, LIBRARY->generaltexth->translate("vcmi.adventureMap.search.hover"), LIBRARY->generaltexth->translate("vcmi.adventureMap.search.tip"), [selectObjOnMap](int index){ selectObjOnMap(index); }, lastSel, std::vector<std::shared_ptr<IImage>>(), true);
		window->onPopup = openObjMap;
		ENGINE->windows().pushWindow(window);
	}
}

bool AdventureMapShortcuts::optionCanDisembark()
{
	const CGHeroInstance *hero = GAME->interface()->localState->getCurrentHero();
	return optionInMapView() && hero && hero->inBoat();
}

bool AdventureMapShortcuts::optionDisembarking()
{
	return state == EAdventureState::DISEMBARKING;
}

void AdventureMapShortcuts::nextObject()
{
	const CGHeroInstance *h = GAME->interface()->localState->getCurrentHero();
	const CGTownInstance *t = GAME->interface()->localState->getCurrentTown();
	if(h)
		nextHero();

	if(t)
		nextTown();
}

void AdventureMapShortcuts::moveHeroDirectional(const Point & direction)
{
	const CGHeroInstance *h = GAME->interface()->localState->getCurrentHero(); //selected hero

	if(!h)
		return;

	if (GAME->map().hasOngoingAnimations())
		return;

	int3 dst = h->visitablePos() + int3(direction.x, direction.y, 0);

	if (!GAME->map().isInMap((dst)))
		return;

	EPathfindingLayer destinationLayer = EPathfindingLayer::AUTO;
	if (h->inBoat() && h->getBoat()->layer == EPathfindingLayer::AVIATE)
		destinationLayer = EPathfindingLayer::AVIATE;

	if (!GAME->interface()->localState->setPath(h, dst, destinationLayer))
		return;

	const CGPath & path = GAME->interface()->localState->getPath(h);

	if (path.nodes.size() > 2)
		owner.onHeroChanged(h);
	else
		if(path.nodes[0].turns == 0)
			GAME->interface()->moveHero(h, path);
}

bool AdventureMapShortcuts::optionCanViewJournal()
{
	return optionInMapView() && GAME->interface()->hasJournalEntries();
}

bool AdventureMapShortcuts::optionCanToggleLevel()
{
	return optionSidePanelActive() && GAME->interface()->cb->getMapSize().z > 1;
}

int AdventureMapShortcuts::optionMapLevel()
{
	return mapLevel;
}

bool AdventureMapShortcuts::optionHeroSleeping()
{
	const CGHeroInstance *hero = GAME->interface()->localState->getCurrentHero();
	return optionInMapView() && hero && GAME->interface()->localState->isHeroSleeping(hero);
}

bool AdventureMapShortcuts::optionHeroAwake()
{
	const CGHeroInstance *hero = GAME->interface()->localState->getCurrentHero();
	return optionInMapView() && hero && !GAME->interface()->localState->isHeroSleeping(hero);
}

bool AdventureMapShortcuts::optionCanVisitObject()
{
	if (!optionHeroSelected() || GAME->interface()->isHeroMoving())
		return false;

	auto * hero = GAME->interface()->localState->getCurrentHero();
	auto objects = GAME->interface()->cb->getVisitableObjs(hero->visitablePos());

	return objects.size() > 1; // there is object other than our hero
}

bool AdventureMapShortcuts::optionHeroSelected()
{
	return optionInMapView() && GAME->interface()->localState->getCurrentHero() != nullptr;
}

bool AdventureMapShortcuts::optionHeroCanCastSpells()
{
	return optionHeroSelected() && GAME->interface()->localState->getCurrentHero()->canCastAdventureSpells();
}

bool AdventureMapShortcuts::optionHeroCanMove()
{
	const auto * hero = GAME->interface()->localState->getCurrentHero();
	return optionInMapView() && hero && GAME->interface()->localState->hasPath(hero) && GAME->interface()->localState->getPath(hero).nextNode().turns == 0;
}

bool AdventureMapShortcuts::optionHasNextHero()
{
	const auto * hero = GAME->interface()->localState->getCurrentHero();
	const auto * nextSuitableHero = GAME->interface()->localState->getNextWanderingHero(hero);

	return optionInMapView() && nextSuitableHero != nullptr;
}

bool AdventureMapShortcuts::optionCanEndTurn()
{
	return optionInMapView() && GAME->interface()->makingTurn;
}

bool AdventureMapShortcuts::optionSpellcasting()
{
	return state == EAdventureState::CASTING_SPELL;
}

bool AdventureMapShortcuts::optionInMapView()
{
	return state == EAdventureState::MAKING_TURN;
}

bool AdventureMapShortcuts::optionReplayTurn()
{
	// enabled during own turn to start a replay, and during a replay to interrupt it
	return state == EAdventureState::MAKING_TURN || GAME->server().isReplayActive();
}

bool AdventureMapShortcuts::optionInWorldView()
{
	return state == EAdventureState::WORLD_VIEW;
}

bool AdventureMapShortcuts::optionSidePanelActive()
{
	return state == EAdventureState::MAKING_TURN || state == EAdventureState::WORLD_VIEW;
}

bool AdventureMapShortcuts::optionLobbyActive()
{
	return optionSidePanelActive() && !ENGINE->isDemoData();
}

bool AdventureMapShortcuts::optionMapScrollingActive()
{
	return state == EAdventureState::MAKING_TURN || state == EAdventureState::WORLD_VIEW;
}

bool AdventureMapShortcuts::optionMapViewActive()
{
	return state == EAdventureState::MAKING_TURN || state == EAdventureState::WORLD_VIEW || state == EAdventureState::CASTING_SPELL || state == EAdventureState::DISEMBARKING;
}

bool AdventureMapShortcuts::optionMarketplace()
{
	if(state != EAdventureState::MAKING_TURN)
		return false;
	for(const CGTownInstance *t : GAME->interface()->cb->getTownsInfo())
		if(t->hasBuilt(BuildingID::MARKETPLACE))
			return true;
	return false;
}

bool AdventureMapShortcuts::optionHeroBoat(const EPathfindingLayer & layer)
{
	const CGHeroInstance *hero = GAME->interface()->localState->getCurrentHero();
	return optionInMapView() && hero && hero->inBoat() && hero->getBoat()->layer == layer;
}

bool AdventureMapShortcuts::optionHeroDig()
{
	auto hero = GAME->interface()->localState->getCurrentHero();
	return optionInMapView() && hero && !GAME->interface()->isHeroMoving() && hero->diggingStatus() == EDiggingStatus::CAN_DIG;
}

bool AdventureMapShortcuts::optionViewStatistic()
{
	if(!GAME->interface()->makingTurn)
		return false;
	auto day = GAME->interface()->cb->getCalendar().getCurrentDay();
	return optionInMapView() && day > 1;
}

bool AdventureMapShortcuts::optionIsLocal()
{
	if (!optionInMapView() || !GAME->server().isHost() || !(GAME->server().serverMode == EServerMode::LOCAL))
		return false;

	//exclude local multiplayer games (hot seat is ok)
	auto hostClientId = GAME->server().hostClientId;
	for(const auto& playerName : GAME->server().playerNames)
	{
		if(playerName.second.connection != hostClientId)
			return false;
	}
	return true;
}

bool AdventureMapShortcuts::optionQuickSaveLoad()
{
	return optionIsLocal() && GAME->server().hasQuickSave();
}
