/*
 * PathfinderCache.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "PathfinderCache.h"

#include "CGPathNode.h"
#include "PathfinderOptions.h"

#include "../callback/IGameInfoCallback.h"
#include "../mapObjects/CGHeroInstance.h"

std::shared_ptr<PathfinderConfig> PathfinderCache::createConfig(const CGHeroInstance * h, CPathsInfo & out)
{
	auto config = std::make_shared<SingleHeroPathfinderConfig>(out, *cb, h);
	config->options = options;

	return config;
}

std::shared_ptr<CPathsInfo> PathsInfoPool::acquire(const int3 & mapSize, const CGHeroInstance * hero)
{
	{
		std::lock_guard lock(mutex);

		while(!buffers.empty())
		{
			auto result = std::move(buffers.back());
			buffers.pop_back();

			// a buffer left over from a game on another map
			if(result->sizes != mapSize)
				continue;

			result->prepareForReuse(hero);
			return result;
		}
	}

	return std::make_shared<CPathsInfo>(mapSize, hero);
}

void PathsInfoPool::release(std::shared_ptr<CPathsInfo> paths)
{
	std::lock_guard lock(mutex);
	buffers.push_back(std::move(paths));
}

std::shared_ptr<CPathsInfo> PathfinderCache::buildPaths(const CGHeroInstance * h)
{
	auto result = pool->acquire(cb->getMapSize(), h);
	auto config = createConfig(h, *result);

	cb->calculatePaths(config);
	return result;
}

PathfinderCache::PathfinderCache(const IGameInfoCallback * cb, const PathfinderOptions & options, std::shared_ptr<PathsInfoPool> pool)
	: cb(cb)
	, pool(std::move(pool))
	, options(options)
{
}

void PathfinderCache::invalidatePaths()
{
	std::lock_guard lock(pathCacheMutex);

	auto entries = std::move(pathCache);
	pathCache.clear();

	// a buffer that someone still reads from stays with its reader
	for(auto & entry : entries)
		if(entry.second.use_count() == 1)
			pool->release(std::move(entry.second));
}

std::shared_ptr<const CPathsInfo> PathfinderCache::getPathsInfo(const CGHeroInstance * h)
{
	std::lock_guard lock(pathCacheMutex);

	auto iter = pathCache.find(h);
	if(iter == std::end(pathCache) || iter->second->heroBonusTreeVersion != h->getTreeVersion())
	{
		if(iter != std::end(pathCache) && iter->second.use_count() == 1)
		{
			auto stale = std::move(iter->second);
			pathCache.erase(iter);
			pool->release(std::move(stale));
		}

		auto result = buildPaths(h);
		pathCache[h] = result;

		return result;
	}
	else
		return iter->second;
}
