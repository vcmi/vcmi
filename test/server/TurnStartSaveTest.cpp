/*
 * TurnStartSaveTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "CGameHandler.h"
#include "activities/ActivityProcessor.h"
#include "processors/TurnOrderProcessor.h"

#include "mock/GameHandlerTestServer.h"
#include "mock/TinyMapGameTest.h"

#include "lib/CPlayerState.h"
#include "lib/GameLibrary.h"
#include "lib/gameState/CGameState.h"
#include "lib/mapping/CMapEvent.h"
#include "lib/serializer/CMemorySerializer.h"

class TurnStartSaveTest : public TinyMapGameTest
{
protected:
	const Services * gameServices() override { return LIBRARY; }

	void configureStartInfo(StartInfo & startInfo) const override
	{
		startInfo.turnTimerInfo.turnTimer = 60000;
	}
};

TEST_F(TurnStartSaveTest, eventsOfTurnNotYetAcceptedRunAfterLoad)
{
	const PlayerColor player(0);

	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.playerActive(player).hero({5, 5, 0}, HeroTypeID(6), player);
	startWithMap(std::move(builder));

	CMapEvent event;
	event.players.insert(player);
	event.humanAffected = true;
	event.computerAffected = true;
	event.firstOccurrence = gameState()->day - 1;
	event.resources[GameResID::GOLD] = 1234;
	map()->events.push_back(event);

	const auto goldBefore = gameState()->getPlayerState(player)->resources[GameResID::GOLD];

	GameHandlerTestServer server(gameState());
	CGameHandler savedHandler(server, gameState());
	savedHandler.turnOrder->addPlayer(player);
	savedHandler.turnOrder->onGameStarted();
	ASSERT_EQ(gameState()->getPlayerState(player)->resources[GameResID::GOLD], goldBefore) << "events must wait until the turn is accepted";

	// save is made while the player did not accept the turn yet
	CMemorySerializer save;
	save.oser & *savedHandler.turnOrder;

	CGameHandler loadedHandler(server, gameState());
	save.iser & *loadedHandler.turnOrder;
	loadedHandler.turnOrder->onGameStarted();

	const auto pause = loadedHandler.activities->topActivity(player);
	ASSERT_NE(pause, nullptr);
	loadedHandler.activities->submitReply(pause->getActiveQuestionID(), player, 0);

	EXPECT_EQ(gameState()->getPlayerState(player)->resources[GameResID::GOLD], goldBefore + 1234);
}
