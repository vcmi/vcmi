/*
 * BAI.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "BAI/v15/BAI_v15.h"

#include "BAI/v15/graph/nodes/action_v15.h"
#include "battle/BattleAction.h"
#include "battle/BattleHex.h"
#include "battle/BattleStateInfoForRetreat.h"
#include "battle/CBattleInfoEssentials.h"
#include "battle/actions/BattleActionType.h"
#include "callback/CBattleCallback.h"

#include "AI/BattleAI/BattleAI.h"
#include "AI/BattleAI/BattleEvaluator.h"
#include "AI/MMAI/common.h"
#include "BAI/v15/render_v15.h"
#include "BAI/v15/verify_v15.h"
#include "entities/building/TownFortifications.h"
#include "mapObjects/CGTownInstance.h"
#include "schema/base.h"
#include "schema/v15/types.h"

namespace MMAI::BAI::V15
{

namespace N = Graph::Nodes;

using PA = S15::Graph::NodeAttributes::Player;
using UA = S15::Graph::NodeAttributes::Unit;
using ActionPtr = std::shared_ptr<const N::Action>;
using AT = S15::ActionType;

BAI::BAI(
	Schema::IModel * model,
	int version,
	const std::shared_ptr<Environment> & env,
	const std::shared_ptr<CBattleCallback> & cb,
	double fallbackValueThreshold,
	bool useCreatureSpells,
	bool useHeroSpells,
	bool enableTactics
)
	: model(model)
	, version(version)
	, logger(cb->getPlayerID().value().toString())
	, env(env)
	, cb(cb)
	, fallbackValueThreshold(fallbackValueThreshold)
	, useCreatureSpells(useCreatureSpells)
	, useHeroSpells(useHeroSpells)
	, enableTactics(enableTactics)
{
}

std::pair<int, double> BAI::getNonRenderActionAndValue()
{
	NestedLogTag _("NN");

	const auto * s = state.get();
	auto pair = model->getActionAndValue(s);
	while(pair.first == Schema::ACTION_RENDER_ANSI)
	{
		logger.debug("Got a RENDER action");
		if(state->supdata->ansiRender.empty())
		{
			state->supdata->ansiRender = renderANSI();
			state->supdata->type = S15::ISupplementaryData::Type::ANSI_RENDER;
		}

		pair = model->getActionAndValue(s);
	}
	state->supdata->ansiRender.clear();
	state->supdata->type = S15::ISupplementaryData::Type::REGULAR;
	return pair;
}

std::unique_ptr<State> BAI::initState(const CPlayerBattleCallback * b)
{
	return std::make_unique<State>(version, cb->getPlayerID().value().toString(), *b);
}

void BAI::battleStart(
	const BattleID & bid,
	const CCreatureSet * army1,
	const CCreatureSet * army2,
	int3 tile,
	const CGHeroInstance * hero1,
	const CGHeroInstance * hero2,
	BattleSide side,
	bool replayAllowed
)
{
	battle = cb->getBattle(bid);
	tacticsHandler = std::make_shared<TacticsHandler>(cb, bid, TacticsHandler::Settings{.enabled = enableTactics});
	state = initState(battle.get());
	getActionTotalMs = 0;
	getActionTotalCalls = 0;

	logger.trace(
		[this]()
		{
			std::ostringstream oss;
			oss << "Battle start:";

			oss << "\n  Town: ";
			if(const auto * town = battle->battleGetDefendedTown())
			{
				const auto fort = town->fortificationsLevel();
				oss << "\n    faction: " << town->getFaction()->getJsonKey();
				oss << "\n    hasMoat: " << fort.hasMoat;
				oss << "\n    wallsHealth: " << static_cast<int>(fort.wallsHealth);
			}

			oss << "\n  Obstacles: ";
			for(const auto & obstacle : battle->battleGetAllObstacles())
				for(const auto & bhex : obstacle->getBlockedTiles())
					oss << bhex.toInt() << ",";

			oss << "\n  Units:";
			for(const auto & cstack : battle->battleGetStacks())
				oss << "\n    " << cstack->getDescription() << ", pos=" << cstack->getPosition().toInt();

			return oss.str();
		}
	);
}

// XXX: battleEnd() is NOT called by CPlayerInterface (i.e. GUI)
//      However, it's called by AAI (i.e. headless) and that's all we want
//      since the terminal result is needed only during training.
void BAI::battleEnd(const BattleID & bid, const BattleResult * br, QuestionID questionID)
{
	state->onBattleEnd(*br, roundcounter);

	logger.debug("MMAI %s this battle.", (br->winner == battle->battleGetMySide() ? "won" : "lost"));

	if(resetting)
	{
		logger.info("Battle ended due to ACTION_RESET: nothing to do");
		return;
	}
	else if(getActionTotalCalls == 0)
	{
		// no actions means battle ended without giving us a turn (OK)
		// Happens if the enemy immediately retreats (we won)
		// or if the enemy one-shots us (we lost)
		logger.info("Battle ended without giving us a turn: nothing to do");
		logger.info("MMAI stats after battle end: 0 predictions");
	}
	// else if(lastAction->actionType == AT::RETREAT)
	// {
	// 	logger.info("Battle ended due to ACTION_RETREAT: reporting terminal state, expecting ACTION_RESET");
	// 	auto a = getNonRenderAction();
	// 	ASSERT(a == Schema::ACTION_RESET, "expected ACTION_RESET, got: " + std::to_string(EI(a)));
	// }
	else
	{
		logger.debug("Battle ended normally: reporting terminal state, expecting ACTION_RESET");
		const auto & [a, _] = getNonRenderActionAndValue();
		ASSERT(a == Schema::ACTION_RESET, "expected ACTION_RESET, got: " + std::to_string(EI(a)));
		logger.info("MMAI stats after battle end: %d predictions, %d ms per prediction", getActionTotalCalls, getActionTotalMs / getActionTotalCalls);
	}

	// BAI is destroyed after this call
	logger.debug("Leaving battleEnd, embracing death");
}

void BAI::battleStacksAttacked(const BattleID & bid, const std::vector<BattleStackAttacked> & bsa, bool ranged)
{
	state->onBattleStacksAttacked(bsa);
}

void BAI::battleTriggerEffect(const BattleID & bid, const BattleTriggerEffect & bte)
{
	state->onBattleTriggerEffect(bte);
}

void BAI::battleNewRound(const BattleID & bid)
{
	++roundcounter;
	logger.debug("round: %d", roundcounter);
};

void BAI::yourTacticPhase(const BattleID & bid, int distance)
{
	tacticsHandler->onTacticsStarted();
}

bool BAI::maybeCastSpell(const CStack * astack, const BattleID & bid)
{
	if(!useHeroSpells)
		return false;

	const auto * hero = battle->battleGetMyHero();

	if(!hero)
		return false;

	if(battle->battleCanCastSpell(hero, spells::Mode::HERO) != ESpellCastProblem::OK)
		return false;

	// getBattleAIAction() here is called to here only to force a
	// side-effect: evaluator.selectStackAction() sets `cachedAttack`
	// which is used by attemptCastingSpell().
	getBattleAIAction(astack, bid);

	logger.debug("Attempting a BattleAI spellcast");
	return getBattleAIEvaluator(astack, bid)->attemptCastingSpell(astack);
}

bool BAI::maybeCastCreatureSpell(const CStack * astack, const BattleID & bid)
{
	if(!useCreatureSpells)
		return false;

	const auto * action = getBattleAIAction(astack, bid);
	if(action->actionType != BattleActionID::UNIT_SPELL)
		return false;

	logger.debug("Attempting a BattleAI creature spellcast");
	cb->battleMakeUnitAction(bid, *action);
	return true;
}

std::shared_ptr<BattleAction> BAI::maybeBuildAutoAction(const CStack * astack, const BattleID & bid) const
{
	if(astack->hasBonusOfType(BonusType::SIEGE_WEAPON) && astack->hasBonusOfType(BonusType::HEALER))
	{
		return std::make_shared<BattleAction>(BattleAction::makeHeal(astack));
	}
	else if(astack->isCatapult())
	{
		if(!astack->canShoot())
			// out of ammo
			return std::make_shared<BattleAction>(BattleAction::makeDefend(astack)); // out of ammo (arrow towers have 99 shots)

		auto ba = std::make_shared<BattleAction>();
		ba->side = astack->unitSide();
		ba->stackNumber = astack->unitId();
		ba->actionType = BattleActionID::CATAPULT;

		if(battle->battleGetGateState() != EGateState::DESTROYED)
		{
			ba->aimToHex(battle->wallPartToBattleHex(EWallPart::GATE));
			return ba;
		}

		using WP = EWallPart;
		auto wallparts = {WP::KEEP, WP::BOTTOM_TOWER, WP::UPPER_TOWER, WP::BELOW_GATE, WP::OVER_GATE, WP::BOTTOM_WALL, WP::UPPER_WALL};

		for(auto wp : wallparts)
		{
			using WS = EWallState;
			auto ws = battle->battleGetWallState(wp);
			if(ws == WS::REINFORCED || ws == WS::INTACT || ws == WS::DAMAGED)
			{
				ba->aimToHex(battle->wallPartToBattleHex(wp));
				return ba;
			}
		}

		// no walls left
		return std::make_shared<BattleAction>(BattleAction::makeDefend(astack));
	}
	else if(astack->isTurret())
	{
		if(!astack->canShoot())
			// out of ammo (arrow towers have 99 shots)
			return std::make_shared<BattleAction>(BattleAction::makeDefend(astack));

		auto allstacks = battle->battleGetStacks(CBattleInfoEssentials::ONLY_ENEMY);
		auto target = std::ranges::max_element(
			allstacks,
			[](const CStack * a, const CStack * b)
			{
				return N::Unit::GetValue(a->unitType()) < N::Unit::GetValue(b->unitType());
			}
		);

		if(target == allstacks.end())
		{
			logger.warn("Could not find an enemy stack to attack. Falling back to a defend.");
			return std::make_shared<BattleAction>(BattleAction::makeDefend(astack));
		}

		return std::make_shared<BattleAction>(BattleAction::makeRangedAttack(astack, *target));
	}

	return nullptr;
}

std::optional<BattleAction> BAI::maybeFleeOrSurrender(const BattleID & bid)
{
	BattleStateInfoForRetreat bs;

	bs.canFlee = battle->battleCanFlee();
	bs.canSurrender = battle->battleCanSurrender(cb->getPlayerID().value());
	if(!bs.canFlee && !bs.canSurrender)
	{
		logger.debug("Can't flee or surrender.");
		return std::nullopt;
	}

	bs.ourSide = battle->battleGetMySide();
	bs.ourHero = battle->battleGetMyHero();
	bs.enemyHero = nullptr;

	for(const auto * stack : battle->battleGetAllStacks(false))
	{
		if(stack->alive())
		{
			if(stack->unitSide() == bs.ourSide)
			{
				bs.ourStacks.push_back(stack);
			}
			else
			{
				bs.enemyStacks.push_back(stack);
				bs.enemyHero = battle->battleGetOwnerHero(stack);
			}
		}
	}

	logger.info("Will ask for surrender/retreat decision...");
	return cb->makeSurrenderRetreatDecision(bid, bs);
}

namespace
{
	BattleAction ToBattleAction(const CPlayerBattleCallback & battle, const ActionPtr & a, const CStack * acstack)
	{
		switch(a->actionType)
		{
			case AT::WAIT:
				assert(a->by && &a->by->cstack == acstack);
				assert(!acstack->waitedThisRound());
				return BattleAction::makeWait(acstack);
			case AT::DEFEND:
				assert(a->by && &a->by->cstack == acstack);
				return BattleAction::makeDefend(acstack);
			case AT::MOVE:
				assert(a->by && &a->by->cstack == acstack);
				assert(a->endsAt.size() > 0);
				return BattleAction::makeMove(acstack, a->endsAt.at(0)->bhex);
			case AT::AMOVE:
				assert(a->by && &a->by->cstack == acstack);
				assert(a->endsAt.size() > 0);
				assert(a->target && battle.isMeleeAttackPossible(acstack, &a->target->cstack, a->endsAt.front()->bhex));
				return BattleActionType::makeAutomaticAttack(battle, *acstack, a->target->cstack.getPosition(), a->endsAt.front()->bhex);
			case AT::SHOOT:
				assert(a->by && &a->by->cstack == acstack);
				assert(a->target && battle.battleCanShoot(acstack, a->target->cstack.getPosition()));
				return BattleAction::makeRangedAttack(acstack, &a->target->cstack);
			default:
				throwf("Unexpected action type: %1%", EI(a->actionType));
		}
	}
}

void BAI::activeStack(const BattleID & bid, const CStack * astack)
{
	// Prevent endless battles between sides that can not kill each other
	const auto player = cb->getPlayerID();
	const auto currentBattle = cb->getBattle(bid);
	if(player && player->isValidPlayer() && currentBattle->battleRoundLimitReached() && currentBattle->battleCanFlee())
	{
		cb->battleMakeUnitAction(bid, BattleAction::makeRetreat(currentBattle->battleGetMySide()));
		return;
	}

	try
	{
		_activeStack(bid, astack);
	}
	catch(const std::exception & e) // NOSONAR
	{
		logger.error("Falling back to BattleAI due to MMAI error: " + std::string(e.what()));
		auto evaluator = BattleEvaluator(env, cb, astack, cb->getPlayerID().value(), bid, battle->battleGetMySide(), 1.0f, 2);
		cb->battleMakeUnitAction(bid, evaluator.selectStackAction(astack));
		return;
	}
}

void BAI::_activeStack(const BattleID & bid, const CStack * astack)
{
	logger.debug("activeStack: " + astack->getDescription());
	battleAIEvaluator.reset();
	battleAIAction.reset();

	if(const auto ba = maybeBuildAutoAction(astack, bid))
	{
		logger.info("Making automatic action with %s", astack->getDescription());
		cb->battleMakeUnitAction(bid, *ba);
		return;
	}

	// Guard against infinite battles
	// (print warning once, make only fallback actions from there on)
	if(!inFallback && getActionTotalCalls >= MMAIFallbackNumActionsTrigger())
	{
		logger.warn("Reached %d predictions, will fall back to BattleAI until this combat ends", MMAIFallbackNumActionsTrigger());
		inFallback = true;
	}

	if(inFallback)
	{
		cb->battleMakeUnitAction(bid, *getBattleAIAction(astack, bid));
		return;
	}

	if(maybeCastSpell(astack, bid))
		return;

	if(maybeCastCreatureSpell(astack, bid))
		return;

	state->onActiveStack(astack, roundcounter);

	auto concede = maybeFleeOrSurrender(bid);
	if(concede)
	{
		logger.info("Making retreat/surrender action.");
		cb->battleMakeUnitAction(bid, *concede);
		return;
	}

	logger.debug("Not conceding.");

	auto t0 = std::chrono::steady_clock::now();
	const auto & [a, v] = getNonRenderActionAndValue();
	auto dt = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
	getActionTotalMs += static_cast<int>(dt);
	getActionTotalCalls += 1;

	// battle should have ended instead
	ASSERT(!resetting, "got activeStack(), but resetting was already true");

	if(a == Schema::ACTION_RESET)
	{
		// XXX: retreat is always allowed for ML, limited by action mask only
		logger.debug("Received ACTION_RESET, will retreat in order to reset battle");
		resetting = true;
		cb->battleMakeUnitAction(bid, BattleAction::makeRetreat(battle->battleGetMySide()));
		return;
	}

	logger.debug("Received action=%d value=%.4f", a, v);
	auto action = state->G->getById<N::Action>(a);
	ASSERT(action->isActive || resetting, "expected active action");

	// MMAI performs poorly when there is no chance to win or inflict any meaningful casualties
	// (defends, or makes meaningless moves) => fallback to BattleAI when it looks like this is the case
	if(v < fallbackValueThreshold && (action->actionType == S15::ActionType::DEFEND || action->actionType == S15::ActionType::MOVE))
	{
		logger.info("Value too low (%.4f < %.2f) for action \"%s\", fallback to BattleAI", v, fallbackValueThreshold, action->humanName());
		cb->battleMakeUnitAction(bid, *getBattleAIAction(astack, bid));
		lastAction.reset();
		return;
	}

	lastAction = action;

	auto ba = ToBattleAction(*battle, action, astack);
	logger.debug(action->humanName());

	if(isMMAIAutoRender())
		std::cout << "\n" << Render(state.get(), action) << "\n";

	if(isMMAIAutoVerify())
		Verify(state.get());

	cb->battleMakeUnitAction(bid, ba);
}

BattleEvaluator * BAI::getBattleAIEvaluator(const CStack * stack, const BattleID & bid)
{
	if(battleAIEvaluator)
		return battleAIEvaluator.get();
	const auto ratio = CBattleAI::getStrengthRatio(battle, battle->battleGetMySide());
	battleAIEvaluator = std::make_unique<BattleEvaluator>(env, cb, stack, cb->getPlayerID().value(), bid, battle->battleGetMySide(), ratio, 2);
	return battleAIEvaluator.get();
}

BattleAction * BAI::getBattleAIAction(const CStack * stack, const BattleID & bid)
{
	if(battleAIAction)
		return battleAIAction.get();
	auto * evaluator = getBattleAIEvaluator(stack, bid);
	battleAIAction = std::make_unique<BattleAction>(evaluator->selectStackAction(stack));
	return battleAIAction.get();
}

void BAI::actionFinished(const BattleID & bid, const BattleAction & action)
{
	// The printed action target is a list of hexId or unitId@hexId: {141,7@138,}
	logger.trace("Action finished: " + action.toString());
	tacticsHandler->onActionFinished(action);
}

std::string BAI::renderANSI() const
{
	const auto str = Render(state.get(), lastAction);

	try
	{
		Verify(state.get());
	}
	catch(const std::exception & e) // NOSONAR
	{
		try
		{
			std::cout << e.what() << "\n";
			std::cout << "Disaster render:\n";
			std::cout << Render(state.get(), lastAction) << "\n";
		}
		catch(std::exception & e2) // NOSONAR
		{
			std::cerr << "(failed: " << e2.what() << ")\n";
		}
		throw;
	}

	return str;
}
}
