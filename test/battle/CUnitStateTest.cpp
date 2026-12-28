/*
 * CUnitStateTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "mock/InitiativeModuleGuard.h"
#include "mock/mock_BonusBearer.h"
#include "mock/mock_UnitInfo.h"
#include "mock/mock_UnitEnvironment.h"
#include "../../lib/battle/CUnitState.h"
#include "../../lib/CCreatureHandler.h"

namespace test
{
using namespace ::testing;

static const int32_t DEFAULT_HP = 123;
static const int32_t DEFAULT_AMOUNT = 100;
static const int32_t DEFAULT_SPEED = 10;
static const BattleHex DEFAULT_POSITION = BattleHex(5, 5);
static const int DEFAULT_ATTACK = 58;
static const int DEFAULT_DEFENCE = 63;

class UnitStateTest : public Test
{
public:
	UnitInfoMock infoMock;
	UnitEnvironmentMock envMock;
	BonusBearerMock bonusMock;

	const CCreature * pikeman;

	battle::CUnitStateDetached subject;

	bool hasAmmoCart;

	UnitStateTest()
		:infoMock(),
		envMock(),
		bonusMock(),
		subject(&infoMock, &bonusMock),
		hasAmmoCart(false)
	{
		pikeman = CreatureID(0).toCreature();
	}

	void setDefaultExpectations()
	{
		bonusMock.addNewBonus(std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::STACKS_SPEED, BonusSource::CREATURE_ABILITY, DEFAULT_SPEED, BonusSourceID()));

		bonusMock.addNewBonus(std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::PRIMARY_SKILL, BonusSource::CREATURE_ABILITY, DEFAULT_ATTACK, BonusSourceID(), BonusSubtypeID(PrimarySkill::ATTACK)));
		bonusMock.addNewBonus(std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::PRIMARY_SKILL, BonusSource::CREATURE_ABILITY, DEFAULT_DEFENCE, BonusSourceID(), BonusSubtypeID(PrimarySkill::DEFENSE)));

		bonusMock.addNewBonus(std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::STACK_HEALTH, BonusSource::CREATURE_ABILITY, DEFAULT_HP, BonusSourceID()));

		EXPECT_CALL(infoMock, unitBaseAmount()).WillRepeatedly(Return(DEFAULT_AMOUNT));
		EXPECT_CALL(infoMock, unitType()).WillRepeatedly(Return(pikeman));

		EXPECT_CALL(envMock, unitHasAmmoCart(_)).WillRepeatedly(Return(hasAmmoCart));
	}

	void makeShooter(int32_t ammo)
	{
		bonusMock.addNewBonus(std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::SHOOTER, BonusSource::CREATURE_ABILITY, 1, BonusSourceID()));
		bonusMock.addNewBonus(std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::SHOTS, BonusSource::CREATURE_ABILITY, ammo, BonusSourceID()));
	}

	void initUnit()
	{
		subject.localInit(&envMock);
		subject.position = DEFAULT_POSITION;
	}
};

TEST_F(UnitStateTest, initialRegular)
{
	setDefaultExpectations();
	initUnit();

	EXPECT_TRUE(subject.alive());
	EXPECT_TRUE(subject.ableToRetaliate());
	EXPECT_FALSE(subject.isGhost());
	EXPECT_FALSE(subject.isDead());
	EXPECT_FALSE(subject.isTurret());
	EXPECT_TRUE(subject.isValidTarget(true));
	EXPECT_TRUE(subject.isValidTarget(false));

	EXPECT_FALSE(subject.isClone());
	EXPECT_FALSE(subject.hasClone());

	EXPECT_FALSE(subject.canCast());
	EXPECT_FALSE(subject.isCaster());
	EXPECT_FALSE(subject.canShoot());
	EXPECT_FALSE(subject.isShooter());

	EXPECT_EQ(subject.getCount(), DEFAULT_AMOUNT);
	EXPECT_EQ(subject.getFirstHPleft(), DEFAULT_HP);
	EXPECT_EQ(subject.getKilled(), 0);
	EXPECT_EQ(subject.getAvailableHealth(), DEFAULT_HP * DEFAULT_AMOUNT);
	EXPECT_EQ(subject.getTotalHealth(), subject.getAvailableHealth());

	EXPECT_EQ(subject.getPosition(), DEFAULT_POSITION);

	EXPECT_EQ(subject.getInitiative(), DEFAULT_SPEED);
	EXPECT_EQ(subject.getInitiative(123456), DEFAULT_SPEED);

	EXPECT_TRUE(subject.canMove());
	EXPECT_TRUE(subject.canMove(123456));
	EXPECT_FALSE(subject.defended());
	EXPECT_FALSE(subject.defended(123456));
	EXPECT_FALSE(subject.moved());
	EXPECT_FALSE(subject.moved(123456));
	EXPECT_TRUE(subject.willMove());
	EXPECT_TRUE(subject.willMove(123456));
	EXPECT_FALSE(subject.waited());
	EXPECT_FALSE(subject.waited(123456));

	EXPECT_EQ(subject.getTotalAttacks(true), 1);
	EXPECT_EQ(subject.getTotalAttacks(false), 1);
}

TEST_F(UnitStateTest, canShoot)
{
	setDefaultExpectations();
	makeShooter(1);
	initUnit();

	EXPECT_FALSE(subject.canCast());
	EXPECT_FALSE(subject.isCaster());
	EXPECT_TRUE(subject.canShoot());
	EXPECT_TRUE(subject.isShooter());

	subject.afterAttack(true, false);

	EXPECT_FALSE(subject.canShoot());
	EXPECT_TRUE(subject.isShooter());
}

TEST_F(UnitStateTest, canShootWithAmmoCart)
{
	hasAmmoCart = true;
	setDefaultExpectations();
	makeShooter(1);
	initUnit();

	EXPECT_FALSE(subject.canCast());
	EXPECT_FALSE(subject.isCaster());
	EXPECT_TRUE(subject.canShoot());
	EXPECT_TRUE(subject.isShooter());

	subject.afterAttack(true, false);

	EXPECT_TRUE(subject.canShoot());
	EXPECT_TRUE(subject.isShooter());
}

TEST_F(UnitStateTest, getAttack)
{
	setDefaultExpectations();

	EXPECT_EQ(subject.getAttack(false), DEFAULT_ATTACK);
	EXPECT_EQ(subject.getAttack(true), DEFAULT_ATTACK);
}

TEST_F(UnitStateTest, getDefense)
{
	setDefaultExpectations();

	EXPECT_EQ(subject.getDefense(false), DEFAULT_DEFENCE);
	EXPECT_EQ(subject.getDefense(true), DEFAULT_DEFENCE);
}

// Frenzy no longer moves these two - what it converts depends on the unit being attacked, so it is
// resolved by the damage calculator and covered by DamageCalculatorTest.

TEST_F(UnitStateTest, additionalAttack)
{
	setDefaultExpectations();

	{
		auto bonus = std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::ADDITIONAL_ATTACK, BonusSource::SPELL_EFFECT, 41, BonusSourceID());

		bonusMock.addNewBonus(bonus);
	}

	EXPECT_EQ(subject.getTotalAttacks(false), 42);
	EXPECT_EQ(subject.getTotalAttacks(true), 42);
}

TEST_F(UnitStateTest, additionalMeleeAttack)
{
	setDefaultExpectations();

	{
		auto bonus = std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::ADDITIONAL_ATTACK, BonusSource::SPELL_EFFECT, 41, BonusSourceID());
		bonus->effectRange = BonusLimitEffect::ONLY_MELEE_FIGHT;

		bonusMock.addNewBonus(bonus);
	}

	EXPECT_EQ(subject.getTotalAttacks(false), 42);
	EXPECT_EQ(subject.getTotalAttacks(true), 1);
}

TEST_F(UnitStateTest, hypnotized)
{
	setDefaultExpectations();

	{
		auto bonus = std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::HYPNOTIZED, BonusSource::SPELL_EFFECT, 41, BonusSourceID());

		bonusMock.addNewBonus(bonus);
	}

	EXPECT_TRUE(subject.isHypnotized());
}

TEST_F(UnitStateTest, additionalRangedAttack)
{
	setDefaultExpectations();

	{
		auto bonus = std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::ADDITIONAL_ATTACK, BonusSource::SPELL_EFFECT, 41, BonusSourceID());
		bonus->effectRange = BonusLimitEffect::ONLY_DISTANCE_FIGHT;

		bonusMock.addNewBonus(bonus);
	}

	EXPECT_EQ(subject.getTotalAttacks(false), 1);
	EXPECT_EQ(subject.getTotalAttacks(true), 42);
}

TEST_F(UnitStateTest, getMinDamage)
{
	setDefaultExpectations();

	{
		auto bonus = std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::CREATURE_DAMAGE, BonusSource::SPELL_EFFECT, 30, BonusSourceID(), BonusCustomSubtype::creatureDamageBoth);
		bonusMock.addNewBonus(bonus);

		bonus = std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::CREATURE_DAMAGE, BonusSource::SPELL_EFFECT, -20, BonusSourceID(), BonusCustomSubtype::creatureDamageMin);
		bonus->effectRange = BonusLimitEffect::ONLY_DISTANCE_FIGHT;
		bonusMock.addNewBonus(bonus);

		bonus = std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::CREATURE_DAMAGE, BonusSource::SPELL_EFFECT, -10, BonusSourceID(), BonusCustomSubtype::creatureDamageMin);
		bonus->effectRange = BonusLimitEffect::ONLY_MELEE_FIGHT;
		bonusMock.addNewBonus(bonus);

	}

	EXPECT_EQ(subject.getMinDamage(false), 20);
	EXPECT_EQ(subject.getMinDamage(true), 10);
}

TEST_F(UnitStateTest, getMaxDamage)
{
	setDefaultExpectations();

	{
		auto bonus = std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::CREATURE_DAMAGE, BonusSource::SPELL_EFFECT, 30, BonusSourceID(), BonusCustomSubtype::creatureDamageBoth);
		bonusMock.addNewBonus(bonus);

		bonus = std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::CREATURE_DAMAGE, BonusSource::SPELL_EFFECT, -20, BonusSourceID(), BonusCustomSubtype::creatureDamageMax);
		bonus->effectRange = BonusLimitEffect::ONLY_DISTANCE_FIGHT;
		bonusMock.addNewBonus(bonus);

		bonus = std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::CREATURE_DAMAGE, BonusSource::SPELL_EFFECT, -10, BonusSourceID(), BonusCustomSubtype::creatureDamageMax);
		bonus->effectRange = BonusLimitEffect::ONLY_MELEE_FIGHT;
		bonusMock.addNewBonus(bonus);
	}

	EXPECT_EQ(subject.getMaxDamage(false), 20);
	EXPECT_EQ(subject.getMaxDamage(true), 10);
}

TEST_F(UnitStateTest, damageNeverNegative)
{
	setDefaultExpectations();

	// two reductions summing past -100% would otherwise give negative damage with min above max
	bonusMock.addNewBonus(std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::CREATURE_DAMAGE, BonusSource::SPELL_EFFECT, 30, BonusSourceID(), BonusCustomSubtype::creatureDamageMin));
	bonusMock.addNewBonus(std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::CREATURE_DAMAGE, BonusSource::SPELL_EFFECT, 50, BonusSourceID(), BonusCustomSubtype::creatureDamageMax));

	for(int reduction : {-100, -15})
	{
		auto bonus = std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::CREATURE_DAMAGE, BonusSource::SPELL_EFFECT, reduction, BonusSourceID(), BonusCustomSubtype::creatureDamageBoth);
		bonus->valType = BonusValueType::PERCENT_TO_ALL;
		bonusMock.addNewBonus(bonus);
	}

	EXPECT_EQ(subject.getMinDamage(false), 0);
	EXPECT_EQ(subject.getMaxDamage(false), 0);
}

TEST_F(UnitStateTest, retaliationAfterBeingAttacked)
{
	setDefaultExpectations();
	initUnit();

	// petrification blocks retaliation only until the unit is attacked
	auto petrified = std::make_shared<Bonus>(BonusDuration::UNTIL_BEING_ATTACKED | BonusDuration::N_TURNS, BonusType::NO_RETALIATION, BonusSource::SPELL_EFFECT, 0, BonusSourceID());
	bonusMock.addNewBonus(petrified);

	EXPECT_FALSE(subject.ableToRetaliate());
	EXPECT_TRUE(subject.ableToRetaliateAfterBeingAttacked());

	auto permanent = std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::NO_RETALIATION, BonusSource::CREATURE_ABILITY, 0, BonusSourceID());
	bonusMock.addNewBonus(permanent);

	EXPECT_FALSE(subject.ableToRetaliateAfterBeingAttacked());
}

TEST_F(UnitStateTest, noRetaliationAfterBeingAttackedWhenAlreadyUsed)
{
	setDefaultExpectations();
	initUnit();

	subject.counterAttacks.use();

	auto petrified = std::make_shared<Bonus>(BonusDuration::UNTIL_BEING_ATTACKED | BonusDuration::N_TURNS, BonusType::NO_RETALIATION, BonusSource::SPELL_EFFECT, 0, BonusSourceID());
	bonusMock.addNewBonus(petrified);

	EXPECT_FALSE(subject.ableToRetaliateAfterBeingAttacked());
}

/// Common part of initiative tests: adds bonus to tested unit
class UnitInitiativeTest : public UnitStateTest
{
public:
	void addBonus(BonusType type, BonusSource source, int value)
	{
		bonusMock.addNewBonus(std::make_shared<Bonus>(BonusDuration::PERMANENT, type, source, value, BonusSourceID()));
	}

	void addTimedBonus(BonusType type, int value, int turns)
	{
		auto bonus = std::make_shared<Bonus>(BonusDuration::N_TURNS, type, BonusSource::SPELL_EFFECT, value, BonusSourceID());
		bonus->turnsRemain = turns;
		bonusMock.addNewBonus(bonus);
	}

	/// Unit state and generic creature code must agree with each other
	void expectInitiative(int turn, int expected)
	{
		EXPECT_EQ(subject.getInitiative(turn), expected);
		EXPECT_EQ(subject.ACreature::getInitiative(turn), expected);
	}
};

// guard is the first base, so module is active before unit is constructed
class UnitInitiativeModuleTest : private InitiativeModuleGuard, public UnitInitiativeTest
{
};

TEST_F(UnitInitiativeTest, disabledModuleIgnoresInitiative)
{
	setDefaultExpectations();
	initUnit();
	addBonus(BonusType::STACKS_INITIATIVE, BonusSource::CREATURE_ABILITY, 20);
	addBonus(BonusType::STACKS_INITIATIVE, BonusSource::HERO_SPECIAL, 1);

	expectInitiative(0, DEFAULT_SPEED);
	expectInitiative(1, DEFAULT_SPEED);
}

TEST_F(UnitInitiativeModuleTest, unitWithoutInitiativeUsesCurrentSpeed)
{
	setDefaultExpectations();
	initUnit();
	expectInitiative(0, DEFAULT_SPEED);

	addTimedBonus(BonusType::STACKS_SPEED, 5, 1);
	expectInitiative(0, DEFAULT_SPEED + 5);
	expectInitiative(1, DEFAULT_SPEED);
}

TEST_F(UnitInitiativeModuleTest, unitWithoutInitiativeIgnoresInitiativeBonuses)
{
	setDefaultExpectations();
	initUnit();
	for(auto source : {BonusSource::TERRAIN_NATIVE, BonusSource::HERO_SPECIAL})
	{
		addBonus(BonusType::STACKS_SPEED, source, 1);
		addBonus(BonusType::STACKS_INITIATIVE, source, 1);
	}

	expectInitiative(0, DEFAULT_SPEED + 2);
	expectInitiative(1, DEFAULT_SPEED + 2);
}

TEST_F(UnitInitiativeModuleTest, unitWithOwnInitiativeIgnoresSpeed)
{
	setDefaultExpectations();
	initUnit();
	addBonus(BonusType::STACKS_INITIATIVE, BonusSource::CREATURE_ABILITY, 4);
	addBonus(BonusType::STACKS_INITIATIVE, BonusSource::TERRAIN_NATIVE, 1);
	addTimedBonus(BonusType::STACKS_SPEED, 5, 1);

	expectInitiative(0, 5);
	expectInitiative(1, 5);
}

}
