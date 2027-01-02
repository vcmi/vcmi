/*
 * PathfinderCache.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "PathfinderOptions.h"
#include "../int3.h"

class IGameInfoCallback;
class CGHeroInstance;
class PathfinderConfig;
struct CPathsInfo;

/// Path buffers no longer in use, reused for the next requested hero instead of allocating new ones.
/// Can be shared between caches that are used one after another, which then need only one set of buffers.
class DLL_LINKAGE PathsInfoPool : boost::noncopyable
{
	std::mutex mutex;
	std::vector<std::shared_ptr<CPathsInfo>> buffers;

public:
	std::shared_ptr<CPathsInfo> acquire(const int3 & mapSize, const CGHeroInstance * hero);
	void release(std::shared_ptr<CPathsInfo> paths);
};

class DLL_LINKAGE PathfinderCache
{
	const IGameInfoCallback * cb;
	std::mutex pathCacheMutex;
	/// Least recently used first
	std::vector<std::pair<const CGHeroInstance *, std::shared_ptr<CPathsInfo>>> pathCache;
	std::shared_ptr<PathsInfoPool> pool;
	PathfinderOptions options;
	size_t maxCachedHeroes;
	std::vector<std::shared_ptr<IPathfindingRule>> extraRules; ///< checked before the standard rules

	/// Returns paths to the pool unless they are referenced outside the cache
	void release(std::shared_ptr<CPathsInfo> paths);

	std::shared_ptr<PathfinderConfig> createConfig(const CGHeroInstance *h, CPathsInfo &out);
	std::shared_ptr<CPathsInfo> buildPaths(const CGHeroInstance *h);
public:
	static constexpr size_t UNLIMITED = std::numeric_limits<size_t>::max();

	/// Keeps paths of at most maxCachedHeroes heroes, dropping the least recently used ones
	PathfinderCache(const IGameInfoCallback * cb, const PathfinderOptions & options, std::shared_ptr<PathsInfoPool> pool = std::make_shared<PathsInfoPool>(), size_t maxCachedHeroes = UNLIMITED, const std::vector<std::shared_ptr<IPathfindingRule>> & extraRules = {});

	/// Invalidates and erases all existing paths from the cache, returning buffers not referenced outside the cache to the pool
	void invalidatePaths();

	/// Returns compute path information for requested hero
	std::shared_ptr<const CPathsInfo> getPathsInfo(const CGHeroInstance * h);
};
