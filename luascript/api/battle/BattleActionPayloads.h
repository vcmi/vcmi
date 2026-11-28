/*
 * BattleActionPayloads.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include <vcmi/scripting/ApiTags.h>
#include <vcmi/spells/Spell.h>

#include "../LuaMetaString.h"
#include "../../../lib/battle/BattleHex.h"
#include "../../../lib/battle/BattleHexArray.h"
#include "../../../lib/battle/BattleSide.h"
#include "../../../lib/battle/Destination.h"
#include "../../../lib/battle/IBattleInfoCallback.h"
#include "../../../lib/battle/Unit.h"
#include "../../../lib/bonuses/BonusList.h"

class BattleAction;
class CBattleInfoCallback;
struct ActionApproach;
struct ActionContext;
struct ActionOption;
struct ActionPreview;

namespace scripting::api
{

/// Option of a battle action type, as the script of the type receives it
struct ActionOptionPayload final : ApiSerializable<ActionOptionPayload>
{
	static constexpr std::string_view luaName = "ActionOption";
	static constexpr std::string_view luaDescription =
		"One way for a unit to use a battle action, offered to the player on the unit's turn. "
		"Passed to the functions of a battle action script.";

	const spells::Spell * spell = nullptr;
	BonusList bonuses;

	ActionOptionPayload(const ActionOption & option, const BonusList & bonuses);
	ActionOptionPayload() = default;

	template<typename Serializer>
	void serializeScript(Serializer & s)
	{
		s("spell", spell, "Spell cast by the option, or nil.");
		s("bonuses", bonuses, "Trigger bonuses of the unit that grant the option, all with the same subtype. Empty for an action without a trigger.");
	}
};

/// One way for the acting unit to reach the hovered hex
struct ActionApproachPayload final : ApiSerializable<ActionApproachPayload>
{
	static constexpr std::string_view luaName = "ActionApproach";
	static constexpr std::string_view luaDescription =
		"One way for the acting unit to reach the hovered hex: the side the hex is approached from, and the hex the unit acts from. "
		"Returned by the `getApproaches` function of a battle action script.";

	BattleHex::EDir direction = BattleHex::NONE;
	BattleHex from;

	explicit ActionApproachPayload(const ActionApproach & approach);
	ActionApproachPayload() = default;

	ActionApproach toApproach() const;

	template<typename Serializer>
	void serializeScript(Serializer & s)
	{
		s("direction", direction, "Side of the hovered hex the unit comes from, from `ENUM.HexDirection`.");
		s("from", from, "Hex the unit acts from.");
	}
};

/// Acting unit and hovered hex of a query about an option
struct ActionContextPayload final : ApiSerializable<ActionContextPayload>
{
	static constexpr std::string_view luaName = "ActionContext";
	static constexpr std::string_view luaDescription =
		"Acting unit and hovered hex of a query about an option of a battle action.";

	const battle::Unit * actor = nullptr;
	BattleHex hoveredHex;
	std::optional<ActionApproachPayload> approach;
	std::vector<battle::Destination> partialTarget;
	BattleSide side = BattleSide::NONE;
	bool legal = false;

	ActionContextPayload(const ActionContext & context, bool legal);
	ActionContextPayload() = default;

	template<typename Serializer>
	void serializeScript(Serializer & s)
	{
		s("actor", actor, "Unit that would make the action.");
		s("hoveredHex", hoveredHex, "Hex under the cursor.");
		s("approach", approach, "Approach to the hovered hex that the cursor position selects among those of `getApproaches`, or nil.");
		s("partialTarget", partialTarget, "Destinations chosen with earlier clicks.");
		s("side", side, "Side that would make the action.");
		s("legal", legal, "True if clicking the hovered hex makes an action that passes `validate`. Set only for `preview`.");
	}
};

/// Battle action of a scripted type, with its target resolved against the battle
struct BattleActionPayload final : ApiSerializable<BattleActionPayload>
{
	static constexpr std::string_view luaName = "BattleAction";
	static constexpr std::string_view luaDescription =
		"Battle action made by a unit, as the script of its type receives it in `validate` and `apply`.";

	BattleSide side = BattleSide::NONE;
	const battle::Unit * actor = nullptr;
	const spells::Spell * spell = nullptr;
	std::vector<battle::Destination> target;
	BonusList bonuses;

	BattleActionPayload(const CBattleInfoCallback & battle, const BattleAction & action, const BonusList & bonuses);
	BattleActionPayload() = default;

	template<typename Serializer>
	void serializeScript(Serializer & s)
	{
		s("side", side, "Side making the action.");
		s("actor", actor, "Unit making the action.");
		s("spell", spell, "Spell of the action, or nil.");
		s("target", target, "Destinations of the action.");
		s("bonuses", bonuses, "Trigger bonuses of the unit that grant the action, all with the same subtype. Empty for an action without a trigger.");
	}
};

/// Range of an estimated amount
struct DamageRangePayload final : ApiSerializable<DamageRangePayload>
{
	static constexpr std::string_view luaName = "DamageRange";
	static constexpr std::string_view luaDescription = "Range of an estimated amount, such as damage or kills.";

	int64_t min = 0;
	int64_t max = 0;

	template<typename Serializer>
	void serializeScript(Serializer & s)
	{
		s("min", min, "Lowest amount.");
		s("max", max, "Highest amount.");
	}
};

/// Estimated outcome of an attack on one unit
struct DamageEstimationPayload final : ApiSerializable<DamageEstimationPayload>
{
	static constexpr std::string_view luaName = "DamageEstimation";
	static constexpr std::string_view luaDescription = "Estimated damage of an attack on one unit, and the creatures it kills.";

	DamageRangePayload damage;
	DamageRangePayload kills;

	explicit DamageEstimationPayload(const DamageEstimation & estimation);
	DamageEstimationPayload() = default;

	template<typename Serializer>
	void serializeScript(Serializer & s)
	{
		s("damage", damage, "Damage dealt.");
		s("kills", kills, "Creatures killed.");
	}
};

/// Estimated outcome of an attack and of the retaliation to it
struct AttackEstimationPayload final : ApiSerializable<AttackEstimationPayload>
{
	static constexpr std::string_view luaName = "AttackEstimation";
	static constexpr std::string_view luaDescription = "Estimated outcome of an attack, and of the retaliation to it.";

	DamageEstimationPayload attack;
	DamageEstimationPayload retaliation;

	template<typename Serializer>
	void serializeScript(Serializer & s)
	{
		s("attack", attack, "Outcome of the attack for the defender.");
		s("retaliation", retaliation, "Outcome of the retaliation for the attacker. Zero if the retaliation is not estimated.");
	}
};

/// Hexes and units of a spell aimed at a hex
struct SpellAreaPayload final : ApiSerializable<SpellAreaPayload>
{
	static constexpr std::string_view luaName = "SpellArea";
	static constexpr std::string_view luaDescription = "Hexes that a spell aimed at a hex covers, and the units it affects.";

	BattleHexArray hexes;
	std::vector<const battle::Unit *> units;

	template<typename Serializer>
	void serializeScript(Serializer & s)
	{
		s("hexes", hexes, "Hexes of the area, without the edge columns that the battlefield does not show.");
		s("units", units, "Units that the spell affects, besides the one on the aimed hex.");
	}
};

/// What the client shows for an option on the hovered hex, as a battle action script returns it
struct ActionPreviewDescriptor final : ApiSerializable<ActionPreviewDescriptor>
{
	static constexpr std::string_view luaName = "ActionPreview";
	static constexpr std::string_view luaDescription =
		"Cursor and status bar text that the client shows for an option of a battle action on the hovered hex. "
		"Returned by the `preview` function of a battle action script.";

	std::string cursor;
	LuaMetaString text;
	BattleHexArray shadedHexes;
	std::vector<const battle::Unit *> affectedUnits;

	ActionPreview toPreview() const;

	template<typename Serializer>
	void serializeScript(Serializer & s)
	{
		s("cursor", cursor, "Identifier of the cursor from `config/cursors.json`.");
		s("text", text, "Status bar text.");
		s("shadedHexes", shadedHexes, "Hexes highlighted on the battlefield, such as where the unit ends up.");
		s("affectedUnits", affectedUnits, "Units affected besides the one on the hovered hex, which the client highlights.");
	}
};

}
