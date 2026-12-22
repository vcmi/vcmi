/*
 * TileOwnersTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */
#include "StdInc.h"

#include "AI/Nullkiller2/Analyzers/DangerHitMapAnalyzer.h"
#include "AI/Nullkiller2/Analyzers/HeroManager.h"
#include "AI/Nullkiller2/Engine/Nullkiller.h"

#include "mock/TinyH3MBuilder.h"
#include "nullkiller2/NullkillerTest.h"

#include "lib/CPlayerState.h"
#include "lib/gameState/CGameState.h"
#include "lib/gameState/TavernHeroesPool.h"
#include "lib/mapObjects/CGTownInstance.h"

namespace
{
const PlayerColor PLAYER(0);

class Nullkiller2_Analyzers_TileOwners : public NullkillerTest
{
protected:
	void setGold(int amount)
	{
		gameState()->players.at(PLAYER).resources[EGameResID::GOLD] = amount;
	}
};
}

TEST_F(Nullkiller2_Analyzers_TileOwners, calculatedOnlyWhenHeroCanBeRecruited)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder
		.size(36, false)
		.playerActive(PLAYER)
		.town({9, 5, 0}, FactionID::CASTLE, PLAYER)
		.hero({15, 15, 0}, HeroTypeID(0), PLAYER);
	startWithMap(std::move(builder));
	revealMap(PLAYER);

	const auto gateway = makeGateway(PLAYER);
	auto & ai = *gateway->nullkiller;
	const auto * town = findAll<CGTownInstance>().front();

	setGold(0);
	ASSERT_FALSE(ai.heroManager->canRecruitHero(town));
	NK2AI::NullkillerTestAccess::prepareState(ai);
	EXPECT_FALSE(ai.dangerHitMap->isTileOwnersUpToDate()) << "nobody reads tile owners while no hero can be recruited";

	setGold(10000);
	CSimpleArmy army;
	gameState()->heroesPool->setHeroForPlayer(PLAYER, TavernHeroSlot::NATIVE, HeroTypeID(1), army, TavernSlotRole::FULL_ARMY, false);
	ASSERT_TRUE(ai.heroManager->canRecruitHero(town));
	NK2AI::NullkillerTestAccess::prepareState(ai);
	EXPECT_TRUE(ai.dangerHitMap->isTileOwnersUpToDate());
	EXPECT_EQ(ai.dangerHitMap->getClosestTown(town->visitablePos()), town);
}
