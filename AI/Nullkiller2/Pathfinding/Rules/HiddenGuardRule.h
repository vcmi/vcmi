/*
* HiddenGuardRule.h, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/

#pragma once

#include "../../../../lib/pathfinder/PathfindingRules.h"

namespace NK2AI
{

class AINodeStorage;
class Nullkiller;

namespace AIPathfinding
{
	/// Blocks tiles with a known guarded map event for own heroes that can not win the battle
	class HiddenGuardRule : public IPathfindingRule
	{
		const Nullkiller * aiNk;
		std::shared_ptr<const AINodeStorage> nodeStorage;

	public:
		/// Without nodeStorage, danger is compared with the current army of the hero
		explicit HiddenGuardRule(const Nullkiller * aiNk, std::shared_ptr<const AINodeStorage> nodeStorage = nullptr);

		void process(
			const PathNodeInfo & source,
			CDestinationNodeInfo & destination,
			const PathfinderConfig * pathfinderConfig,
			CPathfinderHelper * pathfinderHelper) const override;
	};
}

}
