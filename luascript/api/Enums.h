/*
 * Enums.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#pragma once

#include <vcmi/scripting/ApiTags.h>
#include <vcmi/spells/Magic.h>

#include "SignatureOf.h"

#include "../../lib/constants/Enumerations.h"
#include "../../lib/bonuses/BonusEnum.h"
#include "../../lib/battle/BattleHex.h"
#include "../../lib/battle/BattleSide.h"
#include "../../lib/battle/CObstacleInstance.h"
#include "../../lib/constants/EntityIdentifiers.h"
#include "../../lib/mapping/MapDifficulty.h"
#include "../../lib/networkPacks/Component.h"

namespace scripting::api
{

/// One named integer-valued constant in an EnumGroup, with the description shown by LuaLS
/// on hover. The C++ value is what scripts get when they read `ENUM.<Group>.<key>`.
template<typename E>
struct EnumItem
{
	std::string key;
	E           value;
	std::string description;
};

/// Carrier for one enum group exported through `Enums::serializeScript`. Replaces the
/// plain `std::map<std::string, E>` so per-key descriptions can be attached.
template<typename E>
struct EnumGroup
{
	std::vector<EnumItem<E>> items;
};

class Enums : public scripting::ApiSerializable<Enums>
{
	EnumGroup<EHealLevel> exportHealLevel() const;
	EnumGroup<EHealPower> exportHealPower() const;
	EnumGroup<ESpellCastProblem> exportSpellCastProblem() const;
	EnumGroup<spells::AimType> exportAimType() const;
	EnumGroup<BonusDuration::BonusDuration> exportBonusDuration() const;
	EnumGroup<BonusSource> exportBonusSource() const;
	EnumGroup<BonusValueType> exportBonusValueType() const;
	EnumGroup<BonusLimitEffect> exportBonusLimitEffect() const;
	EnumGroup<CObstacleInstance::EObstacleType> exportObstacleType() const;
	EnumGroup<EWallPart> exportWallPart() const;
	EnumGroup<BattleSide> exportBattleSide() const;
	EnumGroup<EMapDifficulty> exportDifficulty() const;
	EnumGroup<PrimarySkill> exportPrimarySkill() const;
	EnumGroup<PlayerColor> exportPlayerColor() const;
	EnumGroup<EPlayerStatus> exportPlayerStatus() const;
	EnumGroup<ComponentType> exportComponentType() const;
	EnumGroup<spells::Mode> exportSpellMode() const;
	EnumGroup<BattleEventType> exportBattleEvent() const;
	EnumGroup<BattleHex::EDir> exportHexDirection() const;

public:
	static constexpr std::string_view luaName = "Enums";
	static constexpr std::string_view luaDescription =
		"The global `ENUM` table — string->integer constants scripts use to avoid magic "
		"numbers. Each field below is a named group; the runtime value is a Lua table whose "
		"keys are the constant names.";

	template<typename Serializer>
	void serializeScript(Serializer & s)
	{
		s("HealLevel",        exportHealLevel(),        "Outcome categories for the heal action: plain heal / resurrect / overheal.");
		s("HealPower",        exportHealPower(),        "Persistence of healing effects: one-battle vs permanent.");
		s("SpellCastProblem", exportSpellCastProblem(), "Error codes returned from spell-cast validation.");
		s("AimType",          exportAimType(),          "Targeting modes a spell can require: none, creature, obstacle, location.");
		s("BonusDuration",    exportBonusDuration(),    "Lifetime selectors used by Bonus / BonusDescriptor `duration`.");
		s("BonusSource",      exportBonusSource(),      "Origin classes used by Bonus / BonusDescriptor `sourceType`.");
		s("BonusValueType",   exportBonusValueType(),   "Combination rules used by Bonus / BonusDescriptor `valueType`.");
		s("BonusLimitEffect", exportBonusLimitEffect(), "Kinds of attack a bonus is limited to, used by Bonus `effectRange`.");
		s("ObstacleType",     exportObstacleType(),     "Obstacle categories used by SpellObstacleDescriptor `obstacleType`.");
		s("WallPart",         exportWallPart(),         "Town-wall sections referenced by siege APIs and `catapultAttack`.");
		s("BattleSide",       exportBattleSide(),       "Battlefield side identifiers: none / attacker / defender.");
		s("Difficulty",       exportDifficulty(),       "Game difficulty levels, named after chess pieces (pawn = easiest, king = hardest).");
		s("PrimarySkill",     exportPrimarySkill(),     "The four primary hero skills.");
		s("PlayerColor",      exportPlayerColor(),      "Player colours, plus the neutral owner used by unowned objects.");
		s("PlayerStatus",     exportPlayerStatus(),     "Whether a player is still playing, has won, or has lost.");
		s("ComponentType",    exportComponentType(),    "Kinds of icons shown in message windows, used by Component `type`.");
		s("SpellMode",        exportSpellMode(),        "Ways a spell is cast, used by BattleActionEnvironment `castSpell`.");
		s("BattleEvent",      exportBattleEvent(),      "Battle events, used by BattleActionEnvironment `fireBattleEvent`.");
		s("HexDirection",     exportHexDirection(),     "Side from which a unit approaches a hex, used by ActionApproach `direction`.");
	}
};

}
