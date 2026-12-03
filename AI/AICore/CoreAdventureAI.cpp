/*
 * CoreAdventureAI.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "CoreAdventureAI.h"

#include "AICoreJson.h"
#include "ActionExecutor.h"
#include "OptionEnumerator.h"
#include "PlayerView.h"

#include "../../lib/AsyncRunner.h"
#include "../../lib/CConfigHandler.h"
#include "../../lib/CCreatureHandler.h"
#include "../../lib/CStack.h"
#include "../../lib/CThreadHelper.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/gameState/InfoAboutArmy.h"
#include "../../lib/texts/MetaString.h"
#include "../../lib/UnlockGuard.h"
#include "../../lib/battle/CPlayerBattleCallback.h"
#include "../../lib/callback/CBattleCallback.h"
#include "../../lib/callback/CCallback.h"
#include "../../lib/gameState/CGameState.h"
#include "../../lib/gameState/EVictoryLossCheckResult.h"
#include "../../lib/mapObjects/CGDwelling.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/networkPacks/Component.h"
#include "../../lib/networkPacks/PacksForClient.h"
#include "../../lib/networkPacks/PacksForClientBattle.h"
#include "../../lib/pathfinder/PathfinderCache.h"
#include "../../lib/pathfinder/PathfinderOptions.h"

namespace AICore
{
CoreAdventureAI::CoreAdventureAI() = default;

CoreAdventureAI::~CoreAdventureAI()
{
	// Derived classes call finish() from their own destructor, while their hooks still exist
	status.setGameEnded();
	stopTasks();
}

void CoreAdventureAI::stopTasks()
{
	if(asyncTasks)
	{
		asyncTasks->wait();
		asyncTasks.reset();
	}
}

std::string CoreAdventureAI::getBattleAIName() const
{
	if(settings["ai"]["combatEnemyAI"].getType() == JsonNode::JsonType::DATA_STRING)
		return settings["ai"]["combatEnemyAI"].String();
	return "BattleAI";
}

ActionExecutor & CoreAdventureAI::actions()
{
	return *executor;
}

PathfinderCache & CoreAdventureAI::paths()
{
	return *pathfinderCache;
}

// ---------------------------------------------------------------------------
// Status tracking

void CoreAdventureAI::requestSent(const CPackForServer * pack, int requestID)
{
	status.requestSent(pack, requestID);
}

void CoreAdventureAI::requestRealized(PackageApplied * pa)
{
	status.requestRealized(pa);
}

void CoreAdventureAI::playerBlocked(int reason, bool start)
{
	status.playerBlocked(reason, start);
}

void CoreAdventureAI::heroVisit(const CGHeroInstance * visitor, const CGObjectInstance * visitedObj, bool start)
{
	status.heroVisit(start);
}

void CoreAdventureAI::battleStart(const BattleID & battleID, const CCreatureSet * army1, const CCreatureSet * army2, int3 tile, const CGHeroInstance * hero1, const CGHeroInstance * hero2, BattleSide side, bool replayAllowed)
{
	status.battleStarted();
	CAdventureAI::battleStart(battleID, army1, army2, tile, hero1, hero2, side, replayAllowed);
}

void CoreAdventureAI::battleEnd(const BattleID & battleID, const BattleResult * br, QuestionID questionID)
{
	auto battle = cbc->getBattle(battleID);
	const bool won = battle && br->winner == battle->battleGetMySide();
	if(controlsBattles())
	{
		JsonNode message;
		message["type"].String() = "battle_end";
		message["battle_id"].Integer() = battleID.getNum();
		message["won"].Bool() = won;
		message["server_rejected_actions"].Integer() = status.battleActionsRejected(); // whole game so far
		notify(message);
	}
	{
		JsonNode summary;
		summary["battle_id"].Integer() = battleID.getNum();
		summary["won"].Bool() = won;
		summary["day"].Integer() = cc->getCalendar().getCurrentDay();
		std::string enemy = "neutral";
		if(battle && battle->battleHasHero(CBattleInfoEssentials::otherSide(battle->battleGetMySide())))
			enemy = battle->battleGetEnemyHero().name.toString(LIBRARY->staticTexts());
		summary["enemy"].String() = enemy;
		onBattleResult(summary);
	}
	lastBattleResult = JsonNode();
	CAdventureAI::battleEnd(battleID, br, questionID);
}

void CoreAdventureAI::battleEnded()
{
	status.battleEnded();
}

void CoreAdventureAI::gameOver(PlayerColor player, const EVictoryLossCheckResult & victoryLossCheckResult)
{
	JsonNode message;
	message["type"].String() = "game_over";
	message["player"].String() = player.toString();
	message["victory"].Bool() = victoryLossCheckResult.victory();
	message["me"].Bool() = player == playerID;
	message["day"].Integer() = cc->getCalendar().getCurrentDay();
	notify(message);

	if(player == playerID)
		status.setGameEnded();
}

// ---------------------------------------------------------------------------
// Lifecycle

void CoreAdventureAI::initGameInterface(std::shared_ptr<Environment> ENV, std::shared_ptr<CCallback> callback)
{
	env = ENV;
	cbc = callback;
	cc = callback;
	playerID = cc->getPlayerID().value();
	cc->waitTillRealize = true;

	asyncTasks = std::make_unique<AsyncRunner>();
	pathfinderCache = std::make_unique<PathfinderCache>(cc.get(), PathfinderOptions(*cc));
	view = std::make_unique<PlayerView>(*cc, *pathfinderCache);
	executor = std::make_unique<ActionExecutor>(*cc, *pathfinderCache, status);

	onGameStart();
}

JsonNode CoreAdventureAI::describeGame() const
{
	return view->describeGame();
}

void CoreAdventureAI::finish()
{
	status.setGameEnded();
	interrupt();
	stopTasks();
}

void CoreAdventureAI::yourTurn(QuestionID questionID)
{
	status.setHavingTurn(true);
	status.addQuestion(questionID);
	answerAsync(questionID, 0);

	asyncTasks->run([this]()
	{
		ScopedThreadName guard(aiName() + "::turn");
		std::shared_lock gsLock(CGameState::mutex);
		try
		{
			playTurn();
		}
		catch(const std::exception & e)
		{
			// the game ending (e.g. at the day cap) stops the turn's thread; that is not an error
			if(status.gameEnded())
				logAi->info("%s: turn stopped, the game is over (%s)", aiName(), e.what());
			else
				logAi->error("%s: turn aborted: %s", aiName(), e.what());
		}
		onTurnFinished();
	});
}

void CoreAdventureAI::playTurn()
{
	status.waitTillFree();
	logAi->info("%s: player %s starting turn, day %d", aiName(), playerID.toString(), cc->getCalendar().getCurrentDay());
	onTurnStarted();

	JsonNode lastResult;
	int actionCount = 0;
	while(true)
	{
		if(status.gameEnded())
			return;

		pathfinderCache->invalidatePaths();
		JsonNode state = view->describeState(lastResult);
		state["options"] = enumerateAdventureOptions(*cc, state);

		JsonNode action;
		{
			// Let the game state change while the front end thinks
			auto unlock = vstd::makeUnlockSharedGuard(CGameState::mutex);
			action = chooseAction(state);
		}

		if(action.isNull())
		{
			logAi->error("%s: no controller, ending turn", aiName());
			break;
		}

		bool endTurn = false;
		try
		{
			lastResult = executor->execute(action, endTurn);
		}
		catch(const std::exception & e)
		{
			lastResult = errorResult(e.what());
		}
		lastResult["action"] = action;
		++actionCount;

		if(endTurn)
			break;
		if(actionCount > 500)
		{
			logAi->warn("%s: action limit reached, ending turn", aiName());
			break;
		}
	}

	finishTurn();
}

void CoreAdventureAI::finishTurn()
{
	status.waitTillFree();
	if(cc->getPlayerStatus(playerID) != EPlayerStatus::INGAME)
		return;

	onTurnEnding();

	// Repeated until this turn is over, but only this one: the next turn may already have started
	const int turn = status.currentTurn();
	for(int attempt = 0; attempt < 10; ++attempt)
	{
		cc->endTurn();
		if(!status.havingTurn(turn) || status.gameEnded())
			break;
	}
}

// ---------------------------------------------------------------------------
// Battles: one decision per unit turn when the front end handles battles

void CoreAdventureAI::activeStack(const BattleID & battleID, const CStack * stack)
{
	auto battle = cbc->getBattle(battleID);
	const bool siegeHelper = stack->isCatapult() || (stack->hasBonusOfType(BonusType::SIEGE_WEAPON) && stack->hasBonusOfType(BonusType::HEALER));
	if(!controlsBattles() || !battle || battle->battleGetTacticDist() > 0 || siegeHelper || !asyncTasks)
	{
		CAdventureAI::activeStack(battleID, stack);
		return;
	}

	// This is the network thread: the front end may take seconds (an HTTP call), so the decision is
	// made on a worker, which then sends the action
	const uint32_t unitID = stack->unitId();
	asyncTasks->run([this, battleID, unitID]()
	{
		ScopedThreadName guard(aiName() + "::battle");
		std::shared_lock gsLock(CGameState::mutex);
		try
		{
			auto battleNow = cbc->getBattle(battleID);
			if(!battleNow || status.gameEnded())
				return;
			const CStack * unit = battleNow->battleGetStackByID(unitID, false);
			if(!unit)
				return;
			playBattleTurn(battleID, unit);
		}
		catch(const std::exception & e)
		{
			logAi->debug("%s: battle turn not played: %s", aiName(), e.what());
		}
	});
}

void CoreAdventureAI::playBattleTurn(const BattleID & battleID, const CStack * stack)
{
	auto battle = cbc->getBattle(battleID);
	BattleTurnOptions options = enumerateBattleTurn(*cc, battleID, *battle, stack);
	if(!lastBattleResult.isNull())
		options.message["last_result"] = lastBattleResult;
	lastBattleResult = JsonNode();

	JsonNode reply;
	{
		// Nothing in the battle moves until this unit acts, but the rest of the game may
		auto unlock = vstd::makeUnlockSharedGuard(CGameState::mutex);
		reply = chooseBattleAction(options.message);
	}
	auto battleNow = cbc->getBattle(battleID);
	if(!battleNow)
		return;

	auto decision = options.decide(reply, *cc, *battleNow, stack);
	lastBattleResult["ok"].Bool() = decision.kind != BattleTurnOptions::Kind::INVALID;
	if(decision.kind == BattleTurnOptions::Kind::INVALID)
		lastBattleResult["error"].String() = decision.error;
	lastBattleResult["action"] = reply;

	switch(decision.kind)
	{
		case BattleTurnOptions::Kind::UNIT_ACTION:
			cbc->battleMakeUnitAction(battleID, decision.action);
			break;
		case BattleTurnOptions::Kind::HERO_SPELL:
			// after a hero spell the same unit is asked again for its own action
			cbc->battleMakeSpellAction(battleID, decision.action);
			break;
		case BattleTurnOptions::Kind::AUTO:
		case BattleTurnOptions::Kind::INVALID:
			CAdventureAI::activeStack(battleID, stack);
			break;
	}
}

// ---------------------------------------------------------------------------
// Dialogs: asked to the front end when it handles dialogs, otherwise default answers

void CoreAdventureAI::answerAsync(QuestionID questionID, int selection)
{
	if(!asyncTasks)
		return;
	asyncTasks->run([this, questionID, selection]()
	{
		ScopedThreadName guard(aiName() + "::answer");
		std::shared_lock gsLock(CGameState::mutex);
		try
		{
			if(questionID != QuestionID(-1))
				cc->selectionMade(selection, questionID);
		}
		catch(const std::exception & e)
		{
			logAi->debug("%s: answer not sent: %s", aiName(), e.what());
		}
	});
}

void CoreAdventureAI::askQuestion(QuestionID questionID, JsonNode question, int defaultValue, std::function<void(const JsonNode &)> beforeAnswer)
{
	status.addQuestion(questionID);
	if(!asyncTasks)
		return;

	question["type"].String() = "question";
	question["default"].Integer() = defaultValue;

	asyncTasks->run([this, questionID, question, defaultValue, beforeAnswer]()
	{
		ScopedThreadName guard(aiName() + "::question");
		std::shared_lock gsLock(CGameState::mutex);

		int answer = defaultValue;
		JsonNode reply;
		if(controlsDialogs())
		{
			auto unlock = vstd::makeUnlockSharedGuard(CGameState::mutex);
			reply = answerQuestion(question);
		}
		if(reply["value"].isNumber())
		{
			int value = static_cast<int>(reply["value"].Integer());
			for(const auto & choice : question["choices"].Vector())
				if(choice["value"].Integer() == value)
					answer = value;
			if(answer != value)
				logAi->warn("%s: answer %d is not a valid choice for %s, using %d", aiName(), value, question["kind"].String(), answer);
		}

		try
		{
			if(beforeAnswer)
				beforeAnswer(reply);

			if(questionID != QuestionID(-1))
				cc->selectionMade(answer, questionID);
		}
		catch(const std::exception & e)
		{
			logAi->debug("%s: answer not sent: %s", aiName(), e.what());
		}
	});
}

void CoreAdventureAI::heroGotLevel(const CGHeroInstance * hero, PrimarySkill pskill, const std::vector<SecondarySkill> & skills, bool moreLevelsFollow, QuestionID questionID)
{
	JsonNode question;
	question["kind"].String() = "level_up";
	question["hero"].Integer() = hero->id.getNum();
	question["level"].Integer() = hero->level;
	question["primary_skill"].String() = PrimarySkill::encode(pskill.getNum());
	question["choices"].Vector();
	for(size_t i = 0; i < skills.size(); ++i)
		question["choices"].Vector().push_back(choice(static_cast<int>(i), SecondarySkill::encode(skills[i].getNum())));
	if(skills.empty())
		question["choices"].Vector().push_back(choice(0, "none"));
	askQuestion(questionID, question, 0);
}

void CoreAdventureAI::commanderGotLevel(const CCommanderInstance * commander, std::vector<ui32> skills, bool moreLevelsFollow, QuestionID questionID)
{
	JsonNode question;
	question["kind"].String() = "commander_level_up";
	question["choices"].Vector();
	for(size_t i = 0; i < std::max<size_t>(skills.size(), 1); ++i)
		question["choices"].Vector().push_back(choice(static_cast<int>(i), "option " + std::to_string(i)));
	askQuestion(questionID, question, 0);
}

void CoreAdventureAI::showBlockingDialog(const std::string & text, const std::vector<Component> & components, QuestionID questionID, const int soundID, bool selection, bool cancel, bool safeToAutoaccept)
{
	JsonNode question;
	question["text"].String() = text;
	question["components"].Vector();
	for(const auto & component : components)
		question["components"].Vector().emplace_back(componentLabel(component));
	question["choices"].Vector();

	int defaultValue = 0;
	if(selection)
	{
		// pick one of the components (numbered from 1); 0 declines when the dialog allows it
		question["kind"].String() = "choose";
		for(size_t i = 0; i < components.size(); ++i)
			question["choices"].Vector().push_back(choice(static_cast<int>(i + 1), componentLabel(components[i])));
		if(cancel)
			question["choices"].Vector().push_back(choice(0, "decline"));
		defaultValue = 1;
	}
	else if(cancel)
	{
		question["kind"].String() = "yes_no";
		question["choices"].Vector().push_back(choice(1, "yes"));
		question["choices"].Vector().push_back(choice(0, "no"));
		defaultValue = 1;
	}
	else
	{
		question["kind"].String() = "acknowledge";
		question["choices"].Vector().push_back(choice(0, "ok"));
	}
	askQuestion(questionID, question, defaultValue);
}

void CoreAdventureAI::showTeleportDialog(const CGHeroInstance * hero, TeleportChannelID channel, TTeleportExitsList exits, bool impassable, QuestionID questionID)
{
	if(impassable)
	{
		status.addQuestion(questionID);
		answerAsync(questionID, -1);
		return;
	}

	// A hero walking a path through this teleport takes the exit the path was planned with
	int3 planned = status.plannedTeleportExit();
	if(planned.isValid())
	{
		for(size_t i = 0; i < exits.size(); ++i)
		{
			const auto * exitObject = cc->tryGetObj(exits[i].first);
			if(exits[i].second == planned || (exitObject && exitObject->visitablePos() == planned))
			{
				status.addQuestion(questionID);
				answerAsync(questionID, static_cast<int>(i));
				return;
			}
		}
	}

	JsonNode question;
	question["kind"].String() = "teleport";
	question["hero"].Integer() = hero->id.getNum();
	question["choices"].Vector();
	question["choices"].Vector().push_back(choice(-1, "random"));
	for(size_t i = 0; i < exits.size(); ++i)
	{
		auto entry = choice(static_cast<int>(i), "exit");
		entry["pos"] = tileToJson(exits[i].second);
		question["choices"].Vector().push_back(entry);
	}
	askQuestion(questionID, question, -1);
}

void CoreAdventureAI::showGarrisonDialog(const CArmedInstance * up, const CGHeroInstance * down, QuestionID questionID, const MetaString & customTitle)
{
	status.addQuestion(questionID);
	answerAsync(questionID, 0);
}

void CoreAdventureAI::showMapObjectSelectDialog(QuestionID questionID, const Component & icon, const MetaString & title, const MetaString & description, const std::vector<ObjectInstanceID> & objects)
{
	status.addQuestion(questionID);
	if(!asyncTasks)
		return;
	asyncTasks->run([this, questionID]()
	{
		std::shared_lock gsLock(CGameState::mutex);
		try
		{
			cc->sendQuestionAnswer(std::nullopt, questionID);
		}
		catch(const std::exception & e)
		{
			logAi->debug("%s: answer not sent: %s", aiName(), e.what());
		}
	});
}

void CoreAdventureAI::showRecruitmentDialog(const CGDwelling * dwelling, const CArmedInstance * dst, int level, QuestionID questionID)
{
	// A hero visiting a creature dwelling: the front end may recruit before the dialog closes
	JsonNode question;
	question["kind"].String() = "recruit";
	question["dwelling"].Integer() = dwelling->id.getNum();
	question["hero"].Integer() = dst->id.getNum();
	question["offers"].Vector();
	for(size_t i = 0; i < dwelling->creatures.size(); ++i)
	{
		const auto & [available, creatureIDs] = dwelling->creatures[i];
		for(const auto & creatureID : creatureIDs)
		{
			JsonNode offer;
			offer["creature"].String() = creatureID.toCreature()->getJsonKey();
			offer["creature_id"].Integer() = creatureID.getNum();
			offer["available"].Integer() = available;
			offer["cost"] = resourcesToJson(creatureID.toCreature()->getFullRecruitCost());
			question["offers"].Vector().push_back(offer);
		}
	}
	question["choices"].Vector().push_back(choice(0, "close"));

	const ObjectInstanceID dwellingID = dwelling->id;
	const ObjectInstanceID recruiterID = dst->id;
	askQuestion(questionID, question, 0, [this, dwellingID, recruiterID](const JsonNode & reply)
	{
		const auto * d = dynamic_cast<const CGDwelling *>(cc->tryGetObj(dwellingID));
		const auto * recruiter = dynamic_cast<const CArmedInstance *>(cc->tryGetObj(recruiterID));
		if(!d || !recruiter)
			return;
		for(const auto & order : reply["recruit"].Vector())
		{
			CreatureID creature(static_cast<int32_t>(order["creature"].Integer()));
			int amount = static_cast<int>(order["amount"].Integer());
			for(size_t level = 0; level < d->creatures.size(); ++level)
			{
				if(!vstd::contains(d->creatures[level].second, creature))
					continue;
				vstd::amin(amount, static_cast<int>(d->creatures[level].first));
				vstd::amin(amount, cc->getResourceAmount().affordableCount(creature.toCreature()->getFullRecruitCost()));
				if(amount > 0 && recruiter->getSlotFor(creature).validSlot())
					cc->recruitCreatures(d, recruiter, creature, amount, static_cast<int>(level));
				break;
			}
		}
	});
}

void CoreAdventureAI::showMarketWindow(const IMarket * market, const CGHeroInstance * visitor, QuestionID questionID)
{
	status.addQuestion(questionID);
	answerAsync(questionID, 0);
}

void CoreAdventureAI::showUniversityWindow(const IMarket * market, const CGHeroInstance * visitor, QuestionID questionID)
{
	status.addQuestion(questionID);
	answerAsync(questionID, 0);
}

void CoreAdventureAI::showTavernWindow(const CGObjectInstance * object, const CGHeroInstance * visitor, QuestionID questionID)
{
	status.addQuestion(questionID);
	answerAsync(questionID, 0);
}

void CoreAdventureAI::heroExchangeStarted(ObjectInstanceID hero1, ObjectInstanceID hero2, QuestionID questionID)
{
	status.addQuestion(questionID);
	auto plan = status.plannedExchange();
	const bool planned = plan && ((plan->hero == hero1 && plan->other == hero2) || (plan->hero == hero2 && plan->other == hero1));
	if(!planned || !asyncTasks)
	{
		answerAsync(questionID, 0);
		return;
	}
	// An "exchange" action walked one hero onto the other: trade while the window is open, then close it
	asyncTasks->run([this, plan, questionID]()
	{
		ScopedThreadName guard(aiName() + "::exchange");
		std::shared_lock gsLock(CGameState::mutex);
		auto done = *plan;
		try
		{
			const auto * hero = cc->getHero(plan->hero);
			const auto * other = cc->getHero(plan->other);
			if(hero && other)
			{
				done.stacksMoved = ActionExecutor::transferBetween(*cc, hero, other, plan->army, plan->artifacts);
				done.artifactsMoved = plan->artifacts != "none";
			}
			status.setPlannedExchange(done);
			cc->selectionMade(0, questionID);
		}
		catch(const std::exception & e)
		{
			logAi->debug("%s: exchange not finished: %s", aiName(), e.what());
		}
	});
}

std::optional<BattleAction> CoreAdventureAI::makeSurrenderRetreatDecision(const BattleID & battleID, const BattleStateInfoForRetreat & battleState)
{
	return std::nullopt;
}
}
