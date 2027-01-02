/*
 * AIGatewayDialogTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "NullkillerTest.h"
#include "mock/GameHandlerTestClient.h"

#include "mock/mock_Environment.h"

#include "lib/AsyncRunner.h"
#include "lib/battle/BattleInfo.h"
#include "lib/battle/BattleLayout.h"
#include "lib/callback/CCallback.h"
#include "lib/callback/IClient.h"
#include "lib/mapObjects/CGHeroInstance.h"
#include "lib/modding/IdentifierStorage.h"
#include "lib/modding/ModScope.h"
#include "lib/networkPacks/PacksForClientBattle.h"
#include "lib/networkPacks/PacksForServer.h"

namespace
{
const PlayerColor PLAYER = PlayerColor(0);
const PlayerColor ENEMY = PlayerColor(1);

/// Records answers that AI sends to the server
class AnswerRecordingClient : public IClient
{
public:
	std::vector<QuestionAnswer> answers;

	std::optional<BattleAction> makeSurrenderRetreatDecision(PlayerColor, const BattleID &, const BattleStateInfoForRetreat &) override
	{
		return std::nullopt;
	}

	int sendRequest(const CPackForServer & request, PlayerColor, bool) override
	{
		if(const auto * answer = dynamic_cast<const QuestionAnswer *>(&request))
			answers.push_back(*answer);
		return static_cast<int>(answers.size());
	}
};

/// Counts artifact swaps, and those of them that server would reject since a question is still open
class ArtifactSwapClient : public GameHandlerTestClient
{
public:
	using GameHandlerTestClient::GameHandlerTestClient;

	int sendRequest(const CPackForServer & request, PlayerColor player, bool waitTillRealize) override
	{
		if(dynamic_cast<const ExchangeArtifacts *>(&request))
		{
			++swaps;
			if(gateway->status.getQuestionsCount() > 0)
				++rejectedSwaps;
		}
		return GameHandlerTestClient::sendRequest(request, player, waitTillRealize);
	}

	NK2AI::AIGateway * gateway = nullptr;
	int swaps = 0;
	int rejectedSwaps = 0;
};

class Nullkiller2_AIGatewayDialog : public NullkillerTest
{
protected:
	/// Reports to the AI a battle in which its hero attacks the enemy one
	void fight(NK2AI::AIGateway & gateway, CCallback & callback, const CGHeroInstance * hero, const CGHeroInstance * enemy, BattleSide winner)
	{
		const BattleID battleID = gameState()->nextBattleID;
		const int3 tile = enemy->visitablePos();
		const std::string battlefieldName = "core:sand_shore";
		const BattleField battlefield(*LIBRARY->identifiers()->getIdentifier(ModScope::scopeGame(), "battlefield", battlefieldName));

		BattleStart start;
		start.battleID = battleID;
		start.info = BattleInfo::setupBattle(
			gameState().get(),
			tile,
			ETerrainId::GRASS,
			battlefield,
			{hero, enemy},
			{hero, enemy},
			BattleLayout::createDefaultLayout(*gameState(), hero, enemy),
			nullptr);
		gameState()->apply(start);
		callback.onBattleStarted(gameState()->getBattle(battleID));

		gateway.playerBlocked(PlayerBlocked::UPCOMING_BATTLE, true);
		gateway.battleStart(battleID, hero, enemy, tile, hero, enemy, BattleSide::ATTACKER, false);

		BattleResult result;
		result.battleID = battleID;
		result.winner = winner;
		gateway.battleEnd(battleID, &result, QuestionID::NONE);
		gateway.battleEnded();
		callback.onBattleEnded(battleID);
		gameState()->currentBattles.clear();
	}
};
}

/// Dialogs such as commander resurrection are not caused by a visit, so AI has no target tile for them
TEST_F(Nullkiller2_AIGatewayDialog, answersDialogWithoutTargetTile)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false).playerActive(PLAYER).hero({5, 5, 0}, HeroTypeID(0), PLAYER);
	startWithMap(std::move(builder));

	AnswerRecordingClient client;
	auto gateway = makeGateway(PLAYER, &client);

	gateway->showBlockingDialog("resurrect commander?", {}, QuestionID(55), 0, false, true, false);
	gateway->asyncTasks->wait();

	ASSERT_EQ(client.answers.size(), 1u);
	EXPECT_EQ(client.answers.front().questionID, QuestionID(55));
	EXPECT_EQ(client.answers.front().reply, 1);

	// server would resolve the question once it applies the answer
	gateway->status.removeQuestion(QuestionID(55));
}

/// Level-up may still be open at the end of a pass, e.g. after construction of a building that gives experience
TEST_F(Nullkiller2_AIGatewayDialog, artifactsAreEquippedAfterLevelUpIsAnswered)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder
		.size(36, false)
		.playerActive(PLAYER)
		.hero({5, 5, 0}, HeroTypeID(0), PLAYER)
		.heroGarrison({{CreatureID(0), 1}})
		.heroBackpack({ArtifactID(7)});
	startWithMap(std::move(builder));
	revealMap(PLAYER); // no exploration, since any task waits for the answer on its own

	ArtifactSwapClient client(gameState(), PLAYER);
	auto gateway = makeGateway(PLAYER, &client);
	client.gateway = gateway.get();

	const int answerRequest = 1;
	gateway->status.addQuestion(QuestionID(55), "level-up");
	gateway->status.attemptedAnsweringQuestion(QuestionID(55), answerRequest);
	std::thread server([&]()
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(200));
		gateway->status.receivedAnswerConfirmation(answerRequest, true);
	});

	gateway->nullkiller->makeTurn();
	server.join();

	EXPECT_GT(client.swaps, 0);
	EXPECT_EQ(client.rejectedSwaps, 0);
}

/// Otherwise AI hires heroes one after another and loses all of them to the same enemy
TEST_F(Nullkiller2_AIGatewayDialog, teleportExitWhereHeroWasKilledIsNotProbedAgain)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder
		.size(36, false)
		.playerActive(PLAYER)
		.hero({5, 5, 0}, HeroTypeID(0), PLAYER)
		.heroGarrison({{CreatureID(0), 1}})
		.playerActive(ENEMY)
		.hero({30, 30, 0}, HeroTypeID(1), ENEMY)
		.heroGarrison({{CreatureID(13), 100}});
	startWithMap(std::move(builder));

	const auto * hero = findHeroByOwner(PLAYER);
	const auto * enemy = findHeroByOwner(ENEMY);
	ASSERT_NE(hero, nullptr);
	ASSERT_NE(enemy, nullptr);

	AnswerRecordingClient client;
	auto callback = makeCallback(PLAYER, &client);
	auto gateway = std::make_unique<NK2AI::AIGateway>();
	const auto environment = std::make_shared<::testing::NiceMock<EnvironmentMock>>(); // battle AI reads difficulty from it
	ON_CALL(*environment, game()).WillByDefault(::testing::Return(gameState().get()));
	gateway->initGameInterface(environment, callback);
	ASSERT_FALSE(callback->isVisible(enemy->visitablePos()));

	// identifiers of objects that player has never seen
	const ObjectInstanceID plannedExit(5000);
	const ObjectInstanceID deadlyExit(5001);
	const ObjectInstanceID unexploredExit(5002);
	const TTeleportExitsList exits = {{plannedExit, int3(20, 5, 0)}, {deadlyExit, enemy->visitablePos()}, {unexploredExit, int3(3, 30, 0)}};

	int question = 0;
	const auto exitsToProbe = [&]()
	{
		gateway->teleportChannelProbingList.clear();
		gateway->destinationTeleport = plannedExit;
		gateway->destinationTeleportPos = int3(20, 5, 0);
		gateway->showTeleportDialog(hero, TeleportChannelID(0), exits, false, QuestionID(++question));
		gateway->asyncTasks->wait();
		gateway->status.removeQuestion(QuestionID(question));
		return gateway->teleportChannelProbingList;
	};

	EXPECT_EQ(exitsToProbe(), std::vector({deadlyExit, unexploredExit}));

	fight(*gateway, *callback, hero, enemy, BattleSide::DEFENDER);
	EXPECT_EQ(exitsToProbe(), std::vector({unexploredExit}));

	fight(*gateway, *callback, hero, enemy, BattleSide::ATTACKER);
	EXPECT_EQ(exitsToProbe(), std::vector({deadlyExit, unexploredExit}));

	// otherwise weak heroes would avoid the exit forever, even after the enemy has left
	fight(*gateway, *callback, hero, enemy, BattleSide::DEFENDER);
	revealMap(PLAYER);
	gateway->tileRevealed({enemy->visitablePos()});
	EXPECT_EQ(gateway->nullkiller->memory->getHiddenGuardStrength(enemy->visitablePos()), 0);
}
