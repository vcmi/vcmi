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

#include "lib/AsyncRunner.h"
#include "lib/callback/IClient.h"
#include "lib/mapObjects/CGHeroInstance.h"
#include "lib/networkPacks/PacksForServer.h"

namespace
{
const PlayerColor PLAYER = PlayerColor(0);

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
