/*
* HiddenGuardRule.cpp, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/
#include "StdInc.h"
#include "HiddenGuardRule.h"

#include "../AINodeStorage.h"
#include "../../AIUtility.h"
#include "../../Engine/Nullkiller.h"
#include "../../../../lib/pathfinder/CPathfinder.h"

namespace NK2AI
{
namespace AIPathfinding
{
	HiddenGuardRule::HiddenGuardRule(const Nullkiller * aiNk, std::shared_ptr<const AINodeStorage> nodeStorage)
		: aiNk(aiNk)
		, nodeStorage(std::move(nodeStorage))
	{
	}

	void HiddenGuardRule::process(
		const PathNodeInfo & source,
		CDestinationNodeInfo & destination,
		const PathfinderConfig * pathfinderConfig,
		CPathfinderHelper * pathfinderHelper) const
	{
		const auto danger = aiNk->memory->getHiddenGuardStrength(destination.coord);

		// flying over the event does not trigger it
		if(danger == 0 || destination.node->layer == EPathfindingLayer::AIR)
			return;

		// enemy heroes are not restricted, otherwise their threat is underestimated
		const auto * hero = pathfinderHelper->hero;
		if(hero->getOwner() != aiNk->playerID)
			return;

		const CCreatureSet * army = nodeStorage ? nodeStorage->getAINode(source.node)->actor->creatureSet : hero;

		if(!isSafeToVisit(hero, army, danger, aiNk->settings->getSafeAttackRatio()))
			destination.blocked = true;
	}
}

}
