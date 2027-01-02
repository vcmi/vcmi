/*
 * BattleSaveTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "BattleTestFixture.h"

#include "mock/GameHandlerTestServer.h"
#include "mock/TinyMapGameTest.h"

#include "../../../server/CGameHandler.h"
#include "../../../server/activities/ActivityProcessor.h"
#include "../../../server/activities/BattleActivities.h"
#include "../../../server/activities/LuaScriptActivity.h"
#include "../../../server/activities/MapActivities.h"
#include "../../../server/battles/BattleProcessor.h"
#include "../../../server/TurnTimerHandler.h"
#include "../../../server/processors/HeroPoolProcessor.h"
#include "../../../server/processors/PlayerMessageProcessor.h"
#include "../../../server/processors/TurnOrderProcessor.h"

#include "../../../lib/CPlayerState.h"
#include "../../../lib/CStack.h"
#include "../../../lib/GameLibrary.h"
#include "../../../lib/StartInfo.h"
#include "../../../lib/battle/BattleAction.h"
#include "../../../lib/battle/BattleInfo.h"
#include "../../../lib/battle/CObstacleInstance.h"
#include "../../../lib/bonuses/Bonus.h"
#include "../../../lib/callback/GameRandomizer.h"
#include "../../../lib/entities/building/TownFortifications.h"
#include "../../../lib/gameState/CGameState.h"
#include "../../../lib/json/JsonNode.h"
#include "../../../lib/mapObjects/CGHeroInstance.h"
#include "../../../lib/mapObjects/CGPandoraBox.h"
#include "../../../lib/mapObjects/CGTownInstance.h"
#include "../../../lib/mapping/CMap.h"
#include "../../../lib/networkPacks/PacksForClient.h"
#include "../../../lib/networkPacks/PacksForClientBattle.h"
#include "../../../lib/serializer/CMemorySerializer.h"
#include "../../../lib/spells/CSpell.h"

/// Records order of packs sent when a loaded game is resumed
class ResumeRecordingServer : public GameHandlerTestServer
{
public:
	using GameHandlerTestServer::GameHandlerTestServer;

	std::vector<std::string> events;

	void applyPack(CPackForClient & pack) override
	{
		if(const auto * blocked = dynamic_cast<const PlayerBlocked *>(&pack); blocked && blocked->startOrEnd == PlayerBlocked::BLOCKADE_STARTED)
			events.push_back((blocked->reason == PlayerBlocked::UPCOMING_BATTLE ? "upcoming battle " : "movement ") + blocked->player.toString());
		if(const auto * visit = dynamic_cast<const HeroVisit *>(&pack); visit && visit->starting)
			events.push_back("visit " + visit->player.toString());
		if(const auto * turn = dynamic_cast<const PlayerStartsTurn *>(&pack))
			events.push_back("turn " + turn->player.toString());
		if(dynamic_cast<const BattleResumed *>(&pack))
			events.push_back("battle resumed");
		if(const auto * activated = dynamic_cast<const BattleSetActiveStack *>(&pack); activated && activated->reason == BattleUnitTurnReason::GAME_LOADED)
			events.push_back("unit activated");

		GameHandlerTestServer::applyPack(pack);
	}
};

/// Game that was saved to memory and loaded again, next to the original one
struct LoadedGame
{
	std::shared_ptr<CGameState> gameState = std::make_shared<CGameState>();
	ResumeRecordingServer server;
	std::unique_ptr<CGameHandler> gameHandler;

	LoadedGame(CGameState & savedState, CGameHandler & savedHandler, PlayerColor hostedPlayer)
		: server(gameState, hostedPlayer)
	{
		CMemorySerializer game;
		CMemorySerializer replay;
		savedState.saveGame(game.oser, replay.oser);
		game.oser & savedHandler;

		gameHandler = std::make_unique<CGameHandler>(server, gameState);
		game.iser.loadingGamestate = true;
		game.iser.cb = gameState.get();
		gameState->loadGame(game.iser);
		game.iser & *gameHandler;
		EXPECT_TRUE(game.isFullyRead());

		gameState->preInit(LIBRARY);
	}

	BattleInfo * battle() const
	{
		return gameState->currentBattles.at(0).get();
	}
};

class BattleSaveTest : public BattleTestFixture
{
public:
	static std::string describeUnit(const CStack * unit)
	{
		std::ostringstream result;
		result << unit->nodeName() << " " << const_cast<CStack *>(unit)->save().toCompactString()
			<< " max health " << unit->getMaxHealth()
			<< " attack " << unit->getAttack(false)
			<< " defense " << unit->getDefense(false)
			<< " damage " << unit->getMinDamage(false) << "-" << unit->getMaxDamage(false)
			<< " initiative " << unit->getInitiative()
			<< " morale " << unit->moraleVal()
			<< " luck " << unit->luckVal()
			<< " level " << unit->unitLevel()
			<< " bonuses " << unit->getAllBonuses(Selector::all)->size();
		for(const auto & spell : unit->activeSpells())
			result << " " << spell.getSpellID().toSpell()->getJsonKey();
		return result.str();
	}

	static std::vector<std::string> describe(const BattleInfo & battle)
	{
		std::vector<std::string> result;
		for(const auto & unit : battle.stacks)
			result.push_back(describeUnit(unit.get()));

		for(const auto & obstacle : battle.obstacles)
		{
			ObstacleChanges info;
			obstacle->toInfo(info);
			result.push_back("obstacle " + std::to_string(obstacle->uniqueID) + info.data.toCompactString());
		}

		for(const auto & [part, state] : battle.si.wallState)
			result.push_back("wall " + std::to_string(static_cast<int>(part)) + " " + std::to_string(static_cast<int>(state)));

		for(const auto side : {BattleSide::ATTACKER, BattleSide::DEFENDER})
			if(const auto * hero = battle.getSideHero(side))
				result.push_back("hero mana " + std::to_string(hero->mana) + " bonuses " + std::to_string(hero->getAllBonuses(Selector::all)->size()));

		result.push_back("round " + std::to_string(battle.getRound()) + " active " + std::to_string(battle.activeStack) + " tactics " + std::to_string(battle.tacticDistance));
		return result;
	}

	LoadedGame saveAndLoad()
	{
		return LoadedGame(*gameState(), *gameHandler, PlayerColor(0));
	}
};

TEST_F(BattleSaveTest, unitsAndObstaclesAreRestored)
{
	startGame();
	// Spirit of Oppression: its bonus is propagated to the whole battle, so it affects units of both sides
	giveArtifact(attackerSideHero, ArtifactID(84), ArtifactPosition::MISC1);
	startBattle();

	auto * healthy = addStack(BattleSide::ATTACKER, CreatureID(0), BattleHex(leftHex), 20);
	auto * wounded = addStack(BattleSide::DEFENDER, CreatureID(2), BattleHex(rightHex), 20);
	auto * dead = addStack(BattleSide::DEFENDER, CreatureID(4), BattleHex(rightHex + 3), 5);
	auto * clone = addStack(BattleSide::ATTACKER, CreatureID(0), BattleHex(leftHex + 3 * GameConstants::BFIELD_WIDTH), 7);
	addQuicksand(BattleHex(leftHex - 2 * GameConstants::BFIELD_WIDTH));
	addForceField(BattleHex(leftHex - 4 * GameConstants::BFIELD_WIDTH));
	beginCombat();

	makeClone(clone);
	injure(wounded, 25);
	injure(dead, 10000);
	teachSpell(attackerSideHero, SpellID(SpellID::BLOODLUST));
	ASSERT_TRUE(castAsHero(attackerSideHero, SpellID(SpellID::BLOODLUST), healthy));

	ASSERT_FALSE(dead->alive());
	ASSERT_FALSE(healthy->activeSpells().empty());

	LoadedGame loaded = saveAndLoad();
	EXPECT_EQ(describe(*loaded.battle()), describe(*battle()));
}

TEST_F(BattleSaveTest, damagedWallsAndMoatAreRestored)
{
	startGame();
	startSiege();
	addMoat(BattleHex(leftHex));
	battle()->setWallState(EWallPart::UPPER_WALL, EWallState::DESTROYED);
	battle()->si.gateState = EGateState::OPENED;

	LoadedGame loaded = saveAndLoad();
	EXPECT_EQ(describe(*loaded.battle()), describe(*battle()));
	EXPECT_EQ(loaded.battle()->getGateState(), EGateState::OPENED);
	ASSERT_NE(loaded.battle()->getDefendedTown(), nullptr);
}

TEST_F(BattleSaveTest, loadedBattleContinuesInTheSameWay)
{
	startGame();
	startBattle();

	auto * attacker = addStack(BattleSide::ATTACKER, CreatureID(0), BattleHex(leftHex), 20);
	auto * defender = addStack(BattleSide::DEFENDER, CreatureID(2), BattleHex(rightHex), 50);
	beginCombat();
	injure(defender, 15);

	// reduces max health, so health of the unit depends on the order in which its state and bonuses are restored
	defender->addNewBonus(std::make_shared<Bonus>(BonusDuration::ONE_BATTLE, BonusType::STACK_HEALTH, BonusSource::SPELL_EFFECT, -3, BonusSourceID(SpellID(SpellID::POISON))));

	LoadedGame loaded = saveAndLoad();
	ASSERT_EQ(describe(*loaded.battle()), describe(*battle()));

	const auto fight = [&](CGameHandler & handler, BattleInfo & ongoing)
	{
		ongoing.activeStack = attacker->unitId();
		BattleAction action = BattleAction::makeMeleeAttack(ongoing.getStack(attacker->unitId()), BattleHex(rightHex), BattleHex(leftHex));
		EXPECT_TRUE(handler.battles->makePlayerBattleAction(ongoing.battleID, PlayerColor(0), action));
	};

	fight(*gameHandler, *battle());
	fight(*loaded.gameHandler, *loaded.battle());
	EXPECT_LT(defender->getCount(), 50);
	EXPECT_EQ(describe(*loaded.battle()), describe(*battle()));
}

class BattleActivitySaveTest : public TinyMapGameTest
{
protected:
	static constexpr int AI_PLAYER = 1;

	const Services * gameServices() override { return LIBRARY; }

	void configurePlayer(PlayerSettings & settings) const override
	{
		if(settings.color == PlayerColor(AI_PLAYER))
			settings.connectedPlayerIDs.clear(); // a player with no connection is an AI
	}

	void configureStartInfo(StartInfo & startInfo) const override
	{
		startInfo.turnTimerInfo.battleTimer = battleTimer;
	}

	void startGame()
	{
		TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
		builder.size(36, false)
			.playerActive(human)
			.playerActive(ai)
			.hero(int3(5, 5, 0), HeroTypeID(0), human).heroGarrison({{CreatureID(0), 200}})
			.hero(int3(8, 8, 0), HeroTypeID(1), ai).heroGarrison({{CreatureID(0), 10}})
			.town(int3(20, 20, 0), FactionID::CASTLE, ai)
			.pandora(int3(5, 5, 0)); // next to the hero, whose visitable tile is to the left of its position
		startWithMap(std::move(builder));

		server = std::make_unique<GameHandlerTestServer>(gameState(), human);
		handler = std::make_unique<CGameHandler>(*server, gameState());
		hero = findHeroByOwner(human);
		enemy = findHeroByOwner(ai);
	}

	/// Leaves the human player in a battle with guards of a pandora's box that grants morale
	void attackPandora()
	{
		auto * pandora = findFirst<CGPandoraBox>();
		pandora->configuration.info.at(0).reward.heroBonuses.push_back(
			std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::MORALE, BonusSource::OBJECT_TYPE, 1, BonusSourceID()));
		ASSERT_TRUE(pandora->setCreature(SlotID(0), CreatureID(0), 1));
		pandoraID = pandora->id;

		ASSERT_TRUE(handler->moveHero(hero->id, hero->convertFromVisitablePos(pandora->visitablePos()), EMovementMode::STANDARD, false, human, EPathfindingLayer::LAND));
		const auto dialog = handler->activities->topActivity(human);
		ASSERT_EQ(handler->activities->submitReply(dialog->getActiveQuestionID(), human, 1), ReplyOutcome::Accepted);
		ASSERT_EQ(handler->activities->topActivity(human)->getType(), ActivityType::Battle);
	}

	LoadedGame saveAndLoad()
	{
		return LoadedGame(*gameState(), *handler, human);
	}

	/// Replies 0 to all open dialogs of the player
	static void answerAll(CGameHandler & gameHandler, PlayerColor player)
	{
		for(int i = 0; i < 20; ++i)
		{
			const auto top = gameHandler.activities->topActivity(player);
			if(!top || !top->endsByPlayerAnswer())
				return;
			ASSERT_EQ(gameHandler.activities->submitReply(top->getActiveQuestionID(), player, 0), ReplyOutcome::Accepted);
		}
	}

	void TearDown() override
	{
		handler.reset();
		server.reset();
		TinyMapGameTest::TearDown();
	}

	const PlayerColor human = PlayerColor(0);
	const PlayerColor ai = PlayerColor(AI_PLAYER);

	std::unique_ptr<GameHandlerTestServer> server;
	std::unique_ptr<CGameHandler> handler;
	CGHeroInstance * hero = nullptr;
	CGHeroInstance * enemy = nullptr;
	ObjectInstanceID pandoraID;
	int battleTimer = 0;
};

TEST_F(BattleActivitySaveTest, objectVisitIsCompletedAfterLoadedBattle)
{
	startGame();
	attackPandora();

	LoadedGame loaded = saveAndLoad();
	loaded.gameHandler->start(true);
	EXPECT_TRUE(loaded.gameHandler->isObjectBeingVisited(pandoraID));

	loaded.gameHandler->battles->cheatBattleVictory(human);
	answerAll(*loaded.gameHandler, human);

	EXPECT_EQ(loaded.gameHandler->activities->topActivity(human), nullptr);
	EXPECT_EQ(loaded.gameState->getObjInstance(pandoraID), nullptr);
	EXPECT_TRUE(loaded.gameState->currentBattles.empty());

	const auto * loadedHero = loaded.gameState->getHero(hero->id);
	EXPECT_EQ(loadedHero->getBonuses(Selector::type()(BonusType::MORALE).And(Selector::sourceType()(BonusSource::OBJECT_TYPE)))->size(), 1);
}

TEST_F(BattleActivitySaveTest, battleIsResumedAfterTurnsAreResumed)
{
	startGame();
	handler->turnOrder->addPlayer(human);
	handler->turnOrder->addPlayer(ai);
	handler->turnOrder->onGameStarted();
	attackPandora();

	LoadedGame loaded = saveAndLoad();
	loaded.gameHandler->start(true);

	const std::vector<std::string> expected = {
		"movement red",
		"visit red",
		"turn red",
		"upcoming battle red",
		"battle resumed",
		"unit activated"
	};
	EXPECT_EQ(loaded.server.events, expected);
}

TEST_F(BattleActivitySaveTest, replayRecordingDoesNotStartDuringLoadedBattle)
{
	startGame();
	attackPandora();

	LoadedGame loaded = saveAndLoad();
	loaded.gameState->replayLog.reconfigureOnLoad(1);
	loaded.gameHandler->start(true);
	EXPECT_TRUE(loaded.gameState->replayLog.empty());

	loaded.gameHandler->battles->cheatBattleVictory(human);
	answerAll(*loaded.gameHandler, human);
	ASSERT_TRUE(loaded.gameState->currentBattles.empty());
	EXPECT_FALSE(loaded.gameState->replayLog.empty());
}

TEST_F(BattleActivitySaveTest, attackingAiIsBlockedBeforeItsTurnIsResumed)
{
	startGame();
	handler->turnOrder->addPlayer(ai);
	handler->turnOrder->onGameStarted();
	handler->battles->startBattle(enemy, hero);

	LoadedGame loaded = saveAndLoad();
	loaded.gameHandler->start(true);

	const std::vector<std::string> expected = {
		"upcoming battle blue",
		"turn blue",
		"upcoming battle red",
		"battle resumed",
		"unit activated"
	};
	EXPECT_EQ(loaded.server.events, expected);
}

TEST_F(BattleActivitySaveTest, bothSidesShareOneLoadedActivity)
{
	startGame();
	handler->battles->startBattle(hero, enemy);

	LoadedGame loaded = saveAndLoad();
	auto & activities = *loaded.gameHandler->activities;

	ASSERT_NE(activities.topActivity(human), nullptr);
	EXPECT_EQ(activities.topActivity(human), activities.topActivity(ai));
	EXPECT_EQ(activities.topActivity(human).get(), &loaded.gameHandler->battles->getBattleActivity(*loaded.battle()));
}

TEST_F(BattleActivitySaveTest, loadedBattleCanBeReplayed)
{
	startGame();
	handler->battles->startBattle(hero, enemy);

	std::vector<BattleHex> initialPositions;
	for(const auto & unit : gameState()->currentBattles.front()->stacks)
		initialPositions.push_back(unit->initialPosition);

	LoadedGame loaded = saveAndLoad();
	loaded.gameHandler->battles->cheatBattleVictory(human);

	const auto dialog = loaded.gameHandler->activities->topActivity(human);
	ASSERT_EQ(dialog->getType(), ActivityType::BattleDialog);
	ASSERT_EQ(loaded.gameHandler->activities->submitReply(dialog->getActiveQuestionID(), human, 1), ReplyOutcome::Accepted);

	ASSERT_EQ(loaded.gameState->currentBattles.size(), 1);
	std::vector<BattleHex> replayedPositions;
	for(const auto & unit : loaded.battle()->stacks)
		replayedPositions.push_back(unit->initialPosition);
	EXPECT_EQ(replayedPositions, initialPositions);
}

TEST_F(BattleActivitySaveTest, heroThatDefendedTownInLoadedBattleVisitsItAgain)
{
	startGame();
	auto * town = findFirst<CGTownInstance>();
	handler->setOwner(town, ai);

	handler->changeObjPos(enemy->id, town->visitablePos(), ai);
	handler->heroVisitCastle(town, enemy);
	ASSERT_EQ(enemy->getVisitedTown(), town);

	const auto layout = BattleLayout::createDefaultLayout(*gameState(), hero, enemy);
	handler->startBattle(hero, enemy, town->visitablePos(), hero, enemy, layout, town);
	ASSERT_FALSE(vstd::contains(enemy->getParentNodes(), &town->townAndVis));

	LoadedGame loaded = saveAndLoad();
	const auto * loadedEnemy = loaded.gameState->getHero(enemy->id);
	const auto * loadedTown = loaded.gameState->getTown(town->id);
	EXPECT_FALSE(vstd::contains(loadedEnemy->getParentNodes(), &loadedTown->townAndVis));
	EXPECT_TRUE(vstd::contains(loadedEnemy->getParentNodes(), loadedTown));
	EXPECT_EQ(loadedEnemy->getAllBonuses(Selector::all)->size(), enemy->getAllBonuses(Selector::all)->size());

	// defender wins and remains in the town
	loaded.gameHandler->battles->cheatBattleVictory(ai);
	answerAll(*loaded.gameHandler, human);

	ASSERT_TRUE(loaded.gameState->currentBattles.empty());
	EXPECT_TRUE(vstd::contains(loadedEnemy->getParentNodes(), &loadedTown->townAndVis));
}

TEST_F(BattleActivitySaveTest, pauseIsNotRestored)
{
	battleTimer = 60000;
	startGame();
	handler->battles->startBattle(enemy, hero);
	handler->activities->addActivity(std::make_shared<TimerPauseActivity>(handler.get(), human));
	ASSERT_FALSE(handler->turnTimerHandler->isTimerEnabled(human));

	LoadedGame loaded = saveAndLoad();
	loaded.gameHandler->start(true);
	EXPECT_EQ(loaded.gameHandler->activities->topActivity(human)->getType(), ActivityType::Battle);
	EXPECT_TRUE(loaded.gameHandler->turnTimerHandler->isTimerEnabled(human));
}

TEST_F(BattleActivitySaveTest, activitiesOfPlayersOutsideOfBattleAreNotSaved)
{
	startGame();
	attackPandora();
	handler->activities->addActivity(std::make_shared<LuaScriptActivity>(handler.get(), ai));

	LoadedGame loaded = saveAndLoad();
	EXPECT_EQ(loaded.gameHandler->activities->topActivity(ai), nullptr);
	EXPECT_EQ(loaded.gameHandler->activities->topActivity(human)->getType(), ActivityType::Battle);
}

TEST_F(BattleActivitySaveTest, battleStartedByScriptCanNotBeSaved)
{
	startGame();
	handler->activities->addActivity(std::make_shared<LuaScriptActivity>(handler.get(), human));
	handler->battles->startBattle(hero, enemy);

	CMemorySerializer save;
	EXPECT_THROW(save.oser & *handler, std::runtime_error);
}

TEST_F(BattleActivitySaveTest, battleWithUnconfirmedResultCanNotBeSaved)
{
	startGame();
	handler->battles->startBattle(hero, enemy);
	handler->battles->cheatBattleVictory(human);
	ASSERT_EQ(handler->activities->topActivity(human)->getType(), ActivityType::BattleDialog);

	CMemorySerializer save;
	EXPECT_THROW(save.oser & *handler, std::runtime_error);
}
