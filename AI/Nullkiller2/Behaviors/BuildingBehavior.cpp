/*
* BuyArmyBehavior.cpp, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/
#include "StdInc.h"
#include "BuildingBehavior.h"
#include "../AIGateway.h"
#include "../AIUtility.h"
#include "../Goals/BuyArmy.h"
#include "../Goals/Composition.h"
#include "../Goals/BuildThis.h"
#include "../Goals/SaveResources.h"
#include "../Engine/Nullkiller.h"

namespace NK2AI
{

using namespace Goals;

namespace
{
	/// Buildings that cost at most 1/N of free gold are built even under high gold pressure
	constexpr int CHEAP_BUILDING_RATIO = 4;
}

std::string BuildingBehavior::toString() const
{
	return "Build";
}

Goals::TGoalVec BuildingBehavior::decompose(const Nullkiller * aiNk) const
{
	Goals::TGoalVec tasks;

	TResources resourcesRequired = aiNk->buildAnalyzer->getMissingResourcesNow();
	TResources totalDevelopmentCost = aiNk->buildAnalyzer->getMissingResourcesInTotal();
	TResources availableResources = aiNk->getFreeResources();
	TResources dailyIncome = aiNk->buildAnalyzer->getDailyIncome();

	logAi->trace("Free resources amount: %s", availableResources.toString());

	resourcesRequired -= availableResources;
	resourcesRequired.removeNegative();

	logAi->trace("daily income: %s", dailyIncome.toString());
	logAi->trace("resources required to develop towns now: %s, total: %s",
		resourcesRequired.toString(),
		totalDevelopmentCost.toString());

	auto & developmentInfos = aiNk->buildAnalyzer->getDevelopmentInfo();
	auto isGoldPressureLow = !aiNk->buildAnalyzer->isGoldPressureOverMax();

	// Simplification: Moved this call before getting into the decomposer
	// aiNk->dangerHitMap->updateHitMap();

	for(auto & developmentInfo : developmentInfos)
	{
		bool emergencyDefense = false;
		uint8_t closestThreat = std::numeric_limits<uint8_t>::max();
		for (auto threat : aiNk->dangerHitMap->getTownThreats(developmentInfo.town))
		{
			closestThreat = std::min(closestThreat, threat.turn);
		}

		if (closestThreat <= 1 && developmentInfo.town->fortLevel() < CGTownInstance::EFortLevel::CASTLE)
		{
			for (auto& buildingInfo : developmentInfo.toBuild)
			{
				if ( !buildingInfo.isMissingResources && (buildingInfo.id == BuildingID::CITADEL || buildingInfo.id == BuildingID::CASTLE))
				{
					tasks.push_back(sptr(BuildThis(buildingInfo, developmentInfo)));
					emergencyDefense = true;
				}
			}
		}

		if (!emergencyDefense)
		{
			for (auto& buildingInfo : developmentInfo.toBuild)
			{
				// weekly army of a developed town keeps gold pressure high nearly all the time.
				// Army purchase has higher priority than these buildings
				const bool isCheap = buildingInfo.buildCost[EGameResID::GOLD] * CHEAP_BUILDING_RATIO <= availableResources[EGameResID::GOLD];
				const bool isWorthBuildingNow = !buildingInfo.isMissingResources && (isCheap || buildingInfo.dailyIncome.nonZero());

				if (isGoldPressureLow || buildingInfo.dailyIncome[EGameResID::GOLD] > 0 || isWorthBuildingNow)
				{
					if (buildingInfo.isMissingResources)
					{
						if (aiNk->getLockedResources().canAfford(buildingInfo.buildCost))
							continue;

						Composition composition;

						composition.addNext(BuildThis(buildingInfo, developmentInfo));
						composition.addNext(SaveResources(buildingInfo.buildCost));
						tasks.push_back(sptr(composition));
					}
					else
					{
						tasks.push_back(sptr(BuildThis(buildingInfo, developmentInfo)));
					}
				}
			}
		}
	}

	return tasks;
}

}
