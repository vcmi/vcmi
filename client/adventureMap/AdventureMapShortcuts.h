/*
 * AdventureMapShortcuts.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#pragma once

#include "../../lib/constants/EntityIdentifiers.h"
#include "../../lib/int3.h"

class Point;
class Rect;

enum class EShortcut;
class AdventureMapInterface;
enum class EAdventureState;

struct AdventureMapShortcutState
{
	EShortcut shortcut;
	bool isEnabled;
	std::function<void()> callback;
};

/// Class that contains list of functions for shortcuts available from adventure map
class AdventureMapShortcuts
{
	AdventureMapInterface & owner;
	EAdventureState state;
	int mapLevel;

	std::string searchLast;
	std::set<ObjectInstanceID> searchVisitedObjects;
	ObjectInstanceID searchHeroID = ObjectInstanceID::NONE;
	std::optional<int3> searchHeroPosition;
	
	void showOverview();
	void worldViewBack();
	void worldViewScale1x();
	void worldViewScale2x();
	void worldViewScale4x();
	void viewStatistic();
	void switchMapLevel();
	void showJournal();
	void toggleTrackHero();
	void toggleGrid();
	void toggleVisitable();
	void toggleBlocked();
	void screenshotWholeMap();
	void toggleSleepWake();
	void setHeroSleeping();
	void setHeroAwake();
	void moveHeroAlongPath();
	void showSpellbook();
	void adventureOptions();
	void systemOptions();
	void cancel();
	void firstHero();
	void nextHero();
	void endTurn();
	void showThievesGuild();
	void showScenarioInfo();
	void toMainMenu();
	void newGame();
	void quitGame();
	void saveGame();
	void loadGame();
	void quickSaveGame();
	void quickLoadGame();
	void digGrail();
	void viewPuzzleMap();
	void replayTurn();
	void restartGame();
	void visitObject();
	void openObject();
	void showMarketplace();
	void firstTown();
	void nextTown();
	void nextObject();
	void zoom( int distance);
	void search(bool next);
	void moveHeroDirectional(const Point & direction);
	void enterDisembarkMode();
	void showWiki();

public:
	explicit AdventureMapShortcuts(AdventureMapInterface & owner);

	std::vector<AdventureMapShortcutState> getShortcuts();

	bool optionCanViewJournal();
	bool optionCanToggleLevel();
	int optionMapLevel();
	bool optionHeroSleeping();
	bool optionHeroAwake();
	bool optionHeroSelected();
	bool optionHeroCanCastSpells();
	bool optionHeroCanMove();
	bool optionHasNextHero();
	bool optionCanVisitObject();
	bool optionCanEndTurn();
	bool optionSpellcasting();
	bool optionInMapView();
	bool optionReplayTurn();
	bool optionInWorldView();
	bool optionSidePanelActive();
	bool optionLobbyActive();
	bool optionMapScrollingActive();
	bool optionMapViewActive();
	bool optionMarketplace();
	bool optionHeroBoat(const EPathfindingLayer & layer);
	bool optionHeroDig();
	bool optionViewStatistic();
	bool optionIsLocal();
	bool optionQuickSaveLoad();
	bool optionCanDisembark();
	bool optionDisembarking();

	void setState(EAdventureState newState);
	EAdventureState getState() const;
	void onMapViewMoved(const Rect & visibleArea, int mapLevel);
};
