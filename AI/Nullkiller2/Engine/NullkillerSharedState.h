/*
* NullkillerSharedState.h, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/
#pragma once

#include "../Analyzers/DangerHitMapAnalyzer.h"

class PathsInfoPool;

namespace NK2AI
{

class AIPathNodePool;

/// Working memory that only the AI player making its turn needs. Only one AI player acts at a time,
/// so all players of the process share one copy instead of each keeping its own. Data left by one
/// player is either detected as stale through generations and owners, or recomputed at turn start.
class NullkillerSharedState : boost::noncopyable
{
	std::mutex mutex;
	std::shared_ptr<AIPathNodePool> nodePool;

public:
	const std::shared_ptr<PathsInfoPool> pathsInfoPool;
	HitMap hitMap;

	NullkillerSharedState();
	~NullkillerSharedState();

	/// Returns the state shared by all AI players that currently exist, creating it if there are none
	static std::shared_ptr<NullkillerSharedState> get();

	/// Returns the node pool, replacing it if it was made for another map or capacity
	std::shared_ptr<AIPathNodePool> getNodePool(const int3 & mapSize, size_t capacity);
};

}
