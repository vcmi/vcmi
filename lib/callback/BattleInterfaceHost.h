/*
 * BattleInterfaceHost.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../battle/BattleAction.h"

class BattleID;
class BattleInfo;
class IBattlePacksReceiver;
class PlayerColor;

enum class BattleSide : int8_t;
struct AutocombatPreferences;

/// Owner of interfaces that take part in battles, either controlled by AI or by a human.
/// Battle packs are forwarded to these interfaces by BattlePackBeforeApplyVisitor and BattlePackAfterApplyVisitor
class DLL_LINKAGE BattleInterfaceHost
{
public:
	/// Action that is being executed, set between StartAction and EndAction packs
	std::optional<BattleAction> currentBattleAction;

	virtual ~BattleInterfaceHost() = default;

	/// Calls functor for every owned interface that receives events of this battle
	virtual void forEachBattleInterface(const BattleInfo & battle, const std::function<void(IBattlePacksReceiver &)> & functor) = 0;

	/// Called after battle was added to gamestate
	virtual void battleStarted(const BattleID & battleID) = 0;
	/// Called after interfaces were notified about the result, while battle is still in gamestate
	virtual void battleFinished(const BattleID & battleID) = 0;
	/// Called on BattleSetActiveStack, except for automatic actions. Color is the player that controls the active unit
	virtual void startPlayerBattleAction(const BattleID & battleID, PlayerColor color) = 0;
	/// Called when control of this side is transferred to server-side AI until the end of the battle
	virtual void battleSideControlledByAI(const BattleID & battleID, BattleSide side, const AutocombatPreferences & preferences) = 0;
};
