/*
 * GuardedObjectTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */
#include "StdInc.h"

#include "AI/Nullkiller2/Engine/Nullkiller.h"
#include "AI/Nullkiller2/Pathfinding/AIPathfinder.h"
#include "AI/Nullkiller2/Pathfinding/Actions/BattleAction.h"

#include "mock/TinyH3MBuilder.h"
#include "nullkiller2/NullkillerTest.h"

#include "lib/mapObjects/CGHeroInstance.h"

namespace
{
const PlayerColor PLAYER(0);
const int3 MINE_ENTRANCE(9, 10, 0); ///< entrance of the mine anchored at (10, 10)
const int3 GUARD_POS(10, 11, 0); ///< its zone of control covers the mine entrance

class Nullkiller2_Pathfinding_GuardedObject : public NullkillerTest
{
};
}

TEST_F(Nullkiller2_Pathfinding_GuardedObject, enteringGuardedMineIsBattle)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder
		.size(36, false)
		.playerActive(PLAYER)
		.abandonedMine(int3(10, 10, 0))
		.monster(GUARD_POS, CreatureID(0), 1, 4)
		.hero(int3(5, 12, 0), HeroTypeID(0), PLAYER)
		.heroGarrison({{CreatureID(13), 10}});
	startWithMap(std::move(builder));
	revealMap(PLAYER);

	auto * hero = findHeroByOwner(PLAYER);
	ASSERT_NE(hero, nullptr);
	hero->setMovementPoints(2000);

	const auto gateway = makeGateway(PLAYER);
	NK2AI::HeroMap<NK2AI::HeroRole> heroes;
	heroes[hero] = NK2AI::HeroRole::MAIN;
	gateway->nullkiller->pathfinder->updatePaths(heroes, NK2AI::PathfinderSettings());

	bool battleAtEntrance = false;
	for(const auto & path : gateway->nullkiller->pathfinder->getPathInfo(MINE_ENTRANCE))
	{
		for(const auto & node : path.nodes)
		{
			if(node.coord == MINE_ENTRANCE && std::dynamic_pointer_cast<const NK2AI::AIPathfinding::BattleAction>(node.specialAction))
				battleAtEntrance = true;
		}
	}
	EXPECT_TRUE(battleAtEntrance) << "guard attacks the hero that steps onto the mine";
}
