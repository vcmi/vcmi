#pragma once

#include "AIGateway.h"
#include "Engine/Nullkiller.h"

namespace NK2AI
{

template<typename TElement, typename TQuery, typename TFunc>
void pforeachTile(const int3 & mapSize, TQuery query, TFunc fn)
{
	for(int z = 0; z < mapSize.z; ++z)
	{
		tbb::parallel_for(
			tbb::blocked_range<size_t>(0, mapSize.x, 64),
			[&](const tbb::blocked_range<size_t> & r)
			{
				int3 pos(0, 0, z);
				std::vector<TElement> elements;

				for(pos.x = r.begin(); pos.x != r.end(); ++pos.x)
				{
					for(pos.y = 0; pos.y < mapSize.y; ++pos.y)
					{
						query(elements, pos);
						fn(pos, elements);
					}
				}
			}
		);
	}
}

template<typename TFunc>
void pforeachTilePaths(const int3 & mapSize, const Nullkiller * aiNk, TFunc fn)
{
	pforeachTile<AIPath>(mapSize, [aiNk](std::vector<AIPath> & paths, const int3 & pos){ aiNk->pathfinder->calculatePathInfo(paths, pos); }, fn);
}

/// Like pforeachTilePaths, for callers that only need reach of unblocked paths
template<typename TFunc>
void pforeachTileReach(const int3 & mapSize, const Nullkiller * aiNk, TFunc fn)
{
	pforeachTile<AITileReach>(mapSize, [aiNk](std::vector<AITileReach> & reach, const int3 & pos){ aiNk->pathfinder->calculateTileReach(reach, pos); }, fn);
}

}
