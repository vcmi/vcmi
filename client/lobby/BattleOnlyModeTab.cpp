/*
 * BattleOnlyModeTab.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "BattleOnlyModeTab.h"
#include "BattleLabHelpers.h"
#include "CLobbyScreen.h"
#include "OpponentPicker.h"

#include "../CServerHandler.h"
#include "../GameEngine.h"
#include "../GameInstance.h"

#include "render/IRenderHandler.h"
#include "render/CAnimation.h"
#include "render/Canvas.h"
#include "render/CanvasImage.h"
#include "render/IFont.h"
#include "../gui/Shortcut.h"
#include "../gui/WindowHandler.h"
#include "../widgets/Buttons.h"
#include "../widgets/GraphicalPrimitiveCanvas.h"
#include "../widgets/TextControls.h"
#include "../widgets/CTextInput.h"
#include "../widgets/Images.h"
#include "../widgets/CComponent.h"
#include "../widgets/MiscWidgets.h"
#include "../windows/GUIClasses.h"
#include "../windows/CHeroOverview.h"
#include "../windows/CCreatureWindow.h"
#include "../windows/InfoWindows.h"

#include "../../lib/BattleFieldHandler.h"
#include "../../lib/CConfigHandler.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/ai/AiCatalog.h"
#include "../../lib/networkPacks/PacksForLobby.h"
#include "../../lib/StartInfo.h"
#include "../../lib/CCreatureHandler.h"
#include "../../lib/CSkillHandler.h"
#include "../../lib/TerrainHandler.h"
#include "../../lib/mapping/MapEditUtils.h"
#include "../../lib/entities/hero/CHero.h"
#include "../../lib/entities/hero/CHeroClass.h"
#include "../../lib/entities/hero/CHeroHandler.h"
#include "../../lib/entities/faction/CTown.h"
#include "../../lib/entities/faction/CTownHandler.h"
#include "../../lib/entities/artifact/CArtifact.h"
#include "../../lib/entities/artifact/CArtHandler.h"
#include "../../lib/mapping/MapFormat.h"
#include "../../lib/spells/SpellSchoolHandler.h"
#include "../../lib/texts/CGeneralTextHandler.h"
#include "../../lib/texts/MetaString.h"
#include "../../lib/texts/TextOperations.h"
#include "../../lib/filesystem/Filesystem.h"
#include "../../lib/serializer/JsonSerializer.h"
#include "../../lib/serializer/JsonDeserializer.h"
#include "../../lib/spells/CSpellHandler.h"

#include <random>

static constexpr int SPELL_ROWS_VISIBLE = 3;
static constexpr int SPELLS_PER_ROW = 4;

namespace
{
std::string tr(const std::string & key)
{
	return LIBRARY->generaltexth->translate(key);
}

std::string formatSigned(int value)
{
	return (value > 0 ? "+" : "") + std::to_string(value);
}

std::string controllerDisplayName(const std::string & ctrl)
{
	if(ctrl == "human")
		return tr("vcmi.lobby.battleLab.controller.human");
	if(ctrl.empty() || ctrl == "ai")
		return tr("vcmi.lobby.battleLab.controller.defaultAi");
	return AiRouter::displayName(ctrl);
}

std::string fortLevelName(BattleOnlyModeStartInfo::EFortLevel level)
{
	switch(level)
	{
	case BattleOnlyModeStartInfo::EFortLevel::NONE:    return tr("vcmi.lobby.battleLab.fortLevel.none");
	case BattleOnlyModeStartInfo::EFortLevel::FORT:    return tr("vcmi.lobby.battleLab.fortLevel.fort");
	case BattleOnlyModeStartInfo::EFortLevel::CITADEL: return tr("vcmi.lobby.battleLab.fortLevel.citadel");
	case BattleOnlyModeStartInfo::EFortLevel::CASTLE:  return tr("vcmi.lobby.battleLab.fortLevel.castle");
	}
	return tr("vcmi.lobby.battleLab.fortLevel.castle");
}

std::string obstacleModeName(BattleOnlyModeStartInfo::EObstacleMode mode)
{
	switch(mode)
	{
	case BattleOnlyModeStartInfo::EObstacleMode::NONE:   return tr("vcmi.lobby.battleLab.obstacles.none");
	case BattleOnlyModeStartInfo::EObstacleMode::RANDOM: return tr("vcmi.lobby.battleLab.obstacles.random");
	case BattleOnlyModeStartInfo::EObstacleMode::SEED:   return tr("vcmi.lobby.battleLab.obstacles.seed");
	}
	return tr("vcmi.lobby.battleLab.obstacles.random");
}

std::string battlefieldDisplayName(BattleField bf)
{
	if(bf == BattleField::NONE)
		return tr("vcmi.lobby.battleLab.battlefieldDefault");
	const auto * info = bf.getInfo();
	if(!info)
		return tr("vcmi.lobby.battleLab.battlefieldDefault");
	std::string name = info->getNameTranslated();
	if(name.empty())
		name = info->identifier;
	for(char & c : name)
		if(c == '_')
			c = ' ';
	if(!name.empty())
		name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
	return name;
}

/// Modal dialog for per-side battle lab details: hero level (with class roll), morale/luck modifiers
/// with computed total, individual war machines, lock flag, and hero/army presets.
class BattleSideDetailsWindow : public CWindowObject
{
	std::shared_ptr<FilledTexturePlayerColored> bg;
	std::shared_ptr<BattleOnlyModeStartInfo> startInfo;
	int side;
	bool & locked;
	std::function<void()> onModified;
	std::function<uint32_t()> nextSeed;

	std::shared_ptr<CLabel> titleLabel;
	std::shared_ptr<CLabel> levelLabel;
	std::shared_ptr<CTextInput> levelInput;
	std::shared_ptr<CButton> rollButton;

	std::shared_ptr<CLabel> moraleLabel;
	std::shared_ptr<CButton> moraleMinus;
	std::shared_ptr<CButton> moralePlus;

	std::shared_ptr<CLabel> luckLabel;
	std::shared_ptr<CButton> luckMinus;
	std::shared_ptr<CButton> luckPlus;

	std::shared_ptr<CLabel> machinesLabel;
	std::shared_ptr<CToggleButton> ballistaToggle;
	std::shared_ptr<CLabel> ballistaLabel;
	std::shared_ptr<CToggleButton> ammoToggle;
	std::shared_ptr<CLabel> ammoLabel;
	std::shared_ptr<CToggleButton> tentToggle;
	std::shared_ptr<CLabel> tentLabel;

	std::shared_ptr<CToggleButton> lockToggle;
	std::shared_ptr<CLabel> lockLabel;

	std::shared_ptr<CLabel> valueLabel;
	std::shared_ptr<CButton> heroPresetButton;
	std::shared_ptr<CButton> armyPresetButton;
	std::shared_ptr<CButton> closeButton;

	void refreshLabels()
	{
		const int mMod = startInfo->moraleModifier[side];
		const int mTot = BattleLab::computeMorale(*startInfo, side);
		moraleLabel->setText(tr("vcmi.lobby.battleLab.morale") + ": " + formatSigned(mMod) + " (" + formatSigned(mTot) + ")");

		const int lMod = startInfo->luckModifier[side];
		const int lTot = BattleLab::computeLuck(*startInfo, side);
		luckLabel->setText(tr("vcmi.lobby.battleLab.luck") + ": " + formatSigned(lMod) + " (" + formatSigned(lTot) + ")");

		MetaString valStr;
		valStr.appendTextID("vcmi.lobby.battleLab.totalValue");
		valStr.replaceNumber(BattleLab::armyAiValue(*startInfo, side));
		valueLabel->setText(valStr.toString(&GAME->translator()));
	}

	void pickPreset(bool forHero)
	{
		std::vector<std::string> items = {
			tr("vcmi.lobby.battleLab.preset.weak"),
			tr("vcmi.lobby.battleLab.preset.medium"),
			tr("vcmi.lobby.battleLab.preset.strong"),
			tr("vcmi.lobby.battleLab.preset.superStrong"),
		};
		const std::string title = tr(forHero ? "vcmi.lobby.battleLab.heroPreset" : "vcmi.lobby.battleLab.armyPreset");
		ENGINE->windows().createAndPushWindow<CObjectListWindow>(items, nullptr, title, title, [this, forHero](int index)
		{
			auto tier = static_cast<BattleLab::PresetTier>(index);
			if(forHero)
			{
				BattleLab::applyHeroPreset(*startInfo, side, tier, nextSeed());
				levelInput->setText(std::to_string(startInfo->heroLevel[side]));
				ballistaToggle->setSelectedSilent(startInfo->ballista[side]);
				ammoToggle->setSelectedSilent(startInfo->ammoCart[side]);
				tentToggle->setSelectedSilent(startInfo->firstAidTent[side]);
			}
			else
			{
				BattleLab::applyArmyPreset(*startInfo, side, tier, nextSeed());
			}
			refreshLabels();
			onModified();
		});
	}

public:
	BattleSideDetailsWindow(std::shared_ptr<BattleOnlyModeStartInfo> si, int sideIndex, bool & sideLocked, std::function<void()> onMod, std::function<uint32_t()> seedFn)
		: CWindowObject(BORDERED)
		, startInfo(std::move(si))
		, side(sideIndex)
		, locked(sideLocked)
		, onModified(std::move(onMod))
		, nextSeed(std::move(seedFn))
	{
		OBJECT_CONSTRUCTION;
		pos = Rect(0, 0, 340, 305);
		center();

		bg = std::make_shared<FilledTexturePlayerColored>(Rect(0, 0, pos.w, pos.h));
		bg->setPlayerColor(PlayerColor(side));
		updateShadow();

		MetaString titleStr;
		titleStr.appendTextID("vcmi.lobby.battleLab.details.title");
		titleStr.replaceNumber(side + 1);
		titleLabel = std::make_shared<CLabel>(pos.w / 2, 20, FONT_BIG, ETextAlignment::CENTER, Colors::YELLOW, titleStr.toString(&GAME->translator()));

		// Hero level + Roll button
		levelLabel = std::make_shared<CLabel>(20, 52, FONT_SMALL, ETextAlignment::CENTERLEFT, Colors::WHITE, tr("vcmi.lobby.battleLab.level") + ":");
		levelInput = std::make_shared<CTextInput>(Rect(100, 44, 52, 18), EFonts::FONT_SMALL, ETextAlignment::CENTER, true);
		levelInput->setFilterNumber(1, 99);
		levelInput->setText(std::to_string(std::max(1, startInfo->heroLevel[side])));
		levelInput->setCallback([this](const std::string & text)
		{
			if(text.empty())
				return;
			startInfo->heroLevel[side] = std::clamp(std::stoi(text), 1, 99);
			onModified();
		});
		rollButton = std::make_shared<CButton>(Point(165, 41), AnimationPath::builtin("settingsWindow/button80"), CButton::tooltip(), [this]()
		{
			if(startInfo->selectedHero[side] == HeroTypeID::NONE)
				return;
			if(startInfo->setupSeed == 0)
				startInfo->setupSeed = nextSeed();
			BattleLab::rollHeroLevel(*startInfo, side, static_cast<uint32_t>(startInfo->setupSeed));
			refreshLabels();
			onModified();
		});
		rollButton->setTextOverlay(tr("vcmi.lobby.battleLab.levelRoll"), FONT_SMALL, Colors::WHITE);
		rollButton->block(startInfo->selectedHero[side] == HeroTypeID::NONE);

		// Morale modifier (-3..+3)
		moraleLabel = std::make_shared<CLabel>(20, 84, FONT_SMALL, ETextAlignment::CENTERLEFT, Colors::WHITE, "");
		moraleMinus = std::make_shared<CButton>(Point(215, 74), AnimationPath::builtin("settingsWindow/button32"), CButton::tooltip(), [this]()
		{
			startInfo->moraleModifier[side] = std::clamp(startInfo->moraleModifier[side] - 1, -3, 3);
			refreshLabels();
			onModified();
		});
		moraleMinus->setTextOverlay("-", FONT_SMALL, Colors::WHITE);
		moralePlus = std::make_shared<CButton>(Point(255, 74), AnimationPath::builtin("settingsWindow/button32"), CButton::tooltip(), [this]()
		{
			startInfo->moraleModifier[side] = std::clamp(startInfo->moraleModifier[side] + 1, -3, 3);
			refreshLabels();
			onModified();
		});
		moralePlus->setTextOverlay("+", FONT_SMALL, Colors::WHITE);

		// Luck modifier (-3..+3)
		luckLabel = std::make_shared<CLabel>(20, 114, FONT_SMALL, ETextAlignment::CENTERLEFT, Colors::WHITE, "");
		luckMinus = std::make_shared<CButton>(Point(215, 104), AnimationPath::builtin("settingsWindow/button32"), CButton::tooltip(), [this]()
		{
			startInfo->luckModifier[side] = std::clamp(startInfo->luckModifier[side] - 1, -3, 3);
			refreshLabels();
			onModified();
		});
		luckMinus->setTextOverlay("-", FONT_SMALL, Colors::WHITE);
		luckPlus = std::make_shared<CButton>(Point(255, 104), AnimationPath::builtin("settingsWindow/button32"), CButton::tooltip(), [this]()
		{
			startInfo->luckModifier[side] = std::clamp(startInfo->luckModifier[side] + 1, -3, 3);
			refreshLabels();
			onModified();
		});
		luckPlus->setTextOverlay("+", FONT_SMALL, Colors::WHITE);

		// Individual war machines
		machinesLabel = std::make_shared<CLabel>(20, 146, FONT_SMALL, ETextAlignment::CENTERLEFT, Colors::YELLOW, tr("vcmi.lobby.battleLab.warMachines") + ":");
		ballistaToggle = std::make_shared<CToggleButton>(Point(20, 162), AnimationPath::builtin("lobby/checkboxSmall"), CButton::tooltip(), [this](bool on)
		{
			startInfo->ballista[side] = on;
			startInfo->warMachines[side] = startInfo->ballista[side] && startInfo->ammoCart[side] && startInfo->firstAidTent[side];
			onModified();
		});
		ballistaToggle->setSelectedSilent(startInfo->ballista[side]);
		ballistaLabel = std::make_shared<CLabel>(42, 169, FONT_SMALL, ETextAlignment::CENTERLEFT, Colors::WHITE, tr("vcmi.lobby.battleLab.ballista"));

		ammoToggle = std::make_shared<CToggleButton>(Point(120, 162), AnimationPath::builtin("lobby/checkboxSmall"), CButton::tooltip(), [this](bool on)
		{
			startInfo->ammoCart[side] = on;
			startInfo->warMachines[side] = startInfo->ballista[side] && startInfo->ammoCart[side] && startInfo->firstAidTent[side];
			onModified();
		});
		ammoToggle->setSelectedSilent(startInfo->ammoCart[side]);
		ammoLabel = std::make_shared<CLabel>(142, 169, FONT_SMALL, ETextAlignment::CENTERLEFT, Colors::WHITE, tr("vcmi.lobby.battleLab.ammoCart"));

		tentToggle = std::make_shared<CToggleButton>(Point(230, 162), AnimationPath::builtin("lobby/checkboxSmall"), CButton::tooltip(), [this](bool on)
		{
			startInfo->firstAidTent[side] = on;
			startInfo->warMachines[side] = startInfo->ballista[side] && startInfo->ammoCart[side] && startInfo->firstAidTent[side];
			onModified();
		});
		tentToggle->setSelectedSilent(startInfo->firstAidTent[side]);
		tentLabel = std::make_shared<CLabel>(252, 169, FONT_SMALL, ETextAlignment::CENTERLEFT, Colors::WHITE, tr("vcmi.lobby.battleLab.firstAidTent"));

		// Lock side against Random + AI value readout
		lockToggle = std::make_shared<CToggleButton>(Point(20, 195), AnimationPath::builtin("lobby/checkboxSmall"), CButton::tooltip(), [this](bool on)
		{
			locked = on;
		});
		lockToggle->setSelectedSilent(locked);
		lockLabel = std::make_shared<CLabel>(42, 202, FONT_SMALL, ETextAlignment::CENTERLEFT, Colors::WHITE, tr("vcmi.lobby.battleLab.lock"));

		valueLabel = std::make_shared<CLabel>(pos.w - 20, 202, FONT_SMALL, ETextAlignment::CENTERRIGHT, Colors::YELLOW, "");

		// Hero & Army preset buttons
		heroPresetButton = std::make_shared<CButton>(Point(20, 228), AnimationPath::builtin("GSPBUT2"), CButton::tooltip(), [this](){ pickPreset(true); });
		heroPresetButton->setTextOverlay(tr("vcmi.lobby.battleLab.heroPreset"), FONT_SMALL, Colors::WHITE);

		armyPresetButton = std::make_shared<CButton>(Point(190, 228), AnimationPath::builtin("GSPBUT2"), CButton::tooltip(), [this](){ pickPreset(false); });
		armyPresetButton->setTextOverlay(tr("vcmi.lobby.battleLab.armyPreset"), FONT_SMALL, Colors::WHITE);

		closeButton = std::make_shared<CButton>(Point((pos.w - 80) / 2, 265), AnimationPath::builtin("settingsWindow/button80"), CButton::tooltip(), [this](){ close(); }, EShortcut::GLOBAL_ACCEPT);
		closeButton->setTextOverlay(tr("core.genrltxt.600"), FONT_SMALL, Colors::WHITE);

		refreshLabels();
	}
};

/// Modal dialog for battlefield options: terrain or siege town, special battlefield, fort level,
/// siege defender mode (hero + garrison vs garrison only), obstacles mode & seed, and battle seed.
class BattleFieldOptionsWindow : public CWindowObject
{
	std::shared_ptr<FilledTexturePlayerColored> bg;
	std::shared_ptr<BattleOnlyModeStartInfo> startInfo;
	bool & lockBattlefield;
	std::function<void()> onModified;
	std::function<void()> onPickTerrainOrTown;

	std::shared_ptr<CLabel> titleLabel;
	std::shared_ptr<CButton> terrainTownBtn;
	std::shared_ptr<CButton> battlefieldTypeBtn;
	std::shared_ptr<CButton> fortLevelBtn;
	std::shared_ptr<CButton> defenderModeBtn;
	std::shared_ptr<CButton> obstaclesBtn;
	std::shared_ptr<CLabel> obstacleSeedLabel;
	std::shared_ptr<CTextInput> obstacleSeedInput;
	std::shared_ptr<CLabel> battleSeedLabel;
	std::shared_ptr<CTextInput> battleSeedInput;
	std::shared_ptr<CToggleButton> lockToggle;
	std::shared_ptr<CLabel> lockLabel;
	std::shared_ptr<CButton> closeButton;

	void refresh()
	{
		const bool isSiege = startInfo->selectedTown != FactionID::ANY;
		const std::string groundName = isSiege
			? startInfo->selectedTown.toEntity(LIBRARY)->getNameTranslated()
			: (startInfo->selectedTerrain != TerrainId::NONE ? startInfo->selectedTerrain.toEntity(LIBRARY)->getNameTranslated() : tr("core.genrltxt.507"));
		terrainTownBtn->setTextOverlay(tr("vcmi.lobby.battleOnlyModeBattlefield") + ": " + groundName, FONT_SMALL, Colors::WHITE);

		battlefieldTypeBtn->setTextOverlay(tr("vcmi.lobby.battleLab.battlefield") + ": " + battlefieldDisplayName(startInfo->selectedBattlefield), FONT_SMALL, Colors::WHITE);
		fortLevelBtn->setTextOverlay(tr("vcmi.lobby.battleLab.fortLevel") + ": " + fortLevelName(startInfo->fortLevel), FONT_SMALL, Colors::WHITE);
		fortLevelBtn->block(!isSiege);

		const bool garrisonOnly = isSiege && startInfo->selectedHero[1] == HeroTypeID::NONE;
		defenderModeBtn->setTextOverlay(
			tr("vcmi.lobby.battleLab.defenderMode") + ": " + tr(garrisonOnly ? "vcmi.lobby.battleLab.defenderMode.garrisonOnly" : "vcmi.lobby.battleLab.defenderMode.heroAndGarrison"),
			FONT_SMALL, Colors::WHITE);
		defenderModeBtn->block(!isSiege);

		obstaclesBtn->setTextOverlay(tr("vcmi.lobby.battleLab.obstacles") + ": " + obstacleModeName(startInfo->obstacleMode), FONT_SMALL, Colors::WHITE);
		const bool seedMode = startInfo->obstacleMode == BattleOnlyModeStartInfo::EObstacleMode::SEED;
		if(seedMode)
			obstacleSeedInput->enable();
		else
			obstacleSeedInput->disable();
	}

	void pickBattlefieldType()
	{
		std::vector<BattleField> ids = { BattleField::NONE };
		std::vector<std::string> texts = { tr("vcmi.lobby.battleLab.battlefieldDefault") };
		for(const auto & bfInfo : LIBRARY->battlefieldsHandler->getObjects())
		{
			if(!bfInfo)
				continue;
			ids.push_back(bfInfo->getId());
			texts.push_back(battlefieldDisplayName(bfInfo->getId()));
		}
		int cur = 0;
		for(size_t i = 0; i < ids.size(); ++i)
			if(ids[i] == startInfo->selectedBattlefield)
				cur = static_cast<int>(i);
		ENGINE->windows().createAndPushWindow<CObjectListWindow>(texts, nullptr, tr("vcmi.lobby.battleLab.battlefield"), tr("vcmi.lobby.battleLab.battlefield"), [this, ids](int index)
		{
			startInfo->selectedBattlefield = ids.at(index);
			refresh();
			onModified();
		}, cur, std::vector<std::shared_ptr<IImage>>(), true, true);
	}

public:
	BattleFieldOptionsWindow(std::shared_ptr<BattleOnlyModeStartInfo> si, bool & locked, std::function<void()> onMod, std::function<void()> onPickGround)
		: CWindowObject(BORDERED)
		, startInfo(std::move(si))
		, lockBattlefield(locked)
		, onModified(std::move(onMod))
		, onPickTerrainOrTown(std::move(onPickGround))
	{
		OBJECT_CONSTRUCTION;
		pos = Rect(0, 0, 360, 315);
		center();

		bg = std::make_shared<FilledTexturePlayerColored>(Rect(0, 0, pos.w, pos.h));
		bg->setPlayerColor(PlayerColor(0));
		updateShadow();

		titleLabel = std::make_shared<CLabel>(pos.w / 2, 20, FONT_BIG, ETextAlignment::CENTER, Colors::YELLOW, tr("vcmi.lobby.battleOnlyModeBattlefield"));

		terrainTownBtn = std::make_shared<CButton>(Point(80, 44), AnimationPath::builtin("GSPButtonClear"), CButton::tooltip(), [this]()
		{
			close();
			onPickTerrainOrTown();
		});

		battlefieldTypeBtn = std::make_shared<CButton>(Point(80, 74), AnimationPath::builtin("GSPButtonClear"), CButton::tooltip(), [this]()
		{
			pickBattlefieldType();
		});

		fortLevelBtn = std::make_shared<CButton>(Point(80, 104), AnimationPath::builtin("GSPButtonClear"), CButton::tooltip(), [this]()
		{
			int next = (static_cast<int>(startInfo->fortLevel) + 1) % 4;
			startInfo->fortLevel = static_cast<BattleOnlyModeStartInfo::EFortLevel>(next);
			refresh();
			onModified();
		});

		defenderModeBtn = std::make_shared<CButton>(Point(80, 134), AnimationPath::builtin("GSPButtonClear"), CButton::tooltip(), [this]()
		{
			if(startInfo->selectedHero[1] != HeroTypeID::NONE)
				startInfo->selectedHero[1] = HeroTypeID::NONE;
			else
			{
				auto allowed = LIBRARY->heroh->getDefaultAllowed();
				for(HeroTypeID h : allowed)
				{
					if(h != startInfo->selectedHero[0])
					{
						startInfo->selectedHero[1] = h;
						break;
					}
				}
			}
			refresh();
			onModified();
		});

		obstaclesBtn = std::make_shared<CButton>(Point(80, 164), AnimationPath::builtin("GSPButtonClear"), CButton::tooltip(), [this]()
		{
			int next = (static_cast<int>(startInfo->obstacleMode) + 1) % 3;
			startInfo->obstacleMode = static_cast<BattleOnlyModeStartInfo::EObstacleMode>(next);
			refresh();
			onModified();
		});

		obstacleSeedLabel = std::make_shared<CLabel>(30, 205, FONT_SMALL, ETextAlignment::CENTERLEFT, Colors::WHITE, tr("vcmi.lobby.battleLab.obstacleSeed") + ":");
		obstacleSeedInput = std::make_shared<CTextInput>(Rect(160, 197, 150, 18), EFonts::FONT_SMALL, ETextAlignment::CENTER, true);
		obstacleSeedInput->setFilterNumber(0, 999999999);
		obstacleSeedInput->setText(std::to_string(startInfo->obstacleSeed));
		obstacleSeedInput->setCallback([this](const std::string & text)
		{
			startInfo->obstacleSeed = text.empty() ? 0 : std::stoll(text);
			onModified();
		});

		battleSeedLabel = std::make_shared<CLabel>(30, 232, FONT_SMALL, ETextAlignment::CENTERLEFT, Colors::WHITE, tr("vcmi.lobby.battleLab.battleSeed") + ":");
		battleSeedInput = std::make_shared<CTextInput>(Rect(160, 224, 150, 18), EFonts::FONT_SMALL, ETextAlignment::CENTER, true);
		battleSeedInput->setFilterNumber(0, 999999999);
		battleSeedInput->setText(std::to_string(startInfo->battleSeed));
		battleSeedInput->setCallback([this](const std::string & text)
		{
			startInfo->battleSeed = text.empty() ? 0 : std::stoll(text);
			onModified();
		});

		lockToggle = std::make_shared<CToggleButton>(Point(30, 255), AnimationPath::builtin("lobby/checkboxSmall"), CButton::tooltip(), [this](bool on)
		{
			lockBattlefield = on;
		});
		lockToggle->setSelectedSilent(lockBattlefield);
		lockLabel = std::make_shared<CLabel>(52, 262, FONT_SMALL, ETextAlignment::CENTERLEFT, Colors::WHITE, tr("vcmi.lobby.battleLab.lock"));

		closeButton = std::make_shared<CButton>(Point((pos.w - 80) / 2, 278), AnimationPath::builtin("settingsWindow/button80"), CButton::tooltip(), [this](){ close(); }, EShortcut::GLOBAL_ACCEPT);
		closeButton->setTextOverlay(tr("core.genrltxt.600"), FONT_SMALL, Colors::WHITE);

		refresh();
	}
};

/// Modal prompt to enter a filename when saving a battle setup.
class BattleSetupSaveWindow : public CWindowObject
{
	std::shared_ptr<FilledTexturePlayerColored> bg;
	std::shared_ptr<CLabel> titleLabel;
	std::shared_ptr<CTextInput> nameInput;
	std::shared_ptr<CButton> okButton;
	std::shared_ptr<CButton> cancelButton;
	std::function<void(const std::string &)> onConfirm;

public:
	BattleSetupSaveWindow(std::function<void(const std::string &)> callback)
		: CWindowObject(BORDERED)
		, onConfirm(std::move(callback))
	{
		OBJECT_CONSTRUCTION;
		pos = Rect(0, 0, 300, 130);
		center();

		bg = std::make_shared<FilledTexturePlayerColored>(Rect(0, 0, pos.w, pos.h));
		bg->setPlayerColor(PlayerColor(0));
		updateShadow();

		titleLabel = std::make_shared<CLabel>(pos.w / 2, 24, FONT_MEDIUM, ETextAlignment::CENTER, Colors::YELLOW, tr("vcmi.lobby.battleLab.fileSavePrompt"));
		nameInput = std::make_shared<CTextInput>(Rect(25, 48, 250, 20), EFonts::FONT_SMALL, ETextAlignment::CENTER, true);
		nameInput->setText("my_battle");
		nameInput->giveFocus();

		okButton = std::make_shared<CButton>(Point(50, 84), AnimationPath::builtin("settingsWindow/button80"), CButton::tooltip(), [this]()
		{
			std::string name = nameInput->getText();
			close();
			if(onConfirm)
				onConfirm(name);
		}, EShortcut::GLOBAL_ACCEPT);
		okButton->setTextOverlay(tr("vcmi.lobby.battleLab.fileSave"), FONT_SMALL, Colors::WHITE);

		cancelButton = std::make_shared<CButton>(Point(170, 84), AnimationPath::builtin("settingsWindow/button80"), CButton::tooltip(), [this]()
		{
			close();
		}, EShortcut::GLOBAL_CANCEL);
		cancelButton->setTextOverlay(tr("vcmi.lobby.battleOnlySpell.actionCancel"), FONT_SMALL, Colors::WHITE);
	}
};
}

BattleOnlyModeTab::BattleOnlyModeTab()
	: startInfo(std::make_shared<BattleOnlyModeStartInfo>())
	, disabledColor(GAME->server().isHost() ? Colors::WHITE : Colors::ORANGE)
	, boxColor(ColorRGBA(128, 128, 128))
	, disabledBoxColor(GAME->server().isHost() ? boxColor : ColorRGBA(116, 92, 16))
{
	OBJECT_CONSTRUCTION;

	try
	{
		JsonNode node = persistentStorage["battleModeSettings"];
		if(!node.isNull())
		{
			node.setModScope(ModScope::scopeGame());
			InstantIdentifierResolver resolver(*LIBRARY->identifiers());
			JsonDeserializer handler(nullptr, resolver, node);
			startInfo->serializeJson(handler);
		}
	}
	catch(std::exception & e)
	{
		logGlobal->error("Error loading saved battleModeSettings, received exception: %s", e.what());
	}

	ensureControllerDefaults();
	OpponentCatalog::get().ensureFresh();

	backgroundImage = std::make_shared<CPicture>(ImagePath::builtin("AdventureOptionsBackgroundClear"), 0, 6);
	title = std::make_shared<CLabel>(220, 28, FONT_BIG, ETextAlignment::CENTER, Colors::YELLOW, tr("vcmi.lobby.battleOnlyMode"));
	capLabel = std::make_shared<CLabel>(220, 44, FONT_TINY, ETextAlignment::CENTER, Colors::WHITE, "");

	// Top action row: Quick setup, Files, Reset (fits inside x = 55..388, y = 52..80)
	buttonQuickSetup = std::make_shared<CButton>(Point(57, 52), AnimationPath::builtin("settingsWindow/button80"), CButton::tooltip(), [this](){ openQuickSetupMenu(); });
	buttonQuickSetup->setTextOverlay(tr("vcmi.lobby.battleLab.quickSetup"), EFonts::FONT_TINY, Colors::WHITE);
	buttonQuickSetup->block(GAME->server().isGuest());

	buttonFiles = std::make_shared<CButton>(Point(178, 52), AnimationPath::builtin("settingsWindow/button80"), CButton::tooltip(), [this](){ openFilesMenu(); });
	buttonFiles->setTextOverlay(tr("vcmi.lobby.battleLab.setupFiles"), EFonts::FONT_TINY, Colors::WHITE);
	buttonFiles->block(GAME->server().isGuest());

	buttonReset = std::make_shared<CButton>(Point(299, 52), AnimationPath::builtin("settingsWindow/button80"), CButton::tooltip(), [this](){ reset(); });
	buttonReset->setTextOverlay(tr("vcmi.lobby.battleOnlyModeReset"), EFonts::FONT_TINY, Colors::WHITE);

	battlefieldSelector = std::make_shared<CButton>(Point(57, 560), AnimationPath::builtin("GSPButtonClear"), CButton::tooltip(), [this](){ openBattlefieldWindow(); });
	battlefieldSelector->block(GAME->server().isGuest());

	heroSelector1 = std::make_shared<BattleOnlyModeHeroSelector>(0, *this, Point(55, 84));
	heroSelector2 = std::make_shared<BattleOnlyModeHeroSelector>(1, *this, Point(55, 322));

	heroSelector1->setInputEnabled(GAME->server().isHost());

	onChange();
}

void BattleOnlyModeTab::ensureControllerDefaults()
{
	if(startInfo->controller[0].empty())
		startInfo->controller[0] = "human";
	if(startInfo->controller[1].empty())
		startInfo->controller[1] = GAME->server().playerNames.size() >= 2 ? "human" : "builtin:BattleAI";
	if(!hasHumanController())
		startInfo->controller[0] = "human";
	if(startInfo->controller[0] == "human" && startInfo->controller[1] == "human" && GAME->server().playerNames.size() < 2)
		startInfo->controller[1] = "builtin:BattleAI";
}

bool BattleOnlyModeTab::hasHumanController() const
{
	return startInfo->controller[0] == "human" || startInfo->controller[1] == "human";
}

uint32_t BattleOnlyModeTab::nextSetupSeed()
{
	static std::mt19937 seedGen(std::random_device{}());
	return static_cast<uint32_t>(seedGen() & 0x7fffffffu);
}

void BattleOnlyModeTab::reset()
{
	if(GAME->server().isHost())
	{
		startInfo->selectedTerrain = TerrainId::DIRT;
		startInfo->selectedTown = FactionID::ANY;
		startInfo->selectedBattlefield = BattleField::NONE;
		startInfo->fortLevel = BattleOnlyModeStartInfo::EFortLevel::CASTLE;
		startInfo->obstacleMode = BattleOnlyModeStartInfo::EObstacleMode::RANDOM;
		startInfo->obstacleSeed = 0;
		startInfo->battleSeed = 0;
		startInfo->setupSeed = 0;
		startInfo->selectedHero[0] = HeroTypeID::NONE;
		startInfo->selectedArmy[0].fill(CStackBasicDescriptor(CreatureID::NONE, 1));
		startInfo->primSkillLevel[0].fill(0);
		startInfo->secSkillLevel[0].fill(std::make_pair(SecondarySkill::NONE, MasteryLevel::NONE));
		startInfo->heroLevel[0] = 1;
		startInfo->moraleModifier[0] = 0;
		startInfo->luckModifier[0] = 0;
		startInfo->artifacts[0].clear();
		startInfo->spellBook[0] = true;
		startInfo->warMachines[0] = false;
		startInfo->ballista[0] = false;
		startInfo->ammoCart[0] = false;
		startInfo->firstAidTent[0] = false;
		startInfo->spells[0].clear();
		startInfo->controller[0] = "human";
		lockedSides = {false, false};
		lockBattlefield = false;
		for(size_t i = 0; i < GameConstants::ARMY_SIZE; i++)
			heroSelector1->selectedArmyInput.at(i)->disable();
		for(size_t i = 0; i < 8; i++)
			heroSelector1->selectedSecSkillInput.at(i)->disable();
	}
	startInfo->selectedHero[1] = HeroTypeID::NONE;
	startInfo->selectedArmy[1].fill(CStackBasicDescriptor(CreatureID::NONE, 1));
	startInfo->primSkillLevel[1].fill(0);
	startInfo->secSkillLevel[1].fill(std::make_pair(SecondarySkill::NONE, MasteryLevel::NONE));
	startInfo->heroLevel[1] = 1;
	startInfo->moraleModifier[1] = 0;
	startInfo->luckModifier[1] = 0;
	startInfo->artifacts[1].clear();
	startInfo->spellBook[1] = true;
	startInfo->warMachines[1] = false;
	startInfo->ballista[1] = false;
	startInfo->ammoCart[1] = false;
	startInfo->firstAidTent[1] = false;
	startInfo->spells[1].clear();
	startInfo->controller[1] = "builtin:BattleAI";
	for(size_t i = 0; i < 8; i++)
		heroSelector2->selectedSecSkillInput.at(i)->disable();
	onChange();
}

void BattleOnlyModeTab::openBattlefieldWindow()
{
	ENGINE->windows().createAndPushWindow<BattleFieldOptionsWindow>(
		startInfo,
		lockBattlefield,
		[this](){ onChange(); },
		[this](){ selectTerrain(); });
}

void BattleOnlyModeTab::openQuickSetupMenu()
{
	std::vector<std::string> options = {
		tr("vcmi.lobby.battleLab.random"),
		tr("vcmi.lobby.battleLab.fairMatch"),
		tr("vcmi.lobby.battleLab.mirror") + " (1 -> 2)",
		tr("vcmi.lobby.battleLab.mirror") + " (2 -> 1)",
		tr("vcmi.lobby.battleLab.swap"),
	};
	const std::string titleStr = tr("vcmi.lobby.battleLab.quickSetup");
	ENGINE->windows().createAndPushWindow<CObjectListWindow>(options, nullptr, titleStr, titleStr, [this](int index)
	{
		switch(index)
		{
		case 0:
			BattleLab::randomizeSetup(*startInfo, lockedSides, lockBattlefield, nextSetupSeed());
			break;
		case 1:
			BattleLab::applyFairMatch(*startInfo, nextSetupSeed());
			break;
		case 2:
			BattleLab::mirrorSide(*startInfo, 0, 1);
			break;
		case 3:
			BattleLab::mirrorSide(*startInfo, 1, 0);
			break;
		case 4:
			BattleLab::swapSides(*startInfo);
			break;
		default:
			return;
		}
		ensureControllerDefaults();
		onChange();
	});
}

void BattleOnlyModeTab::openFilesMenu()
{
	std::vector<std::string> options = {
		tr("vcmi.lobby.battleLab.fileSave"),
		tr("vcmi.lobby.battleLab.fileLoad"),
	};
	const std::string titleStr = tr("vcmi.lobby.battleLab.setupFiles");
	ENGINE->windows().createAndPushWindow<CObjectListWindow>(options, nullptr, titleStr, titleStr, [this](int index)
	{
		if(index == 0)
			promptSaveSetup();
		else if(index == 1)
			openLoadSetup();
	});
}

void BattleOnlyModeTab::promptSaveSetup()
{
	ENGINE->windows().createAndPushWindow<BattleSetupSaveWindow>([this](const std::string & name)
	{
		try
		{
			auto saved = BattleLab::saveSetupFile(*startInfo, name);
			MetaString msg;
			msg.appendTextID("vcmi.lobby.battleLab.fileSaved");
			msg.replaceRawString(saved.filename().string());
			CInfoWindow::showInfoDialog(msg.toString(&GAME->translator()), {});
		}
		catch(const std::exception & e)
		{
			MetaString msg;
			msg.appendTextID("vcmi.lobby.battleLab.fileSaveError");
			msg.replaceRawString(e.what());
			CInfoWindow::showInfoDialog(msg.toString(&GAME->translator()), {});
		}
	});
}

void BattleOnlyModeTab::openLoadSetup()
{
	auto files = BattleLab::listSetupFiles();
	if(files.empty())
	{
		MetaString msg;
		msg.appendTextID("vcmi.lobby.battleLab.fileLoadEmpty");
		msg.replaceRawString(BattleLab::setupsDirectory().string());
		CInfoWindow::showInfoDialog(msg.toString(&GAME->translator()), {});
		return;
	}
	std::vector<std::string> names;
	for(const auto & file : files)
		names.push_back(file.stem().string());
	const std::string titleStr = tr("vcmi.lobby.battleLab.fileLoad");
	ENGINE->windows().createAndPushWindow<CObjectListWindow>(names, nullptr, titleStr, titleStr, [this, files](int index)
	{
		try
		{
			BattleOnlyModeStartInfo loaded;
			BattleLab::loadSetupFile(files.at(index), loaded);
			*startInfo = std::move(loaded);
			ensureControllerDefaults();
			onChange();
		}
		catch(const std::exception & e)
		{
			MetaString msg;
			msg.appendTextID("vcmi.lobby.battleLab.fileLoadError");
			msg.replaceRawString(e.what());
			CInfoWindow::showInfoDialog(msg.toString(&GAME->translator()), {});
		}
	}, 0, std::vector<std::shared_ptr<IImage>>(), true, true);
}

void BattleOnlyModeTab::selectTerrain()
{
	std::vector<std::string> texts;
	std::vector<std::shared_ptr<IImage>> images;

	std::vector<const TerrainType *> terrains;
	std::ranges::copy_if(LIBRARY->terrainTypeHandler->getObjects(), std::back_inserter(terrains), [](auto terrain) { return terrain->isPassable(); });
	for(const auto & terrain : terrains)
	{
		texts.push_back(terrain->getNameTranslated());

		const auto & patterns = LIBRARY->terviewh->getTerrainViewPatterns(terrain->getId());
		TerrainViewPattern pattern;
		for(auto & p : patterns)
			if(p[0].id == "n1")
				pattern = p[0];
		auto image = ENGINE->renderHandler().loadImage(terrain->tilesFilename, pattern.mapping[0].first, 0, EImageBlitMode::OPAQUE);
		image->scaleTo(Point(23, 23), EScalingAlgorithm::NEAREST);
		images.push_back(image);
	}

	auto factions = LIBRARY->townh->getDefaultAllowed();
	for(const auto & faction : factions)
	{
		texts.push_back(faction.toFaction()->getNameTranslated());

		auto image = ENGINE->renderHandler().loadImage(AnimationPath::builtin("ITPA"), faction.toFaction()->getTown()->clientInfo.icons[true][false] + 2, 0, EImageBlitMode::OPAQUE);
		image->scaleTo(Point(35, 23), EScalingAlgorithm::NEAREST);
		images.push_back(image);
	}

	ENGINE->windows().createAndPushWindow<CObjectListWindow>(texts, nullptr, tr("vcmi.lobby.battleOnlyModeBattlefield"), tr("vcmi.lobby.battleOnlyModeBattlefieldSelect"), [this, terrains, factions](int index)
	{
		if(terrains.size() > index)
		{
			startInfo->selectedTerrain = terrains[index]->getId();
			startInfo->selectedTown = FactionID::ANY;
		}
		else
		{
			startInfo->selectedTerrain = TerrainId::NONE;
			auto it = std::next(factions.begin(), index - terrains.size());
			if(it != factions.end())
				startInfo->selectedTown = *it;
		}
		onChange();
	}, (startInfo->selectedTerrain != TerrainId::NONE ? static_cast<int>(startInfo->selectedTerrain) : static_cast<int>(startInfo->selectedTown + terrains.size())), images, true, true);
}

void BattleOnlyModeTab::onChange()
{
	GAME->server().setBattleOnlyModeStartInfo(startInfo);
}

void BattleOnlyModeTab::update()
{
	setTerrainButtonText();
	setStartButtonEnabled();

	bool hasModelSide = false;
	for(int s = 0; s < 2; ++s)
	{
		if(auto parsed = AiRouter::OpponentId::parse(startInfo->controller[s]); parsed && parsed->isModel())
			hasModelSide = true;
	}
	if(hasModelSide)
	{
		MetaString capStr;
		capStr.appendTextID("vcmi.lobby.battleLab.cap");
		capStr.replaceRawString(boost::str(boost::format("$%.2f") % OpponentCatalog::get().maxCostUsd()));
		capLabel->setText(capStr.toString(&GAME->translator()));
	}
	else
		capLabel->setText("");

	heroSelector1->setHeroIcon();
	heroSelector1->setCreatureIcons();
	heroSelector1->setSecSkillIcons();
	heroSelector1->setArtifactIcons();
	heroSelector1->setControllerLabel();
	heroSelector1->spellBook->setSelectedSilent(startInfo->spellBook[0]);
	heroSelector1->warMachines->setSelectedSilent(startInfo->ballista[0] || startInfo->ammoCart[0] || startInfo->firstAidTent[0]);

	heroSelector2->setHeroIcon();
	heroSelector2->setCreatureIcons();
	heroSelector2->setSecSkillIcons();
	heroSelector2->setArtifactIcons();
	heroSelector2->setControllerLabel();
	heroSelector2->spellBook->setSelectedSilent(startInfo->spellBook[1]);
	heroSelector2->warMachines->setSelectedSilent(startInfo->ballista[1] || startInfo->ammoCart[1] || startInfo->firstAidTent[1]);
	redraw();

	JsonNode node;
	JsonSerializer handler(nullptr, node);
	startInfo->serializeJson(handler);
	Settings storage = persistentStorage.write["battleModeSettings"];
	storage->Struct() = node.Struct();
}

void BattleOnlyModeTab::applyStartInfo(std::shared_ptr<BattleOnlyModeStartInfo> si)
{
	if(!si)
		return;
	// Mutate in place so open sub-windows (BattleSideDetailsWindow, BattleFieldOptionsWindow)
	// holding startInfo keep editing the live object instead of a stale copy.
	*startInfo = *si;
	ensureControllerDefaults();
	update();
}

void BattleOnlyModeTab::setTerrainButtonText()
{
	std::string label;
	if(startInfo->selectedTown != FactionID::ANY)
		label = startInfo->selectedTown.toEntity(LIBRARY)->getNameTranslated() + " (" + fortLevelName(startInfo->fortLevel) + ")";
	else if(startInfo->selectedBattlefield != BattleField::NONE)
		label = battlefieldDisplayName(startInfo->selectedBattlefield);
	else if(startInfo->selectedTerrain != TerrainId::NONE)
		label = startInfo->selectedTerrain.toEntity(LIBRARY)->getNameTranslated();
	else
		label = tr("core.genrltxt.507");
	battlefieldSelector->setTextOverlay(tr("vcmi.lobby.battleOnlyModeBattlefield") + ": " + label, EFonts::FONT_SMALL, disabledColor);
}

void BattleOnlyModeTab::setStartButtonEnabled()
{
	bool army2Empty = std::all_of(startInfo->selectedArmy[1].begin(), startInfo->selectedArmy[1].end(), [](const auto & x) { return x.getId() == CreatureID::NONE; });

	bool canStart = (startInfo->selectedTerrain != TerrainId::NONE || startInfo->selectedTown != FactionID::ANY);
	canStart &= (startInfo->selectedHero[0] != HeroTypeID::NONE && ((startInfo->selectedHero[1] != HeroTypeID::NONE) || (startInfo->selectedTown != FactionID::ANY && !army2Empty)));
	canStart &= hasHumanController();
	(static_cast<CLobbyScreen *>(parent))->buttonStart->block(!canStart || GAME->server().isGuest());
}

std::shared_ptr<IImage> drawBlackBox(Point size, std::string text, ColorRGBA color)
{
	auto image = ENGINE->renderHandler().createImage(size, CanvasScalingPolicy::AUTO);
	Canvas canvas = image->getCanvas();
	canvas.drawColor(Rect(0, 0, size.x, size.y), Colors::BLACK);

	std::vector<std::string> lines;
	boost::split(lines, text, boost::is_any_of("\n"));
	int lineH = ENGINE->renderHandler().loadFont(FONT_TINY)->getLineHeight();
	int totalH = lines.size() * lineH;
	int startY = (size.y - totalH) / 2 + lineH / 2;

	for(size_t i = 0; i < lines.size(); ++i)
		canvas.drawText(Point(size.x / 2, startY + i * lineH), FONT_TINY, color, ETextAlignment::CENTER, lines[i]);

	return image;
}

BattleOnlyModeHeroSelector::BattleOnlyModeHeroSelector(int id, BattleOnlyModeTab & p, Point position)
	: owner(p)
	, id(id)
{
	OBJECT_CONSTRUCTION;

	pos.x += position.x;
	pos.y += position.y;

	backgroundImage = std::make_shared<CPicture>(ImagePath::builtin("heroSlotsBlue"), Point(3, 4));

	for(size_t i = 0; i < GameConstants::PRIMARY_SKILLS; i++)
	{
		auto image = std::make_shared<CAnimImage>(AnimationPath::builtin("PSKIL32"), i, 0, 78 + i * 36, 26);
		primSkills.push_back(image);
		primSkillsBorder.push_back(std::make_shared<GraphicalPrimitiveCanvas>(Rect(78 + i * 36, 26, 32, 32)));
		primSkillsBorder.back()->addRectangle(Point(0, 0), Point(32, 32), ColorRGBA(44, 108, 255));
		primSkillsInput.push_back(std::make_shared<CTextInput>(Rect(78 + i * 36, 58, 32, 16), EFonts::FONT_SMALL, ETextAlignment::CENTER, false));
		primSkillsInput.back()->setColor(id == 1 ? Colors::WHITE : owner.disabledColor);
		primSkillsInput.back()->setFilterNumber(0, 100);
		primSkillsInput.back()->setText("0");
		primSkillsInput.back()->setCallback([this, i, id](const std::string & text)
		{
			if(text.empty())
				return;
			owner.startInfo->primSkillLevel[id][i] = std::stoi(text);
			owner.onChange();
		});
	}

	creatureImage.resize(GameConstants::ARMY_SIZE);
	for(size_t i = 0; i < GameConstants::ARMY_SIZE; i++)
	{
		selectedArmyInput.push_back(std::make_shared<CTextInput>(Rect(5 + i * 36, 113, 32, 16), EFonts::FONT_SMALL, ETextAlignment::CENTER, false));
		selectedArmyInput.back()->setColor(id == 1 ? Colors::WHITE : owner.disabledColor);
		selectedArmyInput.back()->setFilterNumber(0, 10000000, 3);
		selectedArmyInput.back()->setText("1");
		selectedArmyInput.back()->setCallback([this, i, id](const std::string & text)
		{
			if(owner.startInfo->selectedArmy[id][i].getId() != CreatureID::NONE)
			{
				owner.startInfo->selectedArmy[id][i].setCount(TextOperations::parseMetric<int>(text));
				owner.onChange();
				selectedArmyInput[i]->enable();
			}
			else
				selectedArmyInput[i]->disable();
		});
	}

	for(size_t i = 0; i < 8; i++)
	{
		bool isLeft = (i % 2 == 0);
		int line = (i / 2);
		Point textPos(261 + (isLeft ? 0 : 36), 41 + line * 54);

		selectedSecSkillInput.push_back(std::make_shared<CTextInput>(Rect(textPos, Point(32, 16)), EFonts::FONT_SMALL, ETextAlignment::CENTER, false));
		selectedSecSkillInput.back()->setColor(id == 1 ? Colors::WHITE : owner.disabledColor);
		selectedSecSkillInput.back()->setFilterNumber(0, 3);
		selectedSecSkillInput.back()->setText("3");
		selectedSecSkillInput.back()->setCallback([this, i, id](const std::string & text)
		{
			if(owner.startInfo->secSkillLevel[id][i].second != MasteryLevel::NONE && !text.empty())
			{
				owner.startInfo->secSkillLevel[id][i].second = static_cast<MasteryLevel::Type>(std::stoi(text));
				owner.onChange();
				selectedSecSkillInput[i]->enable();
			}
			else
				selectedSecSkillInput[i]->disable();
		});
	}
	secSkillImage.resize(8);
	artifactImage.resize(14);

	auto tmpIcon = ENGINE->renderHandler().loadImage(AnimationPath::builtin("Artifact"), ArtifactID(ArtifactID::SPELLBOOK).toArtifact()->getIconIndex(), 0, EImageBlitMode::OPAQUE);
	tmpIcon->scaleTo(Point(16, 16), EScalingAlgorithm::NEAREST);
	addIcon.push_back(std::make_shared<CPicture>(tmpIcon, Point(220, 32)));
	addIcon.back()->addLClickCallback([this](){ manageSpells(); });
	addIcon.back()->addRClickCallback([this, id]()
	{
		std::vector<std::shared_ptr<CComponent>> comps;
		for(auto & spell : owner.startInfo->spells[id])
			comps.push_back(std::make_shared<CComponent>(ComponentType::SPELL, spell, std::nullopt, CComponent::ESize::large));
		CRClickPopup::createAndPush(tr("artifact.core.spellBook.name"), comps);
	});

	spellBook = std::make_shared<CToggleButton>(Point(235, 31), AnimationPath::builtin("lobby/checkboxSmall"), CButton::tooltip(), [this, id](bool enabled)
	{
		owner.startInfo->spellBook[id] = enabled;
		owner.onChange();
		redraw();
	});
	spellBook->setSelectedSilent(owner.startInfo->spellBook[id]);

	tmpIcon = ENGINE->renderHandler().loadImage(AnimationPath::builtin("Artifact"), ArtifactID(ArtifactID::BALLISTA).toArtifact()->getIconIndex(), 0, EImageBlitMode::OPAQUE);
	tmpIcon->scaleTo(Point(16, 16), EScalingAlgorithm::NEAREST);
	addIcon.push_back(std::make_shared<CPicture>(tmpIcon, Point(220, 56)));
	warMachines = std::make_shared<CToggleButton>(Point(235, 55), AnimationPath::builtin("lobby/checkboxSmall"), CButton::tooltip(), [this, id](bool enabled)
	{
		owner.startInfo->warMachines[id] = enabled;
		owner.startInfo->ballista[id] = enabled;
		owner.startInfo->ammoCart[id] = enabled;
		owner.startInfo->firstAidTent[id] = enabled;
		owner.onChange();
		redraw();
	});
	warMachines->setSelectedSilent(owner.startInfo->ballista[id] || owner.startInfo->ammoCart[id] || owner.startInfo->firstAidTent[id]);
	warMachines->pos = warMachines->pos.include(addIcon.back()->pos);

	// Bottom-of-card strip (y = 208..236): Controller picker box, cost estimate, and Details button
	auto controllerBox = std::make_shared<GraphicalPrimitiveCanvas>(Rect(6, 211, 145, 22));
	controllerBox->addBox(Point(0, 0), Point(145, 22), ColorRGBA(18, 22, 40, 210));
	controllerBox->addRectangle(Point(0, 0), Point(145, 22), ColorRGBA(180, 150, 75));
	primSkillsBorder.push_back(controllerBox);

	controllerLabel = std::make_shared<CLabel>(12, 222, FONT_TINY, ETextAlignment::CENTERLEFT, Colors::YELLOW, "", 134);
	controllerArea = std::make_shared<LRClickableArea>(Rect(6, 211, 145, 22), [this]()
	{
		if(GAME->server().isHost())
			openControllerPicker();
	}, [this]()
	{
		const std::string & ctrl = owner.startInfo->controller[this->id];
		if(ctrl == "human")
			CRClickPopup::createAndPush(tr("vcmi.lobby.battleLab.controller.human.help"));
		else
			CRClickPopup::createAndPush(OpponentCatalog::get().describe(ctrl));
	});

	costEstimateLabel = std::make_shared<CLabel>(156, 222, FONT_TINY, ETextAlignment::CENTERLEFT, Colors::WHITE, "", 96);

	detailsButton = std::make_shared<CButton>(Point(254, 208), AnimationPath::builtin("settingsWindow/button80"), CButton::tooltip(), [this]()
	{
		openDetailsWindow();
	});
	detailsButton->setTextOverlay(tr("vcmi.lobby.battleLab.details"), FONT_TINY, Colors::WHITE);
	detailsButton->block(GAME->server().isGuest());

	setHeroIcon();
	setCreatureIcons();
	setSecSkillIcons();
	setArtifactIcons();
	setControllerLabel();
}

void BattleOnlyModeHeroSelector::setControllerLabel()
{
	const std::string & ctrl = owner.startInfo->controller[id];
	std::string text = controllerDisplayName(ctrl);
	if(owner.lockedSides[id])
		text += tr("vcmi.lobby.battleLab.lockedTag");
	controllerLabel->setText(text);
	costEstimateLabel->setText(OpponentCatalog::get().battleCostEstimate(ctrl));
}

void BattleOnlyModeHeroSelector::openControllerPicker()
{
	OpponentCatalog & catalog = OpponentCatalog::get();
	catalog.ensureFresh();
	const int otherSide = 1 - id;
	const bool allowHuman = true;
	const std::string current = owner.startInfo->controller[id];
	auto choices = catalog.battleChoices(allowHuman);

	std::vector<std::string> labels;
	labels.reserve(choices.size());
	for(const auto & c : choices)
		labels.push_back(c.label);

	int selected = 0;
	for(size_t i = 0; i < choices.size(); ++i)
		if(choices[i].selectable && choices[i].id == current)
			selected = static_cast<int>(i);

	std::string desc = catalog.routerStatus();
	if(desc.size() > 38)
		desc = desc.substr(0, 35) + "...";

	auto window = std::make_shared<CObjectListWindow>(
		labels, nullptr,
		tr("vcmi.lobby.battleLab.controller"), desc,
		[this, choices, otherSide](int index)
		{
			if(index < 0 || index >= static_cast<int>(choices.size()))
				return;
			const auto & choice = choices[index];
			if(choice.refresh)
			{
				OpponentCatalog::get().ensureFresh(true);
				ENGINE->dispatchMainThread([this](){ openControllerPicker(); });
				return;
			}
			if(!choice.selectable)
			{
				if(!choice.reason.empty())
					CRClickPopup::createAndPush(choice.reason);
				return;
			}
			// Human vs AI first: at least one side must remain human
			if(choice.id != "human" && owner.startInfo->controller[otherSide] != "human")
			{
				CInfoWindow::showInfoDialog(tr("vcmi.lobby.battleLab.controller.needHuman"), {});
				return;
			}
			// In a single-human lobby, picking Human for both sides isn't supported; inform and keep the other side AI.
			if(choice.id == "human" && owner.startInfo->controller[otherSide] == "human" && GAME->server().playerNames.size() < 2)
			{
				owner.startInfo->controller[otherSide] = "builtin:BattleAI";
				CInfoWindow::showInfoDialog(tr("vcmi.lobby.battleLab.controller.onlyOneHuman"), {});
			}
			owner.startInfo->controller[id] = choice.id;
			owner.onChange();
		},
		selected, std::vector<std::shared_ptr<IImage>>(), true);

	window->onPopup = [choices](int index)
	{
		if(index < 0 || index >= static_cast<int>(choices.size()))
			return;
		const auto & choice = choices[index];
		std::string tip = choice.tooltip;
		if(tip.empty() && !choice.id.empty())
			tip = OpponentCatalog::get().describe(choice.id);
		if(!tip.empty())
			CRClickPopup::createAndPush(tip);
	};
	ENGINE->windows().pushWindow(window);
}

void BattleOnlyModeHeroSelector::openDetailsWindow()
{
	ENGINE->windows().createAndPushWindow<BattleSideDetailsWindow>(
		owner.startInfo,
		id,
		owner.lockedSides[id],
		[this](){ owner.onChange(); },
		[this](){ return owner.nextSetupSeed(); });
}

void BattleOnlyModeHeroSelector::manageSpells()
{
	std::vector<std::shared_ptr<CComponent>> resComps;
	for(auto & spellId : owner.startInfo->spells[id])
		resComps.push_back(std::make_shared<CComponent>(ComponentType::SPELL, spellId, std::nullopt, CComponent::ESize::large));

	auto allowedSet = LIBRARY->spellh->getDefaultAllowed();
	std::vector<SpellID> allSpells(allowedSet.begin(), allowedSet.end());
	allSpells.erase(std::remove_if(allSpells.begin(), allSpells.end(), [](const SpellID & spell)
	{
		return !spell.toSpell()->isCombat();
	}), allSpells.end());
	std::sort(allSpells.begin(), allSpells.end(), [](auto a, auto b)
	{
		auto A = a.toSpell();
		auto B = b.toSpell();
		if(A->getLevel() != B->getLevel())
			return A->getLevel() < B->getLevel();
		for(const auto schoolId : LIBRARY->spellSchoolHandler->getAllObjects())
		{
			if(A->schools.count(schoolId) && !B->schools.count(schoolId))
				return true;
			if(!A->schools.count(schoolId) && B->schools.count(schoolId))
				return false;
		}
		return TextOperations::compareLocalizedStrings(A->getNameTranslated(), B->getNameTranslated());
	});

	std::vector<SpellID> toAdd;
	std::vector<SpellID> toRemove;
	for(const auto & spell : allSpells)
	{
		bool inCurrent = std::find(owner.startInfo->spells[id].begin(), owner.startInfo->spells[id].end(), spell) != owner.startInfo->spells[id].end();
		if(inCurrent)
			toRemove.push_back(spell);
		else
			toAdd.push_back(spell);
	}

	const bool showAddButton = resComps.size() < SPELL_ROWS_VISIBLE * SPELLS_PER_ROW && !toAdd.empty();
	std::vector<std::pair<AnimationPath, CFunctionList<void()>>> pom;
	if(showAddButton)
		pom.emplace_back(AnimationPath::builtin("settingsWindow/button80"), nullptr);
	pom.emplace_back(AnimationPath::builtin("settingsWindow/button80"), nullptr);
	pom.emplace_back(AnimationPath::builtin("settingsWindow/button80"), nullptr);

	auto openList = [this](std::vector<SpellID> list, bool add)
	{
		std::vector<std::string> texts;
		std::vector<std::shared_ptr<IImage>> images;
		for(const auto & s : list)
		{
			texts.push_back(s.toSpell()->getNameTranslated());

			auto image = ENGINE->renderHandler().loadImage(AnimationPath::builtin("SpellInt"), s.toSpell()->getIconIndex() + 1, 0, EImageBlitMode::OPAQUE);
			image->scaleTo(Point(35, 23), EScalingAlgorithm::NEAREST);
			images.push_back(image);
		}

		std::string title = tr(add ? "vcmi.lobby.battleOnlySpellAdd" : "vcmi.lobby.battleOnlySpellRemove");
		auto window = std::make_shared<CObjectListWindow>(texts, nullptr, title, title, [this, list, add](int index)
		{
			auto & v = owner.startInfo->spells[id];
			if(add)
				v.push_back(list[index]);
			else
				v.erase(std::remove(v.begin(), v.end(), list[index]), v.end());

			owner.onChange();
			manageSpells();
		}, 0, images, true, true);
		window->setControllerActionPrompts(
			tr(add ? "vcmi.lobby.battleOnlySpell.actionAdd" : "vcmi.lobby.battleOnlySpell.actionRemove"),
			tr("vcmi.lobby.battleOnlySpell.actionCancel"));
		window->onPopup = [list](int index)
		{
			std::shared_ptr<CComponent> comp = std::make_shared<CComponent>(ComponentType::SPELL, list[index]);
			CRClickPopup::createAndPush(list[index].toSpell()->getDescriptionTranslated(0), CInfoWindow::TCompsInfo(1, comp));
		};
		ENGINE->windows().pushWindow(window);
	};

	auto temp = std::make_shared<CInfoWindow>(tr(owner.startInfo->spells[id].size() ? "vcmi.lobby.battleOnlySpellSelectCurrent" : "vcmi.lobby.battleOnlySpellSelect"), PlayerColor(0), resComps, pom);
	const size_t removeButtonIndex = showAddButton ? 1 : 0;
	if(showAddButton)
	{
		temp->buttons[0]->setOverlay(std::make_shared<CPicture>(ImagePath::builtin("lobby/addChannel")));
		temp->buttons[0]->addCallback([openList, toAdd](){ openList(toAdd, true); });
		temp->buttons[0]->addPopupCallback([](){ CRClickPopup::createAndPush(tr("vcmi.lobby.battleOnlySpellAdd")); });
	}
	temp->buttons[removeButtonIndex]->setOverlay(std::make_shared<CPicture>(ImagePath::builtin("lobby/removeChannel")));
	temp->buttons[removeButtonIndex]->addCallback([openList, toRemove](){ openList(toRemove, false); });
	temp->buttons[removeButtonIndex]->addPopupCallback([](){ CRClickPopup::createAndPush(tr("vcmi.lobby.battleOnlySpellRemove")); });
	temp->buttons[removeButtonIndex]->setEnabled(owner.startInfo->spells[id].size());
	temp->buttons[removeButtonIndex + 1]->setOverlay(std::make_shared<CPicture>(ImagePath::builtin("spellResearch/close")));
	temp->buttons[removeButtonIndex + 1]->addPopupCallback([](){ CRClickPopup::createAndPush(tr("core.genrltxt.600")); });

	ENGINE->windows().pushWindow(temp);
}

void BattleOnlyModeHeroSelector::selectHero()
{
	// First pick a faction filter (or All factions), then pick from that faction's heroes
	std::vector<FactionID> factions = { FactionID::ANY };
	std::vector<std::string> texts = { tr("vcmi.lobby.battleLab.allFactions") };
	std::vector<std::shared_ptr<IImage>> images = { nullptr };
	for(const auto & faction : LIBRARY->townh->getDefaultAllowed())
	{
		factions.push_back(faction);
		texts.push_back(faction.toFaction()->getNameTranslated());
		auto image = ENGINE->renderHandler().loadImage(AnimationPath::builtin("ITPA"), faction.toFaction()->getTown()->clientInfo.icons[true][false] + 2, 0, EImageBlitMode::OPAQUE);
		image->scaleTo(Point(35, 23), EScalingAlgorithm::NEAREST);
		images.push_back(image);
	}
	int cur = 0;
	for(size_t i = 0; i < factions.size(); ++i)
		if(factions[i] == factionFilter)
			cur = static_cast<int>(i);

	ENGINE->windows().createAndPushWindow<CObjectListWindow>(texts, nullptr, tr("vcmi.lobby.battleLab.factionFilter"), tr("vcmi.lobby.battleOnlyModeHeroSelect"), [this, factions](int index)
	{
		factionFilter = factions.at(index);
		selectHeroWithFaction(factionFilter);
	}, cur, images, true, true);
}

void BattleOnlyModeHeroSelector::selectHeroWithFaction(FactionID faction)
{
	auto allowedSet = LIBRARY->heroh->getDefaultAllowed();
	std::vector<HeroTypeID> heroes;
	for(HeroTypeID hid : allowedSet)
	{
		if(faction == FactionID::ANY || hid.toHeroType()->getHeroClass()->faction == faction)
			heroes.push_back(hid);
	}
	std::sort(heroes.begin(), heroes.end(), [](auto a, auto b)
	{
		auto heroA = a.toHeroType();
		auto heroB = b.toHeroType();
		if(heroA->getHeroClass()->faction != heroB->getHeroClass()->faction)
			return heroA->getHeroClass()->faction < heroB->getHeroClass()->faction;
		if(heroA->getHeroClass()->getId() != heroB->getHeroClass()->getId())
			return heroA->getHeroClass()->getId() < heroB->getHeroClass()->getId();
		return heroA->getNameTranslated() < heroB->getNameTranslated();
	});

	int selectedIndex = 0;
	if(owner.startInfo->selectedHero[id] != HeroTypeID::NONE)
	{
		auto it = std::find(heroes.begin(), heroes.end(), owner.startInfo->selectedHero[id]);
		if(it != heroes.end())
			selectedIndex = 1 + static_cast<int>(std::distance(heroes.begin(), it));
	}

	std::vector<std::string> texts;
	std::vector<int32_t> heroIconIndices;
	texts.push_back(tr("core.genrltxt.507"));
	heroIconIndices.push_back(-1);
	for(const auto & h : heroes)
	{
		texts.push_back(h.toHeroType()->getNameTranslated());
		heroIconIndices.push_back(h.toHeroType()->imageIndex);
	}

	auto imageLoader = CObjectListWindow::makeLazyHeroPortraitLoader(std::move(heroIconIndices));
	auto window = std::make_shared<CObjectListWindow>(texts, nullptr, tr("vcmi.lobby.battleOnlyModeHeroSelect"), tr("vcmi.lobby.battleOnlyModeHeroSelect"), [this, heroes](int index)
	{
		if(index == 0)
		{
			owner.startInfo->selectedHero[id] = HeroTypeID::NONE;
			owner.onChange();
			return;
		}
		index--;

		owner.startInfo->selectedHero[id] = heroes[index];
		owner.startInfo->heroLevel[id] = 1;

		for(size_t i = 0; i < GameConstants::PRIMARY_SKILLS; i++)
			owner.startInfo->primSkillLevel[id][i] = heroes[index].toHeroType()->getHeroClass()->primarySkillInitial[i];

		for(size_t i = 0; i < 8; i++)
			if(heroes[index].toHeroType()->secSkillsInit.size() > i)
				owner.startInfo->secSkillLevel[id][i] = std::make_pair(heroes[index].toHeroType()->secSkillsInit[i].first, MasteryLevel::Type(heroes[index].toHeroType()->secSkillsInit[i].second));
			else
				owner.startInfo->secSkillLevel[id][i] = std::make_pair(SecondarySkill::NONE, MasteryLevel::NONE);

		owner.startInfo->spellBook[id] = heroes[index].toHeroType()->haveSpellBook;

		owner.onChange();
	}, selectedIndex, imageLoader, true, true);
	window->onPopup = [heroes](int index)
	{
		if(index == 0)
			return;
		index--;

		ENGINE->windows().createAndPushWindow<CHeroOverview>(heroes.at(index));
	};
	ENGINE->windows().pushWindow(window);
}

void BattleOnlyModeHeroSelector::setHeroIcon()
{
	OBJECT_CONSTRUCTION;

	if(owner.startInfo->selectedHero[id] == HeroTypeID::NONE)
	{
		heroImage = std::make_shared<CPicture>(drawBlackBox(Point(58, 64), tr("vcmi.lobby.battleOnlyModeSelectHero"), id == 1 ? owner.boxColor : owner.disabledBoxColor), Point(6, 7));
		heroLabel = std::make_shared<CLabel>(160, 16, FONT_SMALL, ETextAlignment::CENTER, id == 1 ? Colors::WHITE : owner.disabledColor, tr("core.genrltxt.507"));
		for(size_t i = 0; i < GameConstants::PRIMARY_SKILLS; i++)
			primSkillsInput[i]->setText("0");
	}
	else
	{
		heroImage = std::make_shared<CPicture>(ENGINE->renderHandler().loadAnimation(AnimationPath::builtin("PortraitsLarge"), EImageBlitMode::COLORKEY)->getImage(owner.startInfo->selectedHero[id].toHeroType()->imageIndex), Point(6, 7));
		const std::string title = owner.startInfo->selectedHero[id].toHeroType()->getNameTranslated()
			+ " (L" + std::to_string(std::max(1, owner.startInfo->heroLevel[id])) + ")";
		heroLabel = std::make_shared<CLabel>(160, 16, FONT_SMALL, ETextAlignment::CENTER, id == 1 ? Colors::WHITE : owner.disabledColor, title);
		for(size_t i = 0; i < GameConstants::PRIMARY_SKILLS; i++)
			primSkillsInput[i]->setText(std::to_string(owner.startInfo->primSkillLevel[id][i]));
	}

	heroImage->addLClickCallback([this](){ selectHero(); });

	heroImage->addRClickCallback([this]()
	{
		if(owner.startInfo->selectedHero[id] == HeroTypeID::NONE)
			return;

		ENGINE->windows().createAndPushWindow<CHeroOverview>(owner.startInfo->selectedHero[id].toHeroType()->getId());
	});
}

void BattleOnlyModeHeroSelector::selectCreature(int slot)
{
	auto allowedSet = LIBRARY->creh->getDefaultAllowed();
	std::vector<CreatureID> creatures(allowedSet.begin(), allowedSet.end());
	std::sort(creatures.begin(), creatures.end(), [](auto a, auto b)
	{
		auto creatureA = a.toCreature();
		auto creatureB = b.toCreature();
		if((creatureA->getFactionID() == FactionID::NEUTRAL) != (creatureB->getFactionID() == FactionID::NEUTRAL))
			return creatureA->getFactionID() != FactionID::NEUTRAL;
		if(creatureA->getFactionID() != creatureB->getFactionID())
			return creatureA->getFactionID() < creatureB->getFactionID();
		if(creatureA->getLevel() != creatureB->getLevel())
			return creatureA->getLevel() < creatureB->getLevel();
		if(creatureA->upgrades.size() != creatureB->upgrades.size())
			return creatureA->upgrades.size() > creatureB->upgrades.size();
		return creatureA->getNameSingularTranslated() < creatureB->getNameSingularTranslated();
	});

	int selectedIndex = owner.startInfo->selectedArmy[id][slot].getId() == CreatureID::NONE ? 0 : (1 + std::distance(creatures.begin(), std::find_if(creatures.begin(), creatures.end(), [this, slot](auto creatureID)
	{
		return creatureID == owner.startInfo->selectedArmy[id][slot].getId();
	})));

	std::vector<std::string> texts;
	std::vector<std::shared_ptr<IImage>> images;
	texts.push_back(tr("core.genrltxt.507"));
	images.push_back(nullptr);
	for(const auto & c : creatures)
	{
		texts.push_back(c.toCreature()->getNameSingularTranslated());

		auto image = ENGINE->renderHandler().loadImage(AnimationPath::builtin("CPRSMALL"), c.toCreature()->getIconIndex(), 0, EImageBlitMode::OPAQUE);
		image->scaleTo(Point(23, 23), EScalingAlgorithm::NEAREST);
		images.push_back(image);
	}
	auto window = std::make_shared<CObjectListWindow>(texts, nullptr, tr("vcmi.lobby.battleOnlyModeCreatureSelect"), tr("vcmi.lobby.battleOnlyModeCreatureSelect"), [this, creatures, slot](int index)
	{
		if(index == 0)
		{
			owner.startInfo->selectedArmy[id][slot] = CStackBasicDescriptor(CreatureID::NONE, 1);
			owner.onChange();
			return;
		}
		index--;

		auto creature = creatures.at(index).toCreature();
		owner.startInfo->selectedArmy[id][slot] = CStackBasicDescriptor(creature->getId(), 100);
		owner.onChange();
	}, selectedIndex, images, true, true);
	window->onPopup = [creatures](int index)
	{
		if(index == 0)
			return;
		index--;

		ENGINE->windows().createAndPushWindow<CStackWindow>(creatures.at(index).toCreature(), true);
	};
	ENGINE->windows().pushWindow(window);
}

void BattleOnlyModeHeroSelector::setCreatureIcons()
{
	OBJECT_CONSTRUCTION;

	for(int i = 0; i < creatureImage.size(); i++)
	{
		if(owner.startInfo->selectedArmy[id][i].getId() == CreatureID::NONE)
		{
			MetaString str;
			str.appendTextID("vcmi.lobby.battleOnlyModeSelectUnit");
			str.replaceNumber(i + 1);
			creatureImage[i] = std::make_shared<CPicture>(drawBlackBox(Point(32, 32), str.toString(&GAME->translator()), id == 1 ? owner.boxColor : owner.disabledBoxColor), Point(6 + i * 36, 78));
			selectedArmyInput[i]->disable();
		}
		else
		{
			auto unit = owner.startInfo->selectedArmy[id][i];
			auto creatureID = unit.getId();
			creatureImage[i] = std::make_shared<CPicture>(ENGINE->renderHandler().loadAnimation(AnimationPath::builtin("CPRSMALL"), EImageBlitMode::COLORKEY)->getImage((*LIBRARY->creh)[creatureID]->getIconIndex()), Point(6 + i * 36, 78));
			selectedArmyInput[i]->setText(TextOperations::formatMetric(unit.getCount(), 3));
			selectedArmyInput[i]->enable();
		}

		creatureImage[i]->addLClickCallback([this, i](){ selectCreature(i); });

		creatureImage[i]->addRClickCallback([this, i]()
		{
			if(owner.startInfo->selectedArmy[id][i].getId() == CreatureID::NONE)
				return;

			ENGINE->windows().createAndPushWindow<CStackWindow>((*LIBRARY->creh)[owner.startInfo->selectedArmy[id][i].getId()], true);
		});
	}
}

void BattleOnlyModeHeroSelector::selectSecSkill(int slot)
{
	auto allowedSet = LIBRARY->skillh->getDefaultAllowed();
	std::vector<SecondarySkill> skills(allowedSet.begin(), allowedSet.end());
	skills.erase(
		std::remove_if(
			skills.begin(),
			skills.end(),
			[this, slot](auto & skill)
			{
				return std::any_of(
					owner.startInfo->secSkillLevel[id].begin(), owner.startInfo->secSkillLevel[id].end(),
					[&skill](auto & s) { return s.first == skill; }
				) && owner.startInfo->secSkillLevel[id][slot].first != skill;
			}
		),
		skills.end()
	);
	std::sort(skills.begin(), skills.end(), [](auto a, auto b)
	{
		return a.toSkill()->getNameTranslated() < b.toSkill()->getNameTranslated();
	});

	int selectedIndex = owner.startInfo->secSkillLevel[id][slot].second == MasteryLevel::NONE ? 0 : (1 + std::distance(skills.begin(), std::find_if(skills.begin(), skills.end(), [this, slot](auto skillID)
	{
		return skillID == owner.startInfo->secSkillLevel[id][slot].first;
	})));

	std::vector<std::string> texts;
	std::vector<std::shared_ptr<IImage>> images;
	texts.push_back(tr("core.genrltxt.507"));
	images.push_back(nullptr);
	for(const auto & c : skills)
	{
		texts.push_back(c.toSkill()->getNameTranslated());

		auto image = ENGINE->renderHandler().loadImage(AnimationPath::builtin("SECSK32"), c.toSkill()->getIconIndex(0), 0, EImageBlitMode::OPAQUE);
		image->scaleTo(Point(23, 23), EScalingAlgorithm::NEAREST);
		images.push_back(image);
	}
	auto window = std::make_shared<CObjectListWindow>(texts, nullptr, tr("vcmi.lobby.battleOnlyModeSecSkillSelect"), tr("vcmi.lobby.battleOnlyModeSecSkillSelect"), [this, skills, slot](int index)
	{
		if(index == 0)
		{
			owner.startInfo->secSkillLevel[id][slot] = std::make_pair(SecondarySkill::NONE, MasteryLevel::NONE);
			owner.onChange();
			return;
		}
		index--;

		auto skill = skills.at(index).toSkill();
		owner.startInfo->secSkillLevel[id][slot] = std::make_pair(skill->getId(), MasteryLevel::EXPERT);
		owner.onChange();
	}, selectedIndex, images, true, true);
	window->onPopup = [skills](int index)
	{
		if(index == 0)
			return;
		index--;

		auto skillId = skills.at(index);
		std::shared_ptr<CComponent> comp = std::make_shared<CComponent>(ComponentType::SEC_SKILL, skillId, MasteryLevel::EXPERT);
		CRClickPopup::createAndPush(skillId.toSkill()->getDescriptionTranslated(MasteryLevel::EXPERT), CInfoWindow::TCompsInfo(1, comp));
	};
	ENGINE->windows().pushWindow(window);
}

void BattleOnlyModeHeroSelector::setSecSkillIcons()
{
	OBJECT_CONSTRUCTION;

	for(int i = 0; i < secSkillImage.size(); i++)
	{
		bool isLeft = (i % 2 == 0);
		int line = (i / 2);
		Point imgPos(261 + (isLeft ? 0 : 36), 7 + line * 54);
		auto skillInfo = owner.startInfo->secSkillLevel[id][i];
		if(skillInfo.second == MasteryLevel::NONE)
		{
			MetaString str;
			str.appendTextID("vcmi.lobby.battleOnlyModeSelectSkill");
			str.replaceNumber(i + 1);
			secSkillImage[i] = std::make_shared<CPicture>(drawBlackBox(Point(32, 32), str.toString(&GAME->translator()), id == 1 ? owner.boxColor : owner.disabledBoxColor), imgPos);
			selectedSecSkillInput[i]->disable();
		}
		else
		{
			secSkillImage[i] = std::make_shared<CPicture>(ENGINE->renderHandler().loadAnimation(AnimationPath::builtin("SECSK32"), EImageBlitMode::COLORKEY)->getImage(skillInfo.first.toSkill()->getIconIndex(skillInfo.second - 1)), imgPos);
			selectedSecSkillInput[i]->setText(std::to_string(skillInfo.second));
			selectedSecSkillInput[i]->enable();
		}

		secSkillImage[i]->addLClickCallback([this, i](){ selectSecSkill(i); });

		secSkillImage[i]->addRClickCallback([this, i]()
		{
			auto skillId = owner.startInfo->secSkillLevel[id][i].first;
			auto skillLevel = owner.startInfo->secSkillLevel[id][i].second;

			if(skillLevel == MasteryLevel::NONE)
				return;

			std::shared_ptr<CComponent> comp = std::make_shared<CComponent>(ComponentType::SEC_SKILL, skillId, skillLevel);
			CRClickPopup::createAndPush(skillId.toSkill()->getDescriptionTranslated(skillLevel), CInfoWindow::TCompsInfo(1, comp));
		});
	}
}

std::vector<ArtifactPosition> getArtPos()
{
	std::vector<ArtifactPosition> artPos = {
		ArtifactPosition::HEAD, ArtifactPosition::SHOULDERS, ArtifactPosition::NECK, ArtifactPosition::RIGHT_HAND, ArtifactPosition::LEFT_HAND, ArtifactPosition::TORSO, ArtifactPosition::FEET,
		ArtifactPosition::RIGHT_RING, ArtifactPosition::LEFT_RING, ArtifactPosition::MISC1, ArtifactPosition::MISC2, ArtifactPosition::MISC3, ArtifactPosition::MISC4, ArtifactPosition::MISC5
	};
	return artPos;
}

void BattleOnlyModeHeroSelector::selectArtifact(int slot, ArtifactID artifactId)
{
	auto artPos = getArtPos();

	auto allowedSet = LIBRARY->arth->getDefaultAllowed();
	std::vector<ArtifactID> artifacts(allowedSet.begin(), allowedSet.end());
	artifacts.erase(
		std::remove_if(
			artifacts.begin(),
			artifacts.end(),
			[this, slot, artPos](auto & artifact)
			{
				auto possibleSlots = artifact.toArtifact()->getPossibleSlots();
				std::vector<ArtifactPosition> allowedSlots;
				if(possibleSlots.find(ArtBearer::HERO) != possibleSlots.end() && !possibleSlots.at(ArtBearer::HERO).empty())
					allowedSlots = possibleSlots.at(ArtBearer::HERO);

				return (std::any_of(owner.startInfo->artifacts[id].begin(), owner.startInfo->artifacts[id].end(), [&artifact](auto & a) { return a.second == artifact; })
					&& owner.startInfo->artifacts[id][artPos[slot]] != artifact)
					|| !std::any_of(allowedSlots.begin(), allowedSlots.end(), [slot, artPos](auto & p) { return p == artPos[slot]; });
			}
		),
		artifacts.end()
	);
	std::sort(artifacts.begin(), artifacts.end(), [](auto a, auto b)
	{
		return a.toArtifact()->getNameTranslated() < b.toArtifact()->getNameTranslated();
	});

	int selectedIndex = artifactId == ArtifactID::NONE ? 0 : (1 + std::distance(artifacts.begin(), std::find_if(artifacts.begin(), artifacts.end(), [artifactId](auto artID)
	{
		return artID == artifactId;
	})));

	std::vector<std::string> texts;
	std::vector<std::shared_ptr<IImage>> images;
	texts.push_back(tr("core.genrltxt.507"));
	images.push_back(nullptr);
	for(const auto & a : artifacts)
	{
		texts.push_back(a.toArtifact()->getNameTranslated());

		auto image = ENGINE->renderHandler().loadImage(AnimationPath::builtin("Artifact"), a.toArtifact()->getIconIndex(), 0, EImageBlitMode::OPAQUE);
		image->scaleTo(Point(23, 23), EScalingAlgorithm::NEAREST);
		images.push_back(image);
	}
	auto window = std::make_shared<CObjectListWindow>(texts, nullptr, tr("vcmi.lobby.battleOnlyModeArtifactSelect"), tr("vcmi.lobby.battleOnlyModeArtifactSelect"), [this, artifacts, slot, artPos](int index)
	{
		if(index == 0)
		{
			owner.startInfo->artifacts[id][artPos[slot]] = ArtifactID::NONE;
			owner.onChange();
			return;
		}
		index--;

		auto artifact = artifacts.at(index);
		owner.startInfo->artifacts[id][artPos[slot]] = artifact;
		owner.onChange();
	}, selectedIndex, images, true, true);
	window->onPopup = [artifacts](int index)
	{
		if(index == 0)
			return;
		index--;

		auto artifactId = artifacts.at(index);
		std::shared_ptr<CComponent> comp = std::make_shared<CComponent>(ComponentType::ARTIFACT, artifactId);
		CRClickPopup::createAndPush(artifactId.toArtifact()->getDescriptionTranslated(), CInfoWindow::TCompsInfo(1, comp));
	};
	ENGINE->windows().pushWindow(window);
}

void BattleOnlyModeHeroSelector::setArtifactIcons()
{
	OBJECT_CONSTRUCTION;

	auto artPos = getArtPos();

	for(int i = 0; i < artifactImage.size(); i++)
	{
		int xPos = i % 7;
		int yPos = i / 7;
		Point imgPos(6 + xPos * 36, 137 + yPos * 36);
		auto artifactId = owner.startInfo->artifacts[id][artPos[i]];
		if(artifactId == ArtifactID::NONE)
		{
			MetaString str;
			str.appendTextID("vcmi.lobby.battleOnlyModeSelectArtifact");
			str.replaceTextID("vcmi.lobby.battleOnlyModeSelectArtifact", artPos[i]);
			artifactImage[i] = std::make_shared<CPicture>(drawBlackBox(Point(32, 32), str.toString(&GAME->translator()), id == 1 ? owner.boxColor : owner.disabledBoxColor), imgPos);
		}
		else
		{
			auto image = ENGINE->renderHandler().loadImage(AnimationPath::builtin("Artifact"), artifactId.toArtifact()->getIconIndex(), 0, EImageBlitMode::OPAQUE);
			image->scaleTo(Point(32, 32), EScalingAlgorithm::NEAREST);
			artifactImage[i] = std::make_shared<CPicture>(image, imgPos);
		}

		artifactImage[i]->addLClickCallback([this, i, artifactId](){ selectArtifact(i, artifactId); });

		artifactImage[i]->addRClickCallback([this, i, artPos]()
		{
			auto artId = owner.startInfo->artifacts[id][artPos[i]];
			if(artId == ArtifactID::NONE)
				return;

			std::shared_ptr<CComponent> comp = std::make_shared<CComponent>(ComponentType::ARTIFACT, artId);
			CRClickPopup::createAndPush(artId.toArtifact()->getDescriptionTranslated(), CInfoWindow::TCompsInfo(1, comp));
		});
	}
}

void BattleOnlyModeTab::startBattle()
{
	ensureControllerDefaults();
	// Persist the user's setup (keeping battleSeed == 0 as "random on next Start")
	JsonNode node;
	JsonSerializer handler(nullptr, node);
	startInfo->serializeJson(handler);
	Settings storage = persistentStorage.write["battleModeSettings"];
	storage->Struct() = node.Struct();

	// Generate a concrete battle seed on a per-run copy so Repeat reproduces this battle
	// without overwriting the user's 0 ("random") setting.
	auto runSetup = std::make_shared<BattleOnlyModeStartInfo>(*startInfo);
	if(runSetup->battleSeed == 0)
		runSetup->battleSeed = nextSetupSeed();
	GAME->server().setBattleOnlyModeStartInfo(runSetup);
	GAME->server().selectScenario(ScenarioSelection{ScenarioSelection::EType::BATTLE_ONLY, ""});
	ExtraOptionsInfo extraOptions;
	extraOptions.unlimitedReplay = true;
	GAME->server().setExtraOptionsInfo(extraOptions);
	GAME->server().sendStartGame(false, false);
}
