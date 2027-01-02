/*
 * BattleEvaluatorTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../server/battles/BattleTestFixture.h"

#include "AI/BattleAI/BattleEvaluator.h"
#include "lib/GameLibrary.h"
#include "lib/ObstacleHandler.h"
#include "lib/battle/BattleAction.h"
#include "lib/battle/CObstacleInstance.h"
#include "lib/battle/CPlayerBattleCallback.h"
#include "lib/callback/CBattleCallback.h"
#include "server/CGameHandler.h"

namespace test
{
class BattleEvaluatorTest : public BattleTestFixture
{
public:
	void SetUp() override
	{
		BattleTestFixture::SetUp();
		startGame();
		startBattle();
		battle()->stacks.clear();
	}

	/// Snapshots the battle as BattleAI of the defending player sees it
	void evaluateAsDefender()
	{
		callback = std::make_shared<CBattleCallback>(defenderSideHero->getOwner(), nullptr);
		callback->onBattleStarted(battle());
		hypotheticalBattle = std::make_shared<HypotheticBattle>(gameHandler.get(), callback->getBattle(BattleID(0)));
		damageCache.buildDamageCache(hypotheticalBattle, BattleSide::DEFENDER);
	}

	BattleAction moveTowards(
		const CStack * stack,
		const BattleHexArray & movementTargets,
		const BattleHexArray & finalDestinationHexes)
	{
		evaluateAsDefender();
		PotentialTargets targets(stack, damageCache, hypotheticalBattle);
		BattleEvaluator evaluator(gameHandler, callback, hypotheticalBattle, damageCache, stack,
			defenderSideHero->getOwner(), BattleID(0), BattleSide::DEFENDER, 1.0f, BattleAISettings());

		return evaluator.goTowardsNearest(stack, movementTargets, targets, finalDestinationHexes);
	}

	BattleAction moveTowards(const CStack * stack, const CStack * target)
	{
		auto primaryTargetHexes = target->getAttackableHexes(stack);
		return moveTowards(stack, primaryTargetHexes, primaryTargetHexes);
	}

	AttackPossibility evaluateMelee(const CStack * attacker, const CStack * defender, BattleHex from)
	{
		evaluateAsDefender();
		return AttackPossibility::evaluate(BattleAttackInfo(attacker, defender, 0, false), from, damageCache, hypotheticalBattle);
	}

	void addObstacle()
	{
		const auto * obstacleInfo = LIBRARY->obstacles()->getByName("core:12");
		ASSERT_NE(obstacleInfo, nullptr);

		auto obstacle = std::make_shared<CObstacleInstance>();
		obstacle->ID = obstacleInfo->obstacle.getNum(); // ObDtS03: dead tree and rocks
		obstacle->pos = BattleHex(9, 6);
		battle()->obstacles.push_back(obstacle);
	}

	std::shared_ptr<CBattleCallback> callback;
	std::shared_ptr<HypotheticBattle> hypotheticalBattle;
	DamageCache damageCache;
};

TEST_F(BattleEvaluatorTest, HypnotizedUnitGoesForItsFormerAllies)
{
	auto * elf = addStack(BattleSide::DEFENDER, creatureByName("core:woodElf"), BattleHex(14, 8), 30);
	addStack(BattleSide::ATTACKER, creatureByName("core:griffin"), BattleHex(9, 5), 5);
	auto * behemoth = addStack(BattleSide::DEFENDER, creatureByName("core:behemoth"), BattleHex(10, 5), 3);
	hypnotize(behemoth);

	// BattleAI of the attacking player controls the hypnotized behemoth
	callback = std::make_shared<CBattleCallback>(attackerSideHero->getOwner(), nullptr);
	callback->onBattleStarted(battle());
	hypotheticalBattle = std::make_shared<HypotheticBattle>(gameHandler.get(), callback->getBattle(BattleID(0)));
	damageCache.buildDamageCache(hypotheticalBattle, BattleSide::ATTACKER);
	BattleEvaluator evaluator(gameHandler, callback, hypotheticalBattle, damageCache, behemoth,
		attackerSideHero->getOwner(), BattleID(0), BattleSide::ATTACKER, 1.0f, BattleAISettings());

	BattleAction action = evaluator.selectStackAction(behemoth);

	ASSERT_EQ(action.actionType, BattleActionID::MELEE_ATTACK);
	EXPECT_EQ(action.target[1].hexValue, elf->getPosition());
}

TEST_F(BattleEvaluatorTest, UnitLookupFindsStateOfInnermostBattleThatChangedIt)
{
	auto * elf = addStack(BattleSide::DEFENDER, creatureByName("core:woodElf"), BattleHex(14, 8), 30);
	auto * griffin = addStack(BattleSide::ATTACKER, creatureByName("core:griffin"), BattleHex(9, 5), 5);
	auto * behemoth = addStack(BattleSide::DEFENDER, creatureByName("core:behemoth"), BattleHex(10, 5), 3);
	evaluateAsDefender();

	auto nested = std::make_shared<HypotheticBattle>(gameHandler.get(), hypotheticalBattle);
	const auto outerElf = hypotheticalBattle->getForUpdate(elf->unitId());
	const auto innerGriffin = nested->getForUpdate(griffin->unitId());

	EXPECT_EQ(nested->battleGetUnitByID(elf->unitId()), outerElf.get());
	EXPECT_EQ(nested->battleGetUnitByID(griffin->unitId()), innerGriffin.get());
	EXPECT_EQ(hypotheticalBattle->battleGetUnitByID(griffin->unitId()), callback->getBattle(BattleID(0))->battleGetUnitByID(griffin->unitId()));
	EXPECT_EQ(nested->battleGetUnitByID(behemoth->unitId()), callback->getBattle(BattleID(0))->battleGetUnitByID(behemoth->unitId()));
	EXPECT_EQ(nested->battleGetUnitByID(12345), nullptr);
}

TEST_F(BattleEvaluatorTest, AttacksSuitableTargetOnWayToMovementWaypoint)
{
	auto * elf = addStack(BattleSide::ATTACKER, creatureByName("core:woodElf"), BattleHex(1, 8), 30);
	auto * griffin = addStack(BattleSide::ATTACKER, creatureByName("core:griffin"), BattleHex(7, 4), 1);
	auto * behemoth = addStack(BattleSide::DEFENDER, creatureByName("core:behemoth"), BattleHex(14, 5), 3);

	addObstacle();

	BattleHex movementWaypoint(9, 7);
	BattleHexArray movementWaypoints{movementWaypoint};
	auto reachability = battle()->getReachability(behemoth);
	ASSERT_EQ(reachability.distances[movementWaypoint.toInt()], behemoth->getMovementRange(0));
	auto action = moveTowards(behemoth, movementWaypoints, elf->getAttackableHexes(behemoth));

	ASSERT_EQ(action.actionType, BattleActionID::MELEE_ATTACK);
	ASSERT_EQ(action.target.size(), 2);
	EXPECT_EQ(action.target[1].hexValue, griffin->getPosition());
}

TEST_F(BattleEvaluatorTest, SkipsTargetIfAttackWouldDelayPrimaryTarget)
{
	auto * elf = addStack(BattleSide::ATTACKER, creatureByName("core:woodElf"), BattleHex(2, 7), 30);
	addStack(BattleSide::ATTACKER, creatureByName("core:griffin"), BattleHex(13, 1), 1);
	auto * behemoth = addStack(BattleSide::DEFENDER, creatureByName("core:behemoth"), BattleHex(13, 5), 3);

	auto action = moveTowards(behemoth, elf);

	EXPECT_EQ(action.actionType, BattleActionID::MOVE);
}

TEST_F(BattleEvaluatorTest, SkipsUnprofitableTargetWithoutDelayingPrimaryTarget)
{
	auto * elf = addStack(BattleSide::ATTACKER, creatureByName("core:woodElf"), BattleHex(1, 8), 30);
	addStack(BattleSide::ATTACKER, creatureByName("core:angel"), BattleHex(7, 4), 20);
	auto * behemoth = addStack(BattleSide::DEFENDER, creatureByName("core:behemoth"), BattleHex(14, 5), 3);

	addObstacle();

	BattleHexArray movementWaypoints{BattleHex(9, 7)};
	auto action = moveTowards(behemoth, movementWaypoints, elf->getAttackableHexes(behemoth));

	EXPECT_EQ(action.actionType, BattleActionID::MOVE);
}

TEST_F(BattleEvaluatorTest, EnemyOnlyAreaAttackDoesNotDamageAnAlly)
{
	const auto * enemy = addStack(BattleSide::ATTACKER, creatureByName("core:peasant"), BattleHex(7, 5), 100);
	const auto * hydra = addStack(BattleSide::DEFENDER, creatureByName("core:hydra"), BattleHex(8, 5), 10);
	const auto * ally = addStack(BattleSide::DEFENDER, creatureByName("core:peasant"), BattleHex(8, 4), 100);

	auto attack = evaluateMelee(hydra, enemy, hydra->getPosition());
	EXPECT_GT(attack.defenderDamageReduce, 0);
	EXPECT_EQ(attack.collateralDamageReduce, 0);
	EXPECT_FALSE(vstd::contains_if(attack.affectedUnits, [ally](const auto & unit)
	{
		return unit->unitId() == ally->unitId();
	}));
}

TEST_F(BattleEvaluatorTest, DragonBreathStillDamagesAnAllyBehindTheTarget)
{
	const auto * enemy = addStack(BattleSide::ATTACKER, creatureByName("core:peasant"), BattleHex(7, 5), 100);
	addStack(BattleSide::DEFENDER, creatureByName("core:peasant"), BattleHex(6, 5), 100);
	const auto * dragon = addStack(BattleSide::DEFENDER, creatureByName("core:blackDragon"), BattleHex(8, 5), 3);

	auto attack = evaluateMelee(dragon, enemy, dragon->getPosition());
	EXPECT_GT(attack.collateralDamageReduce, 0);
}

TEST_F(BattleEvaluatorTest, NestedDamageCacheEstimatesOnlyChangedUnitsAgain)
{
	auto * ours = addStack(BattleSide::DEFENDER, creatureByName("core:swordsman"), BattleHex(14, 5), 20);
	auto * changed = addStack(BattleSide::ATTACKER, creatureByName("core:griffin"), BattleHex(1, 3), 10);
	auto * untouched = addStack(BattleSide::ATTACKER, creatureByName("core:griffin"), BattleHex(1, 7), 10);
	evaluateAsDefender();

	const std::vector<Bonus> attackBonus = {Bonus(BonusDuration::PERMANENT, BonusType::PRIMARY_SKILL, BonusSource::OTHER, 20, BonusSourceID(), BonusSubtypeID(PrimarySkill::ATTACK))};
	auto state = std::make_shared<HypotheticBattle>(gameHandler.get(), hypotheticalBattle);
	state->getForUpdate(changed->unitId())->addUnitBonus(attackBonus);
	// changed after the parent cache was built, but not in the nested battle, so its damage must be copied from the parent cache
	hypotheticalBattle->getForUpdate(untouched->unitId())->addUnitBonus(attackBonus);

	DamageCache inner(&damageCache);
	inner.buildDamageCache(state, BattleSide::DEFENDER, true);

	const auto * oursAfter = state->battleGetUnitByID(ours->unitId());
	EXPECT_GT(inner.getDamage(state->battleGetUnitByID(changed->unitId()), oursAfter, state),
		damageCache.getDamage(changed, ours, hypotheticalBattle));
	EXPECT_EQ(inner.getDamage(state->battleGetUnitByID(untouched->unitId()), oursAfter, state),
		damageCache.getDamage(untouched, ours, hypotheticalBattle));
}

TEST_F(BattleEvaluatorTest, DoubleAttackReceivesOnlyOneRetaliation)
{
	const auto * griffins = addStack(BattleSide::ATTACKER, creatureByName("core:royalGriffin"), BattleHex(8, 5), 50);
	const auto * crusaders = addStack(BattleSide::DEFENDER, creatureByName("core:crusader"), BattleHex(9, 5), 20);
	ASSERT_EQ(crusaders->getTotalAttacks(false), 2);
	ASSERT_TRUE(griffins->hasBonusOfType(BonusType::UNLIMITED_RETALIATIONS));

	DamageEstimation retaliation;
	battle()->battleEstimateDamage(BattleAttackInfo(crusaders, griffins, 0, false), &retaliation);
	const int64_t retaliationDamage = (retaliation.damage.min + retaliation.damage.max) / 2;
	ASSERT_GT(retaliationDamage, 0);

	auto attack = evaluateMelee(crusaders, griffins, crusaders->getPosition());

	EXPECT_EQ(attack.attackerState->getAvailableHealth(), crusaders->getAvailableHealth() - retaliationDamage);
}

/// Drives the whole hero-spell decision of BattleAI and reports what it chose to cast. Spells are
/// the one part of the AI that is blind to plain damage numbers, so a scenario grants exactly one
/// spell and asks whether the AI found it worth casting at all.
class BattleEvaluatorSpellTest : public BattleEvaluatorTest
{
public:
	/// Captures the decision instead of sending it to a server, which tests do not run
	class DecisionRecorder : public CBattleCallback
	{
	public:
		using CBattleCallback::CBattleCallback;

		std::optional<BattleAction> spellAction;

		void battleMakeSpellAction(const BattleID &, const BattleAction & action) override
		{
			spellAction = action;
		}
	};

	/// Lets our hero - the one defending - cast the given spell, and nothing else
	void teachDefender(SpellID spell, int spellPower = 10)
	{
		giveArtifact(defenderSideHero, ArtifactID::SPELLBOOK, ArtifactPosition::SPELLBOOK);
		defenderSideHero->addSpellToSpellbook(spell);
		defenderSideHero->setPrimarySkill(PrimarySkill::SPELL_POWER, spellPower, ChangeValueMode::ABSOLUTE);
		defenderSideHero->setPrimarySkill(PrimarySkill::KNOWLEDGE, spellPower, ChangeValueMode::ABSOLUTE);
		defenderSideHero->mana = 9999;
	}

	/// Runs one turn of our stack exactly as BattleAI would: pick the best action first, so that a
	/// spell is only cast when it beats what the stack could do on its own, then offer the spell
	bool canBreachWalls = false;
	BattleAISettings settings;

	std::optional<BattleAction> decideSpell(const CStack * activeStack)
	{
		const auto side = activeStack->unitSide();
		const auto owner = (side == BattleSide::DEFENDER ? defenderSideHero : attackerSideHero)->getOwner();
		auto recorder = std::make_shared<DecisionRecorder>(owner, nullptr);
		recorder->onBattleStarted(battle());

		BattleEvaluator evaluator(gameHandler, recorder, activeStack, owner, BattleID(0), side, 1.0f, settings);

		evaluator.selectStackAction(activeStack);
		evaluator.attemptCastingSpell(activeStack);
		canBreachWalls = evaluator.canBreachWalls();

		return recorder->spellAction;
	}

	/// The unit a recorded spell action was aimed at
	const CStack * targetOf(const BattleAction & action) const
	{
		if(action.target.empty())
			return nullptr;

		return battle()->battleGetStackByPos(action.target.front().hexValue, true);
	}
};

TEST_F(BattleEvaluatorSpellTest, SlowsTheEnemyItIsAlreadyStandingNextTo)
{
	teachDefender(SpellID::SLOW);

	// adjacent, so that attacking is a live option and the spell has to be worth more than it.
	// A fast enemy has the most to lose from being slowed, and loses no health by it
	auto * cavalier = addStack(BattleSide::ATTACKER, creatureByName("core:cavalier"), BattleHex(7, 5), 20);
	auto * ours = addStack(BattleSide::DEFENDER, creatureByName("core:swordsman"), BattleHex(8, 5), 30);

	auto action = decideSpell(ours);

	ASSERT_TRUE(action.has_value());
	EXPECT_EQ(action->spell, SpellID(SpellID::SLOW));
	EXPECT_EQ(targetOf(*action), cavalier);
}

TEST_F(BattleEvaluatorSpellTest, HastensOwnUnitAlthoughItAddsNoDamage)
{
	teachDefender(SpellID::HASTE);

	addStack(BattleSide::ATTACKER, creatureByName("core:swordsman"), BattleHex(1, 5), 30);
	// slow enough that the walk across the field costs it a real share of the battle
	auto * ours = addStack(BattleSide::DEFENDER, creatureByName("core:zombie"), BattleHex(15, 5), 40);

	auto action = decideSpell(ours);

	ASSERT_TRUE(action.has_value());
	EXPECT_EQ(action->spell, SpellID(SpellID::HASTE));
	EXPECT_EQ(targetOf(*action), ours);
}

TEST_F(BattleEvaluatorSpellTest, SlowsTheEnemyThatIsWorthMore)
{
	teachDefender(SpellID::SLOW);

	auto * angels = addStack(BattleSide::ATTACKER, creatureByName("core:angel"), BattleHex(1, 3), 10);
	addStack(BattleSide::ATTACKER, creatureByName("core:peasant"), BattleHex(1, 7), 10);
	auto * ours = addStack(BattleSide::DEFENDER, creatureByName("core:swordsman"), BattleHex(15, 5), 30);

	auto action = decideSpell(ours);

	ASSERT_TRUE(action.has_value());
	EXPECT_EQ(targetOf(*action), angels);
}

TEST_F(BattleEvaluatorSpellTest, PrefersRestoringManyCreaturesToDamageSpell)
{
	teachDefender(SpellID::RESURRECTION);
	defenderSideHero->setSecSkillLevel(SecondarySkill::EARTH_MAGIC, 2, ChangeValueMode::ABSOLUTE);
	defenderSideHero->addSpellToSpellbook(SpellID(SpellID::MAGIC_ARROW));

	addStack(BattleSide::ATTACKER, creatureByName("core:griffin"), BattleHex(7, 5), 15);
	const auto * active = addStack(BattleSide::DEFENDER, creatureByName("core:swordsman"), BattleHex(8, 5), 40);
	auto * wounded = addStack(BattleSide::DEFENDER, creatureByName("core:peasant"), BattleHex(14, 5), 300);
	// a single survivor must not cap the value of restoring the rest, or Magic Arrow would look better
	int64_t damage = wounded->getAvailableHealth() - wounded->getMaxHealth();
	wounded->damage(damage);
	ASSERT_EQ(wounded->getCount(), 1);

	auto action = decideSpell(active);

	ASSERT_TRUE(action.has_value());
	EXPECT_EQ(action->spell, SpellID(SpellID::RESURRECTION));
	EXPECT_EQ(targetOf(*action), wounded);
}

TEST_F(BattleEvaluatorSpellTest, KeepsCastWithBestDirectEffectWhenOnlyTopCastIsEvaluated)
{
	settings.topCasts = 1;
	teachDefender(SpellID::RESURRECTION);
	defenderSideHero->setSecSkillLevel(SecondarySkill::EARTH_MAGIC, 2, ChangeValueMode::ABSOLUTE);
	defenderSideHero->addSpellToSpellbook(SpellID(SpellID::MAGIC_ARROW));

	addStack(BattleSide::ATTACKER, creatureByName("core:griffin"), BattleHex(7, 5), 15);
	const auto * active = addStack(BattleSide::DEFENDER, creatureByName("core:swordsman"), BattleHex(8, 5), 40);
	auto * wounded = addStack(BattleSide::DEFENDER, creatureByName("core:peasant"), BattleHex(14, 5), 300);
	int64_t damage = wounded->getAvailableHealth() - wounded->getMaxHealth();
	wounded->damage(damage);

	auto action = decideSpell(active);

	ASSERT_TRUE(action.has_value());
	EXPECT_EQ(action->spell, SpellID(SpellID::RESURRECTION));
}

TEST_F(BattleEvaluatorSpellTest, DeclinesUselessSpellWhenDistantShooterDoesNotConsiderWaiting)
{
	settings.waitedAttacks = 0;
	teachDefender(SpellID::PROTECTION_FROM_AIR);

	addStack(BattleSide::ATTACKER, creatureByName("core:swordsman"), BattleHex(1, 5), 60);
	auto * ours = addStack(BattleSide::DEFENDER, creatureByName("core:archer"), BattleHex(15, 5), 20);
	ASSERT_TRUE(battle()->battleHasShootingPenalty(ours, BattleHex(1, 5)));

	auto action = decideSpell(ours);

	EXPECT_FALSE(action.has_value());
}

TEST_F(BattleEvaluatorSpellTest, DeclinesUselessSpellWhenStackCannotAct)
{
	teachDefender(SpellID::PROTECTION_FROM_AIR);

	addStack(BattleSide::ATTACKER, creatureByName("core:swordsman"), BattleHex(1, 5), 30);
	auto * ours = addStack(BattleSide::DEFENDER, creatureByName("core:swordsman"), BattleHex(15, 5), 30);
	ours->addNewBonus(std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::BIND_EFFECT, BonusSource::OTHER, 0, BonusSourceID()));
	ASSERT_EQ(ours->getMovementRange(), 0);

	auto action = decideSpell(ours);

	EXPECT_FALSE(action.has_value());
}

TEST_F(BattleEvaluatorSpellTest, PrefersCheaperSpellForAnEquivalentFinishingKill)
{
	teachDefender(SpellID::IMPLOSION, 18);
	defenderSideHero->addSpellToSpellbook(SpellID(SpellID::FIREBALL));
	defenderSideHero->setSecSkillLevel(SecondarySkill::FIRE_MAGIC, 3, ChangeValueMode::ABSOLUTE);
	defenderSideHero->setSecSkillLevel(SecondarySkill::EARTH_MAGIC, 3, ChangeValueMode::ABSOLUTE);
	addStack(BattleSide::ATTACKER, creatureByName("core:zealot"), BattleHex(1, 2), 3);
	auto * ours = addStack(BattleSide::DEFENDER, creatureByName("core:devil"), BattleHex(6, 2), 1);
	int64_t damage = ours->getAvailableHealth() - 39;
	ours->damage(damage);

	auto action = decideSpell(ours);
	ASSERT_TRUE(action.has_value());
	EXPECT_EQ(action->spell, SpellID(SpellID::FIREBALL));
}

/// Tests whether attackers of a town without a catapult breach its walls with a spell
class BattleEvaluatorSiegeTest : public BattleEvaluatorSpellTest
{
public:
	void SetUp() override
	{
		BattleTestFixture::SetUp();
		startGame();
		startSiege();
		battle()->stacks.clear();
		teachSpell(attackerSideHero, SpellID::EARTHQUAKE);
	}

};

TEST_F(BattleEvaluatorSiegeTest, BreachesIntactWallsForWalkingUnits)
{
	auto * ours = addStack(BattleSide::ATTACKER, creatureByName("core:pikeman"), BattleHex(3, 5), 30);
	addStack(BattleSide::DEFENDER, creatureByName("core:archer"), BattleHex(14, 5), 20);

	auto action = decideSpell(ours);
	EXPECT_TRUE(canBreachWalls);
	ASSERT_TRUE(action.has_value());
	EXPECT_EQ(action->spell, SpellID(SpellID::EARTHQUAKE));
}

TEST_F(BattleEvaluatorSiegeTest, IgnoresWallsThatAlreadyHaveBreach)
{
	auto * ours = addStack(BattleSide::ATTACKER, creatureByName("core:pikeman"), BattleHex(3, 5), 30);
	addStack(BattleSide::DEFENDER, creatureByName("core:archer"), BattleHex(14, 5), 20);
	battle()->setWallState(EWallPart::BOTTOM_WALL, EWallState::DESTROYED);

	auto action = decideSpell(ours);
	EXPECT_FALSE(canBreachWalls);
	EXPECT_FALSE(action.has_value() && action->spell == SpellID(SpellID::EARTHQUAKE));
}

TEST_F(BattleEvaluatorSiegeTest, CannotBreachWallsUnderSpellLevelLimit)
{
	auto * ours = addStack(BattleSide::ATTACKER, creatureByName("core:pikeman"), BattleHex(3, 5), 30);
	addStack(BattleSide::DEFENDER, creatureByName("core:archer"), BattleHex(14, 5), 20);
	// Recanter's Cloak forbids Earthquake, a level 3 spell
	attackerSideHero->addNewBonus(std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::BLOCK_MAGIC_ABOVE, BonusSource::OTHER, 2, BonusSourceID()));

	decideSpell(ours);
	EXPECT_FALSE(canBreachWalls);
}

class BattleEvaluatorTeleportTest : public BattleEvaluatorSiegeTest
{
public:
	/// Slow unit with Expert Teleport, standing in front of intact walls
	CStack * addTeleporter()
	{
		auto * caster = addStack(BattleSide::ATTACKER, creatureByName("core:pikeman"), BattleHex(1, 1), 1);
		caster->addNewBonus(std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::SPELLCASTER, BonusSource::OTHER, 3, BonusSourceID(), BonusSubtypeID(SpellID(SpellID::TELEPORT))));
		caster->addNewBonus(std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::CASTS, BonusSource::OTHER, 99, BonusSourceID()));
		return caster;
	}

	BattleAction decide(const CStack * activeStack)
	{
		auto battleCallback = std::make_shared<CBattleCallback>(attackerSideHero->getOwner(), nullptr);
		battleCallback->onBattleStarted(battle());
		BattleEvaluator evaluator(gameHandler, battleCallback, activeStack, attackerSideHero->getOwner(), BattleID(0), BattleSide::ATTACKER, 1.0f, BattleAISettings());
		return evaluator.selectStackAction(activeStack);
	}
};

TEST_F(BattleEvaluatorTeleportTest, BringsStrongAllyToEnemyBehindWalls)
{
	auto * caster = addTeleporter();
	auto * behemoth = addStack(BattleSide::ATTACKER, creatureByName("core:behemoth"), BattleHex(3, 5), 30);
	auto * archer = addStack(BattleSide::DEFENDER, creatureByName("core:archer"), BattleHex(14, 5), 20);

	const auto action = decide(caster);

	ASSERT_EQ(action.actionType, BattleActionID::UNIT_SPELL);
	EXPECT_EQ(action.spell, SpellID(SpellID::TELEPORT));
	ASSERT_EQ(action.target.size(), 2);
	EXPECT_EQ(action.target[0].unitValue, behemoth->unitId());
	EXPECT_TRUE(archer->getAttackableHexes(behemoth).contains(action.target[1].hexValue));
	EXPECT_TRUE(act(action)) << "server must accept the action";
	EXPECT_EQ(behemoth->getPosition(), action.target[1].hexValue);
}

TEST_F(BattleEvaluatorTeleportTest, DoesNotSendWeakAllyToStrongEnemy)
{
	auto * caster = addTeleporter();
	addStack(BattleSide::ATTACKER, creatureByName("core:pikeman"), BattleHex(3, 5), 1);
	addStack(BattleSide::DEFENDER, creatureByName("core:behemoth"), BattleHex(14, 5), 50);

	EXPECT_NE(decide(caster).actionType, BattleActionID::UNIT_SPELL);
}

/// Tests whether defenders of a town with a working tower stay inside the walls
class BattleEvaluatorTownDefenderTest : public BattleEvaluatorTest
{
public:
	CStack * tower = nullptr;

	void SetUp() override
	{
		BattleTestFixture::SetUp();
		startGame();
		startSiege();
		battle()->stacks.clear();
		tower = addStack(BattleSide::DEFENDER, creatureByName("core:arrowTower"), BattleHex(BattleHex::CASTLE_CENTRAL_TOWER), 1);
		// catapult is neither a shooter nor a melee threat
		addStack(BattleSide::ATTACKER, creatureByName("core:catapult"), BattleHex(1, 7), 1);
	}

	bool holdsWalls(const CStack * stack)
	{
		evaluateAsDefender();
		BattleEvaluator evaluator(gameHandler, callback, hypotheticalBattle, damageCache, stack,
			defenderSideHero->getOwner(), BattleID(0), BattleSide::DEFENDER, 1.0f, BattleAISettings());
		return evaluator.shouldHoldWalls(stack);
	}
};

TEST_F(BattleEvaluatorTownDefenderTest, LeavesWallsWhenOutshotByEnemyWithoutMelee)
{
	auto * ours = addStack(BattleSide::DEFENDER, creatureByName("core:ironGolem"), BattleHex(14, 5), 45);
	addStack(BattleSide::ATTACKER, creatureByName("core:masterGremlin"), BattleHex(2, 5), 260);
	EXPECT_FALSE(holdsWalls(ours));
}

TEST_F(BattleEvaluatorTownDefenderTest, LeavesWallsWhenEnemyShooterIsBlocked)
{
	auto * ours = addStack(BattleSide::DEFENDER, creatureByName("core:ironGolem"), BattleHex(14, 5), 45);
	// a shooter, since a melee unit outside the walls would be a reason to leave on its own
	addStack(BattleSide::DEFENDER, creatureByName("core:archer"), BattleHex(3, 5), 1);
	addStack(BattleSide::ATTACKER, creatureByName("core:masterGremlin"), BattleHex(2, 5), 260);
	EXPECT_FALSE(holdsWalls(ours));
}

TEST_F(BattleEvaluatorTownDefenderTest, HoldsWallsAgainstStrongMelee)
{
	auto * ours = addStack(BattleSide::DEFENDER, creatureByName("core:ironGolem"), BattleHex(14, 5), 45);
	addStack(BattleSide::ATTACKER, creatureByName("core:masterGremlin"), BattleHex(2, 5), 260);
	addStack(BattleSide::ATTACKER, creatureByName("core:ironGolem"), BattleHex(2, 8), 45);
	EXPECT_TRUE(holdsWalls(ours));
}

TEST_F(BattleEvaluatorTownDefenderTest, LeavesWallsOnceTowersAreOutOfShots)
{
	auto * ours = addStack(BattleSide::DEFENDER, creatureByName("core:dwarf"), BattleHex(14, 5), 6);
	addStack(BattleSide::ATTACKER, creatureByName("core:pikeman"), BattleHex(2, 5), 300);
	EXPECT_TRUE(holdsWalls(ours));

	tower->shots.use(tower->shots.available());
	EXPECT_FALSE(holdsWalls(ours));
}

TEST_F(BattleEvaluatorTownDefenderTest, LeavesWallsToSupportUnitsOutside)
{
	auto * inside = addStack(BattleSide::DEFENDER, creatureByName("core:ironGolem"), BattleHex(14, 5), 25);
	addStack(BattleSide::ATTACKER, creatureByName("core:masterGremlin"), BattleHex(1, 2), 260);
	addStack(BattleSide::ATTACKER, creatureByName("core:ironGolem"), BattleHex(1, 8), 20);
	EXPECT_TRUE(holdsWalls(inside));

	auto * outside = addStack(BattleSide::DEFENDER, creatureByName("core:ironGolem"), BattleHex(5, 5), 10);
	EXPECT_FALSE(holdsWalls(inside));
	EXPECT_FALSE(holdsWalls(outside));
}

TEST_F(BattleEvaluatorTownDefenderTest, HoldsWallsWhenEnemyCannotShoot)
{
	auto * ours = addStack(BattleSide::DEFENDER, creatureByName("core:ironGolem"), BattleHex(14, 5), 45);
	addStack(BattleSide::DEFENDER, creatureByName("core:archer"), BattleHex(14, 8), 20);
	addStack(BattleSide::ATTACKER, creatureByName("core:pikeman"), BattleHex(2, 5), 10);
	EXPECT_TRUE(holdsWalls(ours));
}
}
