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
/// Can be shared between caches, so that only the buffers in use by any of them take memory.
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
	std::map<const CGHeroInstance *, std::shared_ptr<CPathsInfo>> pathCache;
	std::shared_ptr<PathsInfoPool> pool;
	PathfinderOptions options;

	std::shared_ptr<PathfinderConfig> createConfig(const CGHeroInstance *h, CPathsInfo &out);
	std::shared_ptr<CPathsInfo> buildPaths(const CGHeroInstance *h);
public:
	PathfinderCache(const IGameInfoCallback * cb, const PathfinderOptions & options, std::shared_ptr<PathsInfoPool> pool);

	/// Invalidates and erases all existing paths from the cache, returning buffers not referenced outside the cache to the pool
	void invalidatePaths();

	/// Returns compute path information for requested hero
	std::shared_ptr<const CPathsInfo> getPathsInfo(const CGHeroInstance * h);
};
