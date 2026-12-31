/*
 * SimultaneousTurnsTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "CGameHandler.h"
#include "processors/TurnOrderProcessor.h"

#include "mock/GameHandlerTestServer.h"
#include "mock/TinyMapGameTest.h"

#include "lib/GameLibrary.h"
#include "lib/gameState/CGameState.h"

/// Parameter is color of the human player
class SimultaneousTurnsTest : public TinyMapGameTest, public ::testing::WithParamInterface<PlayerColor>
{
protected:
	const Services * gameServices() override { return LIBRARY; }

	void configurePlayer(PlayerSettings & settings) const override
	{
		if(settings.color != GetParam())
			settings.connectedPlayerIDs.clear();
	}
};

TEST_P(SimultaneousTurnsTest, aiPlaysDuringTurnOfHuman)
{
	const PlayerColor first(0);
	const PlayerColor last(7);

	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false)
		.playerActive(first)
		.town({6, 6, 0}, FactionID::CASTLE, first)
		.playerActive(last)
		.town({30, 30, 0}, FactionID::CASTLE, last);
	startWithMap(std::move(builder));

	gameState()->getStartInfo()->simturnsInfo.allowHumanWithAI = true;
	gameState()->getStartInfo()->simturnsInfo.optionalTurns = 100;

	GameHandlerTestServer server(gameState());
	CGameHandler gameHandler(server, gameState());
	gameHandler.turnOrder->addPlayer(first);
	gameHandler.turnOrder->addPlayer(last);
	gameHandler.turnOrder->onGameStarted();

	EXPECT_TRUE(gameHandler.turnOrder->isPlayerMakingTurn(first));
	EXPECT_TRUE(gameHandler.turnOrder->isPlayerMakingTurn(last));
}

INSTANTIATE_TEST_SUITE_P(HumanColor, SimultaneousTurnsTest, ::testing::Values(PlayerColor(0), PlayerColor(7)));
