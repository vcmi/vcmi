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

TEST_F(OwnerTurnBonusTest, moraleOfArmyIsUpdatedWhenTroopMixingExpires)
{
	startTestGame();

	const auto * player = gameState->getPlayerState(PlayerColor(0));
	ASSERT_FALSE(player->getHeroes().empty());
	auto * hero = gameState->getHero(player->getHeroes().front()->id);

	hero->clearSlots();
	hero->setCreature(SlotID(0), CreatureID::ARCHER, 1); // good
	hero->setCreature(SlotID(1), CreatureID::IMP, 1); // evil

	const auto moraleFromArmy = [hero]()
	{
		return hero->valOfBonuses(Selector::type()(BonusType::MORALE).And(Selector::sourceType()(BonusSource::ARMY)));
	};
	EXPECT_EQ(moraleFromArmy(), 0);

	for(auto alignment : {EAlignment::GOOD, EAlignment::EVIL})
		hero->addNewBonus(std::make_shared<Bonus>(BonusDuration::ONE_DAY, BonusType::ALIGNMENT_MIX, BonusSource::OTHER, 0, BonusSourceID(), BonusCustomSubtype::alignment(alignment)));
	hero->updateMoraleBonusFromArmy();
	ASSERT_EQ(moraleFromArmy(), 1);

	NewTurn newTurn;
	newTurn.day = gameState->day + 1;
	gameEventCallback->sendAndApply(newTurn);
	EXPECT_FALSE(hero->hasTroopMixingBonus());
	EXPECT_EQ(moraleFromArmy(), 0);
}
