/*
 * NoTargetActions.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "NoTargetActions.h"

#include "IBattleActionEnvironment.h"

#include "../BattleAction.h"
#include "../CBattleInfoCallback.h"
#include "../CUnitState.h"
#include "../../callback/IGameInfoCallback.h"
#include "../../spells/Problem.h"

bool SkipTurnAction::isUnitAction() const
{
	return true;
}

bool SkipTurnAction::validate(const IGameInfoCallback & game, const CBattleInfoCallback & battle, const BattleAction & action, spells::Problem & problem) const
{
	return true;
}

void SkipTurnAction::apply(IBattleActionEnvironment & env, const CBattleInfoCallback & battle, const BattleAction & action) const
{
}

void BadMoraleAction::apply(IBattleActionEnvironment & env, const CBattleInfoCallback & battle, const BattleAction & action) const
{
	env.addBattleLogLine(getActor(battle, action).formatGeneralMessage(-34));
}

bool EndTacticsPhaseAction::isTacticsAction() const
{
	return true;
}

bool EndTacticsPhaseAction::validate(const IGameInfoCallback & game, const CBattleInfoCallback & battle, const BattleAction & action, spells::Problem & problem) const
{
	if(!battle.battleTacticDist())
	{
		problem.add(MetaString::createFromRawString("Tactics phase is already over!"));
		return false;
	}

	if(action.side != battle.battleGetTacticsSide())
	{
		problem.add(MetaString::createFromRawString("Only the side with tactics can end the tactics phase!"));
		return false;
	}

	return true;
}

void EndTacticsPhaseAction::apply(IBattleActionEnvironment & env, const CBattleInfoCallback & battle, const BattleAction & action) const
{
	env.endTacticsPhase();
}

bool RetreatAction::isTacticsAction() const
{
	return true;
}

bool RetreatAction::isBattleEndAction() const
{
	return true;
}

bool RetreatAction::validate(const IGameInfoCallback & game, const CBattleInfoCallback & battle, const BattleAction & action, spells::Problem & problem) const
{
	if(!battle.battleCanFlee(battle.sideToPlayer(action.side)))
	{
		problem.add(MetaString::createFromRawString("Cannot retreat!"));
		return false;
	}
	return true;
}

void RetreatAction::apply(IBattleActionEnvironment & env, const CBattleInfoCallback & battle, const BattleAction & action) const
{
	env.endBattle(EBattleResult::ESCAPE, battle.otherSide(action.side));
}

bool SurrenderAction::isTacticsAction() const
{
	return true;
}

bool SurrenderAction::isBattleEndAction() const
{
	return true;
}

bool SurrenderAction::validate(const IGameInfoCallback & game, const CBattleInfoCallback & battle, const BattleAction & action, spells::Problem & problem) const
{
	PlayerColor player = battle.sideToPlayer(action.side);
	int cost = battle.battleGetSurrenderCost(player);
	if(cost < 0)
	{
		problem.add(MetaString::createFromRawString("Cannot surrender!"));
		return false;
	}

	if(game.getResource(player, EGameResID::GOLD) < cost)
	{
		problem.add(MetaString::createFromRawString("Not enough gold to surrender!"));
		return false;
	}
	return true;
}

void SurrenderAction::apply(IBattleActionEnvironment & env, const CBattleInfoCallback & battle, const BattleAction & action) const
{
	PlayerColor player = battle.sideToPlayer(action.side);
	PlayerColor victor = battle.sideToPlayer(battle.otherSide(action.side));
	int cost = battle.battleGetSurrenderCost(player);
	env.giveResource(player, EGameResID::GOLD, -cost);
	if(victor.isValidPlayer())
		env.giveResource(victor, EGameResID::GOLD, cost);
	env.endBattle(EBattleResult::SURRENDER, battle.otherSide(action.side));
}
