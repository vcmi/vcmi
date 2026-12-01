/*
 * OptionEnumerator.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../../lib/battle/BattleAction.h"
#include "../../lib/json/JsonNode.h"

class CCallback;

class CPlayerBattleCallback;
class CStack;

namespace AICore
{
/// Adventure-map options: a compact list of actions the server would accept right now.
/// Each option is itself a valid ActionExecutor action plus "id" (stable within the state),
/// "desc" (one line for prompts) and hints (target, target_type, turns, cost), e.g.
///   {"id":"move:h12:o345","type":"move","hero":12,"to":[3,4,0],"target":345,"target_type":"mine","turns":0,"cost":1.2,"desc":"..."}
/// Built from a PlayerView state (so both agree) plus checks the state does not carry.
/// Call with a shared lock on the game state held.
JsonNode enumerateAdventureOptions(CCallback & cc, const JsonNode & state);

/// What the active unit can do in a battle, as the protocol v2 "battle" message, plus the sets
/// that a reply is validated against before anything is sent to the server.
struct BattleTurnOptions
{
	JsonNode message;

	BattleSide mySide = BattleSide::NONE;
	std::set<int> moves;
	std::set<std::pair<uint32_t, int>> melee;
	std::set<uint32_t> ranged;
	bool canWait = false;
	bool canRetreat = false;
	std::map<int, std::set<int>> spellTargets; ///< spell id -> hexes it can target

	/// How a reply is carried out
	enum class Kind
	{
		UNIT_ACTION, ///< battleMakeUnitAction(action)
		HERO_SPELL, ///< battleMakeSpellAction(action); the same unit is asked again afterwards
		AUTO, ///< let the battle AI play this unit turn
		INVALID ///< not a listed option: error says why, the battle AI plays this unit turn
	};

	struct Decision
	{
		Kind kind = Kind::INVALID;
		BattleAction action;
		std::string error;
	};

	/// Checks a reply such as {"type": "melee", "target": 5, "from": 40} against the options.
	/// battleNow: the battle as it is now (units may have changed while the reply was computed)
	Decision decide(const JsonNode & reply, const CPlayerBattleCallback & battleNow, const CStack * stack) const;
};

BattleTurnOptions enumerateBattleTurn(const BattleID & battleID, const CPlayerBattleCallback & battle, const CStack * stack);
}
