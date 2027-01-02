/*
 * BattlePackVisitors.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../networkPacks/NetPackVisitor.h"

class BattleID;
class BattleInterfaceHost;
class CGameState;
class IBattlePacksReceiver;

class DLL_LINKAGE BattlePackVisitorBase : public ICPackVisitor
{
protected:
	BattleInterfaceHost & host;
	const CGameState & gs;

	BattlePackVisitorBase(BattleInterfaceHost & host, const CGameState & gs);

	/// Calls method of every interface that receives events of this battle
	template<typename... Args, typename... Args2>
	void notifyBattleInterfaces(const BattleID & battleID, void (IBattlePacksReceiver::*method)(const BattleID &, Args...), const Args2 &... args) const;
};

/// Forwards battle packs to battle interfaces, must visit a pack before it is applied to gamestate
class DLL_LINKAGE BattlePackBeforeApplyVisitor : public BattlePackVisitorBase
{
public:
	BattlePackBeforeApplyVisitor(BattleInterfaceHost & host, const CGameState & gs);

	void visitBattleStart(BattleStart & pack) override;
	void visitBattleNextRound(BattleNextRound & pack) override;
	void visitBattleUpdateGateState(BattleUpdateGateState & pack) override;
	void visitBattleResult(BattleResult & pack) override;
	void visitBattleStackMoved(BattleStackMoved & pack) override;
	void visitBattleAttack(BattleAttack & pack) override;
	void visitStartAction(StartAction & pack) override;
	void visitStacksInjured(StacksInjured & pack) override;
};

/// Forwards battle packs to battle interfaces, must visit a pack after it is applied to gamestate
class DLL_LINKAGE BattlePackAfterApplyVisitor : public BattlePackVisitorBase
{
public:
	BattlePackAfterApplyVisitor(BattleInterfaceHost & host, const CGameState & gs);

	void visitBattleStart(BattleStart & pack) override;
	void visitBattleNextRound(BattleNextRound & pack) override;
	void visitBattleTacticsEnded(BattleTacticsEnded & pack) override;
	void visitBattleSideControlledByAI(BattleSideControlledByAI & pack) override;
	void visitBattleSetActiveStack(BattleSetActiveStack & pack) override;
	void visitBattleLogMessage(BattleLogMessage & pack) override;
	void visitBattleTriggerEffect(BattleTriggerEffect & pack) override;
	void visitBattleAnimationPlayed(BattleAnimationPlayed & pack) override;
	void visitBattleSpellCast(BattleSpellCast & pack) override;
	void visitSetStackEffect(SetStackEffect & pack) override;
	void visitBattleUnitsChanged(BattleUnitsChanged & pack) override;
	void visitBattleObstaclesChanged(BattleObstaclesChanged & pack) override;
	void visitCatapultAttack(CatapultAttack & pack) override;
	void visitEndAction(EndAction & pack) override;
};
