/*
 * BattleWindow.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "BattleActionEntry.h"

#include "../gui/CIntObject.h"
#include "../gui/InterfaceObjectConfigurable.h"
#include "../../lib/battle/CBattleInfoCallback.h"

class CStack;
class CGTownInstance;

class CButton;
class AiCostWidget;
class BattleInterface;
class BattleConsole;
class BattleReasoningPanel;
class BattleRenderer;
class StackQueue;
class TurnTimerWidget;
class HeroInfoBasicPanel;
class StackInfoBasicPanel;
class QuickSpellPanel;
class UnitActionPanel;

/// GUI object that handles functionality of panel at the bottom of combat screen
class BattleWindow : public InterfaceObjectConfigurable
{
	BattleInterface & owner;

	std::shared_ptr<StackQueue> queue;
	std::shared_ptr<BattleConsole> console;
	std::shared_ptr<HeroInfoBasicPanel> attackerHeroWindow;
	std::shared_ptr<HeroInfoBasicPanel> defenderHeroWindow;
	std::shared_ptr<StackInfoBasicPanel> attackerStackWindow;
	std::shared_ptr<StackInfoBasicPanel> defenderStackWindow;

	std::shared_ptr<QuickSpellPanel> quickSpellWindow;
	std::shared_ptr<UnitActionPanel> unitActionWindow;

	std::shared_ptr<TurnTimerWidget> attackerTimerWidget;
	std::shared_ptr<TurnTimerWidget> defenderTimerWidget;

	std::shared_ptr<AiCostWidget> aiCostWidget;
	std::shared_ptr<CButton> reasoningToggleButton;
	std::shared_ptr<BattleReasoningPanel> reasoningPanel;

	/// button press handling functions
	void bOptionsf();
	void bSurrenderf();
	void bFleef();

	/// true if the player's hero in this battle is essential to the scenario, so losing it (retreat/surrender) ends the game
	bool ownHeroLossEndsScenario() const;
	void bAutofightf();
	void bSpellf();
	void bWaitf();
	void bDefencef();
	void bConsoleUpf();
	void bConsoleDownf();
	void bTacticNextStack();
	void bTacticPhaseEnd();
	void bOpenActiveUnit();
	void bOpenHoveredUnit();

	/// functions for handling actions after they were confirmed by popup window
	void reallyFlee();
	void reallySurrender(bool allowMarketplaceOffer = true, bool marketplaceSaleFailed = false);
	void offerMarketplaceForSurrender();
	bool canOfferMarketplaceForSurrender() const;
	const CGTownInstance * findTownWithMarketplace() const;
	
	void useSpellIfPossible(int slot);

	/// flip battle queue visibility to opposite
	void toggleQueueVisibility();
	void createQueue();

	/// flip a boolean battle display setting (hex grid / mouse shadow / movement shadow)
	void toggleBattleSetting(const std::string & name);

	/// flip visibility of the hovered-stack info panel
	void toggleStackInfoWindowsVisibility();

	void toggleStickyHeroWindowsVisibility();
	void toggleStickyQuickSpellVisibility();
	void createStickyHeroInfoWindows();
	void createQuickSpellWindow();
	void createTimerInfoWindows();
	void createBattleLabWidgets();
	void toggleReasoningPanel();

	std::shared_ptr<BattleConsole> buildBattleConsole(const JsonNode &) const;

	bool onlyOnePlayerHuman;

	bool hasSpaceForQuickActions() const;
	bool quickActionsPanelActive() const;
	bool placeInfoWindowsOutside() const;

public:
	BattleWindow(BattleInterface & owner );

	/// Battlefield area available for prompts, excluding visible queue and side panels.
	Rect controllerPromptArea(Rect field) const;

	/// Closes window once battle finished
	void close();

	/// Toggle StackQueue visibility
	void hideQueue();
	void showQueue();

	/// Toggle permanent hero info windows visibility (HD mod feature)
	void hideStickyHeroWindows();
	void showStickyHeroWindows();

	/// Toggle permanent quickspell windows visibility
	void hideStickyQuickSpellWindow();
	void showStickyQuickSpellWindow();

	/// Event handler for netpack changing hero mana points
	void heroManaPointsChanged(const CGHeroInstance * hero);

	/// block all UI elements when player is not allowed to act, e.g. during enemy turn
	void blockUI(bool on);

	/// Refresh queue after turn order changes
	void updateQueue();

	// Set positions for hero & stack info window
	void setPositionInfoWindow();
	void positionBattleLabWidgets();

	/// Refresh sticky variant of hero info window after spellcast, side same as in BattleSpellCast::side
	void updateHeroInfoWindow(uint8_t side, const InfoAboutHero & hero);

	/// Refresh sticky variant of hero info window after spellcast, side same as in BattleSpellCast::side
	void updateStackInfoWindow(const CStack * stack);

	/// Get mouse-hovered battle queue unit ID if any found
	std::optional<uint32_t> getQueueHoveredUnitId();

	void activate() override;
	void deactivate() override;
	void keyPressed(EShortcut key) override;
	bool captureThisKey(EShortcut key) override;
	void clickPressed(const Point & cursorPosition) override;
	void show(Canvas & to) override;
	void showAll(Canvas & to) override;
	void onScreenResize() override;

	/// Toggle UI to displaying tactics phase
	void tacticPhaseStarted();

	/// Toggle UI to displaying battle log in place of tactics UI
	void tacticPhaseEnded();

	/// Set possible alternative options to fill unit actions panel
	void setPossibleActions(const BattleActionEntries & allActions);

	/// Refreshes the reasoning panel after a battle action has been applied (W14)
	void onActionApplied();

	/// ends battle with autocombat
	void endWithAutocombat();
};

