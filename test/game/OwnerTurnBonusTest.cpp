/*
 * OwnerTurnBonusTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "GameStateTest.h"

#include "../../lib/CPlayerState.h"
#include "../../lib/bonuses/Bonus.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/networkPacks/PacksForClient.h"

class OwnerTurnBonusTest : public GameStateTest
{
};

TEST_F(OwnerTurnBonusTest, bonusExpiresOnlyOnOwnersTurn)
{
	startTestGame();

	const auto * player = gameState->getPlayerState(PlayerColor(0));
	ASSERT_FALSE(player->getHeroes().empty());
	auto * hero = gameState->getHero(player->getHeroes().front()->id);

	hero->addNewBonus(std::make_shared<Bonus>(BonusDuration::UNTIL_OWNER_TURN, BonusType::DISGUISED, BonusSource::OTHER, 1, BonusSourceID()));
	ASSERT_TRUE(hero->hasBonusOfType(BonusType::DISGUISED));

	ExpireOwnerTurnBonuses otherPlayer;
	otherPlayer.player = PlayerColor(1);
	gameEventCallback->sendAndApply(otherPlayer);
	EXPECT_TRUE(hero->hasBonusOfType(BonusType::DISGUISED));

	ExpireOwnerTurnBonuses owner;
	owner.player = PlayerColor(0);
	gameEventCallback->sendAndApply(owner);
	EXPECT_FALSE(hero->hasBonusOfType(BonusType::DISGUISED));
}
