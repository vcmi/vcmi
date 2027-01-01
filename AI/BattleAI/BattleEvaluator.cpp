/*
 * BattleAI.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "BattleEvaluator.h"
#include "BattleExchangeVariant.h"

#include "StackWithBonuses.h"
#include "tbb/parallel_for.h"
#include "SpellTargetsEvaluator.h"
#include "../../lib/CStopWatch.h"
#include "../../lib/CThreadHelper.h"
#include "../../lib/battle/CPlayerBattleCallback.h"
#include "../../lib/callback/CBattleCallback.h"
#include "../../lib/mapObjects/CGTownInstance.h"
#include "../../lib/entities/building/TownFortifications.h"
#include "../../lib/spells/BattleSpellMechanics.h"
#include "../../lib/spells/ISpellMechanics.h"
#include "../../lib/spells/Problem.h"
#include "../../lib/spells/CSpellHandler.h"
#include "../../lib/battle/BattleStateInfoForRetreat.h"
#include "../../lib/battle/CObstacleInstance.h"
#include "../../lib/battle/BattleAction.h"
#include "../../lib/battle/actions/BattleActionType.h"
#include "../../lib/CRandomGenerator.h"
#include "../../lib/GameLibrary.h"

// TODO: remove
// Eventually only IBattleInfoCallback and battle::Unit should be used,
// CUnitState should be private and CStack should be removed completely
#include "../../lib/CStack.h"

#define LOGL(text) print(text)
#define LOGFL(text, formattingEl) print(boost::str(boost::format(text) % formattingEl))

enum class SpellTypes
{
	ADVENTURE, BATTLE, OTHER
};

SpellTypes spellType(const CSpell * spell)
{
	if(!spell->isCombat() || spell->isCreatureAbility())
		return SpellTypes::OTHER;

	if(spell->isOffensive() || spell->hasEffects() || spell->hasBattleEffects())
		return SpellTypes::BATTLE;

	return SpellTypes::OTHER;
}

BattleEvaluator::BattleEvaluator(
	std::shared_ptr<Environment> env,
	std::shared_ptr<CBattleCallback> cb,
	const battle::Unit * activeStack,
	PlayerColor playerID,
	BattleID battleID,
	BattleSide side,
	float strengthRatio,
	const BattleAISettings & settings)
	:scoreEvaluator(cb->getBattle(battleID), env, strengthRatio, settings),
	cachedAttack(), playerID(playerID), side(side), env(env),
	cb(cb), strengthRatio(strengthRatio), battleID(battleID), settings(settings)
{
	hb = std::make_shared<HypotheticBattle>(env.get(), cb->getBattle(battleID));
	damageCache.buildDamageCache(hb, side);

	targets = std::make_unique<PotentialTargets>(activeStack, damageCache, hb);
}

BattleEvaluator::BattleEvaluator(
	std::shared_ptr<Environment> env,
	std::shared_ptr<CBattleCallback> cb,
	std::shared_ptr<HypotheticBattle> hb,
	DamageCache & damageCache,
	const battle::Unit * activeStack,
	PlayerColor playerID,
	BattleID battleID,
	BattleSide side,
	float strengthRatio,
	const BattleAISettings & settings)
	:scoreEvaluator(cb->getBattle(battleID), env, strengthRatio, settings),
	cachedAttack(), playerID(playerID), side(side), env(env), cb(cb), hb(hb),
	damageCache(damageCache), strengthRatio(strengthRatio), battleID(battleID), settings(settings)
{
	targets = std::make_unique<PotentialTargets>(activeStack, damageCache, hb);
}

std::vector<BattleHex> BattleEvaluator::getBrokenWallMoatHexes() const
{
	std::vector<BattleHex> result;

	for(EWallPart wallPart : { EWallPart::BOTTOM_WALL, EWallPart::BELOW_GATE, EWallPart::OVER_GATE, EWallPart::UPPER_WALL })
	{
		auto state = cb->getBattle(battleID)->battleGetWallState(wallPart);

		if(state != EWallState::DESTROYED)
			continue;

		auto wallHex = cb->getBattle(battleID)->wallPartToBattleHex(wallPart);
		auto moatHex = wallHex.cloneInDirection(BattleHex::LEFT);

		result.push_back(moatHex);

		moatHex = moatHex.cloneInDirection(BattleHex::LEFT);
		auto obstaclesSecondRow = cb->getBattle(battleID)->battleGetAllObstaclesOnPos(moatHex, false);

		for(auto obstacle : obstaclesSecondRow)
		{
			if(obstacle->obstacleType == CObstacleInstance::EObstacleType::MOAT)
			{
				result.push_back(moatHex);
				break;
			}
		}
	}

	return result;
}

bool BattleEvaluator::hasWorkingTowers() const
{
	bool keepIntact = cb->getBattle(battleID)->battleGetWallState(EWallPart::KEEP) != EWallState::NONE && cb->getBattle(battleID)->battleGetWallState(EWallPart::KEEP) != EWallState::DESTROYED;
	bool upperIntact = cb->getBattle(battleID)->battleGetWallState(EWallPart::UPPER_TOWER) != EWallState::NONE && cb->getBattle(battleID)->battleGetWallState(EWallPart::UPPER_TOWER) != EWallState::DESTROYED;
	bool bottomIntact = cb->getBattle(battleID)->battleGetWallState(EWallPart::BOTTOM_TOWER) != EWallState::NONE && cb->getBattle(battleID)->battleGetWallState(EWallPart::BOTTOM_TOWER) != EWallState::DESTROYED;
	return keepIntact || upperIntact || bottomIntact;
}

float BattleEvaluator::getShootingValue(BattleSide shootingSide) const
{
	const auto battle = cb->getBattle(battleID);
	const auto targets = battle->battleGetUnitsIf([&](const battle::Unit * u)
	{
		return u->unitSide() != shootingSide && u->isValidTarget() && !u->hasBonusOfType(BonusType::SIEGE_WEAPON);
	});
	// not battleCanShoot, since a blocked shooter can shoot again once its blocker is dead
	const auto shooters = battle->battleGetUnitsIf([&](const battle::Unit * u)
	{
		return u->unitSide() == shootingSide && u->alive() && u->canShoot() && !u->isCatapult();
	});

	float result = 0;
	for(const auto * shooter : shooters)
	{
		float best = 0;
		for(const auto * target : targets)
		{
			const auto damage = averageDmg(battle->battleEstimateDamage(BattleAttackInfo(shooter, target, 0, true)).damage);
			vstd::amax(best, AttackPossibility::calculateDamageReduce(target, damage * shooter->getTotalAttacks(true), damageCache));
		}
		result += best;
	}
	return result;
}

bool BattleEvaluator::shouldHoldWalls(const battle::Unit * stack) const
{
	// how many times more valuable our melee units must be than enemy ones to fight outside the walls
	constexpr float sallyMeleeAdvantage = 2;

	if(stack->unitSide() != BattleSide::DEFENDER || !hasWorkingTowers())
		return false;

	const auto battle = cb->getBattle(battleID);

	// walking back inside would only waste turns
	if(!battle->battleIsInsideWalls(stack->getPosition()))
		return false;

	BattleSideArray<float> meleeValue = {};
	for(const auto * unit : battle->battleAliveUnits())
	{
		if(unit->canShoot() || unit->hasBonusOfType(BonusType::SIEGE_WEAPON))
			continue;

		// units that already left the walls would die without support. Summoned units may appear outside on their own
		if(unit->unitSide() == BattleSide::DEFENDER && !unit->isTemporary() && !battle->battleIsInsideWalls(unit->getPosition()))
			return false;

		meleeValue[unit->unitSide()] += damageCache.getOriginalValue(unit) * CombatValue::stackScale(*unit);
	}

	return meleeValue[BattleSide::DEFENDER] < meleeValue[BattleSide::ATTACKER] * sallyMeleeAdvantage
		|| getShootingValue(BattleSide::DEFENDER) >= getShootingValue(BattleSide::ATTACKER);
}

float BattleEvaluator::scoreBonusEffects(const battle::Units & units, const DamageCache & cache) const
{
	float result = 0;

	for(const auto * unit : units)
	{
		const auto * before = cb->getBattle(battleID)->battleGetUnitByID(unit->unitId());

		// a unit the spell summoned or destroyed is worth what its health is worth, counted elsewhere
		if(!before || !before->alive() || !unit->alive())
			continue;

		const auto & context = cache.facing.at(unit->unitSide());
		const auto gainedPerCreature = LIBRARY->creh->getCombatValue().getAIValue(unit, context) - cache.getOriginalValue(unit);

		// stack size is taken from before the cast, so that health the spell changed is not counted twice
		const float gained = gainedPerCreature * CombatValue::stackScale(*before);
		const float forUs = unit->unitSide() == side ? gained : -gained;

		result += forUs * (forUs > 0
			? scoreEvaluator.getPositiveEffectMultiplier()
			: scoreEvaluator.getNegativeEffectMultiplier());
	}

	return result;
}

static constexpr int minTurnsToSkipRecast = 2;

static bool hasLongerLastingEffect(const battle::Unit * unit, const CSpell * spell)
{
	const auto effects = unit->getBonuses(Selector::source(BonusSource::SPELL_EFFECT, BonusSourceID(spell->id)));
	return std::any_of(effects->begin(), effects->end(), [](const auto & bonus)
	{
		return (bonus->duration & BonusDuration::N_TURNS) && bonus->turnsRemain >= minTurnsToSkipRecast;
	});
}

std::optional<PossibleSpellcast> BattleEvaluator::findBestCreatureSpell(const CStack * stack)
{
	if(!stack->canCast())
		return std::nullopt;

	std::vector<SpellID> spellsToCast;
	TConstBonusListPtr bl = stack->getBonusesOfType(BonusType::SPELLCASTER);

	//TODO: faerie dragon type spell should be selected by server
	SpellID creatureSpellToCast = cb->getBattle(battleID)->getRandomCastedSpell(CRandomGenerator::getDefault(), stack);

	for(const auto & bonus : *bl)
		if(!bonus->parameters && bonus->subtype.as<SpellID>().hasValue())
			spellsToCast.push_back(bonus->subtype.as<SpellID>());

	if(creatureSpellToCast.hasValue())
		spellsToCast.push_back(creatureSpellToCast);

	std::vector<PossibleSpellcast> possibleCasts;

	for(const auto spellID : spellsToCast)
	{
		const CSpell * spell = spellID.toSpell();

		if(!spell->canBeCast(cb->getBattle(battleID).get(), spells::Mode::CREATURE_ACTIVE, stack))
			continue;

		spells::BattleCast temp(cb->getBattle(battleID).get(), stack, spells::Mode::CREATURE_ACTIVE, spell);
		const auto mechanics = spell->battleMechanics(&temp);

		if(mechanics->getTargetTypes() == std::vector{spells::AimType::CREATURE, spells::AimType::LOCATION})
		{
			if(auto teleport = findBestTeleport(*mechanics, spell))
				possibleCasts.push_back(*teleport);
			continue;
		}

		for(const auto & target : SpellTargetEvaluator::getViableTargets(mechanics.get()))
		{
			// refreshing a spell that still has turns left only wastes the action
			const auto * targetUnit = !target.empty() ? cb->getBattle(battleID)->battleGetUnitByPos(target.front().hexValue, true) : nullptr;
			if(targetUnit && hasLongerLastingEffect(targetUnit, spell))
				continue;

			PossibleSpellcast ps;
			ps.dest = target;
			ps.spell = spell;
			evaluateCreatureSpellcast(stack, ps);
			possibleCasts.push_back(ps);
		}
	}

	std::sort(
		possibleCasts.begin(), possibleCasts.end(),
		[&](const PossibleSpellcast & lhs, const PossibleSpellcast & rhs)
		{
			return lhs.value > rhs.value;
		}
	);

	if(!possibleCasts.empty() && possibleCasts.front().value > 0)
		return possibleCasts.front();

	return std::nullopt;
}

std::optional<PossibleSpellcast> BattleEvaluator::findBestTeleport(const spells::Mechanics & mechanics, const CSpell * spell)
{
	std::optional<PossibleSpellcast> best;
	scoreEvaluator.updateReachabilityMap(hb);

	for(const auto * unit : hb->battleAliveUnits(side))
	{
		// shooters fight from a distance, and units without movement would be stuck at destination
		if(unit->isTurret() || unit->getMovementRange() == 0 || hb->battleCanShoot(unit))
			continue;

		PotentialTargets unitTargets(unit, damageCache, hb);
		if(!unitTargets.possibleAttacks.empty())
			continue;

		for(const auto * enemy : unitTargets.unreachableEnemies)
		{
			for(const auto & hex : enemy->getAttackableHexes(unit))
			{
				const spells::Target target{spells::Destination(unit), spells::Destination(hex)};
				spells::detail::ProblemImpl ignored;
				if(!mechanics.canBeCastAt(target, ignored))
					continue;

				const auto attack = AttackPossibility::evaluate(BattleAttackInfo(unit, enemy, 0, false), hex, damageCache, hb);
				const float value = scoreEvaluator.evaluateExchange(attack, unit->moved() ? 1 : 0, unitTargets, damageCache, hb);

				if(value > 0 && (!best || value > best->value))
				{
					best.emplace();
					best->spell = spell;
					best->dest = target;
					best->value = value;
				}
			}
		}
	}

	return best;
}

BattleAction BattleEvaluator::selectStackAction(const CStack * stack)
{
#if BATTLE_TRACE_LEVEL >= 1
	logAi->trace("Select stack action");
#endif
	//evaluate casting spell for spellcasting stack
	std::optional<PossibleSpellcast> bestSpellcast = findBestCreatureSpell(stack);

	auto moveTarget = scoreEvaluator.findMoveTowardsUnreachable(stack, *targets, damageCache, hb);
	float score = EvaluationResult::INEFFECTIVE_SCORE;
	const bool holdWalls = shouldHoldWalls(stack);

	if(targets->possibleAttacks.empty() && bestSpellcast.has_value() && bestSpellcast->value > moveTarget.score)
	{
		activeActionMade = true;
		return BattleAction::makeUnitSpell(stack, bestSpellcast->dest, bestSpellcast->spell->id);
	}

	if(!targets->possibleAttacks.empty())
	{
#if BATTLE_TRACE_LEVEL>=1
		logAi->trace("Evaluating attack for %s", stack->getDescription());
#endif

		auto evaluationResult = scoreEvaluator.findBestTarget(stack, *targets, damageCache, hb, holdWalls && !stack->canShoot());
		auto & bestAttack = evaluationResult.bestAttack;

		cachedAttack.ap = bestAttack;
		cachedAttack.score = evaluationResult.score;
		cachedAttack.turn = 0;
		cachedAttack.waited = evaluationResult.wait;

		//TODO: consider more complex spellcast evaluation, f.e. because "re-retaliation" during enemy move in same turn for melee attack etc.
		if(bestSpellcast.has_value() && bestSpellcast->value > bestAttack.damageDiff())
		{
			// return because spellcast value is damage dealt and score is dps reduce
			activeActionMade = true;
			return BattleAction::makeUnitSpell(stack, bestSpellcast->dest, bestSpellcast->spell->id);
		}

		if(evaluationResult.score > score)
		{
			score = evaluationResult.score;

			logAi->debug("BattleAI: %s -> %s x %d, from %d curpos %d dist %d speed %d: +%2f -%2f = %2f",
				bestAttack.attackerState->unitType()->getJsonKey(),
				bestAttack.affectedUnits[0]->unitType()->getJsonKey(),
				bestAttack.affectedUnits[0]->getCount(),
				bestAttack.from.toInt(),
				bestAttack.attack.attacker->getPosition().toInt(),
				bestAttack.attack.chargeDistance,
				bestAttack.attack.attacker->getMovementRange(0),
				bestAttack.defenderDamageReduce,
				bestAttack.attackerDamageReduce,
				score
			);

			if (moveTarget.score <= score)
			{
				if(evaluationResult.wait)
				{
					return BattleAction::makeWait(stack);
				}
				else if(bestAttack.attack.shooting)
				{
					activeActionMade = true;
					return BattleAction::makeRangedAttack(stack, bestAttack.attack.defender);
				}
				else
				{
					if(bestAttack.collateralDamageReduce
						&& bestAttack.collateralDamageReduce >= bestAttack.defenderDamageReduce / 2
						&& score < 0)
					{
						return BattleAction::makeDefend(stack);
					}

					if(holdWalls && !hb->battleIsInsideWalls(bestAttack.from))
					{
						logAi->trace("Evaluating exchange at %d self-defense", stack->getPosition());

						BattleAttackInfo bai(stack, stack, 0, false);
						AttackPossibility apDefend(stack->getPosition(), stack->getPosition(), bai);

						float defenseValue = scoreEvaluator.evaluateExchange(apDefend, 0, *targets, damageCache, hb);

						if((defenseValue > score && score <= 0) || (defenseValue > 2 * score && score > 0))
						{
							return BattleAction::makeDefend(stack);
						}
					}
					
					activeActionMade = true;
					return BattleActionType::makeAutomaticAttack(*cb->getBattle(battleID), *stack, bestAttack.attack.defenderPos, bestAttack.from);
				}
			}
		}
	}

	//ThreatMap threatsToUs(stack); // These lines may be useful but they are't used in the code.
	if(moveTarget.score > score)
	{
		score = moveTarget.score;
		cachedAttack.ap = moveTarget.cachedAttack;
		cachedAttack.score = score;
		cachedAttack.turn = moveTarget.turnsToReach;

		if(stack->waited())
		{
			logAi->debug(
				"Moving %s towards hex %s[%d], score: %2f",
				stack->getDescription(),
				moveTarget.cachedAttack->attack.defender->getDescription(),
				moveTarget.cachedAttack->attack.defender->getPosition(),
				moveTarget.score);

			const auto primaryTargetHexes = moveTarget.cachedAttack->attack.defender->getAttackableHexes(stack);

			return goTowardsNearest(stack, moveTarget.positions, *targets, primaryTargetHexes);
		}
		else
		{
			cachedAttack.waited = true;

			return BattleAction::makeWait(stack);
		}
	}

	if(score <= EvaluationResult::INEFFECTIVE_SCORE
		&& !stack->hasBonusOfType(BonusType::FLYING)
		&& stack->getMovementRange(0) != 0
		&& stack->unitSide() == BattleSide::ATTACKER
	   && cb->getBattle(battleID)->battleGetFortifications().hasMoat)
	{
		auto brokenWallMoat = getBrokenWallMoatHexes();

		if(brokenWallMoat.size())
		{
			if(stack->doubleWide() && vstd::contains(brokenWallMoat, stack->getPosition()))
			{
				// step out of the moat - but only if the engine actually allows standing there,
				// otherwise the server rejects our action and the stack stays active forever
				const auto sideStep = stack->getPosition().cloneInDirection(BattleHex::RIGHT);
				const auto availableHexes = cb->getBattle(battleID)->battleGetAvailableHexes(stack, false);

				if(availableHexes.contains(sideStep))
				{
					activeActionMade = true;
					return BattleAction::makeMove(stack, sideStep);
				}
			}
			else
			{
				activeActionMade = true;
				return goTowardsNearest(stack, brokenWallMoat, *targets, brokenWallMoat);
			}
		}
	}

	return stack->waited() ?  BattleAction::makeDefend(stack) : BattleAction::makeWait(stack);
}

uint64_t timeElapsed(std::chrono::time_point<std::chrono::steady_clock> start)
{
	auto end = std::chrono::steady_clock::now();

	return std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
}

BattleAction BattleEvaluator::moveOrAttack(
	const CStack * stack,
	const BattleHex & movementTarget,
	const PotentialTargets & potentialTargets,
	const BattleHexArray & allowedAttackOrigins)
{
	float bestAttackValue = 0.0f;
	std::optional<AttackPossibility> attackOnTheWay;

	for(const auto & target : potentialTargets.possibleAttacks)
	{
		if(!target.attack.shooting
			&& (target.from == movementTarget || allowedAttackOrigins.contains(target.from))
			&& target.attackValue() > bestAttackValue)
		{
			bestAttackValue = target.attackValue();
			attackOnTheWay = target;
		}
	}

	if(attackOnTheWay)
	{
		activeActionMade = true;
		return BattleActionType::makeAutomaticAttack(*cb->getBattle(battleID), *stack, attackOnTheWay->attack.defender->getPosition(), attackOnTheWay->from);
	}
	else
	{
		if(stack->position == movementTarget)
			return BattleAction::makeDefend(stack);
		else
			return BattleAction::makeMove(stack, movementTarget);
	}
}

BattleHexArray BattleEvaluator::findBlockingPositions(const CStack * stack, const BattleHexArray & positions)
{
	if(settings.blockingCheckTurns == 0)
		return {};

	// parallel, since each check computes reachability of all our units
	// not vector<bool>, since its elements can not be written from different threads
	std::vector<uint8_t> blocking(positions.size());

	tbb::parallel_for(size_t(0), positions.size(), [&](size_t i)
	{
		blocking[i] = scoreEvaluator.checkPositionBlocksOurStacks(*hb, stack, positions[i]);
	});

	BattleHexArray result;
	for(size_t i = 0; i < positions.size(); ++i)
	{
		if(blocking[i])
			result.insert(positions[i]);
	}

	return result;
}

BattleAction BattleEvaluator::goTowardsNearest(
	const CStack * stack,
	const BattleHexArray & movementTargets,
	const PotentialTargets & potentialTargets,
	const BattleHexArray & finalDestinationHexes)
{
	auto reachability = cb->getBattle(battleID)->getReachability(stack);
	auto avHexes = cb->getBattle(battleID)->battleGetAvailableHexes(reachability, stack, false);

	if(shouldHoldWalls(stack))
	{
		avHexes.eraseIf([&](const BattleHex & hex)
		{
			return !cb->getBattle(battleID)->battleIsInsideWalls(hex);
		});
	}

	if(avHexes.empty() || movementTargets.empty()) //we are blocked or dest is blocked
	{
		return BattleAction::makeDefend(stack);
	}

	BattleHexArray sortedMovementTargets = movementTargets;

	sortedMovementTargets.sort([&reachability](const BattleHex & h1, const BattleHex & h2) -> bool
		{
			return reachability.distances[h1.toInt()] < reachability.distances[h2.toInt()];
		});

	BattleHex nearestMovementTarget = sortedMovementTargets.front();

	if(reachability.distances[nearestMovementTarget.toInt()] > GameConstants::BFIELD_SIZE)
	{
		logAi->trace("No reachable hexes.");
		return BattleAction::makeDefend(stack);
	}

	auto moveOrAttackTowards = [&](const BattleHex & movementDestination) -> BattleAction
	{
		BattleHexArray allowedAttackOrigins;
		const auto movementRange = stack->getMovementRange(0);

		if(movementRange == 0)
			return moveOrAttack(stack, movementDestination, potentialTargets);

		ReachabilityInfo::TDistances remainingDistances;
		remainingDistances.fill(ReachabilityInfo::INFINITE_DIST);

		// The closest final destination may change after taking a useful target on the way.
		std::vector<BattleHex> reachableDestinations;
		for(const auto & finalDestinationHex : finalDestinationHexes)
		{
			if(reachability.isReachable(finalDestinationHex))
				reachableDestinations.push_back(finalDestinationHex);
		}

		std::vector<ReachabilityInfo::TDistances> destinationDistances(reachableDestinations.size());
		tbb::parallel_for(size_t(0), reachableDestinations.size(), [&](size_t i)
		{
			BattleHexArray knownAccessible = stack->getHexes();
			knownAccessible.insert(battle::Unit::getHexes(
				reachableDestinations[i],
				stack->doubleWide(),
				stack->unitSide()));

			ReachabilityInfo::Parameters targetParams(stack, reachableDestinations[i]);
			targetParams.knownAccessible = &knownAccessible;
			destinationDistances[i] = cb->getBattle(battleID)->getReachability(targetParams).distances;
		});

		for(const auto & distances : destinationDistances)
		{
			for(size_t i = 0; i < remainingDistances.size(); ++i)
				remainingDistances[i] = std::min(remainingDistances[i], distances[i]);
		}

		const auto movementDistance = remainingDistances[movementDestination.toInt()];
		const auto turnsAfterMovement = (movementDistance + movementRange - 1) / movementRange;

		for(const auto & target : potentialTargets.possibleAttacks)
		{
			if(target.attack.shooting
				|| !avHexes.contains(target.from)
				|| remainingDistances[target.from.toInt()] == ReachabilityInfo::INFINITE_DIST)
				continue;

			const auto distanceAfterAttack = remainingDistances[target.from.toInt()];
			const auto turnsAfterAttack = (distanceAfterAttack + movementRange - 1) / movementRange;

			// The attack origin must not delay arrival at the final destination.
			if(turnsAfterAttack <= turnsAfterMovement)
				allowedAttackOrigins.insert(target.from);
		}

		const auto blockingOrigins = findBlockingPositions(stack, allowedAttackOrigins);
		allowedAttackOrigins.eraseIf([&](const BattleHex & hex) { return blockingOrigins.contains(hex); });

		return moveOrAttack(stack, movementDestination, potentialTargets, allowedAttackOrigins);
	};

	// this turn
	for(const auto & hex : sortedMovementTargets)
	{
		if(avHexes.contains(hex))
		{
			return moveOrAttackTowards(hex);
		}

		if(stack->coversPos(hex))
		{
			logAi->warn("Warning: already standing on neighbouring hex!");
			//We shouldn't even be here...
			return BattleAction::makeDefend(stack);
		}
	}

	// not this turn
	scoreEvaluator.updateReachabilityMap(hb);

	if(stack->hasBonusOfType(BonusType::FLYING))
	{
		BattleHexArray obstacleHexes;

		const auto & obstacles = hb->battleGetAllObstacles();

		for (const auto & obst : obstacles) 
		{
			if(obst->triggersEffects())
			{
				auto triggerAbility =  LIBRARY->spells()->getById(obst->getTrigger());
				auto triggerIsNegative = triggerAbility->isNegative() || triggerAbility->isDamage();

				if(triggerIsNegative)
					obstacleHexes.insert(obst->getAffectedTiles());
			}
		}
		// Flying stack doesn't go hex by hex, so we can't backtrack using predecessors.
		// We just check all available hexes and pick the one closest to the target.
		const auto blockingHexes = findBlockingPositions(stack, avHexes);
		auto nearestAvailableHex = vstd::minElementByFun(avHexes, [&nearestMovementTarget, &obstacleHexes, &blockingHexes](const BattleHex & hex) -> int
		{
			const int NEGATIVE_OBSTACLE_PENALTY = 100; // avoid landing on negative obstacle (moat, fire wall, etc)
			const int BLOCKED_STACK_PENALTY = 100; // avoid landing on moat

			auto distance = BattleHex::getDistance(nearestMovementTarget, hex);

			if(obstacleHexes.contains(hex))
				distance += NEGATIVE_OBSTACLE_PENALTY;

			return blockingHexes.contains(hex) ? BLOCKED_STACK_PENALTY + distance : distance;
		});

		return moveOrAttackTowards(*nearestAvailableHex);
	}
	else
	{
		BattleHexArray availablePath;
		for(BattleHex hex = nearestMovementTarget; hex.isValid(); hex = reachability.predecessors[hex.toInt()])
		{
			if(avHexes.contains(hex))
				availablePath.insert(hex);
		}

		const auto blockingHexes = findBlockingPositions(stack, availablePath);

		// the path starts at the target, so the first non-blocking hex is the closest one
		for(BattleHex hex = nearestMovementTarget; hex.isValid(); hex = reachability.predecessors[hex.toInt()])
		{
			if(avHexes.contains(hex) && !blockingHexes.contains(hex))
				return moveOrAttackTowards(hex);
		}

		return BattleAction::makeDefend(stack);
	}
}

static constexpr std::array<EWallPart, 5> passableWallParts = {
	EWallPart::BOTTOM_WALL, EWallPart::BELOW_GATE, EWallPart::OVER_GATE, EWallPart::UPPER_WALL, EWallPart::GATE
};

/// Whether any of wall parts that block the way into town is in a different state in the two battles
static bool wallsChanged(const CBattleInfoCallback & before, const CBattleInfoCallback & after)
{
	return std::ranges::any_of(passableWallParts, [&](EWallPart part){ return before.battleGetWallState(part) != after.battleGetWallState(part); });
}

bool BattleEvaluator::wallsBreached(const CBattleInfoCallback & battle)
{
	return std::ranges::any_of(passableWallParts, [&](EWallPart part){ return battle.battleGetWallState(part) == EWallState::DESTROYED; });
}

float BattleEvaluator::breachValue() const
{
	const auto battle = cb->getBattle(battleID);

	if(side != BattleSide::ATTACKER || battle->getAttackableWallParts().empty() || wallsBreached(*battle))
		return 0;

	uint64_t ourArmy = 0;
	uint64_t walkers = 0;
	float enemyArmy = 0;

	for(const auto * unit : battle->battleGetUnitsIf([](const battle::Unit * u){ return u->alive() && !u->hasBonusOfType(BonusType::SIEGE_WEAPON); }))
	{
		if(unit->unitSide() != side)
		{
			enemyArmy += damageCache.getOriginalValue(unit) * CombatValue::stackScale(*unit);
			continue;
		}

		const auto value = unit->estimateCombatValue();
		ourArmy += value;
		if(!unit->isShooter() && !unit->hasBonusOfType(BonusType::FLYING))
			walkers += value;
	}

	return ourArmy == 0 ? 0 : enemyArmy * walkers / ourArmy;
}

bool BattleEvaluator::canCastSpell()
{
	auto hero = cb->getBattle(battleID)->battleGetMyHero();
	if(!hero)
		return false;

	return cb->getBattle(battleID)->battleCanCastSpell(hero, spells::Mode::HERO) == ESpellCastProblem::OK;
}

bool BattleEvaluator::attemptCastingSpell(const CStack * activeStack)
{
	auto hero = cb->getBattle(battleID)->battleGetMyHero();
	if(!hero)
		return false;

	LOGL("Casting spells sounds like fun. Let's see...");
	const auto allSpells = LIBRARY->spellh->getObjects();
	std::vector<std::vector<PossibleSpellcast>> castsPerSpell(allSpells.size());

	tbb::parallel_for(size_t(0), allSpells.size(), [&](size_t i)
	{
		const CSpell * spell = allSpells[i];

		if(spellType(spell) != SpellTypes::BATTLE || !spell->canBeCast(cb->getBattle(battleID).get(), spells::Mode::HERO, hero))
			return;

		spells::BattleCast temp(cb->getBattle(battleID).get(), hero, spells::Mode::HERO, spell);

		for(const auto & target : SpellTargetEvaluator::getViableTargets(spell->battleMechanics(&temp).get()))
		{
			PossibleSpellcast ps;
			ps.dest = target;
			ps.spell = spell;
			castsPerSpell[i].push_back(ps);
		}
	});

	std::vector<PossibleSpellcast> possibleCasts;
	for(const auto & casts : castsPerSpell)
		vstd::concatenate(possibleCasts, casts);

	LOGFL("Found %d spell-target combinations.", possibleCasts.size());
	if(possibleCasts.empty())
		return false;

	using ValueMap = PossibleSpellcast::ValueMap;

	auto evaluateQueue = [&](ValueMap & values, const std::vector<battle::Units> & queue, std::shared_ptr<HypotheticBattle> state, size_t minTurnSpan, bool * enemyHadTurnOut) -> bool
	{
		bool firstRound = true;
		bool enemyHadTurn = false;
		size_t ourTurnSpan = 0;

		bool stop = false;

		for(auto & round : queue)
		{
			if(!firstRound)
				state->nextRound();
			for(auto unit : round)
			{
				if(!vstd::contains(values, unit->unitId()))
					values[unit->unitId()] = 0;

				if(!unit->alive())
					continue;

				if(state->battleGetOwner(unit) != playerID)
				{
					enemyHadTurn = true;

					if(!firstRound || state->battleCastSpells(unit->unitSide()) == 0)
					{
						//enemy could counter our spell at this point
						//anyway, we do not know what enemy will do
						//just stop evaluation
						stop = true;
						break;
					}
				}
				else if(!enemyHadTurn)
				{
					ourTurnSpan++;
				}

				state->nextTurn(unit->unitId(), BattleUnitTurnReason::TURN_QUEUE);

				PotentialTargets potentialTargets(unit, damageCache, state);

				if(!potentialTargets.possibleAttacks.empty())
				{
					AttackPossibility attackPossibility = potentialTargets.bestAction();

					auto stackWithBonuses = state->getForUpdate(unit->unitId());
					*stackWithBonuses = *attackPossibility.attackerState;

					if(attackPossibility.defenderDamageReduce > 0)
					{
						stackWithBonuses->removeUnitBonus(Bonus::UntilAttack);
						stackWithBonuses->removeUnitBonus(Bonus::UntilOwnAttack);
					}
					if(attackPossibility.attackerDamageReduce > 0)
						stackWithBonuses->removeUnitBonus(Bonus::UntilBeingAttacked);

					for(auto affected : attackPossibility.affectedUnits)
					{
						stackWithBonuses = state->getForUpdate(affected->unitId());
						*stackWithBonuses = *affected;

						if(attackPossibility.defenderDamageReduce > 0)
							stackWithBonuses->removeUnitBonus(Bonus::UntilBeingAttacked);
						if(attackPossibility.attackerDamageReduce > 0 && attackPossibility.attack.defender->unitId() == affected->unitId())
							stackWithBonuses->removeUnitBonus(Bonus::UntilAttack);
					}
				}

				auto bav = potentialTargets.bestActionValue();

				//best action is from effective owner`s point if view, we need to convert to our point if view
				if(state->battleGetOwner(unit) != playerID)
					bav = -bav;
				values[unit->unitId()] += bav;
			}

			firstRound = false;

			if(stop)
				break;
		}

		if(enemyHadTurnOut)
			*enemyHadTurnOut = enemyHadTurn;

		return ourTurnSpan >= minTurnSpan;
	};

	ValueMap valueOfStack;
	ValueMap healthOfStack;

	TStacks all = cb->getBattle(battleID)->battleGetAllStacks(false);

	size_t ourRemainingTurns = 0;

	for(auto unit : all)
	{
		healthOfStack[unit->unitId()] = unit->getAvailableHealth();
		valueOfStack[unit->unitId()] = 0;

		if(cb->getBattle(battleID)->battleGetOwner(unit) == playerID && unit->canMove() && !unit->moved())
			ourRemainingTurns++;
	}

	LOGFL("I have %d turns left in this round", ourRemainingTurns);

	const bool castNow = ourRemainingTurns <= 1;
	const float breachScore = breachValue();

	if(castNow)
		print("I should try to cast a spell now");
	else
		print("I could wait better moment to cast a spell");

	auto amount = all.size();

	std::vector<battle::Units> turnOrder;

	cb->getBattle(battleID)->battleGetTurnOrder(turnOrder, amount, 2); //no more than 1 turn after current, each unit at least once

	{
		bool enemyHadTurn = false;

		auto state = std::make_shared<HypotheticBattle>(env.get(), cb->getBattle(battleID));

		evaluateQueue(valueOfStack, turnOrder, state, 0, &enemyHadTurn);

		if(!enemyHadTurn)
		{
			auto battleIsFinishedOpt = state->battleIsFinished();

			if(battleIsFinishedOpt)
			{
				print("No need to cast a spell. Battle will finish soon.");
				return false;
			}
		}
	}

	CStopWatch timer;

	auto forEachCast = [](size_t count, const std::function<void(size_t)> & body)
	{
#if BATTLE_TRACE_LEVEL >= 1
		for(size_t i = 0; i < count; ++i)
			body(i);
#else
		tbb::parallel_for(size_t(0), count, body);
#endif
	};

	struct CastEvaluation
	{
		std::shared_ptr<HypotheticBattle> state;
		bool needFullEval = false;
		/// Value of direct effects of the cast, without the following action of the active unit
		float directScore = 0;
	};

	std::vector<CastEvaluation> evaluations(possibleCasts.size());

	forEachCast(possibleCasts.size(), [&](size_t i)
	{
		auto & ps = possibleCasts[i];
		auto & evaluation = evaluations[i];

#if BATTLE_TRACE_LEVEL >= 1
		if(ps.dest.empty())
			logAi->trace("Evaluating %s", ps.spell->getNameTranslated());
		else
		{
			auto psFirst = ps.dest.front();
			auto strWhere = psFirst.unitValue ? psFirst.unitValue->getDescription() : std::to_string(psFirst.hexValue.toInt());

			logAi->trace("Evaluating %s at %s", ps.spell->getNameTranslated(), strWhere);
		}
#endif

		auto state = std::make_shared<HypotheticBattle>(env.get(), cb->getBattle(battleID));
		evaluation.state = state;

		spells::BattleCast cast(state.get(), hero, spells::Mode::HERO, ps.spell);
		cast.castEval(state->getServerCallback(), ps.dest);

		const auto allUnits = state->battleGetUnitsIf([](const battle::Unit * u) -> bool { return u->isValidTarget(true); });

		evaluation.needFullEval = vstd::contains_if(allUnits, [&](const battle::Unit * u) -> bool
			{
				auto original = cb->getBattle(battleID)->battleGetUnitByID(u->unitId());
				return  !original || u->getMovementRange() != original->getMovementRange();
			});

		float damageToHostilesScore = 0;
		float damageToFriendliesScore = 0;
		// nested caches use original unit values of the root cache, so the result is the same
		float bonusEffectsScore = scoreBonusEffects(allUnits, damageCache);

		for(const auto & unit : allUnits)
		{
			if(!unit->isValidTarget(true))
				continue;

			auto newHealth = unit->getAvailableHealth();
			auto oldHealth = vstd::find_or(healthOfStack, unit->unitId(), 0); // old health value may not exist for newly summoned units

			if(oldHealth != newHealth)
			{
				auto damage = std::abs(oldHealth - newHealth);
				auto originalDefender = cb->getBattle(battleID)->battleGetUnitByID(unit->unitId());
				const battle::Unit * valuationUnit = newHealth > oldHealth || !originalDefender || !originalDefender->alive()
					? unit
					: originalDefender;

				auto dpsReduce = AttackPossibility::calculateDamageReduce(
					valuationUnit,
					damage,
					damageCache);

				auto ourUnit = unit->unitSide() == side ? 1 : -1;
				auto goodEffect = newHealth > oldHealth ? 1 : -1;

				if(ourUnit * goodEffect == 1)
				{
					auto isMagical = state->getForUpdate(unit->unitId())->summoned
						|| unit->isClone()
						|| unit->isGhost();

					// healing summoned units has no value, they are removed after battle
					if(ourUnit == 1 && isMagical)
						continue;

					damageToHostilesScore += dpsReduce * scoreEvaluator.getPositiveEffectMultiplier();
				}
				else
					// discourage AI making collateral damage with spells
					damageToFriendliesScore -= 4 * dpsReduce * scoreEvaluator.getNegativeEffectMultiplier();

#if BATTLE_TRACE_LEVEL >= 1
				logAi->trace(
					"Spell %s affects %s (%d), dps: %2f oldHealth: %d newHealth: %d",
					ps.spell->getNameTranslated(),
					unit->creatureId().toCreature()->getNameSingularTranslated(),
					unit->getCount(),
					dpsReduce,
					oldHealth,
					newHealth);
#endif
			}
		}

		evaluation.directScore = damageToFriendliesScore + damageToHostilesScore + bonusEffectsScore;

		// simulation ends before walking units pass the breach, so its value is added separately
		if(breachScore > 0 && wallsChanged(*cb->getBattle(battleID), *state))
		{
			evaluation.directScore += breachScore;
			breachCastFound = true;
		}

#if BATTLE_TRACE_LEVEL >= 1
		logAi->trace("Direct score for %s: %2f (friedly damage: %2f, hostile damage: %2f, bonuses: %2f)", ps.spell->getJsonKey(), evaluation.directScore, damageToFriendliesScore, damageToHostilesScore, bonusEffectsScore);
#endif
	});

	// evaluating the action of the active unit is slow, so it is limited to topCasts
	std::vector<size_t> consideredCasts(possibleCasts.size());
	std::iota(consideredCasts.begin(), consideredCasts.end(), 0);

	if(settings.topCasts > 0 && settings.topCasts < consideredCasts.size())
	{
		std::ranges::stable_sort(consideredCasts, std::ranges::greater(), [&](size_t i) { return evaluations[i].directScore; });
		consideredCasts.resize(settings.topCasts);

		for(auto & ps : possibleCasts)
			ps.value = std::numeric_limits<float>::lowest();
	}

	forEachCast(consideredCasts.size(), [&](size_t index)
	{
		const size_t i = consideredCasts[index];
		auto & ps = possibleCasts[i];
		auto & evaluation = evaluations[i];
		auto & state = evaluation.state;

		DamageCache innerCache(&damageCache);

		// onlyChanged does not account for changes outside of units, such as destroyed walls
		innerCache.buildDamageCache(state, side, !settings.recomputeAllDamageAfterCast);

		if(cachedAttack.ap && cachedAttack.waited)
		{
			state->makeWait(activeStack);
		}

		float stackActionScore = 0;

		if(evaluation.needFullEval || !cachedAttack.ap)
		{
#if BATTLE_TRACE_LEVEL >= 1
			logAi->trace("Full evaluation is started due to stack speed affected.");
#endif

			PotentialTargets innerTargets(activeStack, innerCache, state);
			BattleExchangeEvaluator innerEvaluator(state, env, strengthRatio, settings);

			innerEvaluator.updateReachabilityMap(state);

			auto moveTarget = innerEvaluator.findMoveTowardsUnreachable(activeStack, innerTargets, innerCache, state);

			if(!innerTargets.possibleAttacks.empty())
			{
				auto newStackAction = innerEvaluator.findBestTarget(activeStack, innerTargets, innerCache, state);

				stackActionScore = std::max(moveTarget.score, newStackAction.score);
			}
			else
			{
				stackActionScore = moveTarget.score;
			}
		}
		else
		{
			auto updatedAttacker = state->getForUpdate(cachedAttack.ap->attack.attacker->unitId());
			auto updatedDefender = state->getForUpdate(cachedAttack.ap->attack.defender->unitId());
			auto updatedBai = BattleAttackInfo(
				updatedAttacker.get(),
				updatedDefender.get(),
				cachedAttack.ap->attack.chargeDistance,
				cachedAttack.ap->attack.shooting);

			auto updatedAttack = AttackPossibility::evaluate(updatedBai, cachedAttack.ap->from, innerCache, state);

			BattleExchangeEvaluator innerEvaluator(scoreEvaluator);

			stackActionScore = innerEvaluator.evaluateExchange(updatedAttack, cachedAttack.turn, *targets, innerCache, state);
		}

		if (vstd::isAlmostEqual(stackActionScore, static_cast<float>(EvaluationResult::INEFFECTIVE_SCORE)))
			ps.value = evaluation.directScore;
		else
			ps.value = stackActionScore + evaluation.directScore;

#if BATTLE_TRACE_LEVEL >= 1
		logAi->trace("Total score for %s: %2f (action: %2f, direct: %2f)", ps.spell->getJsonKey(), ps.value, stackActionScore, evaluation.directScore);
#endif
	});

	LOGFL("Evaluation took %d ms", timer.getDiff());

	auto castToPerform = *std::ranges::max_element(possibleCasts,
		[&](const PossibleSpellcast & left, const PossibleSpellcast & right) -> bool
		{
			if(left.value < right.value)
				return true;
			if(right.value < left.value)
				return false;
			return cb->getBattle(battleID)->battleGetSpellCost(left.spell, hero)
				> cb->getBattle(battleID)->battleGetSpellCost(right.spell, hero);
		});

	const float baselineScore = vstd::isAlmostEqual(cachedAttack.score, EvaluationResult::INEFFECTIVE_SCORE)
		? 0.0f : cachedAttack.score;
	if(castToPerform.value > baselineScore && !vstd::isAlmostEqual(castToPerform.value, baselineScore))
	{
		// debug rather than trace, so that a cast the server refuses can be matched to the spell in reported logs
		logAi->debug("%s will cast %s (value %f)", hero->getNameTextID(), castToPerform.spell->getJsonKey(), castToPerform.value);
		cb->battleMakeSpellAction(battleID, BattleAction::makeHeroSpell(side, castToPerform.dest, castToPerform.spell->id));
		activeActionMade = true;

		return true;
	}

	LOGFL("Best spell is %s. But it is actually useless (value %d).", castToPerform.spell->getNameTranslated() % castToPerform.value);

	return false;
}

void BattleEvaluator::evaluateCreatureSpellcast(const CStack * stack, PossibleSpellcast & ps)
{
	HypotheticBattle state(env.get(), cb->getBattle(battleID));

	spells::BattleCast cast(&state, stack, spells::Mode::CREATURE_ACTIVE, ps.spell);
	cast.castEval(state.getServerCallback(), ps.dest);

	float totalGain = 0;

	for(const auto * after : state.battleGetUnitsIf([](const battle::Unit * u) -> bool { return u->isValidTarget(true); }))
	{
		const auto & context = damageCache.facing.at(after->unitSide());
		const auto * before = cb->getBattle(battleID)->battleGetUnitByID(after->unitId());

		// a unit that the spell summoned had no value before it, and is worth everything it brings
		const auto valueBefore = before ? before->estimateCombatValue(context) : 0;
		const float gained = static_cast<float>(after->estimateCombatValue(context)) - valueBefore;
		const float forUs = after->unitSide() == side ? gained : -gained;

		if(forUs < 0)
		{
			ps.value = -1;
			return; //do not harm own units at all
		}

		totalGain += forUs;
	}

	ps.value = totalGain;
}

void BattleEvaluator::print(const std::string & text) const
{
	logAi->trace("%s Battle AI[%p]: %s", playerID.toString(), this, text);
}
