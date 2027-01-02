/*
 * ExecuteHeroChainTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */
#include "StdInc.h"

#include "AI/Nullkiller2/AIGateway.h"
#include "AI/Nullkiller2/Goals/ExecuteHeroChain.h"
#include "AI/Nullkiller2/Pathfinding/Actions/BattleAction.h"
#include "AI/Nullkiller2/Pathfinding/AIPathfinder.h"

#include "mock/GameHandlerTestClient.h"
#include "mock/TinyH3MBuilder.h"
#include "nullkiller2/NullkillerTest.h"

#include "lib/gameState/CGameState.h"
#include "lib/CPlayerState.h"
#include "lib/mapObjects/CGHeroInstance.h"
#include "lib/mapObjects/CGTownInstance.h"
#include "lib/mapObjects/MiscObjects.h"
#include "lib/networkPacks/PacksForServer.h"

namespace
{
const PlayerColor PLAYER(0);
const PlayerColor ENEMY(1);
const int3 HERO_ANCHOR_POS(6, 5, 0);
const int3 HERO_POS(5, 5, 0);
const int3 SCROLL_POS(6, 5, 0);
const int3 BEYOND_SCROLL_POS(7, 5, 0);

class MoveCountingClient : public GameHandlerTestClient
{
public:
	using GameHandlerTestClient::GameHandlerTestClient;

	int sendRequest(const CPackForServer & request, PlayerColor player, bool waitTillRealize) override
	{
		if(dynamic_cast<const MoveHero *>(&request))
			++movementRequests;

		const int result = GameHandlerTestClient::sendRequest(request, player, waitTillRealize);
		// client invalidates paths on applied packs such as TryMoveHero and RemoveObject
		if(gateway)
			gateway->invalidatePaths();
		return result;
	}

	int movementRequests = 0;
	NK2AI::AIGateway * gateway = nullptr;
};

class ExecuteHeroChainMovementTest : public NullkillerTest
{
protected:
	void startGame()
	{
		TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
		builder
			.size(36, false)
			.playerActive(PLAYER)
			.hero(HERO_ANCHOR_POS, HeroTypeID(0), PLAYER)
			.heroGarrison({{CreatureID(0), 1}})
			.scroll(SCROLL_POS, SpellID(0))
			.playerActive(ENEMY)
			.hero({30, 30, 0}, HeroTypeID(1), ENEMY);

		startWithMap(std::move(builder));
	}
};
}

TEST_F(ExecuteHeroChainMovementTest, pickupOnRouteDoesNotStopChain)
{
	startGame();
	revealMap(PLAYER);

	auto * hero = findHeroByOwner(PLAYER);
	auto * scroll = findFirst<CGArtifact>();
	ASSERT_NE(hero, nullptr);
	ASSERT_NE(scroll, nullptr);
	ASSERT_EQ(hero->visitablePos(), HERO_POS);
	ASSERT_EQ(scroll->visitablePos(), SCROLL_POS);
	const auto scrollID = scroll->id;
	hero->setMovementPoints(2000);

	MoveCountingClient client(gameState(), PLAYER);
	auto gateway = makeGateway(PLAYER, &client);
	client.gateway = gateway.get();

	NK2AI::AIPath path;
	path.targetHero = hero;
	path.heroArmy = hero;
	path.chainMask = 1;
	path.nodes.push_back(pathNode(*hero, BEYOND_SCROLL_POS));
	path.nodes.push_back(pathNode(*hero, SCROLL_POS));
	path.nodes.push_back(pathNode(*hero, HERO_POS));

	EXPECT_NO_THROW(NK2AI::Goals::ExecuteHeroChain(path).accept(gateway.get()));
	EXPECT_EQ(gameState()->getObjInstance(scrollID), nullptr) << "the hero must pick up the scroll";
	EXPECT_EQ(hero->visitablePos(), BEYOND_SCROLL_POS) << "the chain must continue through the tile freed by the pickup";
	EXPECT_EQ(client.movementRequests, 3);
}

TEST_F(ExecuteHeroChainMovementTest, repeatedIdleChainFailsForReplanning)
{
	startGame();

	auto * hero = findHeroByOwner(PLAYER);
	ASSERT_NE(hero, nullptr);
	hero->setMovementPoints(2000);

	MoveCountingClient client(gameState(), PLAYER);
	auto gateway = makeGateway(PLAYER, &client);

	NK2AI::AIPath path;
	path.targetHero = hero;
	path.heroArmy = hero;
	path.chainMask = 1;
	path.nodes.push_back(pathNode(*hero, HERO_POS));

	EXPECT_NO_THROW(NK2AI::Goals::ExecuteHeroChain(path).accept(gateway.get()));
	EXPECT_THROW(NK2AI::Goals::ExecuteHeroChain(path).accept(gateway.get()), NK2AI::cannotFulfillGoalException)
		<< "an idle chain counted as success would be selected again on every pass";
	EXPECT_EQ(client.movementRequests, 0);
}

TEST_F(ExecuteHeroChainMovementTest, multiTurnNodeLocksHeroWithoutMovementPoints)
{
	startGame();
	revealMap(PLAYER);

	auto * hero = findHeroByOwner(PLAYER);
	ASSERT_NE(hero, nullptr);
	hero->setMovementPoints(10); // not enough for a single step

	const int3 destination(20, 5, 0);
	const std::shared_ptr<const NK2AI::SpecialAction> battle = std::make_shared<NK2AI::AIPathfinding::BattleAction>(destination);

	for(const auto & action : {std::shared_ptr<const NK2AI::SpecialAction>(), battle})
	{
		SCOPED_TRACE(action ? "battle" : "movement");
		MoveCountingClient client(gameState(), PLAYER);
		auto gateway = makeGateway(PLAYER, &client);

		auto node = pathNode(*hero, destination);
		node.turns = 1;
		node.specialAction = action;

		NK2AI::AIPath path;
		path.targetHero = hero;
		path.heroArmy = hero;
		path.chainMask = 1;
		path.nodes.push_back(node);

		EXPECT_NO_THROW(NK2AI::Goals::ExecuteHeroChain(path).accept(gateway.get()));
		EXPECT_TRUE(gateway->nullkiller->isHeroLocked(hero)) << "the hero must wait for the next turn instead of failing the route";
		EXPECT_EQ(client.movementRequests, 0);
	}
}

TEST_F(ExecuteHeroChainMovementTest, targetTileHiddenAfterPlanningFailsForReplanning)
{
	startGame();
	revealMap(PLAYER);

	auto * hero = findHeroByOwner(PLAYER);
	ASSERT_NE(hero, nullptr);
	hero->setMovementPoints(2000);

	MoveCountingClient client(gameState(), PLAYER);
	auto gateway = makeGateway(PLAYER, &client);

	NK2AI::AIPath path;
	path.targetHero = hero;
	path.heroArmy = hero;
	path.chainMask = 1;
	path.nodes.push_back(pathNode(*hero, BEYOND_SCROLL_POS));
	path.nodes.push_back(pathNode(*hero, SCROLL_POS));
	path.nodes.push_back(pathNode(*hero, HERO_POS));

	// e.g. Cover of Darkness of a player acting simultaneously
	gameState()->getPlayerTeam(PLAYER)->fogOfWarMap[BEYOND_SCROLL_POS] = 0;

	EXPECT_THROW(NK2AI::Goals::ExecuteHeroChain(path).accept(gateway.get()), NK2AI::stalePlanException);
}

/// Planner adds garrison and recruits of the town to the army of a hero that stands inside, so hero must not leave without them
TEST_F(ExecuteHeroChainMovementTest, heroTakesGarrisonAndRecruitsOfTownHeStandsIn)
{
	for(const ui32 recruits : {0u, 50u})
	{
		SCOPED_TRACE("recruits: " + std::to_string(recruits));

		TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
		builder
			.size(36, false)
			.playerActive(PLAYER)
			.town({10, 10, 0}, FactionID::CASTLE, PLAYER)
			.hero({9, 10, 0}, HeroTypeID(0), PLAYER)
			.heroGarrison({{CreatureID(0), 1}})
			.playerActive(ENEMY)
			.hero({30, 30, 0}, HeroTypeID(1), ENEMY);
		startWithMap(std::move(builder));
		revealMap(PLAYER);

		auto * hero = findHeroByOwner(PLAYER);
		auto * town = findFirst<CGTownInstance>();
		ASSERT_NE(hero, nullptr);
		ASSERT_NE(town, nullptr);
		town->clearSlots();
		town->setCreature(SlotID(0), CreatureID(13), 20);
		town->creatures.at(0) = {recruits, {CreatureID(0)}};
		grantResources(PLAYER, GameResID(EGameResID::GOLD), 100000);

		GameHandlerTestClient client(gameState(), PLAYER);
		auto gateway = makeGateway(PLAYER, &client);
		ASSERT_EQ(hero->getVisitedTown(), town);
		hero->setMovementPoints(2000);
		NK2AI::NullkillerTestAccess::prepareState(*gateway->nullkiller);

		const int3 target = town->visitablePos() + int3(0, 4, 0);
		const auto paths = gateway->nullkiller->pathfinder->getPathInfo(target);
		const auto path = std::ranges::find_if(paths, [&](const NK2AI::AIPath & candidate)
		{
			return candidate.heroArmy->estimateCombatValue() > town->estimateCombatValue();
		});
		ASSERT_NE(path, paths.end()) << "planner did not consider the garrison";
		const auto plannedStrength = path->heroArmy->estimateCombatValue();

		NK2AI::Goals::ExecuteHeroChain(*path).accept(gateway.get());
		EXPECT_EQ(hero->visitablePos(), target);
		EXPECT_GE(hero->estimateCombatValue(), plannedStrength);

		gateway.reset();
		TearDown();
		SetUp();
	}
}
