/*
 * PlayerView.h, part of VCMI engine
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

namespace AICore
{
/// The adventure-map state one player can see (fog of war applies), as the protocol v2
/// "state" message: day, resources, heroes (with exploration frontier), towns (with what can be
/// built and recruited) and every visible visitable object with each hero's reach.
/// Call with a shared lock on the game state held.
class PlayerView
{
	CCallback & cc;
	PathfinderCache & paths;

public:
	PlayerView(CCallback & cc, PathfinderCache & paths);

	/// lastResult: outcome of the previous action, added as "last_result" when not null
	JsonNode describeState(const JsonNode & lastResult) const;
	JsonNode describeHero(const CGHeroInstance * hero) const;
	JsonNode describeTown(const CGTownInstance * town) const;
};
}
