/*
 * AIGatewayMovementTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */
#include "StdInc.h"

#include "mock/TinyH3MBuilder.h"
#include "nullkiller2/NullkillerTest.h"
#include "nullkiller2/ScriptedMovementClient.h"

#include "AI/Nullkiller2/Goals/ExecuteHeroChain.h"
#include "AI/Nullkiller2/Pathfinding/AIPathfinder.h"
#include "AI/Nullkiller2/Pathfinding/Actions/WhirlpoolAction.h"

#include "lib/bonuses/Bonus.h"
#include "lib/callback/CCallback.h"
#include "lib/mapObjects/CGTownInstance.h"

namespace
{
const PlayerColor PLAYER(0);

class Nullkiller2_AIGateway : public NullkillerTest
{
protected:
	void startGame()
	{
		TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
		builder.size(36, false)
			.playerActive(PLAYER)
			.hero({5, 5, 0}, HeroTypeID(0), PLAYER)
			.heroGarrison({{CreatureID::ARCHER, 1}})
			.terrain(UNREACHABLE_TILE, TerrainId::ROCK);

		startWithMap(std::move(builder));
		revealMap(PLAYER);

		hero = findHeroByOwner(PLAYER);
		ASSERT_NE(hero, nullptr);
		hero->setMovementPoints(2000);

		client = std::make_unique<ScriptedMovementClient>(gameState());
		callback = makeCallback(PLAYER, client.get());
		gateway = makeGateway(callback);
		client->notify(*gateway);
	}

	NK2AI::HeroMovementResult moveHeroTo(const int3 & destination)
	{
		return gateway->moveHeroToTile(destination, NK2AI::HeroPtr(hero, callback.get()));
	}

	int3 distantDestination() const
	{
		return hero->visitablePos() + int3(4, 0, 0);
	}

	/// Hero in front of a wall of rock, behind which is only reachable through whirlpools
	void startWhirlpoolGame(uint16_t archers, bool secondExit = false)
	{
		TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
		builder.size(36, false)
			.playerActive(PLAYER)
			.hero({5, 5, 0}, HeroTypeID(0), PLAYER)
			.heroGarrison({{CreatureID::ARCHER, archers}})
			.whirlpool(ENTRY_WHIRLPOOL)
			.whirlpool(EXIT_WHIRLPOOL);
		if(secondExit)
			builder.whirlpool({26, 30, 0});
		for(int y = 0; y < 36; ++y)
			builder.terrain({18, y, 0}, TerrainId::ROCK);

		startWithMap(std::move(builder));
		revealMap(PLAYER);

		hero = findHeroByOwner(PLAYER);
		ASSERT_NE(hero, nullptr);
		hero->setMovementPoints(2000);

		client = std::make_unique<ScriptedMovementClient>(gameState());
		callback = makeCallback(PLAYER, client.get());
		gateway = makeGateway(callback);
		client->notify(*gateway);
	}

	std::vector<NK2AI::AIPath> plannedPaths(const int3 & tile)
	{
		NK2AI::HeroMap<NK2AI::HeroRole> heroes;
		heroes[hero] = NK2AI::HeroRole::MAIN;
		gateway->nullkiller->pathfinder->updatePaths(heroes, NK2AI::PathfinderSettings());
		return gateway->nullkiller->pathfinder->getPathInfo(tile);
	}

	const CGWhirlpool * whirlpoolAt(const int3 & tile) const
	{
		for(const auto * whirlpool : findAll<CGWhirlpool>())
			if(whirlpool->visitableAt(tile))
				return whirlpool;
		return nullptr;
	}

	/// Emulates the server: hero who steps onto the entry whirlpool, or visits it again, lands on the given tile
	void landOnWhirlpoolVisitAt(const int3 & landing)
	{
		client->afterMovement = [this, landing]()
		{
			// like the real client, which invalidates paths on applied packs
			gateway->invalidatePaths();

			if(whirlpoolAt(hero->visitablePos()) != whirlpoolAt(ENTRY_WHIRLPOOL))
				return;

			TryMoveHero teleport;
			teleport.id = hero->id;
			teleport.start = hero->pos;
			teleport.end = hero->convertFromVisitablePos(landing);
			teleport.result = TryMoveHero::TELEPORTATION;
			teleport.movePoints = hero->movementPointsRemaining();
			gameState()->apply(teleport);
		};
	}

	void giveWhirlpoolProtection()
	{
		hero->addNewBonus(std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::WHIRLPOOL_PROTECTION, BonusSource::OTHER, 0, BonusSourceID()));
	}

	static int whirlpoolActions(const NK2AI::AIPath & path)
	{
		return std::count_if(path.nodes.begin(), path.nodes.end(), [](const auto & node)
		{
			return std::dynamic_pointer_cast<const NK2AI::AIPathfinding::WhirlpoolAction>(node.specialAction) != nullptr;
		});
	}

	const int3 UNREACHABLE_TILE{20, 20, 0};
	const int3 ENTRY_WHIRLPOOL{10, 5, 0}; ///< visitable at 8..10 x 4..5
	const int3 EXIT_WHIRLPOOL{26, 5, 0}; ///< visitable at 24..26 x 4..5
	const int3 BEHIND_WALL{28, 7, 0};

	std::unique_ptr<ScriptedMovementClient> client;
	std::shared_ptr<CCallback> callback;
	std::unique_ptr<NK2AI::AIGateway> gateway;
	CGHeroInstance * hero = nullptr;
};
}

TEST_F(Nullkiller2_AIGateway, stopsRouteWhenMoveConsumesLastMovementPoint)
{
	startGame();
	client->drainMovement(0);

	const auto destination = distantDestination();

	EXPECT_EQ(moveHeroTo(destination), NK2AI::HeroMovementResult::PROGRESSED);
	EXPECT_EQ(client->movementRequests, 1) << "a hero without movement points must not request further steps";
	EXPECT_EQ(hero->movementPointsRemaining(), 0);
	EXPECT_NE(hero->visitablePos(), destination);
}

TEST_F(Nullkiller2_AIGateway, stopsRouteWhenMoveLeavesFewerMovementPointsThanPlanned)
{
	startGame();
	client->drainMovement(1);

	EXPECT_EQ(moveHeroTo(distantDestination()), NK2AI::HeroMovementResult::PROGRESSED);
	EXPECT_EQ(client->movementRequests, 1) << "the server would reject a step the hero can no longer afford";
	EXPECT_EQ(hero->movementPointsRemaining(), 1);
}

TEST_F(Nullkiller2_AIGateway, stopsRouteWhenStepBecomesMoreExpensiveThanPlanned)
{
	const HeroTypeID fortressHero(112);
	const CreatureID gnoll(98);

	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false)
		.playerActive(PLAYER)
		.hero({5, 5, 0}, fortressHero, PLAYER)
		.heroGarrison({{gnoll, 1}});
	for(int x = 4; x < 10; ++x)
		builder.terrain({x, 5, 0}, TerrainId::SWAMP);

	startWithMap(std::move(builder));
	revealMap(PLAYER);
	hero = findHeroByOwner(PLAYER);
	ASSERT_NE(hero, nullptr);

	// native swamp costs 100 per step, so the first step leaves the planned 160 points
	hero->setMovementPoints(260);
	client = std::make_unique<ScriptedMovementClient>(gameState());
	client->drainMovement(160);
	// non-native unit given by a map event makes swamp cost 175
	client->afterMovement = [this]() { hero->addToSlot(SlotID(1), CreatureID::ARCHER, 1); };
	callback = makeCallback(PLAYER, client.get());
	gateway = makeGateway(callback);
	client->notify(*gateway);

	EXPECT_EQ(moveHeroTo(distantDestination()), NK2AI::HeroMovementResult::PROGRESSED);
	EXPECT_EQ(client->movementRequests, 1) << "the server would reject a step that costs more than the hero has";
}

TEST_F(Nullkiller2_AIGateway, throwsAndStopsRouteAfterFailedMovePacket)
{
	startGame();
	client->failMovement();

	const auto startPosition = hero->visitablePos();

	EXPECT_THROW(moveHeroTo(distantDestination()), NK2AI::cannotFulfillGoalException);
	EXPECT_EQ(client->movementRequests, 1) << "a rejected step must end the route";
	EXPECT_EQ(hero->visitablePos(), startPosition);
}

TEST_F(Nullkiller2_AIGateway, reportsUnreachableTileAsBlocked)
{
	startGame();

	EXPECT_EQ(moveHeroTo(UNREACHABLE_TILE), NK2AI::HeroMovementResult::BLOCKED);
	EXPECT_EQ(client->movementRequests, 0);
}

TEST_F(Nullkiller2_AIGateway, travelsBetweenTownsThroughCastleGate)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false)
		.playerActive(PLAYER)
		.town({10, 10, 0}, FactionID::INFERNO, PLAYER)
		.town({30, 30, 0}, FactionID::INFERNO, PLAYER)
		.hero({6, 12, 0}, HeroTypeID(0), PLAYER)
		.heroGarrison({{CreatureID::ARCHER, 1}});

	startWithMap(std::move(builder));
	revealMap(PLAYER);

	hero = findHeroByOwner(PLAYER);
	ASSERT_NE(hero, nullptr);
	hero->setMovementPoints(1000);

	const auto towns = findAll<CGTownInstance>();
	ASSERT_EQ(towns.size(), 2);
	for(auto * town : towns)
		town->addBuilding(BuildingID::SPECIAL_3);
	ASSERT_TRUE(towns[0]->hasBuilt(BuildingSubID::CASTLE_GATE));
	const auto * farTown = towns[0]->visitablePos().dist2d(hero->visitablePos()) > towns[1]->visitablePos().dist2d(hero->visitablePos()) ? towns[0] : towns[1];

	client = std::make_unique<ScriptedMovementClient>(gameState());
	callback = makeCallback(PLAYER, client.get());
	gateway = makeGateway(callback);
	client->notify(*gateway);

	EXPECT_EQ(moveHeroTo(farTown->visitablePos()), NK2AI::HeroMovementResult::COMPLETE);
	EXPECT_EQ(client->castleTeleportRequests, 1) << "the far town is out of reach on foot, but reachable through castle gate of the near town";
	EXPECT_EQ(hero->visitablePos(), farTown->visitablePos());
}

TEST_F(Nullkiller2_AIGateway, plannerChargesUnprotectedHeroForWhirlpoolOnce)
{
	startWhirlpoolGame(10);

	const auto paths = plannedPaths(BEHIND_WALL);
	ASSERT_FALSE(paths.empty());
	for(const auto & path : paths)
		EXPECT_EQ(whirlpoolActions(path), 1) << "units are taken once, on entering the whirlpool: " << path.toString();
}

TEST_F(Nullkiller2_AIGateway, plannerDoesNotChargeProtectedHeroForWhirlpool)
{
	startWhirlpoolGame(10);
	giveWhirlpoolProtection();

	const auto paths = plannedPaths(BEHIND_WALL);
	ASSERT_FALSE(paths.empty());
	for(const auto & path : paths)
	{
		EXPECT_EQ(whirlpoolActions(path), 0) << path.toString();
		EXPECT_EQ(path.armyLoss, 0) << path.toString();
	}
}

TEST_F(Nullkiller2_AIGateway, plannerRoutesUnprotectedHeroOnlyThroughWhirlpoolWithSingleExit)
{
	startWhirlpoolGame(10, true);
	EXPECT_TRUE(plannedPaths(BEHIND_WALL).empty()) << "unprotected hero would land at a random one of the exits";

	giveWhirlpoolProtection();
	EXPECT_FALSE(plannedPaths(BEHIND_WALL).empty()) << "protected hero chooses the exit";
}

TEST_F(Nullkiller2_AIGateway, movementDoesNotRouteUnprotectedHeroThroughWhirlpool)
{
	startWhirlpoolGame(10);
	EXPECT_FALSE(gateway->nullkiller->getPathsInfo(hero)->getPathInfo(BEHIND_WALL)->reachable()) << "unprotected hero can not choose the exit";
}

TEST_F(Nullkiller2_AIGateway, movementRoutesProtectedHeroThroughWhirlpool)
{
	startWhirlpoolGame(1);
	EXPECT_TRUE(gateway->nullkiller->getPathsInfo(hero)->getPathInfo(BEHIND_WALL)->reachable()) << "single creature is not affected by whirlpool";
}

TEST_F(Nullkiller2_AIGateway, unprotectedHeroContinuesChainFromRandomWhirlpoolExit)
{
	startWhirlpoolGame(10);
	const auto paths = plannedPaths(BEHIND_WALL);
	ASSERT_FALSE(paths.empty());

	const int3 landing(24, 4, 0);
	ASSERT_EQ(whirlpoolAt(landing), whirlpoolAt(EXIT_WHIRLPOOL));
	landOnWhirlpoolVisitAt(landing);

	EXPECT_NO_THROW(NK2AI::Goals::ExecuteHeroChain(paths.front()).accept(gateway.get()));
	EXPECT_EQ(hero->visitablePos(), BEHIND_WALL);
}

TEST_F(Nullkiller2_AIGateway, unprotectedHeroLeavesWhirlpoolHeStandsOnByVisitingIt)
{
	startWhirlpoolGame(10);

	TryMoveHero onWhirlpool;
	onWhirlpool.id = hero->id;
	onWhirlpool.start = hero->pos;
	onWhirlpool.end = hero->convertFromVisitablePos(ENTRY_WHIRLPOOL);
	onWhirlpool.result = TryMoveHero::TELEPORTATION;
	onWhirlpool.movePoints = hero->movementPointsRemaining();
	gameState()->apply(onWhirlpool);
	gateway->invalidatePaths();

	const auto paths = plannedPaths(BEHIND_WALL);
	ASSERT_FALSE(paths.empty());

	landOnWhirlpoolVisitAt(int3(25, 5, 0));

	EXPECT_NO_THROW(NK2AI::Goals::ExecuteHeroChain(paths.front()).accept(gateway.get()));
	EXPECT_EQ(hero->visitablePos(), BEHIND_WALL);
	EXPECT_TRUE(client->requested(ENTRY_WHIRLPOOL)) << "hero visits the whirlpool under him";
}

TEST_F(Nullkiller2_AIGateway, unprotectedHeroReplansAfterLandingOnUnplannedWhirlpool)
{
	startWhirlpoolGame(10);
	const auto paths = plannedPaths(BEHIND_WALL);
	ASSERT_FALSE(paths.empty());

	// entry whirlpool stands in for another whirlpool of the channel, e.g. one hidden at the time of planning
	landOnWhirlpoolVisitAt(int3(8, 4, 0));
	EXPECT_THROW(NK2AI::Goals::ExecuteHeroChain(paths.front()).accept(gateway.get()), NK2AI::stalePlanException);
}

TEST_F(Nullkiller2_AIGateway, replansWhenWhirlpoolSendsHeroToUnplannedExit)
{
	startWhirlpoolGame(1);

	// e.g. planned exit tile got occupied; entry whirlpool stands in for another whirlpool of the channel
	landOnWhirlpoolVisitAt(int3(8, 4, 0));

	EXPECT_THROW(moveHeroTo(BEHIND_WALL), NK2AI::stalePlanException);
	EXPECT_EQ(hero->visitablePos(), int3(8, 4, 0));
}

/// Hero can be left without army, e.g. in saves where commander died after winning a battle alone.
/// Planner must not look for the weakest stack to lose in whirlpool
TEST_F(Nullkiller2_AIGateway, plansWhirlpoolRouteForHeroWithoutArmy)
{
	startWhirlpoolGame(1);
	hero->eraseStack(SlotID(0));
	ASSERT_EQ(hero->stacksCount(), 0);

	EXPECT_FALSE(plannedPaths(BEHIND_WALL).empty());
}
