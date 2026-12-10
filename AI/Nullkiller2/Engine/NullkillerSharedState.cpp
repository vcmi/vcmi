/*
* NullkillerSharedState.cpp, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/
#include "StdInc.h"
#include "NullkillerSharedState.h"

#include "../Pathfinding/AINodeStorage.h"
#include "../../../lib/pathfinder/PathfinderCache.h"

namespace NK2AI
{

NullkillerSharedState::NullkillerSharedState()
	: pathsInfoPool(std::make_shared<PathsInfoPool>())
{
}

NullkillerSharedState::~NullkillerSharedState() = default;

std::shared_ptr<NullkillerSharedState> NullkillerSharedState::get()
{
	static std::mutex instanceMutex;
	static std::weak_ptr<NullkillerSharedState> instance;

	std::lock_guard lock(instanceMutex);
	auto result = instance.lock();
	if(!result)
	{
		result = std::make_shared<NullkillerSharedState>();
		instance = result;
	}
	return result;
}

std::shared_ptr<AIPathNodePool> NullkillerSharedState::getNodePool(const int3 & mapSize, size_t capacity)
{
	std::lock_guard lock(mutex);

	if(!nodePool || !nodePool->fits(mapSize, capacity))
		nodePool = std::make_shared<AIPathNodePool>(mapSize, capacity);

	return nodePool;
}

}
