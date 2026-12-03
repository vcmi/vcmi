/*
 * ActionExecutor.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../../lib/json/JsonNode.h"

class CCallback;
class PathfinderCache;

class CArmedInstance;
class CGHeroInstance;
class CGTownInstance;
class BuildingID;
class int3;

namespace AICore
{
class ServerStatus;

/// One parameter of an adventure-map action. `kind` says what the value refers to, so front ends
/// can offer the right values: "hero", "town", "object" (map object ids), "building", "creature"
/// (ids), "count" and "index" (plain integers), "tile" ([x, y, z]), "direction" ("give", "take" or "none").
struct ActionParameter
{
	std::string name;
	std::string kind;
	bool required = true;
	std::string description;
};

/// An action ActionExecutor runs; tools for chat models are generated from these
struct ActionDefinition
{
	std::string type;
	std::string description;
	std::vector<ActionParameter> parameters;
};

/// Runs protocol v2 adventure-map actions for one player and reports the outcome as
/// {"ok": true, ...} or {"ok": false, "error": "..."}. Actions are validated first with the rules
/// the server applies, so an invalid action is reported here instead of being rejected by the server.
///
/// Actions: end_turn, move {hero, to: [x,y,z]} (walks the whole path today, through teleports and
/// boats), build {town, building}, recruit {town, creature, amount}, transfer_army {town, hero},
/// build_boat {object}, recruit_hero {town, hero_index?}, exchange {hero, other, army?, artifacts?}
/// (army and artifacts: give, take or none), swap_garrison {town}, leave_army {town, hero}.
///
/// Call from an AI worker thread with a shared lock on the game state held.
class ActionExecutor
{
	CCallback & cc;
	PathfinderCache & paths;
	ServerStatus & status;

public:
	ActionExecutor(CCallback & cc, PathfinderCache & paths, ServerStatus & status);

	/// Every action execute() accepts, with its parameters
	static const std::vector<ActionDefinition> & definitions();
	static const ActionDefinition * definition(const std::string & type);
	/// Empty if the action's type is known and every parameter it has (and every required one) has
	/// the right JSON type; otherwise why not. execute() checks this before anything else.
	static std::string checkShape(const JsonNode & action);

	/// Whether the server would build it now: canBuildStructure allows it and it is built the normal
	/// way (not an automatic or special building, and a grail building only with the grail in town)
	static bool canBuildNow(const CCallback & cc, const CGTownInstance * town, const BuildingID & building);
	/// Why the server would refuse to hire a hero in our town now (the checks of HeroPoolProcessor::hireHero),
	/// or an empty string if it would hire one
	static std::string hireHeroProblem(const CCallback & cc, const CGTownInstance * town);
	/// Why the server would refuse swap_garrison in our town now (the checks of CGameHandler::garrisonSwap),
	/// or an empty string if it would swap
	static std::string swapGarrisonProblem(const CCallback & cc, const CGTownInstance * town);
	/// Whether the hero stands in a town's garrison, where it can't walk until swap_garrison takes it out
	static bool inGarrison(const CGHeroInstance * hero);

	/// Which troops moveStacks leaves behind
	enum class KeepBack
	{
		NOTHING,
		STRONGEST, ///< the strongest stack
		ONE_CREATURE ///< one creature, if everything would go (heroes can't be left without troops)
	};
	/// Moves stacks from one army into another the server lets us arrange (same town, or an open
	/// exchange window): same creatures merge, others go to free slots. Returns the stacks moved.
	static int moveStacks(CCallback & cc, const CArmedInstance * from, const CArmedInstance * to, KeepBack keep);
	/// The transfers of an exchange: army and artifacts are "give" (hero to other), "take" or "none"
	static int transferBetween(CCallback & cc, const CGHeroInstance * hero, const CGHeroInstance * other, const std::string & army, const std::string & artifacts);

	/// endTurn is set when the action ends the turn
	JsonNode execute(const JsonNode & action, bool & endTurn);
	JsonNode moveHero(const CGHeroInstance * hero, const int3 & destination);
};
}
