/*
 * BattleOnlyModeTab.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../windows/CWindowObject.h"
#include "../../lib/constants/EntityIdentifiers.h"

class CGHeroInstance;
class CCreatureSet;
class BattleOnlyModeStartInfo;

class FilledTexturePlayerColored;
class CButton;
class CPicture;
class CLabel;
class CMultiLineLabel;
class BattleOnlyModeTab;
class CAnimImage;
class GraphicalPrimitiveCanvas;
class CTextInput;
class TransparentFilledRectangle;
class CToggleButton;
class LRClickableArea;

class BattleOnlyModeHeroSelector : public CIntObject
{
private:
	BattleOnlyModeTab & owner;

	std::shared_ptr<CPicture> backgroundImage;
	std::shared_ptr<CPicture> heroImage;
	std::shared_ptr<CLabel> heroLabel;
	std::shared_ptr<CLabel> controllerLabel;
	std::shared_ptr<LRClickableArea> controllerArea;
	std::shared_ptr<CLabel> costEstimateLabel;
	std::shared_ptr<CButton> detailsButton;
	std::vector<std::shared_ptr<CPicture>> creatureImage;
	std::vector<std::shared_ptr<CPicture>> secSkillImage;
	std::vector<std::shared_ptr<CPicture>> artifactImage;

	std::vector<std::shared_ptr<CPicture>> addIcon;

	FactionID factionFilter = FactionID::ANY;

	void selectHero();
	void selectHeroWithFaction(FactionID faction);
	void selectCreature(int slot);
	void selectSecSkill(int slot);
	void selectArtifact(int slot, ArtifactID artifactId);
	void openControllerPicker();
	void openDetailsWindow();

	int id;
public:
	std::vector<std::shared_ptr<CAnimImage>> primSkills;
	std::vector<std::shared_ptr<GraphicalPrimitiveCanvas>> primSkillsBorder;
	std::vector<std::shared_ptr<CTextInput>> primSkillsInput;

	std::vector<std::shared_ptr<CTextInput>> selectedArmyInput;
	std::vector<std::shared_ptr<CTextInput>> selectedSecSkillInput;

	std::shared_ptr<CToggleButton> spellBook;
	std::shared_ptr<CToggleButton> warMachines;

	void setHeroIcon();
	void setCreatureIcons();
	void setSecSkillIcons();
	void setArtifactIcons();
	void setControllerLabel();
	void manageSpells();
	BattleOnlyModeHeroSelector(int id, BattleOnlyModeTab & owner, Point position);
};

class BattleOnlyModeTab : public CIntObject
{
	friend class BattleOnlyModeHeroSelector;
private:
	std::shared_ptr<BattleOnlyModeStartInfo> startInfo;
	std::array<bool, 2> lockedSides = {false, false};
	bool lockBattlefield = false;

	std::shared_ptr<CPicture> backgroundImage;
	std::shared_ptr<CLabel> title;
	std::shared_ptr<CLabel> capLabel;

	std::shared_ptr<CButton> battlefieldSelector;
	std::shared_ptr<CButton> buttonQuickSetup;
	std::shared_ptr<CButton> buttonFiles;
	std::shared_ptr<CButton> buttonReset;
	std::shared_ptr<BattleOnlyModeHeroSelector> heroSelector1;
	std::shared_ptr<BattleOnlyModeHeroSelector> heroSelector2;

	ColorRGBA disabledColor;
	ColorRGBA boxColor;
	ColorRGBA disabledBoxColor;

	void onChange();
	void update();
	void setTerrainButtonText();
	void selectTerrain();
	void openBattlefieldWindow();
	void openQuickSetupMenu();
	void openFilesMenu();
	void promptSaveSetup();
	void openLoadSetup();
	void ensureControllerDefaults();
	bool hasHumanController() const;
	uint32_t nextSetupSeed();
	void reset();
public:
	BattleOnlyModeTab();
	void applyStartInfo(std::shared_ptr<BattleOnlyModeStartInfo> si);
	std::shared_ptr<BattleOnlyModeStartInfo> getStartInfo() const { return startInfo; }
	void startBattle();
	void setStartButtonEnabled();
};
