/*
 * ServerBattleAITest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "BattleTestFixture.h"

#include "../../../server/CGameHandler.h"
#include "../../../server/battles/BattleProcessor.h"
#include "../../../server/battles/ServerBattleAI.h"

#include "../../../lib/CPlayerState.h"
#include "../../../lib/CStack.h"
#include "../../../lib/StartInfo.h"
#include "../../../lib/battle/AutocombatPreferences.h"
#include "../../../lib/battle/BattleInfo.h"
#include "../../../lib/gameState/CGameState.h"
#include "../../../lib/mapObjects/CGCreature.h"
#include "../../../lib/mapObjects/CGHeroInstance.h"
#include "../../../lib/networkPacks/StackLocation.h"

/// Battle of a human player in which server-side AI runs on a task queue, same as on the real server
class ServerBattleAITest : public BattleTestFixture
{
public:
	static constexpr PlayerColor human = PlayerColor(0);
	static constexpr PlayerColor enemy = PlayerColor(1);

	std::deque<std::function<void()>> tasks;

	void prepare()
	{
		startGame();
		server.battleAI = std::make_shared<ServerBattleAI>(gameHandler, [this](std::function<void()> task){ tasks.push_back(std::move(task)); });
		gameState()->players.at(human).human = true;
		gameState()->players.at(enemy).human = false;
	}

	void TearDown() override
	{
		tasks.clear();
		server.battleAI.reset();
		BattleTestFixture::TearDown();
	}

	void setArmySize(const CArmedInstance * army, int count)
	{
		gameHandler->changeStackCount(StackLocation(army->id, army->Slots().begin()->first), count, ChangeValueMode::ABSOLUTE);
	}

	/// Starts battle of the human against pikemen without owner
	void fightNeutrals(int humanUnits, int neutralUnits)
	{
		setArmySize(attackerSideHero, humanUnits);
		gameHandler->createWanderingMonster(int3(20, 20, 0), CreatureID(0), neutralUnits);
		const auto * monster = findFirst<CGCreature>();
		ASSERT_NE(monster, nullptr);
		gameHandler->startBattle(attackerSideHero, monster);
		ASSERT_EQ(gameState()->currentBattles.size(), 1u);
	}

	void fightHero()
	{
		setArmySize(attackerSideHero, 20);
		setArmySize(defenderSideHero, 5);
		gameHandler->startBattle(attackerSideHero, defenderSideHero);
		ASSERT_EQ(gameState()->currentBattles.size(), 1u);
	}

	PlayerColor actingPlayer() const
	{
		return battle()->battleGetOwner(battle()->battleActiveUnit());
	}

	void runTasks()
	{
		for(int i = 0; i < 10000 && !tasks.empty(); ++i)
		{
			auto task = std::move(tasks.front());
			tasks.pop_front();
			task();
		}
		ASSERT_TRUE(tasks.empty());
	}

	bool finishWithAI(const PlayerColor & player)
	{
		return gameHandler->battles->finishBattleWithAI(battle()->getBattleID(), player, AutocombatPreferences());
	}

	TurnTimerInfo & timerSettings()
	{
		return const_cast<StartInfo *>(gameState()->getStartInfo())->turnTimerInfo;
	}
};

TEST_F(ServerBattleAITest, neutralUnitsActOnServerAndLeaveTurnsOfHumanAlone)
{
	prepare();
	fightNeutrals(50, 50);

	for(int i = 0; i < 4; ++i)
	{
		runTasks();
		ASSERT_TRUE(server.battleResults.empty());
		ASSERT_EQ(actingPlayer(), human);

		const int round = battle()->battleGetRound();
		ASSERT_TRUE(gameHandler->battles->makePlayerBattleAction(battle()->getBattleID(), human, BattleAction::makeDefend(battle()->battleActiveUnit())));
		// neutral unit is next, its decision must not be made while action of the human is still processed
		if(battle()->battleGetRound() == round)
		{
			EXPECT_EQ(actingPlayer(), PlayerColor::NEUTRAL);
			EXPECT_FALSE(tasks.empty());
		}
	}
}

TEST_F(ServerBattleAITest, finishesBattleAgainstNeutrals)
{
	prepare();
	fightNeutrals(50, 10);

	ASSERT_TRUE(finishWithAI(human));
	EXPECT_TRUE(gameHandler->battles->isControlledByAI(human));
	EXPECT_TRUE(server.battleResults.empty());

	runTasks();

	ASSERT_EQ(server.battleResults.size(), 1u);
	EXPECT_EQ(server.battleResults.front().winner, BattleSide::ATTACKER);
}

TEST_F(ServerBattleAITest, finishesBattleLeftDuringTacticsPhase)
{
	prepare();
	fightNeutrals(50, 10);
	runTasks();
	battle()->tacticDistance = 3;
	battle()->tacticsSide = BattleSide::ATTACKER;

	ASSERT_TRUE(finishWithAI(human));
	runTasks();

	EXPECT_EQ(server.battleResults.size(), 1u);
}

TEST_F(ServerBattleAITest, playsOnlyTheSideOfThePlayerAgainstAnotherHero)
{
	prepare();
	fightHero();

	ASSERT_TRUE(finishWithAI(human));
	runTasks();

	ASSERT_TRUE(server.battleResults.empty());
	EXPECT_EQ(actingPlayer(), enemy);
}

TEST_F(ServerBattleAITest, doesNotReplaceHumanInBattleAgainstAnotherHuman)
{
	prepare();
	gameState()->players.at(enemy).human = true;
	fightHero();

	EXPECT_FALSE(finishWithAI(human));
	EXPECT_FALSE(finishWithAI(PlayerColor(2)));
	EXPECT_FALSE(gameHandler->battles->isControlledByAI(human));
}

TEST_F(ServerBattleAITest, finishesBattleWhenTimeOfHumanRunsOut)
{
	prepare();
	timerSettings().turnTimer = 1000; // battle timer is active only together with turn or base timer
	timerSettings().battleTimer = 1000;
	fightNeutrals(50, 10);
	runTasks();

	gameHandler->tick(500);
	gameHandler->tick(400);
	EXPECT_FALSE(gameHandler->battles->isControlledByAI(human));

	gameHandler->tick(200);
	gameHandler->tick(200);
	EXPECT_TRUE(gameHandler->battles->isControlledByAI(human));

	runTasks();
	EXPECT_EQ(server.battleResults.size(), 1u);
}

TEST_F(ServerBattleAITest, turnTimerDoesNotLimitBattleOutsideOfOwnTurn)
{
	prepare();
	timerSettings().turnTimer = 1000;
	fightHero();
	ASSERT_FALSE(gameState()->isPlayerMakingTurn(human));

	for(int i = 0; i < 10; ++i)
		gameHandler->tick(1000);

	EXPECT_FALSE(gameHandler->battles->isControlledByAI(human));
}
