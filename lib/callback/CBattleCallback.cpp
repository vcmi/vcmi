/*
 * CBattleCallback.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "CBattleCallback.h"

#include "CGameInterface.h"
#include "IClient.h"

#include "../UnlockGuard.h"
#include "../battle/CPlayerBattleCallback.h"
#include "../battle/IBattleState.h"
#include "../gameState/CGameState.h"
#include "../networkPacks/PacksForServer.h"

CBattleCallback::CBattleCallback(std::optional<PlayerColor> player, IClient * C):
	cl(C),
	player(player)
{
}

void CBattleCallback::battleMakeUnitAction(const BattleID & battleID, const BattleAction & action)
{
	MakeAction ma;
	ma.ba = action;
	ma.battleID = battleID;
	sendRequest(ma);
}

void CBattleCallback::battleMakeTacticAction(const BattleID & battleID, const BattleAction & action )
{
	MakeAction ma;
	ma.ba = action;
	ma.battleID = battleID;
	sendRequest(ma);
}

void CBattleCallback::battleFinishWithAI(const BattleID & battleID, const AutocombatPreferences & preferences)
{
	FinishBattleWithAI request;
	request.battleID = battleID;
	request.preferences = preferences;
	sendRequest(request);
}

std::optional<BattleAction> CBattleCallback::makeSurrenderRetreatDecision(const BattleID & battleID, const BattleStateInfoForRetreat & battleState)
{
	return cl->makeSurrenderRetreatDecision(getPlayerID().value(), battleID, battleState);
}

std::shared_ptr<CPlayerBattleCallback> CBattleCallback::getBattle(const BattleID & battleID)
{
	if (activeBattles.count(battleID))
		return activeBattles.at(battleID);

	const std::string playerName = player ? player->toString() : "none";
	throw std::runtime_error(
		"Failed to find battle " + std::to_string(battleID.getNum()) +
		" of player " + playerName +
		". Number of ongoing battles: " + std::to_string(activeBattles.size()));
}

std::optional<PlayerColor> CBattleCallback::getPlayerID() const
{
	return player;
}

void CBattleCallback::onBattleStarted(const IBattleInfo * info)
{
	const std::string playerName = player ? player->toString() : "none";

	if (activeBattles.count(info->getBattleID()) > 0)
		throw std::runtime_error(
			"Player " + playerName +
			" is already engaged in battle " + std::to_string(info->getBattleID().getNum()));

	// a spectator standing in for a player, e.g. under gosolo, also watches battles that player is not in
	PlayerColor viewer = getPlayerID().value();
	if(viewer != info->getSidePlayer(BattleSide::ATTACKER) && viewer != info->getSidePlayer(BattleSide::DEFENDER))
		viewer = PlayerColor::SPECTATOR;

	logGlobal->debug("Battle %d started for player %s", info->getBattleID(), playerName);
	activeBattles[info->getBattleID()] = std::make_shared<CPlayerBattleCallback>(info, viewer);
}

void CBattleCallback::onBattleEnded(const BattleID & battleID)
{
	const std::string playerName = player ? player->toString() : "none";

	if (activeBattles.count(battleID) == 0)
		throw std::runtime_error(
			"Player " + playerName +
			" is not engaged in battle " + std::to_string(battleID.getNum()));

	logGlobal->debug("Battle %d ended for player %s", battleID, playerName);
	activeBattles.erase(battleID);
}

std::map<BattleID, std::shared_ptr<CPlayerBattleCallback>> CBattleCallback::getActiveBattles()
{
	return activeBattles;
}

void CBattleCallback::battleMakeSpellAction(const BattleID & battleID, const BattleAction & action)
{
	assert(action.actionType == BattleActionID::HERO_SPELL);
	MakeAction mca(action);
	mca.battleID = battleID;
	sendRequest(mca);
}

int CBattleCallback::sendRequest(const CPackForServer & request)
{
	return cl->sendRequest(request, getPlayerID().value(), waitTillRealize);
}
