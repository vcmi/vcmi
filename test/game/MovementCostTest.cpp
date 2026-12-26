/*
 * MovementCostTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "GameStateTest.h"

#include "mock/TinyMapGameTest.h"

#include "../../lib/CPlayerState.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapping/TerrainTile.h"
#include "../../lib/networkPacks/PacksForClient.h"
#include "../../lib/pathfinder/CPathfinder.h"
#include "../../lib/pathfinder/PathfinderOptions.h"
#include "../../server/CGameHandler.h"
#include "../../server/IGameServer.h"

namespace
{

constexpr ui8 FAVORABLE_WINDS_FLAG = 128;

class GameServerMock : public IGameServer
{
public:
	MOCK_METHOD(void, setState, (EServerState value), (override));
	MOCK_METHOD(EServerState, getState, (), (const, override));
	MOCK_METHOD(bool, isPlayerHost, (const PlayerColor & color), (const, override));
	MOCK_METHOD(bool, hasPlayerAt, (PlayerColor player, GameConnectionID connectionID), (const, override));
	MOCK_METHOD(bool, hasBothPlayersAtSameConnection, (PlayerColor left, PlayerColor right), (const, override));
	MOCK_METHOD(void, applyPack, (CPackForClient & pack), (override));
	MOCK_METHOD(void, sendPack, (CPackForClient & pack, GameConnectionID connectionID), (override));
	MOCK_METHOD(bool, canSaveGame, (), (const, override));
};

}

class MovementCostTest : public GameStateTest
{
};

TEST_F(MovementCostTest, usesExplicitDestinationLayer)
{
	startTestGame();

	const auto heroes = gameState->getPlayerState(PlayerColor(0))->getHeroes();
	ASSERT_FALSE(heroes.empty());
	const auto * hero = heroes.front();

	const int3 sourcePosition = hero->visitablePos();
	const int3 destinationPosition = sourcePosition + int3(1, 0, 0);
	TerrainTile sourceTile = *gameState->getTile(sourcePosition);
	TerrainTile destinationTile = *gameState->getTile(destinationPosition);
	sourceTile.extTileFlags |= FAVORABLE_WINDS_FLAG;

	CPathfinderHelper helper(*gameState, hero, PathfinderOptions(*gameState));
	const int landCost = helper.getMovementCost(
		sourcePosition, destinationPosition, EPathfindingLayer::LAND, 1000, false, &sourceTile, &destinationTile);
	const int sailCost = helper.getMovementCost(
		sourcePosition, destinationPosition, EPathfindingLayer::SAIL, 1000, false, &sourceTile, &destinationTile);

	EXPECT_EQ(sailCost, static_cast<int>(landCost * 2.0 / 3));
}

TEST_F(MovementCostTest, flyingPenaltyAppliesOnlyToObstacles)
{
	startTestGame();

	auto * hero = gameState->getPlayerState(PlayerColor(0))->getHeroes().front();
	const int3 source = hero->visitablePos();
	const int3 destination = source + int3(1, 0, 0);
	TerrainTile sourceTile = *gameState->getTile(source);
	TerrainTile freeTile = *gameState->getTile(destination);
	freeTile.blockingObjects.clear();
	freeTile.visitableObjects.clear();
	TerrainTile blockedTile = freeTile;
	blockedTile.blockingObjects.push_back(ObjectInstanceID(0));
	TerrainTile waterTile = freeTile;
	waterTile.terrainType = ETerrainId::WATER;

	const auto cost = [&](const TerrainTile & tile, const EPathfindingLayer & layer)
	{
		CPathfinderHelper helper(*gameState, hero, PathfinderOptions(*gameState));
		return helper.getMovementCost(source, destination, layer, 1000, false, &sourceTile, &tile);
	};
	const int walkingCost = cost(freeTile, EPathfindingLayer::LAND);

	auto fly = std::make_shared<Bonus>(BonusDuration::ONE_DAY, BonusType::FLYING_MOVEMENT, BonusSource::OTHER, 40, BonusSourceID());
	gameState->getHero(hero->id)->addNewBonus(fly);

	EXPECT_EQ(cost(freeTile, EPathfindingLayer::LAND), std::min(walkingCost, 140));
	EXPECT_EQ(cost(blockedTile, EPathfindingLayer::AIR), 140);
	EXPECT_EQ(cost(waterTile, EPathfindingLayer::AIR), 140);

	// walking on water does not use flying penalty, even if hero can also fly
	auto waterWalk = std::make_shared<Bonus>(BonusDuration::ONE_DAY, BonusType::WATER_WALKING, BonusSource::OTHER, 0, BonusSourceID());
	gameState->getHero(hero->id)->addNewBonus(waterWalk);
	EXPECT_EQ(cost(waterTile, EPathfindingLayer::WATER), 100);
	EXPECT_EQ(cost(waterTile, EPathfindingLayer::AIR), 140);

	// rough terrain does not add to the penalty
	sourceTile.terrainType = ETerrainId::SWAMP;
	EXPECT_EQ(cost(freeTile, EPathfindingLayer::LAND), 140);
	EXPECT_EQ(cost(blockedTile, EPathfindingLayer::AIR), 140);
}

TEST_F(MovementCostTest, pathfinderAndExecutorUseSameSailCost)
{
	startTestGame();

	const auto heroes = gameState->getPlayerState(PlayerColor(0))->getHeroes();
	ASSERT_FALSE(heroes.empty());
	const auto * hero = heroes.front();
	const int3 sourcePosition = hero->visitablePos();
	const int3 embarkPosition = sourcePosition + int3(1, 0, 0);
	const int3 destinationPosition = sourcePosition + int3(2, 0, 0);

	auto & embarkTile = gameState->getMap().getTile(embarkPosition);
	auto & destinationTile = gameState->getMap().getTile(destinationPosition);
	embarkTile.terrainType = ETerrainId::WATER;
	destinationTile.terrainType = ETerrainId::WATER;

	testing::NiceMock<GameServerMock> server;
	ON_CALL(server, applyPack(testing::_)).WillByDefault([this](CPackForClient & pack)
	{
		gameState->apply(pack);
	});
	CGameHandler gameHandler(server, gameState);
	const int initialMovementPoints = hero->movementPointsRemaining();
	gameHandler.createBoat(embarkPosition, BoatId::CASTLE, hero->getOwner());
	ASSERT_FALSE(gameHandler.moveHero(
		hero->id,
		hero->convertFromVisitablePos(embarkPosition),
		EMovementMode::STANDARD,
		false,
		hero->getOwner(),
		EPathfindingLayer::AUTO));
	EXPECT_EQ(hero->visitablePos(), sourcePosition);
	EXPECT_EQ(hero->movementPointsRemaining(), initialMovementPoints);

	ASSERT_TRUE(gameHandler.moveHero(
		hero->id,
		hero->convertFromVisitablePos(embarkPosition),
		EMovementMode::STANDARD,
		false,
		hero->getOwner(),
		EPathfindingLayer::SAIL));
	ASSERT_TRUE(hero->inBoat());
	gameHandler.setMovePoints(hero->id, initialMovementPoints);
	gameState->getMap().getTile(embarkPosition).extTileFlags |= FAVORABLE_WINDS_FLAG;

	CPathsInfo paths(gameState->getMapSize(), hero);
	auto config = std::make_shared<SingleHeroPathfinderConfig>(paths, *gameState, hero);
	CPathfinder pathfinder(*gameState, config);
	pathfinder.calculatePaths();

	const auto * destinationNode = paths.getNode(destinationPosition, EPathfindingLayer::SAIL);
	ASSERT_TRUE(destinationNode->reachable());
	ASSERT_EQ(destinationNode->turns, 0);
	ASSERT_EQ(destinationNode->action, EPathNodeAction::NORMAL);
	const int expectedMovementPoints = destinationNode->moveRemains;
	ASSERT_GT(expectedMovementPoints, 0);

	ASSERT_TRUE(gameHandler.moveHero(
		hero->id,
		hero->convertFromVisitablePos(destinationPosition),
		EMovementMode::STANDARD,
		false,
		hero->getOwner(),
		destinationNode->layer));
	EXPECT_EQ(hero->movementPointsRemaining(), expectedMovementPoints);
}

class PathShapeTest : public TinyMapGameTest
{
};

TEST_F(PathShapeTest, pathWithinOneTurnHasNoDetours)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false)
		.playerActive(PlayerColor(0))
		.hero(int3(18, 18, 0), HeroTypeID(0), PlayerColor(0));
	startWithMap(std::move(builder));

	auto * hero = findHeroAt(int3(18, 18, 0));
	ASSERT_NE(hero, nullptr);
	for(auto & tile : gameState()->getPlayerTeam(PlayerColor(0))->fogOfWarMap)
		tile = 1;

	int detours = 0;
	std::string firstDetour;

	// All paths that use up movement points of a turn cost the same, no matter how long they are
	for(int movePoints = 300; movePoints < 1500; movePoints += 97)
	{
		hero->setMovementPoints(movePoints);
		CPathsInfo paths(gameState()->getMapSize(), hero);
		CPathfinder pathfinder(*gameState(), std::make_shared<SingleHeroPathfinderConfig>(paths, *gameState(), hero));
		pathfinder.calculatePaths();

		for(int x = 0; x < 36; ++x)
		{
			for(int y = 0; y < 36; ++y)
			{
				CGPath path;
				const int3 target(x, y, 0);
				if(!paths.getPath(path, target) || path.nodes.front().turns != 0)
					continue;

				const int3 delta = target - hero->visitablePos();
				const int expectedSteps = std::max(std::abs(delta.x), std::abs(delta.y));
				const int expectedDiagonals = std::min(std::abs(delta.x), std::abs(delta.y));
				int diagonals = 0;
				for(size_t i = 1; i < path.nodes.size(); ++i)
				{
					const int3 step = path.nodes[i].coord - path.nodes[i - 1].coord;
					diagonals += step.x != 0 && step.y != 0;
				}

				if(path.nodes.size() - 1 != expectedSteps || diagonals != expectedDiagonals)
				{
					++detours;
					if(firstDetour.empty())
						firstDetour = "to " + target.toString() + " with " + std::to_string(movePoints) + " points";
				}
			}
		}
	}
	EXPECT_EQ(detours, 0) << "first detour is " << firstDetour;
}
