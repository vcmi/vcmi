/*
 * UnitLimitTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "BattleTestFixture.h"

#include "../../../lib/GameLibrary.h"
#include "../../../lib/GameSettings.h"

/// Summon and clone fail once the side has the maximum number of units, dead ones included, as in H3
class UnitLimitTest : public BattleTestFixture
{
public:
	void setLimit(int limit)
	{
		auto * settings = const_cast<GameSettings *>(dynamic_cast<const GameSettings *>(LIBRARY->engineSettings()));
		settings->addOverride(EGameSettings::COMBAT_MAX_UNITS_PER_SIDE, JsonNode(limit));
	}

	void TearDown() override
	{
		setLimit(0);
		BattleTestFixture::TearDown();
	}

	int unitsOf(BattleSide side) const
	{
		return std::ranges::count_if(battle()->stacks, [side](const auto & stack){ return stack->unitSide() == side && !stack->isGhost(); });
	}
};

TEST_F(UnitLimitTest, SummonFailsOnceSideIsFull)
{
	startGame();
	startBattle();
	const SpellID summon = spellByName("vcmi-test:testSummonSameUnit");
	teachSpell(attackerSideHero, summon);
	beginCombat();

	const int units = unitsOf(BattleSide::ATTACKER);
	setLimit(units);
	EXPECT_FALSE(castAsHero(attackerSideHero, summon, battle::Target{}));
	EXPECT_EQ(unitsOf(BattleSide::ATTACKER), units);

	setLimit(units + 1);
	EXPECT_TRUE(castAsHero(attackerSideHero, summon, battle::Target{}));
	EXPECT_EQ(unitsOf(BattleSide::ATTACKER), units + 1);
}

TEST_F(UnitLimitTest, FullSideCanStillReinforceItsSummonedUnit)
{
	startGame();
	startBattle();
	const SpellID summon = spellByName("vcmi-test:testSummonSameUnit");
	teachSpell(attackerSideHero, summon);
	beginCombat();

	ASSERT_TRUE(castAsHero(attackerSideHero, summon, battle::Target{}));
	const int units = unitsOf(BattleSide::ATTACKER);
	setLimit(units);
	endRound();

	EXPECT_TRUE(castAsHero(attackerSideHero, summon, battle::Target{})) << "summoned elementals are reinforced without adding a unit";
	EXPECT_EQ(unitsOf(BattleSide::ATTACKER), units);
}

TEST_F(UnitLimitTest, DeadUnitsKeepTheirPlace)
{
	startGame();
	startBattle();
	CStack * pikemen = addStack(BattleSide::ATTACKER, CreatureID(0), BattleHex(leftHex), 10);
	beginCombat();

	injure(pikemen, pikemen->getTotalHealth());
	ASSERT_FALSE(pikemen->alive());

	setLimit(unitsOf(BattleSide::ATTACKER));
	EXPECT_FALSE(battle()->battleCanAddUnit(BattleSide::ATTACKER));
	EXPECT_TRUE(battle()->battleCanAddUnit(BattleSide::DEFENDER));
}

/// Demons replace the corpse, so the limit does not apply even if the side started above it
TEST_F(UnitLimitTest, DemonsReplaceCorpseOnFullSide)
{
	startGame();
	startBattle();
	CStack * corpse = addStack(BattleSide::ATTACKER, CreatureID(0), BattleHex(leftHex), 100);
	CStack * pitLord = addStack(BattleSide::ATTACKER, creatureByName("core:pitLord"), BattleHex(3, 3), 50);
	beginCombat();
	injure(corpse, corpse->getTotalHealth());

	const int units = unitsOf(BattleSide::ATTACKER);
	setLimit(units - 1);
	EXPECT_TRUE(castAsUnit(pitLord, spellByName("core:summonDemons"), corpse->getPosition()));
	EXPECT_TRUE(corpse->isGhost());
	EXPECT_EQ(unitsOf(BattleSide::ATTACKER), units);
}

TEST_F(UnitLimitTest, CloneFailsOnceSideIsFull)
{
	startGame();
	startBattle();
	CStack * pikemen = addStack(BattleSide::ATTACKER, CreatureID(0), BattleHex(leftHex), 10);
	teachSpell(attackerSideHero, SpellID::CLONE);
	beginCombat();

	const int units = unitsOf(BattleSide::ATTACKER);
	setLimit(units);
	EXPECT_FALSE(castAsHero(attackerSideHero, SpellID::CLONE, pikemen));
	EXPECT_EQ(unitsOf(BattleSide::ATTACKER), units);

	setLimit(0);
	EXPECT_TRUE(castAsHero(attackerSideHero, SpellID::CLONE, pikemen));
	EXPECT_EQ(unitsOf(BattleSide::ATTACKER), units + 1);
}
