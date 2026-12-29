/*
 * MaxHealthChangeTest.cpp, part of VCMI engine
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
#include "../../../lib/bonuses/Bonus.h"
#include "../../../lib/bonuses/Updaters.h"
#include "../../../lib/mapObjects/CGHeroInstance.h"
#include "../../../lib/networkPacks/SetStackEffect.h"
#include "../../../lib/networkPacks/StackLocation.h"

/// Verifies that current health is recalculated properly when STACK_HEALTH bonus is applied
class MaxHealthChangeTest : public BattleTestFixture
{
};

TEST_F(MaxHealthChangeTest, updatesCurrentHealth)
{
	startGame();
	startBattle();

	auto * healthyUnit = addStack(BattleSide::ATTACKER, CreatureID(0), BattleHex(leftHex), 1);
	auto * woundedUnit = addStack(BattleSide::ATTACKER, CreatureID(0), BattleHex(leftHex + 1), 1);
	auto * killedUnit = addStack(BattleSide::ATTACKER, CreatureID(0), BattleHex(leftHex + 2), 1);
	beginCombat();

	const int32_t maxHealth = healthyUnit->getMaxHealth();
	ASSERT_GT(maxHealth, 1);

	injure(woundedUnit, maxHealth - 1);
	ASSERT_EQ(woundedUnit->getCount(), 1);
	ASSERT_EQ(woundedUnit->getFirstHPleft(), 1);

	injure(killedUnit, maxHealth);
	EXPECT_FALSE(killedUnit->alive());

	SetStackEffect age;
	age.battleID = BattleID(0);
	Bonus ageBonus(BonusDuration::PERMANENT, BonusType::STACK_HEALTH, BonusSource::OTHER, -50, BonusSourceID());
	ageBonus.valType = BonusValueType::PERCENT_TO_ALL;
	age.toAdd.emplace_back(healthyUnit->unitId(), std::vector<Bonus>{ageBonus});
	age.toAdd.emplace_back(woundedUnit->unitId(), std::vector<Bonus>{ageBonus});
	gameHandler->sendAndApply(age);

	EXPECT_EQ(woundedUnit->getMaxHealth(), maxHealth / 2);
	EXPECT_TRUE(woundedUnit->alive());
	ASSERT_EQ(woundedUnit->getCount(), 1);
	ASSERT_EQ(woundedUnit->getFirstHPleft(), 1);

	EXPECT_EQ(healthyUnit->getMaxHealth(), maxHealth / 2);
	EXPECT_EQ(healthyUnit->getCount(), 1);
	ASSERT_EQ(healthyUnit->getFirstHPleft(), maxHealth / 2);

	SetStackEffect bonusHealth;
	bonusHealth.battleID = BattleID(0);
	Bonus healthBonus(BonusDuration::PERMANENT, BonusType::STACK_HEALTH, BonusSource::OTHER, 2, BonusSourceID());
	healthBonus.valType = BonusValueType::ADDITIVE_VALUE;
	bonusHealth.toAdd.emplace_back(healthyUnit->unitId(), std::vector<Bonus>{healthBonus});
	bonusHealth.toAdd.emplace_back(woundedUnit->unitId(), std::vector<Bonus>{healthBonus});
	bonusHealth.toAdd.emplace_back(killedUnit->unitId(), std::vector<Bonus>{healthBonus});
	gameHandler->sendAndApply(bonusHealth);

	EXPECT_EQ(woundedUnit->getMaxHealth(), maxHealth / 2 + 1);
	EXPECT_TRUE(woundedUnit->alive());
	ASSERT_EQ(woundedUnit->getCount(), 1);
	ASSERT_EQ(woundedUnit->getFirstHPleft(), 2);

	EXPECT_EQ(healthyUnit->getMaxHealth(), maxHealth / 2 + 1);
	EXPECT_EQ(healthyUnit->getCount(), 1);
	ASSERT_EQ(healthyUnit->getFirstHPleft(), maxHealth / 2 + 1);

	EXPECT_FALSE(killedUnit->alive());
}

TEST_F(MaxHealthChangeTest, erasingStackUpdatesBonusesThatCountArmySize)
{
	startGame();

	auto * hero = attackerSideHero;
	hero->clearSlots();
	hero->setCreature(SlotID(0), CreatureID(0), 10);
	hero->setCreature(SlotID(1), CreatureID(0), 5);

	auto bonus = std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::STACK_HEALTH, BonusSource::OTHER, 1, BonusSourceID());
	auto updater = std::make_shared<TimesArmySizeUpdater>();
	updater->minimum = 0;
	updater->maximum = 100;
	updater->stepSize = 1;
	bonus->updater = updater;
	hero->addNewBonus(bonus);

	startBattle();
	const auto units = battle()->battleGetStacksIf([base = hero->getStackPtr(SlotID(0))](const CStack * stack)
	{
		return stack->base == base;
	});
	ASSERT_EQ(units.size(), 1);
	const auto * unit = units.front();
	const int32_t healthWithBothStacks = unit->getMaxHealth();

	// Unit health is recalculated while the stack is being detached from the army
	gameHandler->eraseStack(StackLocation(hero->id, SlotID(1)), true);
	EXPECT_EQ(unit->getMaxHealth(), healthWithBothStacks - 5);
}
