/*
 * PotentialTargets.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "PotentialTargets.h"
#include "../../lib/CStack.h"//todo: remove
#include "../../lib/battle/actions/AutomaticActions.h"
#include "../../lib/mapObjects/CGTownInstance.h"

#include <tbb/parallel_for.h>

PotentialTargets::PotentialTargets(
	const battle::Unit * attacker,
	const DamageCache & damageCache,
	std::shared_ptr<HypotheticBattle> state)
{
	auto attackerInfo = state->battleGetUnitByID(attacker->unitId());
	auto reachability = state->getReachability(attackerInfo);
	auto avHexes = state->battleGetAvailableHexes(reachability, attackerInfo, false);

	//FIXME: this should part of battleGetAvailableHexes
	bool isBerserk = attackerInfo->hasBonusOfType(BonusType::ATTACKS_NEAREST_CREATURE);
	// the unit that a berserk attacker attacks, and the hex it attacks from, or nullptr if it attacks no unit
	const battle::Unit * berserkTarget = nullptr;
	BattleHex berserkAttackFrom = BattleHex::INVALID;
	bool berserkShoots = false;

	if(isBerserk)
	{
		const BattleAction forcedAction = AutomaticActions::chooseBerserkAction(*state, *attackerInfo);
		const bool melee = forcedAction.actionType == BattleActionID::MELEE_ATTACK
			|| forcedAction.actionType == BattleActionID::MELEE_ATTACK_AND_RETURN
			|| forcedAction.actionType == BattleActionID::LONG_WEAPON_ATTACK;
		berserkShoots = forcedAction.actionType == BattleActionID::RANGED_ATTACK;

		if(melee || berserkShoots)
		{
			const battle::Target target = forcedAction.getTarget(state.get());
			const battle::Destination & attacked = target.back();
			berserkTarget = attacked.unitValue ? attacked.unitValue : state->battleGetUnitByPos(attacked.hexValue, true);
			if(melee)
				berserkAttackFrom = target.front().hexValue;
		}
	}

	auto aliveUnits = state->battleGetUnitsIf([=](const battle::Unit * unit)
	{
		return unit->isValidTarget() && !unit->isInvincible() && unit->unitId() != attackerInfo->unitId();
	});

	struct Candidate
	{
		const battle::Unit * defender;
		bool shooting;
		BattleHex hex;
		std::optional<AttackPossibility> attack;
	};

	std::vector<Candidate> candidates;
	// defenders that are unreachable unless one of their candidates is a valid attack
	std::vector<const battle::Unit *> meleeDefenders;

	for(auto defender : aliveUnits)
	{
		if(!isBerserk && !state->battleMatchOwner(attackerInfo, defender))
			continue;

		if(isBerserk)
		{
			if (berserkTarget && defender->unitId() == berserkTarget->unitId())
				candidates.push_back({defender, berserkShoots, berserkAttackFrom, std::nullopt});
			else
				unreachableEnemies.push_back(defender);
		}
		else if(state->battleCanShoot(attackerInfo, defender->getPosition()))
		{
			candidates.push_back({defender, true, BattleHex::INVALID, std::nullopt});
		}
		else
		{
			meleeDefenders.push_back(defender);

			// a blocked war machine, e.g. Ballista, can neither shoot nor fight in melee
			for(const BattleHex & hex : avHexes)
			{
				if(attackerInfo->isMeleeAttacker() && state->isMeleeAttackPossible(attackerInfo, defender, hex))
					candidates.push_back({defender, false, hex, std::nullopt});
			}
		}
	}

	// parallel, since each evaluation runs the damage script several times
	tbb::parallel_for(size_t(0), candidates.size(), [&](size_t i)
	{
		auto & candidate = candidates[i];
		int distance = candidate.hex.isValid() ? reachability.distances[candidate.hex.toInt()] : 0;
		auto bai = BattleAttackInfo(attackerInfo, candidate.defender, distance, candidate.shooting);

		candidate.attack = AttackPossibility::evaluate(bai, candidate.hex, damageCache, state);
	});

	for(auto & candidate : candidates)
	{
		if(!candidate.shooting && !isBerserk && candidate.attack->affectedUnits.empty())
			continue;

		possibleAttacks.push_back(std::move(*candidate.attack));
	}

	for(auto defender : meleeDefenders)
	{
		if(!vstd::contains_if(possibleAttacks, [=](const AttackPossibility & pa) { return pa.attack.defender->unitId() == defender->unitId(); }))
			unreachableEnemies.push_back(defender);
	}

	std::ranges::sort(possibleAttacks, [](const AttackPossibility & lhs, const AttackPossibility & rhs) -> bool
	{
		return lhs.damageDiff() > rhs.damageDiff();
	});
}

int64_t PotentialTargets::bestActionValue() const
{
	if(possibleAttacks.empty())
		return 0;

	return bestAction().attackValue();
}

const AttackPossibility & PotentialTargets::bestAction() const
{
	if(possibleAttacks.empty())
		throw std::runtime_error("No best action, since we don't have any actions");

	return possibleAttacks.front();
}
