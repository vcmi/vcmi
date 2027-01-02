/*
 * AIUtilityTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "AI/Nullkiller2/AIGateway.h"
#include "AI/Nullkiller2/AIUtility.h"

#include "nullkiller2/NullkillerTest.h"

#include "lib/CPlayerState.h"
#include "lib/gameState/CGameState.h"
#include "lib/gameState/QuestInfo.h"
#include "lib/mapObjects/CGHeroInstance.h"
#include "lib/mapObjects/Quest.h"
#include "lib/networkPacks/PacksForClient.h"

namespace
{
const PlayerColor PLAYER = PlayerColor(0);
const int3 HERO_POS(5, 5, 0);
const int3 SEER_POS(7, 5, 0);

TinyH3M::TinyH3MBuilder makeQuestlessSeerMap()
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::HOTA);
	builder
		.hotaVersion(3)
		.size(36, false)
		.name("NK2QuestlessSeer")
		.playerActive(PLAYER)
		.randomTown({2, 2, 0}, PLAYER)
		.hero(HERO_POS, HeroTypeID(0), PLAYER)
		.seerHutMulti(SEER_POS, {}, {});

	return builder;
}

TinyH3M::TinyH3MBuilder makeQuestGuardMap()
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::HOTA);
	builder
		.hotaVersion(3)
		.size(36, false)
		.name("NK2KnownQuestGuard")
		.playerActive(PLAYER)
		.randomTown({2, 2, 0}, PLAYER)
		.hero(HERO_POS, HeroTypeID(0), PLAYER)
		.questGuard(SEER_POS, TinyH3M::TinyH3MBuilder::missionLevel(30));

	return builder;
}

class Nullkiller2_AIUtility : public NullkillerTest {};
}

TEST_F(Nullkiller2_AIUtility, trackedSeerWithoutActiveQuestIsNotVisitable)
{
	ASSERT_NO_FATAL_FAILURE(startWithMap(makeQuestlessSeerMap()));

	const auto * hero = findHeroAt(HERO_POS);
	const auto * seer = expectAt<SeerHut>(SEER_POS);
	ASSERT_NE(hero, nullptr);
	ASSERT_EQ(seer->getActiveQuest(), nullptr);

	gameState()->players.at(PLAYER).quests.push_back(seer->getQuestIdentity());

	const auto callback = makeCallback(PLAYER);
	auto gateway = std::make_unique<NK2AI::AIGateway>();
	gateway->initGameInterface(std::shared_ptr<Environment>(), callback);

	EXPECT_FALSE(NK2AI::shouldVisit(gateway->nullkiller.get(), hero, seer));
}

// quest objects are never remembered as visited, so a known but unmet guard would be revisited every pass
TEST_F(Nullkiller2_AIUtility, knownUnmetQuestGuardIsNotVisitable)
{
	ASSERT_NO_FATAL_FAILURE(startWithMap(makeQuestGuardMap()));

	const auto * hero = findHeroAt(HERO_POS);
	const auto * guard = expectAt<QuestGuard>(SEER_POS);
	ASSERT_NE(hero, nullptr);

	const auto callback = makeCallback(PLAYER);
	auto gateway = std::make_unique<NK2AI::AIGateway>();
	gateway->initGameInterface(std::shared_ptr<Environment>(), callback);

	EXPECT_TRUE(NK2AI::shouldVisit(gateway->nullkiller.get(), hero, guard));

	gameState()->players.at(PLAYER).quests.push_back(guard->getQuestIdentity());

	EXPECT_FALSE(NK2AI::shouldVisit(gateway->nullkiller.get(), hero, guard));
}

// exchanging armies with the hero on the object uses up a pass and grants nothing, and is repeated by every other hero
TEST_F(Nullkiller2_AIUtility, objectUnderOwnHeroIsNotVisitableByOthers)
{
	const int3 stonePos(10, 5, 0);
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder
		.size(36, false)
		.playerActive(PLAYER)
		.playerActive(PlayerColor(1))
		.terrainOverlay(stonePos, Obj::LEARNING_STONE)
		.hero(HERO_POS, HeroTypeID(0), PLAYER)
		.hero({20, 20, 0}, HeroTypeID(1), PLAYER)
		.hero({30, 30, 0}, HeroTypeID(2), PlayerColor(1));
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(builder)));

	const auto * hero = findHeroAt(HERO_POS);
	const auto * other = findHeroAt({20, 20, 0});
	const auto * stone = findObjectAt(stonePos);
	ASSERT_NE(hero, nullptr);
	ASSERT_NE(other, nullptr);
	ASSERT_NE(stone, nullptr);
	revealMap(PLAYER);

	const auto callback = makeCallback(PLAYER);
	auto gateway = std::make_unique<NK2AI::AIGateway>();
	gateway->initGameInterface(std::shared_ptr<Environment>(), callback);
	EXPECT_TRUE(NK2AI::shouldVisit(gateway->nullkiller.get(), hero, stone));

	TryMoveHero move;
	move.id = other->id;
	move.result = TryMoveHero::TELEPORTATION;
	move.start = other->anchorPos();
	move.end = other->convertFromVisitablePos(stonePos);
	apply(move);
	ASSERT_EQ(other->visitablePos(), stonePos);

	EXPECT_FALSE(NK2AI::shouldVisit(gateway->nullkiller.get(), hero, stone));
	EXPECT_TRUE(NK2AI::shouldVisit(gateway->nullkiller.get(), other, stone));
}
