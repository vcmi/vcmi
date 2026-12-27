/*
 * HiddenGuardTest.cpp, part of VCMI engine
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
#include "nullkiller2/ScriptedMovementClient.h"

#include "lib/battle/BattleInfo.h"
#include "lib/battle/BattleLayout.h"
#include "lib/callback/CCallback.h"
#include "lib/mapObjects/CGHeroInstance.h"
#include "lib/mapObjects/CGPandoraBox.h"
#include "lib/modding/IdentifierStorage.h"
#include "lib/modding/ModScope.h"
#include "lib/networkPacks/PacksForClientBattle.h"
#include "lib/pathfinder/CGPathNode.h"

namespace
{
const PlayerColor PLAYER(0);
const int3 EVENT_POS(10, 10, 0);
const int3 TARGET(15, 10, 0);

class Nullkiller2_Pathfinding_HiddenGuard : public NullkillerTest
{
protected:
	/// Hero west of a map event guarded by angels; with the wall the only way east is the event tile
	void startGame(uint16_t heroArchangels, bool wall)
	{
		TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
		builder
			.size(36, false)
			.playerActive(PLAYER)
			.hero({6, 10, 0}, HeroTypeID(0), PLAYER)
			.heroGarrison({{CreatureID(13), heroArchangels}})
			.event(EVENT_POS);

		for(int y = 0; wall && y < 36; ++y)
		{
			if(y != EVENT_POS.y)
				builder.terrain({EVENT_POS.x, y, 0}, TerrainId::ROCK);
		}

		startWithMap(std::move(builder));
		revealMap(PLAYER);

		hero = findHeroByOwner(PLAYER);
		ASSERT_NE(hero, nullptr);
		ASSERT_EQ(hero->visitablePos().y, EVENT_POS.y);
		hero->setMovementPoints(2000);

		event = expectAt<CGEvent>(EVENT_POS);
		ASSERT_NE(event, nullptr);
		ASSERT_EQ(event->visitablePos(), EVENT_POS);
		ASSERT_TRUE(event->setCreature(SlotID(0), CreatureID(12), 10));

		client = std::make_unique<ScriptedMovementClient>(gameState());
		callback = makeCallback(PLAYER, client.get());
		gateway = makeGateway(callback);
		client->notify(*gateway);
	}

	NK2AI::AIMemory & memory() const
	{
		return *gateway->nullkiller->memory;
	}

	void rememberEvent()
	{
		memory().rememberHiddenGuard(EVENT_POS, event->estimateCombatValue());
		gateway->invalidatePaths();
	}

	bool plannerReachesTarget()
	{
		NK2AI::HeroMap<NK2AI::HeroRole> heroes;
		heroes[hero] = NK2AI::HeroRole::MAIN;
		gateway->nullkiller->pathfinder->updatePaths(heroes, NK2AI::PathfinderSettings());
		return !gateway->nullkiller->pathfinder->getPathInfo(TARGET).empty();
	}

	/// Tiles the hero would really walk over
	std::vector<int3> walkedTiles() const
	{
		CGPath path;
		gateway->nullkiller->getPathsInfo(hero)->getPath(path, TARGET);

		std::vector<int3> result;
		for(const auto & node : path.nodes)
			result.push_back(node.coord);
		return result;
	}

	/// Runs the hero into the event and reports the given winner to the AI
	void fightEvent(BattleSide winner)
	{
		const BattleID battleID = gameState()->nextBattleID;
		const BattleSideArray<const CGHeroInstance *> heroes{hero, nullptr};
		const BattleSideArray<const CArmedInstance *> armies{hero, event};
		const std::string battlefieldName = "core:sand_shore";
		const BattleField battlefield(*LIBRARY->identifiers()->getIdentifier(ModScope::scopeGame(), "battlefield", battlefieldName));

		BattleStart start;
		start.battleID = battleID;
		start.info = BattleInfo::setupBattle(
			gameState().get(),
			EVENT_POS,
			ETerrainId::GRASS,
			battlefield,
			armies,
			heroes,
			BattleLayout::createDefaultLayout(*gameState(), hero, event),
			nullptr);
		gameState()->apply(start);
		callback->onBattleStarted(gameState()->getBattle(battleID));

		gateway->playerBlocked(PlayerBlocked::UPCOMING_BATTLE, true);
		gateway->battleStart(battleID, hero, event, EVENT_POS, hero, nullptr, BattleSide::ATTACKER, false);

		BattleResult result;
		result.battleID = battleID;
		result.winner = winner;
		gateway->battleEnd(battleID, &result, QuestionID::NONE);
		gateway->battleEnded();
		callback->onBattleEnded(battleID);
	}

	CGHeroInstance * hero = nullptr;
	CGEvent * event = nullptr;
	std::unique_ptr<ScriptedMovementClient> client;
	std::shared_ptr<CCallback> callback;
	std::unique_ptr<NK2AI::AIGateway> gateway;
};
}

TEST_F(Nullkiller2_Pathfinding_HiddenGuard, weakHeroWalksAroundKnownEvent)
{
	ASSERT_NO_FATAL_FAILURE(startGame(1, false));
	ASSERT_TRUE(vstd::contains(walkedTiles(), EVENT_POS)) << "the event lies on the shortest way";

	rememberEvent();

	EXPECT_FALSE(walkedTiles().empty());
	EXPECT_FALSE(vstd::contains(walkedTiles(), EVENT_POS)) << "the hero would die on the way to a safe target";
	EXPECT_TRUE(plannerReachesTarget());
}

TEST_F(Nullkiller2_Pathfinding_HiddenGuard, weakHeroDoesNotPassEventInPassage)
{
	ASSERT_NO_FATAL_FAILURE(startGame(1, true));
	ASSERT_TRUE(plannerReachesTarget());

	rememberEvent();

	EXPECT_FALSE(plannerReachesTarget());
	EXPECT_TRUE(walkedTiles().empty());
}

TEST_F(Nullkiller2_Pathfinding_HiddenGuard, strongHeroFightsThroughEventInPassage)
{
	ASSERT_NO_FATAL_FAILURE(startGame(1000, true));

	rememberEvent();

	EXPECT_TRUE(plannerReachesTarget());
	EXPECT_TRUE(vstd::contains(walkedTiles(), EVENT_POS));
}

TEST_F(Nullkiller2_Pathfinding_HiddenGuard, eventIsRememberedUntilItIsBeaten)
{
	ASSERT_NO_FATAL_FAILURE(startGame(1, false));

	ASSERT_NO_FATAL_FAILURE(fightEvent(BattleSide::DEFENDER));
	EXPECT_EQ(memory().getHiddenGuardStrength(EVENT_POS), event->estimateCombatValue());

	gameState()->currentBattles.clear();
	ASSERT_NO_FATAL_FAILURE(fightEvent(BattleSide::ATTACKER));
	EXPECT_EQ(memory().getHiddenGuardStrength(EVENT_POS), 0);
}

TEST_F(Nullkiller2_Pathfinding_HiddenGuard, eventIsForgottenWhenHeroPassesItWithoutBattle)
{
	ASSERT_NO_FATAL_FAILURE(startGame(1000, true));
	rememberEvent();

	// the client starts no battles, as if another player has defeated the guards
	gateway->moveHeroToTile(TARGET, NK2AI::HeroPtr(hero, callback.get()));

	ASSERT_EQ(hero->visitablePos(), TARGET);
	EXPECT_EQ(memory().getHiddenGuardStrength(EVENT_POS), 0);
}

TEST_F(Nullkiller2_Pathfinding_HiddenGuard, eventIsRememberedWhenHeroFliesOverIt)
{
	ASSERT_NO_FATAL_FAILURE(startGame(1, false));
	hero->addNewBonus(std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::FLYING_MOVEMENT, BonusSource::OTHER, 0, BonusSourceID()));
	rememberEvent();

	gateway->moveHeroToTile(TARGET, NK2AI::HeroPtr(hero, callback.get()));

	ASSERT_EQ(hero->visitablePos(), TARGET);
	ASSERT_TRUE(client->requested(EVENT_POS)) << "the event lies on the shortest way";
	EXPECT_EQ(memory().getHiddenGuardStrength(EVENT_POS), event->estimateCombatValue()) << "flying over the event does not trigger it";
}
