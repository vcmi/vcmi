/*
 * ServerBattleAI.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "ServerBattleAI.h"

#include "BattleProcessor.h"

#include "../CGameHandler.h"

#include "../../lib/CConfigHandler.h"
#include "../../lib/CStack.h"
#include "../../lib/battle/BattleInfo.h"
#include "../../lib/battle/BattleStateInfoForRetreat.h"
#include "../../lib/callback/AIFactory.h"
#include "../../lib/callback/BattlePackVisitors.h"
#include "../../lib/callback/CBattleCallback.h"
#include "../../lib/callback/CBattleGameInterface.h"
#include "../../lib/gameState/CGameState.h"
#include "../../lib/networkPacks/PacksForServer.h"

ServerBattleAI::ServerBattleAI(std::shared_ptr<CGameHandler> gameHandler, TaskScheduler scheduler)
	: gameHandler(std::move(gameHandler))
	, scheduler(std::move(scheduler))
{
	auto & neutral = controllers[PlayerColor::NEUTRAL];
	neutral.callback = std::make_shared<CBattleCallback>(PlayerColor::NEUTRAL, this);
	neutral.ai = AIFactory::createBattleAI(settings["ai"]["combatNeutralAI"].String());
	neutral.ai->initBattleInterface(this->gameHandler, neutral.callback);
}

ServerBattleAI::~ServerBattleAI() = default;

void ServerBattleAI::beforePackApplied(CPackForClient & pack)
{
	BattlePackBeforeApplyVisitor visitor(*this, gameHandler->gameState());
	pack.visit(visitor);
}

void ServerBattleAI::afterPackApplied(CPackForClient & pack)
{
	BattlePackAfterApplyVisitor visitor(*this, gameHandler->gameState());
	pack.visit(visitor);
}

void ServerBattleAI::forEachBattleInterface(const BattleInfo & battle, const std::function<void(IBattlePacksReceiver &)> & functor)
{
	for(const auto side : {BattleSide::ATTACKER, BattleSide::DEFENDER})
	{
		const auto controller = controllers.find(battle.getSidePlayer(side));
		if(controller != controllers.end())
			functor(*controller->second.ai);
	}
}

void ServerBattleAI::battleStarted(const BattleID & battleID)
{
	const auto & battle = *gameHandler->gameState().getBattle(battleID);

	// only the defender can be neutral, and sides of players are transferred to AI later
	if(battle.getSidePlayer(BattleSide::DEFENDER) == PlayerColor::NEUTRAL)
		joinBattle(controllers.at(PlayerColor::NEUTRAL), battle, BattleSide::DEFENDER);
}

void ServerBattleAI::battleFinished(const BattleID & battleID)
{
	vstd::erase_if(controllers, [&battleID](auto & entry)
	{
		auto & [player, controller] = entry;
		if(!controller.callback->getActiveBattles().count(battleID))
			return false;

		controller.callback->onBattleEnded(battleID);
		return player != PlayerColor::NEUTRAL;
	});
}

void ServerBattleAI::startPlayerBattleAction(const BattleID & battleID, PlayerColor color)
{
	schedule(battleID, color, [this, battleID, color](Controller & controller)
	{
		makeDecision(controller, battleID, color);
	});
}

void ServerBattleAI::battleSideControlledByAI(const BattleID & battleID, BattleSide side, const AutocombatPreferences & preferences)
{
	const auto & battle = *gameHandler->gameState().getBattle(battleID);
	const PlayerColor player = battle.getSidePlayer(side);

	auto & controller = controllers[player];
	controller.callback = std::make_shared<CBattleCallback>(player, this);
	controller.ai = AIFactory::createBattleAI(settings["ai"]["combatAlliedAI"].String());
	controller.ai->initBattleInterface(gameHandler, controller.callback, preferences);

	joinBattle(controller, battle, side);
	startPlayerBattleAction(battleID, player);
}

int ServerBattleAI::sendRequest(const CPackForServer & request, PlayerColor player, bool waitTillRealize)
{
	const auto & makeAction = dynamic_cast<const MakeAction &>(request);

	schedule(makeAction.battleID, player, [this, player, battleID = makeAction.battleID, action = makeAction.ba](Controller & controller)
	{
		if(!gameHandler->battles->makePlayerBattleAction(battleID, player, action))
			logGlobal->error("Battle AI of %s made an invalid action: %s", player.toString(), action.toString());
	});
	return 0;
}

std::optional<BattleAction> ServerBattleAI::makeSurrenderRetreatDecision(PlayerColor player, const BattleID & battleID, const BattleStateInfoForRetreat & battleState)
{
	return battleState.retreatFromStalemate();
}

void ServerBattleAI::joinBattle(Controller & controller, const BattleInfo & battle, BattleSide side)
{
	controller.callback->onBattleStarted(&battle);
	controller.ai->battleStart(battle.getBattleID(), battle.getSideArmy(BattleSide::ATTACKER), battle.getSideArmy(BattleSide::DEFENDER), battle.getLocation(),
		battle.getSideHero(BattleSide::ATTACKER), battle.getSideHero(BattleSide::DEFENDER), side, battle.replayAllowed);
}

void ServerBattleAI::schedule(const BattleID & battleID, const PlayerColor & player, std::function<void(Controller &)> task)
{
	if(!vstd::contains(controllers, player))
		return; // player is controlled by a client

	scheduler([weakThis = weak_from_this(), battleID, player, task = std::move(task)]()
	{
		const auto self = weakThis.lock();
		if(!self)
			return; // game is over

		const auto controller = self->controllers.find(player);
		if(controller != self->controllers.end() && controller->second.callback->getActiveBattles().count(battleID))
			task(controller->second);
	});
}

void ServerBattleAI::makeDecision(Controller & controller, const BattleID & battleID, const PlayerColor & player)
{
	const auto & battle = *gameHandler->gameState().getBattle(battleID);

	if(battle.getTacticDist() != 0)
	{
		if(battle.getSidePlayer(battle.getTacticsSide()) == player)
			controller.ai->yourTacticPhase(battleID, battle.getTacticDist());
		return;
	}

	const CStack * activeUnit = battle.battleGetStackByID(battle.getActiveStackID(), false);
	// control may be transferred while a unit of the enemy is active
	if(activeUnit && battle.battleGetOwner(activeUnit) == player)
		controller.ai->activeStack(battleID, activeUnit);
}
