/*
 * BattleAI.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "BattleAI.h"
#include "BattleEvaluator.h"
#include "BattleExchangeVariant.h"

#include "StackWithBonuses.h"
#include "tbb/parallel_for.h"
#include "../../lib/CStopWatch.h"
#include "../../lib/CThreadHelper.h"
#include "../../lib/battle/CPlayerBattleCallback.h"
#include "../../lib/callback/CBattleCallback.h"
#include "../../lib/callback/IGameInfoCallback.h"
#include "../../lib/mapObjects/CGTownInstance.h"
#include "../../lib/spells/ISpellMechanics.h"
#include "../../lib/battle/BattleAction.h"
#include "../../lib/battle/BattleStateInfoForRetreat.h"
#include "../../lib/battle/CObstacleInstance.h"
#include "../../lib/CRandomGenerator.h"
#include "../../lib/StartInfo.h"
#include "../../lib/CStack.h" // TODO: remove
                              // Eventually only IBattleInfoCallback and battle::Unit should be used,
                              // CUnitState should be private and CStack should be removed completely
#include "../../lib/logging/VisualLogger.h"

#define LOGL(text) print(text)
#define LOGFL(text, formattingEl) print(boost::str(boost::format(text) % formattingEl))

CBattleAI::CBattleAI() = default;

CBattleAI::~CBattleAI() = default;

void logHexNumbers()
{
#if BATTLE_TRACE_LEVEL >= 1
	logVisual->updateWithLock("hexes", [](IVisualLogBuilder & b)
		{
			for(BattleHex hex = BattleHex(0); hex < GameConstants::BFIELD_SIZE; ++hex)
				b.addText(hex, std::to_string(hex.toInt()));
		});
#endif
}

void CBattleAI::setCallbacks(std::shared_ptr<Environment> ENV, std::shared_ptr<CBattleCallback> CB)
{
	env = ENV;
	cb = CB;
	playerID = CB->getPlayerID().value();

	logHexNumbers();
}

void CBattleAI::initBattleInterface(std::shared_ptr<Environment> ENV, std::shared_ptr<CBattleCallback> CB)
{
	setCallbacks(ENV, CB);
	loadSettings(playerID == PlayerColor::NEUTRAL ? "neutral" : "enemy");
}

void CBattleAI::initBattleInterface(std::shared_ptr<Environment> ENV, std::shared_ptr<CBattleCallback> CB, AutocombatPreferences autocombatPreferences)
{
	setCallbacks(ENV, CB);
	autobattlePreferences = autocombatPreferences;
	loadSettings("autocombat");
	// for auto-combat this is set by the game option instead of the config
	settings.useSpells = autocombatPreferences.enableSpellsUsage;
	lopsidedBattleSettings.useSpells = autocombatPreferences.enableSpellsUsage;
}

void CBattleAI::loadSettings(const std::string & aiType)
{
	settings = BattleAISettings::load(aiType, env->game()->getStartInfo()->difficulty);
	lopsidedBattleSettings = BattleAISettings::load(aiType, 0);
}

void CBattleAI::yourTacticPhase(const BattleID & battleID, int distance)
{
	battles.at(battleID).tacticsHandler->onTacticsStarted();
}

void CBattleAI::actionFinished(const BattleID & battleID, const BattleAction & action)
{
	battles.at(battleID).tacticsHandler->onActionFinished(action);
}

float CBattleAI::getStrengthRatio(std::shared_ptr<CBattleInfoCallback> cb, BattleSide side)
{
	auto stacks = cb->battleGetAllStacks();
	uint64_t our = 0;
	uint64_t enemy = 0;

	// evaluate each side against its actual opponent, to account for bonuses useful only against that opponent
	const auto ourEnemy = CombatValueContext::against(*cb, side);
	const auto theirEnemy = CombatValueContext::against(*cb, CBattleInfoEssentials::otherSide(side));

	for(auto stack : stacks)
	{
		if(stack->unitSide() == side)
			our += stack->estimateCombatValue(ourEnemy);
		else
			enemy += stack->estimateCombatValue(theirEnemy);
	}

	return enemy == 0 ? 1.0f : static_cast<float>(our) / enemy;
}

void CBattleAI::activeStack(const BattleID & battleID, const CStack * stack )
{
	LOG_TRACE_PARAMS(logAi, "stack: %s", stack->nodeName());

	auto timeElapsed = [](std::chrono::time_point<std::chrono::high_resolution_clock> start) -> uint64_t
	{
		auto end = std::chrono::high_resolution_clock::now();

		return std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
	};

	auto & state = battles.at(battleID);
	BattleAction result = BattleAction::makeDefend(stack);

	auto start = std::chrono::high_resolution_clock::now();

	if(stack->isCatapult())
	{
		cb->battleMakeUnitAction(battleID, useCatapult(battleID, stack));
		return;
	}
	if(stack->hasBonusOfType(BonusType::SIEGE_WEAPON) && stack->hasBonusOfType(BonusType::HEALER))
	{
		cb->battleMakeUnitAction(battleID, BattleAction::makeHeal(stack));
		return;
	}

#if BATTLE_TRACE_LEVEL>=1
	logAi->trace("Build evaluator and targets");
#endif

	const float strengthRatio = getStrengthRatio(cb->getBattle(battleID), state.side);
	const bool lopsided = settings.lopsidedStrengthRatio > 0 && strengthRatio > settings.lopsidedStrengthRatio;
	const auto & currentSettings = lopsided ? lopsidedBattleSettings : settings;

	BattleEvaluator evaluator(
		env, cb, stack, playerID, battleID, state.side,
		strengthRatio,
		currentSettings);

	result = evaluator.selectStackAction(stack);

	// re-evaluating spells after each cast is slow when hero has many casts per turn (e.g. from cheats)
	if(currentSettings.useSpells
		&& state.heroCastBeforeUnit != stack->unitId()
		&& evaluator.canCastSpell()
		&& shouldConsiderCasting(state, cb->getBattle(battleID)->battleGetRound(), currentSettings))
	{
		auto spelCasted = evaluator.attemptCastingSpell(stack);

		// only known while hero can cast, so kept until the next chance to cast
		state.heroCanBreachWalls = evaluator.canBreachWalls();

		if(spelCasted)
		{
			state.heroCastBeforeUnit = stack->unitId();
			return;
		}
	}
	state.heroCastBeforeUnit.reset();

	logAi->trace("Spellcast attempt completed in %lld", timeElapsed(start));

	if(auto action = considerFleeingOrSurrendering(battleID))
	{
		cb->battleMakeUnitAction(battleID, *action);
		return;
	}

	if(result.actionType == BattleActionID::DEFEND)
	{
		state.movesSkippedByDefense++;
	}
	else if(result.actionType != BattleActionID::WAIT)
	{
		state.movesSkippedByDefense = 0;
	}

	logAi->trace("BattleAI decision made in %lld", timeElapsed(start));

	cb->battleMakeUnitAction(battleID, result);
}

bool CBattleAI::shouldConsiderCasting(BattleState & state, int round, const BattleAISettings & currentSettings) const
{
	// rolled once per round, since a roll for every unit would almost always let a hero of a large army cast
	if(state.castingRolledRound != round)
	{
		state.castingRolledRound = round;
		state.castingAllowed = CRandomGenerator::getDefault().nextInt(0, 99) < currentSettings.spellCastChance;
	}

	return state.castingAllowed;
}

BattleAction CBattleAI::useCatapult(const BattleID & battleID, const CStack * stack)
{
	if(cb->getBattle(battleID)->getAttackableWallParts().empty())
		return BattleAction::makeDefend(stack);

	battles.at(battleID).movesSkippedByDefense = 0;

	// catapult will pick a target on its own, according to its targeting rules
	return BattleAction::makeCatapultShot(stack);
}

void CBattleAI::battleStart(const BattleID & battleID, const CCreatureSet *army1, const CCreatureSet *army2, int3 tile, const CGHeroInstance *hero1, const CGHeroInstance *hero2, BattleSide Side, bool replayAllowed)
{
	LOG_TRACE(logAi);
	auto tacticsSettings = TacticsHandler::Settings{.enabled = autobattlePreferences.enableTacticsUsage};
	auto & state = battles[battleID];
	state = BattleState();
	state.side = Side;
	state.tacticsHandler = std::make_unique<TacticsHandler>(cb, battleID, tacticsSettings);
}

void CBattleAI::battleEnd(const BattleID & battleID, const BattleResult * br, QuestionID queryID)
{
	battles.erase(battleID);
}

void CBattleAI::print(const std::string &text) const
{
	logAi->trace("%s Battle AI[%p]: %s", playerID.toString(), this, text);
}

std::optional<BattleAction> CBattleAI::considerFleeingOrSurrendering(const BattleID & battleID)
{
	BattleStateInfoForRetreat bs;

	bs.canFlee = cb->getBattle(battleID)->battleCanFlee();
	bs.canSurrender = cb->getBattle(battleID)->battleCanSurrender(playerID);
	bs.ourSide = cb->getBattle(battleID)->battleGetMySide();
	bs.ourHero = cb->getBattle(battleID)->battleGetMyHero();
	bs.enemyHero = nullptr;
	int enemyCreatureCount = 0;

	for(auto stack : cb->getBattle(battleID)->battleGetAllStacks(false))
	{
		if(stack->alive())
		{
			if(stack->unitSide() == bs.ourSide)
				bs.ourStacks.push_back(stack);
			else
			{
				bs.enemyStacks.push_back(stack);
				enemyCreatureCount += stack->getCount();
				bs.enemyHero = cb->getBattle(battleID)->battleGetOwnerHero(stack);
			}
		}
	}

	auto & state = battles.at(battleID);
	int round = cb->getBattle(battleID)->battleGetRound();
	if(enemyCreatureCount < state.lastEnemyCreatureCount)
		state.lastEnemyLossRound = round;
	state.lastEnemyCreatureCount = enemyCreatureCount;

	// units wait behind intact walls while hero still has mana to breach them
	if(state.heroCanBreachWalls)
	{
		state.movesSkippedByDefense = 0;
		state.lastEnemyLossRound = round;
	}

	bs.turnsSkippedByDefense = state.movesSkippedByDefense / bs.ourStacks.size();
	bs.turnsWithoutEnemyLosses = round - state.lastEnemyLossRound;

	if(!bs.canFlee && !bs.canSurrender)
	{
		return std::nullopt;
	}

	return cb->makeSurrenderRetreatDecision(battleID, bs);
}
