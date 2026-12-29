/*
 * TavernRecruitmentTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "CGameHandler.h"
#include "processors/HeroPoolProcessor.h"

#include "mock/GameHandlerTestServer.h"
#include "mock/TinyMapGameTest.h"

#include "lib/CPlayerState.h"
#include "lib/GameLibrary.h"
#include "lib/callback/CCallback.h"
#include "lib/gameState/CGameState.h"
#include "lib/mapObjects/CGHeroInstance.h"
#include "lib/mapObjects/CGTownInstance.h"
#include "lib/mapping/CMap.h"

class TavernRecruitmentTest : public TinyMapGameTest
{
protected:
	const Services * gameServices() override { return LIBRARY; }
};

TEST_F(TavernRecruitmentTest, mapMayForbidPlayerToRecruitHeroes)
{
	const PlayerColor player(0);

	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false)
		.playerActive(player)
		.town({10, 10, 0}, FactionID::CASTLE, player);
	startWithMap(std::move(builder));

	auto * town = gameState()->getMap().getObjects<CGTownInstance>().front();
	town->addBuilding(BuildingID::TAVERN);
	gameState()->getPlayerState(player)->resources[GameResID::GOLD] = 10000;

	GameHandlerTestServer server(gameState());
	CGameHandler gameHandler(server, gameState());
	gameHandler.onNewTurn();

	CCallback callback(gameState(), player, nullptr);
	const auto heroes = callback.getAvailableHeroes(town);
	ASSERT_FALSE(heroes.empty());
	const HeroTypeID heroToHire = heroes.front()->getHeroTypeID();

	auto & forbidden = gameState()->getMap().players.at(player.getNum()).heroRecruitmentForbidden;

	forbidden = true;
	EXPECT_TRUE(callback.getAvailableHeroes(town).empty());
	EXPECT_FALSE(gameHandler.heroPool->hireHero(town->id, heroToHire, player, HeroTypeID::NONE));

	forbidden = false;
	EXPECT_TRUE(gameHandler.heroPool->hireHero(town->id, heroToHire, player, HeroTypeID::NONE));
}
