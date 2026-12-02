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
class int3;

namespace AICore
{
class ServerStatus;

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

	/// endTurn is set when the action ends the turn
	JsonNode execute(const JsonNode & action, bool & endTurn);
	JsonNode moveHero(const CGHeroInstance * hero, const int3 & destination);
};
}
