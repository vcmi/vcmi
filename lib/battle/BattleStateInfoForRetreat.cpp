/*
 * BattleStateInfoForRetreat.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "BattleStateInfoForRetreat.h"
#include "BattleAction.h"
#include "Unit.h"
#include "CBattleInfoCallback.h"
#include "../mapObjects/CGHeroInstance.h"

BattleStateInfoForRetreat::BattleStateInfoForRetreat():
	canFlee(false),
	canSurrender(false),
	isLastTurnBeforeDie(false),
	ourHero(nullptr),
	enemyHero(nullptr),
	ourSide(BattleSide::NONE),
	turnsSkippedByDefense(0),
	turnsWithoutEnemyLosses(0)
{
}

std::optional<BattleAction> BattleStateInfoForRetreat::retreatFromStalemate() const
{
	if(canFlee && (turnsSkippedByDefense > 30 || turnsWithoutEnemyLosses > 30))
		return BattleAction::makeRetreat(ourSide);

	return std::nullopt;
}

uint64_t getFightingStrength(const battle::Units & stacks, const CGHeroInstance * hero = nullptr)
{
	uint64_t result = 0;

	for(const battle::Unit * stack : stacks)
	{
		result += stack->estimateCombatValue();
	}

	// unit values already include attack and defense of their hero, so only its magic is left to account for
	if(hero)
	{
		result = static_cast<uint64_t>(result * hero->getMagicStrength());
	}

	return result;
}

uint64_t BattleStateInfoForRetreat::getOurStrength() const
{
	return getFightingStrength(ourStacks, ourHero);
}

uint64_t BattleStateInfoForRetreat::getEnemyStrength() const
{
	return getFightingStrength(enemyStacks, enemyHero);
}
