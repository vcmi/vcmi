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

class CGHeroInstance;
class CGTownInstance;
class BuildingID;
class int3;

namespace AICore
{
class ServerStatus;

/// One parameter of an adventure-map action. `kind` says what the value refers to, so front ends
/// can offer the right values: "hero", "town", "object" (map object ids), "building", "creature"
/// (ids), "count" and "index" (plain integers), "tile" ([x, y, z]).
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
/// build_boat {object}, recruit_hero {town, hero_index?}.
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

	/// endTurn is set when the action ends the turn
	JsonNode execute(const JsonNode & action, bool & endTurn);
	JsonNode moveHero(const CGHeroInstance * hero, const int3 & destination);
};
}
