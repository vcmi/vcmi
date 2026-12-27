/*
 * BuildAnalyzerTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */
#include "StdInc.h"

#include "AI/Nullkiller2/Analyzers/BuildAnalyzer.h"
#include "AI/Nullkiller2/Behaviors/BuildingBehavior.h"
#include "AI/Nullkiller2/Goals/BuildThis.h"

#include "mock/TinyH3MBuilder.h"
#include "nullkiller2/NullkillerTest.h"

#include "lib/CPlayerState.h"
#include "lib/callback/CCallback.h"
#include "lib/entities/ResourceTypeHandler.h"
#include "lib/mapObjects/CGTownInstance.h"

namespace
{
const PlayerColor PLAYER(0);

class Nullkiller2_Analyzers_BuildAnalyzer : public NullkillerTest
{
protected:
	void startGame()
	{
		TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
		builder
			.size(36, false)
			.playerActive(PLAYER)
			.town({10, 10, 0}, FactionID::CASTLE, PLAYER)
			.hero({20, 20, 0}, HeroTypeID(0), PLAYER)
			.heroGarrison({{CreatureID::ARCHER, 1}});

		startWithMap(std::move(builder));
		revealMap(PLAYER);

		town = findFirst<CGTownInstance>();
		ASSERT_NE(town, nullptr);
		gateway = makeGateway(PLAYER);
	}

	void setGold(int gold)
	{
		auto & resources = gameState()->getPlayerState(PLAYER)->resources;
		for(const auto & resource : LIBRARY->resourceTypeHandler->getAllObjects())
			resources[resource] = 100;
		resources[GameResID::GOLD] = gold;
	}

	void build(const std::vector<BuildingID> & buildings)
	{
		for(const auto & building : buildings)
			if(!town->hasBuilt(building))
				town->addBuilding(building);
	}

	CGTownInstance * town = nullptr;
	std::unique_ptr<NK2AI::AIGateway> gateway;
};
}

TEST_F(Nullkiller2_Analyzers_BuildAnalyzer, developedTownUnderGoldPressureStillBuildsWhatItCanSpare)
{
	ASSERT_NO_FATAL_FAILURE(startGame());
	build({
		BuildingID::TOWN_HALL, BuildingID::CITY_HALL, BuildingID::CAPITOL, BuildingID::FORT, BuildingID::CITADEL, BuildingID::CASTLE,
		BuildingID::MARKETPLACE, BuildingID::BLACKSMITH, BuildingID::TAVERN, BuildingID::MAGES_GUILD_1});
	for(int level = 0; level < 7; ++level)
	{
		build({BuildingID::getDwellingFromLevel(level, 0)});
		// done by the server when a dwelling is built, town without it has no growth
		town->creatures.at(level).second = {town->getTown()->creatures.at(level).front()};
	}

	auto & ai = *gateway->nullkiller;
	ai.dangerHitMap->updateHitMap();
	const auto planBuildings = [&](int gold)
	{
		setGold(gold);
		ai.buildAnalyzer->update();
		EXPECT_TRUE(ai.buildAnalyzer->isGoldPressureOverMax()) << "weekly army of the town costs more than the player has";

		std::set<BuildingID> planned;
		for(const auto & goal : NK2AI::Goals::BuildingBehavior().decompose(&ai))
		{
			const auto * task = dynamic_cast<const NK2AI::Goals::BuildThis *>(goal.get());
			EXPECT_NE(task, nullptr) << "saving resources for a building would block purchase of army";
			if(task)
				planned.insert(task->buildingInfo.id);
		}
		return planned;
	};

	const auto planned = planBuildings(10000);
	EXPECT_TRUE(planned.contains(BuildingID::RESOURCE_SILO));
	EXPECT_TRUE(planned.contains(BuildingID::SPECIAL_2)) << "Stables cost less than a quarter of the gold";
	EXPECT_FALSE(planBuildings(5000).contains(BuildingID::SPECIAL_2)) << "Stables are affordable, but cost more than a quarter of the gold";
}
