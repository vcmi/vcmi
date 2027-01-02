/*
 * ServerBattleAI.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../../lib/callback/BattleInterfaceHost.h"
#include "../../lib/callback/IClient.h"
#include "../../lib/constants/EntityIdentifiers.h"

class CBattleCallback;
class CBattleGameInterface;
class CGameHandler;
struct CPackForClient;

/// Battle AIs that run on the server: of neutral units, and of sides whose control was transferred by BattleSideControlledByAI.
class ServerBattleAI final : public BattleInterfaceHost, public IClient, public std::enable_shared_from_this<ServerBattleAI>, boost::noncopyable
{
public:
	/// Runs task later on the server thread
	using TaskScheduler = std::function<void(std::function<void()>)>;

	ServerBattleAI(std::shared_ptr<CGameHandler> gameHandler, TaskScheduler scheduler);
	~ServerBattleAI();

	/// Must be called for every pack before it is applied to gamestate of the server
	void beforePackApplied(CPackForClient & pack);
	/// Must be called for every pack after it is applied to gamestate of the server
	void afterPackApplied(CPackForClient & pack);

private:
	struct Controller
	{
		std::shared_ptr<CBattleCallback> callback;
		std::shared_ptr<CBattleGameInterface> ai;
	};

	std::shared_ptr<CGameHandler> gameHandler;
	TaskScheduler scheduler;
	std::map<PlayerColor, Controller> controllers;

	// BattleInterfaceHost impl
	void forEachBattleInterface(const BattleInfo & battle, const std::function<void(IBattlePacksReceiver &)> & functor) override;
	void battleStarted(const BattleID & battleID) override;
	void battleFinished(const BattleID & battleID) override;
	void startPlayerBattleAction(const BattleID & battleID, PlayerColor color) override;
	void battleSideControlledByAI(const BattleID & battleID, BattleSide side, const AutocombatPreferences & preferences) override;

	// IClient impl
	int sendRequest(const CPackForServer & request, PlayerColor player, bool waitTillRealize) override;
	std::optional<BattleAction> makeSurrenderRetreatDecision(PlayerColor player, const BattleID & battleID, const BattleStateInfoForRetreat & battleState) override;

	void joinBattle(Controller & controller, const BattleInfo & battle, BattleSide side);
	/// Runs task later on the server thread, or drops it if AI of the player is no longer in the battle.
	/// Needed for all decisions and actions of AI, since packs are applied in the middle of other game logic
	void schedule(const BattleID & battleID, const PlayerColor & player, std::function<void(Controller &)> task);
	void makeDecision(Controller & controller, const BattleID & battleID, const PlayerColor & player);
};
