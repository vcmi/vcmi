/*
* AIPathfinderConfig.h, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/

#pragma once

#include "AINodeStorage.h"
#include "../../../lib/pathfinder/PathfinderOptions.h"

namespace NK2AI
{

class Nullkiller;

namespace AIPathfinding
{
	class AIPathfinderConfig : public PathfinderConfig
	{
	private:
		HeroMap<std::unique_ptr<CPathfinderHelper>> pathfindingHelpers;
		std::shared_ptr<AINodeStorage> aiNodeStorage;

	public:
		AIPathfinderConfig(Nullkiller * aiNk, std::shared_ptr<AINodeStorage> nodeStorage, bool allowBypassObjects, bool useDimensionDoor);
		~AIPathfinderConfig();

		CPathfinderHelper * getOrCreatePathfinderHelper(const PathNodeInfo & source, const IGameInfoCallback & gameInfo) override;
		bool isLayerAvailable(const PathNodeInfo & source, EPathfindingLayer layer, CPathfinderHelper * pathfinderHelper) const override;
		int getMaxMovePoints(const PathNodeInfo & source, EPathfindingLayer layer, CPathfinderHelper * pathfinderHelper) const override;
		bool isAirshipMovement(const PathNodeInfo & source, CPathfinderHelper * pathfinderHelper) const override;
	};
}

}
