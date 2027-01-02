/*
 * BattlePackVisitors.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "BattlePackVisitors.h"

#include "BattleInterfaceHost.h"
#include "IBattlePacksReceiver.h"

#include "../CStack.h"
#include "../battle/BattleInfo.h"
#include "../gameState/CGameState.h"
#include "../networkPacks/PacksForClientBattle.h"
#include "../networkPacks/SetStackEffect.h"

BattlePackVisitorBase::BattlePackVisitorBase(BattleInterfaceHost & host, const CGameState & gs)
	: host(host)
	, gs(gs)
{
}

template<typename... Args, typename... Args2>
void BattlePackVisitorBase::notifyBattleInterfaces(const BattleID & battleID, void (IBattlePacksReceiver::*method)(const BattleID &, Args...), const Args2 &... args) const
{
	const auto * battle = gs.getBattle(battleID);
	if(!battle)
		throw std::runtime_error("Received a pack for battle " + std::to_string(battleID.getNum()) + " that is not in the gamestate!");

	host.forEachBattleInterface(*battle, [&](IBattlePacksReceiver & receiver)
	{
		(receiver.*method)(battleID, args...);
	});
}

BattlePackBeforeApplyVisitor::BattlePackBeforeApplyVisitor(BattleInterfaceHost & host, const CGameState & gs)
	: BattlePackVisitorBase(host, gs)
{
}

void BattlePackBeforeApplyVisitor::visitBattleStart(BattleStart & pack)
{
	// battle is not in the gamestate yet
	host.forEachBattleInterface(*pack.info, [&pack](IBattlePacksReceiver & receiver)
	{
		receiver.battleStartBefore(pack.battleID, pack.info->getSideArmy(BattleSide::ATTACKER), pack.info->getSideArmy(BattleSide::DEFENDER),
			pack.info->tile, pack.info->getSideHero(BattleSide::ATTACKER), pack.info->getSideHero(BattleSide::DEFENDER));
	});
}

void BattlePackBeforeApplyVisitor::visitBattleNextRound(BattleNextRound & pack)
{
	notifyBattleInterfaces(pack.battleID, &IBattlePacksReceiver::battleNewRoundFirst);
}

void BattlePackBeforeApplyVisitor::visitBattleUpdateGateState(BattleUpdateGateState & pack)
{
	notifyBattleInterfaces(pack.battleID, &IBattlePacksReceiver::battleGateStateChanged, pack.state);
}

void BattlePackBeforeApplyVisitor::visitBattleResult(BattleResult & pack)
{
	notifyBattleInterfaces(pack.battleID, &IBattlePacksReceiver::battleEnd, &pack, pack.questionID);
	host.battleFinished(pack.battleID);
}

void BattlePackBeforeApplyVisitor::visitBattleStackMoved(BattleStackMoved & pack)
{
	const CStack * movedStack = gs.getBattle(pack.battleID)->battleGetStackByID(pack.stack);
	notifyBattleInterfaces(pack.battleID, &IBattlePacksReceiver::battleStackMoved, movedStack, pack.tilesToMove, pack.distance, pack.teleporting);
}

void BattlePackBeforeApplyVisitor::visitBattleAttack(BattleAttack & pack)
{
	notifyBattleInterfaces(pack.battleID, &IBattlePacksReceiver::battleAttack, &pack);

	// battleStacksAttacked should be executed before BattleAttack.applyGs() to play animation before damaging unit
	// so this has to be here instead of BattlePackAfterApplyVisitor
	notifyBattleInterfaces(pack.battleID, &IBattlePacksReceiver::battleStacksAttacked, pack.bsa, pack.shot());
}

void BattlePackBeforeApplyVisitor::visitStartAction(StartAction & pack)
{
	host.currentBattleAction = pack.ba;
	notifyBattleInterfaces(pack.battleID, &IBattlePacksReceiver::actionStarted, pack.ba);
}

void BattlePackBeforeApplyVisitor::visitStacksInjured(StacksInjured & pack)
{
	notifyBattleInterfaces(pack.battleID, &IBattlePacksReceiver::battleStacksAttacked, pack.stacks, false);
}

BattlePackAfterApplyVisitor::BattlePackAfterApplyVisitor(BattleInterfaceHost & host, const CGameState & gs)
	: BattlePackVisitorBase(host, gs)
{
}

void BattlePackAfterApplyVisitor::visitBattleStart(BattleStart & pack)
{
	host.battleStarted(pack.battleID);
}

void BattlePackAfterApplyVisitor::visitBattleNextRound(BattleNextRound & pack)
{
	notifyBattleInterfaces(pack.battleID, &IBattlePacksReceiver::battleNewRound);
}

void BattlePackAfterApplyVisitor::visitBattleTacticsEnded(BattleTacticsEnded & pack)
{
	notifyBattleInterfaces(pack.battleID, &IBattlePacksReceiver::battleTacticsEnded);
}

void BattlePackAfterApplyVisitor::visitBattleSideControlledByAI(BattleSideControlledByAI & pack)
{
	host.battleSideControlledByAI(pack.battleID, pack.side, pack.preferences);
}

void BattlePackAfterApplyVisitor::visitBattleSetActiveStack(BattleSetActiveStack & pack)
{
	if(pack.reason == BattleUnitTurnReason::AUTOMATIC_ACTION)
		return;

	const auto * battle = gs.getBattle(pack.battleID);
	const CStack * activated = battle->battleGetStackByID(pack.stack);

	host.startPlayerBattleAction(pack.battleID, battle->battleGetOwner(activated));
}

void BattlePackAfterApplyVisitor::visitBattleLogMessage(BattleLogMessage & pack)
{
	notifyBattleInterfaces(pack.battleID, &IBattlePacksReceiver::battleLogMessage, pack.lines);
}

void BattlePackAfterApplyVisitor::visitBattleTriggerEffect(BattleTriggerEffect & pack)
{
	notifyBattleInterfaces(pack.battleID, &IBattlePacksReceiver::battleTriggerEffect, pack);
}

void BattlePackAfterApplyVisitor::visitBattleAnimationPlayed(BattleAnimationPlayed & pack)
{
	notifyBattleInterfaces(pack.battleID, &IBattlePacksReceiver::battleAnimationPlayed, pack);
}

void BattlePackAfterApplyVisitor::visitBattleSpellCast(BattleSpellCast & pack)
{
	notifyBattleInterfaces(pack.battleID, &IBattlePacksReceiver::battleSpellCast, &pack);
}

void BattlePackAfterApplyVisitor::visitSetStackEffect(SetStackEffect & pack)
{
	notifyBattleInterfaces(pack.battleID, &IBattlePacksReceiver::battleStacksEffectsSet, pack);
}

void BattlePackAfterApplyVisitor::visitBattleUnitsChanged(BattleUnitsChanged & pack)
{
	notifyBattleInterfaces(pack.battleID, &IBattlePacksReceiver::battleUnitsChanged, pack.changedStacks);
}

void BattlePackAfterApplyVisitor::visitBattleObstaclesChanged(BattleObstaclesChanged & pack)
{
	notifyBattleInterfaces(pack.battleID, &IBattlePacksReceiver::battleObstaclesChanged, pack.change);
}

void BattlePackAfterApplyVisitor::visitCatapultAttack(CatapultAttack & pack)
{
	notifyBattleInterfaces(pack.battleID, &IBattlePacksReceiver::battleCatapultAttacked, pack);
}

void BattlePackAfterApplyVisitor::visitEndAction(EndAction & pack)
{
	notifyBattleInterfaces(pack.battleID, &IBattlePacksReceiver::actionFinished, host.currentBattleAction.value());
	host.currentBattleAction.reset();
}
