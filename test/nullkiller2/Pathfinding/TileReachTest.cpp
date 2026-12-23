/*
 * TileReachTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */
#include "StdInc.h"

#include "AI/Nullkiller2/Engine/Nullkiller.h"
#include "AI/Nullkiller2/Pathfinding/AIPathfinder.h"

#include "mock/TinyH3MBuilder.h"
#include "nullkiller2/NullkillerTest.h"

#include "lib/mapObjects/CGHeroInstance.h"

namespace
{
const PlayerColor PLAYER(0);
const int MAP_SIZE = 36;

class Nullkiller2_Pathfinding_TileReach : public NullkillerTest
{
protected:
	using Reach = std::tuple<const CGHeroInstance *, float, uint8_t>;

	std::unique_ptr<NK2AI::AIGateway> startGuardedMap()
	{
		TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
		builder
			.size(MAP_SIZE, false)
			.playerActive(PLAYER)
			.abandonedMine(int3(10, 10, 0), CreatureID(0), 10, 20)
			.monster(int3(10, 11, 0), CreatureID(0), 1, 4)
			.monster(int3(20, 20, 0), CreatureID(12), 50, 4)
			.monster(int3(25, 8, 0), CreatureID(3), 5, 4)
			.monster(int3(5, 13, 0), CreatureID(1), 5, 4)
			.borderGate(int3(15, 12, 0), 0)
			.questGuard(int3(12, 18, 0))
			.hero(int3(5, 12, 0), HeroTypeID(0), PLAYER)
			.heroGarrison({{CreatureID(13), 10}})
			.heroSpells({SpellID(SpellID::decode("core:fly"))})
			.heroEquipped({{ArtifactPosition::SPELLBOOK, ArtifactID::SPELLBOOK}})
			.hero(int3(8, 22, 0), HeroTypeID(1), PLAYER)
			.heroGarrison({{CreatureID(1), 20}});
		startWithMap(std::move(builder));
		revealMap(PLAYER);
		auto * flyingHero = findHeroByOwner(PLAYER);
		EXPECT_EQ(flyingHero->visitablePos(), int3(4, 12, 0));
		flyingHero->mana = 100; // adds Fly casts to the paths
		return makeGateway(PLAYER);
	}

	/// Compares the reach query with full path reconstruction on every tile; returns number of blocked paths seen
	int expectReachMatchesPaths(const NK2AI::Nullkiller & ai)
	{
		int blockedPaths = 0;
		int reachCount = 0;
		std::vector<NK2AI::AITileReach> reach;

		for(int x = 0; x < MAP_SIZE; ++x)
		{
			for(int y = 0; y < MAP_SIZE; ++y)
			{
				const int3 pos(x, y, 0);
				std::multiset<Reach> expected;
				for(const auto & path : ai.pathfinder->getPathInfo(pos))
				{
					if(path.getFirstBlockedAction())
						blockedPaths++;
					else
						expected.emplace(path.targetHero, path.movementCost(), path.turn());
				}

				std::multiset<Reach> actual;
				ai.pathfinder->calculateTileReach(reach, pos);
				for(const auto & entry : reach)
					actual.emplace(entry.actor->hero, entry.cost, entry.turns);

				reachCount += actual.size();
				EXPECT_EQ(expected, actual) << "at " << pos.toString();
			}
		}

		EXPECT_GT(reachCount, 0);
		return blockedPaths;
	}
};
}

TEST_F(Nullkiller2_Pathfinding_TileReach, matchesPathsWithoutHeroChains)
{
	const auto gateway = startGuardedMap();
	auto & ai = *gateway->nullkiller;

	NK2AI::PathfinderSettings settings;
	settings.useHeroChain = false;
	ai.pathfinder->updatePaths(ai.getHeroesForPathfinding(), settings);

	EXPECT_GT(expectReachMatchesPaths(ai), 0) << "border gate without a key must block some paths";
}

TEST_F(Nullkiller2_Pathfinding_TileReach, matchesPathsWithHeroChains)
{
	const auto gateway = startGuardedMap();
	auto & ai = *gateway->nullkiller;

	NK2AI::PathfinderSettings settings;
	settings.useHeroChain = true;
	ai.pathfinder->updatePaths(ai.getHeroesForPathfinding(), settings);

	expectReachMatchesPaths(ai);
}
