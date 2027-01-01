/*
 * BattleFlowProcessor.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "BattleFlowProcessor.h"

#include "BattleProcessor.h"

#include "../CGameHandler.h"
#include "../TurnTimerHandler.h"

#include "../../lib/CPlayerState.h"
#include "../../lib/CStack.h"
#include "../../lib/IGameSettings.h"
#include "../../lib/battle/CBattleInfoCallback.h"
#include "../../lib/battle/IBattleState.h"
#include "../../lib/battle/actions/AutomaticActions.h"
#include "../../lib/bonuses/BonusParameters.h"
#include "../../lib/callback/GameRandomizer.h"
#include "../../lib/callback/IGameInfoCallback.h"
#include "../../lib/entities/building/TownFortifications.h"
#include "../../lib/mapObjects/CGTownInstance.h"
#include "../../lib/networkPacks/PacksForClient.h"
#include "../../lib/networkPacks/PacksForClientBattle.h"
#include "../../lib/spells/BonusCaster.h"
#include "../../lib/spells/ISpellMechanics.h"
#include "../../lib/spells/ObstacleCasterProxy.h"
#include "../../lib/spells/CSpell.h"

#include <vstd/RNG.h>

static BonusParametersEnchanter enchanterParameters(const Bonus & bonus)
{
	if(!bonus.parameters)
		return {};
	return bonus.parameters->toCustom<BonusParametersEnchanter>();
}

BattleFlowProcessor::BattleFlowProcessor(BattleProcessor * owner, CGameHandler * newGameHandler)
	: owner(owner)
	, gameHandler(newGameHandler)
{
}

void BattleFlowProcessor::tryPlaceMoats(const CBattleInfoCallback & battle)
{
	const auto * town = battle.battleGetDefendedTown();

	if (!town)
		return;

	const auto & fortifications = town->fortificationsLevel();

	//Moat should be initialized here, because only here we can use spellcasting
	if (fortifications.hasMoat)
	{
		const auto * h = battle.battleGetFightingHero(BattleSide::DEFENDER);
		const auto * actualCaster = h ? static_cast<const spells::Caster*>(h) : nullptr;
		auto moatCaster = spells::SilentCaster(battle.sideToPlayer(BattleSide::DEFENDER), actualCaster);
		auto cast = spells::BattleCast(&battle, &moatCaster, spells::Mode::PASSIVE, fortifications.moatSpell.toSpell());
		auto target = spells::Target();
		cast.cast(gameHandler->spellcastEnvironment(), target);
	}
}

void BattleFlowProcessor::onBattleStarted(const CBattleInfoCallback & battle)
{
	// before anything acts and before tactics, so that a unit whose stats depend on the battle it
	// finds itself in - an arrow tower reading its town - is right from the first frame the player sees
	for(const CStack * stack : battle.battleGetAllStacks(true))
		owner->processBattleEventTriggers(battle, BattleEventType::BATTLE_SETUP, stack, nullptr);

	tryPlaceMoats(battle);

	if (battle.battleGetTacticDist() == 0)
		onTacticsEnded(battle);
}

void BattleFlowProcessor::onBattleResumed(const CBattleInfoCallback & battle)
{
	// there is no active unit during tactics phase
	if(battle.battleGetTacticDist() == 0)
		setActiveStack(battle, battle.battleActiveUnit(), BattleUnitTurnReason::GAME_LOADED);
}

void BattleFlowProcessor::castOpeningSpells(const CBattleInfoCallback & battle)
{
	for(auto i : {BattleSide::ATTACKER, BattleSide::DEFENDER})
	{
		const auto * h = battle.battleGetFightingHero(i);
		if (!h)
			continue;

		TConstBonusListPtr bl = h->getBonusesOfType(BonusType::OPENING_BATTLE_SPELL);

		for (const auto & b : *bl)
		{
			spells::BonusCaster caster(h, b);

			SpellID spellID = b->subtype.as<SpellID>();
			if (!spellID.hasValue())
			{
				logGlobal->error("unable to cast spell - OPENING_BATTLE_SPELL has invalid spell set!");
				continue;
			}
			const CSpell * spell = spellID.toSpell();

			spells::BattleCast parameters(&battle, &caster, spells::Mode::PASSIVE, spell);
			int32_t spellLevel = b->parameters ? b->parameters->toNumber() : 3;
			parameters.setSpellLevel(spellLevel);
			parameters.setEffectDuration(b->val);
			parameters.forceMassive = true;
			parameters.castIfPossible(gameHandler->spellcastEnvironment(), spells::Target());
		}
	}
}

void BattleFlowProcessor::onTacticsEnded(const CBattleInfoCallback & battle)
{
	//initial stacks appearance triggers, e.g. built-in bonus spells
	auto initialStacks = battle.battleGetAllStacks(true);

	for (const CStack * stack : initialStacks)
	{
		owner->processBattleEventTriggers(battle, BattleEventType::BATTLE_START, stack, nullptr);
	}

	castOpeningSpells(battle);
	owner->flushPendingEvents(battle);

	// it is possible that due to opening spells one side was eliminated -> check for end of battle
	if (owner->checkBattleStateChanges(battle))
		return;

	startNextRound(battle, true);
	activateNextStack(battle);
}

void BattleFlowProcessor::startNextRound(const CBattleInfoCallback & battle, bool isFirstRound)
{
	BattleNextRound bnr;
	bnr.battleID = battle.getBattle()->getBattleID();
	logGlobal->debug("Next round starts");
	gameHandler->sendAndApply(bnr);

	// operate on copy - removing obstacles will invalidate iterator on 'battle' container
	auto obstacles = battle.battleGetAllObstacles();
	for (const auto & obstPtr : obstacles)
	{
		const auto * sco = dynamic_cast<const SpellCreatedObstacle *>(obstPtr.get());
		if (sco && sco->turnsRemaining == 0)
			removeObstacle(battle, *obstPtr);
	}

	// first round is covered by the battle start triggers, which ran just before this
	if(!isFirstRound)
	{
		for(const auto * stack : battle.battleGetAllStacks(true))
			if(stack->alive())
				owner->processBattleEventTriggers(battle, BattleEventType::ROUND_START, stack, nullptr);
	}
}

bool BattleFlowProcessor::endBattleIfRoundLimitReached(const CBattleInfoCallback & battle)
{
	const auto & gameInfo = gameHandler->gameInfo();
	const auto maxRounds = gameInfo.getSettings().getInteger(EGameSettings::COMBAT_MAX_ROUNDS);
	if(maxRounds <= 0 || battle.battleGetRound() < maxRounds)
		return false;

	logGlobal->warn("Battle reached its round limit of %d rounds", maxRounds);

	const bool canRetreat = battle.battleCanFlee(battle.sideToPlayer(BattleSide::ATTACKER));
	for(const auto side : {BattleSide::ATTACKER, BattleSide::DEFENDER})
	{
		const auto player = battle.sideToPlayer(side);
		const auto * playerState = gameInfo.tryGetPlayerState(player);
		if(!playerState || !playerState->isHuman())
			continue;

		InfoWindow notification;
		notification.player = player;
		notification.text.appendTextID(canRetreat ? "vcmi.battle.roundLimit.retreat" : "vcmi.battle.roundLimit.defeat");
		notification.text.replaceNumber(maxRounds);
		gameHandler->showInfoDialog(&notification);
	}

	owner->setBattleResult(battle, canRetreat ? EBattleResult::ESCAPE : EBattleResult::NORMAL, BattleSide::DEFENDER);
	return true;
}

const CStack * BattleFlowProcessor::getNextStack(const CBattleInfoCallback & battle)
{
	std::vector<battle::Units> q;
	battle.battleGetTurnOrder(q, 1, 0, -1); //todo: get rid of "turn -1"

	if(q.empty())
		return nullptr;

	if(q.front().empty())
		return nullptr;

	const auto * next = q.front().front();
	const auto * stack = dynamic_cast<const CStack *>(next);

	// regeneration takes place before everything else but only during first turn attempt in each round
	// also works under blind and similar effects
	if(stack && stack->alive() && !stack->waited())
	{
		BattleTriggerEffect bte;
		bte.battleID = battle.getBattle()->getBattleID();
		bte.stackID = stack->unitId();
		bte.effect = BonusType::HP_REGENERATION;

		// STACK_HEALTH bonus can be reduced after stack was created - e.g. by battle-wide debuff of creature
		// summoned after battle start. In this case stack health is higher than its current max health,
		// so lost health has to be clamped to 0 instead of producing negative regeneration value
		const int32_t lostHealth = static_cast<int32_t>(stack->getMaxHealth()) - stack->getFirstHPleft();
		if(stack->hasBonusOfType(BonusType::HP_REGENERATION) && lostHealth > 0)
			bte.val = std::min(lostHealth, stack->valOfBonuses(BonusType::HP_REGENERATION));

		if(bte.val > 0) // anything to heal
			gameHandler->sendAndApply(bte);
	}

	if(!next || !next->willMove())
		return nullptr;

	return stack;
}

void BattleFlowProcessor::activateNextStack(const CBattleInfoCallback & battle)
{
	// Find next stack that requires manual control
	for (;;)
	{
		// battle has ended
		if (owner->checkBattleStateChanges(battle))
			return;

		const CStack * next = getNextStack(battle);

		// No stacks to move - start next round.
		// Every unit can be unable to act for several rounds in a row, e.g. when both sides are paralyzed
		// or frozen - keep starting new rounds, as H3 does, until an effect expires and some unit can act
		while (!next)
		{
			if(endBattleIfRoundLimitReached(battle))
				return;

			startNextRound(battle, false);

			// round start triggers (e.g. damage-over-time battle event scripts) may have killed the last
			// units of a side - end the battle now instead of giving a turn to a surviving stack
			if (owner->checkBattleStateChanges(battle))
				return;

			next = getNextStack(battle);
			if (!next)
				logGlobal->warn("No valid stack to act during round! Skipping to next round!");
		}

		removeGhosts(battle);

		gameHandler->turnTimerHandler->onBattleNextStack(battle.getBattle()->getBattleID(), *next);

		// activation removes the bonuses that last until the unit gets its turn, so an automatic action
		// is chosen from the same state that it is validated and applied in
		setActiveStack(battle, next, BattleUnitTurnReason::AUTOMATIC_ACTION);

		if (!tryMakeAutomaticAction(battle, next))
		{
			if(next->alive()) {
				setActiveStack(battle, next, BattleUnitTurnReason::TURN_QUEUE);
				break;
			}
		}
	}
}

bool BattleFlowProcessor::tryMakeAutomaticAction(const CBattleInfoCallback & battle, const CStack * next)
{
	if(const auto action = AutomaticActions::chooseAction(battle, *next, *gameHandler->randomizer))
	{
		makeAutomaticAction(battle, next, *action);
		return true;
	}

	stackTurnTrigger(battle, next); //various effects

	if(next->fear)
	{
		makeStackDoNothing(battle, next); //end immediately if stack was affected by fear
		return true;
	}

	return false;
}

bool BattleFlowProcessor::tryActivateBerserkPenalty(const CBattleInfoCallback & battle, const CStack * next)
{
	if (!next->hasBonusOfType(BonusType::ATTACKS_NEAREST_CREATURE))
		return false;

	makeAutomaticAction(battle, next, AutomaticActions::chooseBerserkAction(battle, *next));
	return true;
}

bool BattleFlowProcessor::rollGoodMorale(const CBattleInfoCallback & battle, const CStack * next)
{
	//check for good morale
	auto nextStackMorale = next->moraleVal();
	if(    !next->hadMorale
		&& !next->defended()
		&& !next->waited()
		&& !next->fear
		&& next->alive()
		&& next->canMove()
		&& nextStackMorale > 0)
	{
		ObjectInstanceID ownerArmy = battle.getBattle()->getSideArmy(next->unitSide())->id;
		if (gameHandler->randomizer->rollGoodMorale(ownerArmy, nextStackMorale))
		{
			BattleTriggerEffect bte;
			bte.battleID = battle.getBattle()->getBattleID();
			bte.stackID = next->unitId();
			bte.effect = BonusType::MORALE;
			bte.val = 1;
			bte.additionalInfo = 0;
			gameHandler->sendAndApply(bte); //play animation
			return true;
		}
	}
	return false;
}

void BattleFlowProcessor::onActionMade(const CBattleInfoCallback & battle, const BattleAction &ba, bool valid)
{
	const auto * actedStack = battle.battleGetStackByID(ba.stackNumber, false);
	const auto * activeStack = battle.battleActiveUnit();

	//we're after action, all results applied

	// check whether action has ended the battle
	if(owner->checkBattleStateChanges(battle))
		return;

	removeBrokenBindings(battle);
	// the acting unit may keep its turn, e.g. after a hero spell, but corpses that leave no remains must go now
	removeGhosts(battle);

	// tactics - next stack will be selected by player
	if(battle.battleGetTacticDist() != 0)
		return;

	// creature will not skip the turn after casting a spell if spell uses canCastWithoutSkip
	if(valid && ba.actionType == BattleActionID::UNIT_SPELL)
	{
		assert(activeStack != nullptr);
		assert(actedStack != nullptr);

		if(ba.spell.toSpell()->canCastWithoutSkip())
		{
			setActiveStack(battle, actedStack, BattleUnitTurnReason::UNIT_SPELLCAST);
			return;
		}
	}

	if (ba.isUnitAction())
	{
		assert(activeStack != nullptr);
		assert(actedStack != nullptr);

		if (rollGoodMorale(battle, actedStack))
		{
			// Good morale - same stack makes 2nd turn
			setActiveStack(battle, actedStack, BattleUnitTurnReason::MORALE);
			return;
		}
	}
	else
	{
		if (activeStack && activeStack->alive())
		{
			bool activeStackAffectedBySpell = !activeStack->canMove() ||
				tryActivateBerserkPenalty(battle, battle.battleGetStackByID(battle.getBattle()->getActiveStackID()));

			// this is action made by hero AND unit is neither killed nor affected by reflected spell like blind or berserk
			// keep current active stack for next action
			if (!activeStackAffectedBySpell)
			{
				setActiveStack(battle, activeStack, BattleUnitTurnReason::HERO_SPELLCAST);
				return;
			}
		}
	}

	activateNextStack(battle);
}

void BattleFlowProcessor::makeStackDoNothing(const CBattleInfoCallback & battle, const CStack * next)
{
	makeAutomaticAction(battle, next, BattleAction::makeSkipTurn(next));
}

bool BattleFlowProcessor::makeAutomaticAction(const CBattleInfoCallback & battle, const CStack *stack, const BattleAction &ba)
{
	assert(battle.battleActiveUnit() == stack);
	return owner->makeAutomaticBattleAction(battle, ba);
}

void BattleFlowProcessor::removeObstacle(const CBattleInfoCallback & battle, const CObstacleInstance & obstacle)
{
	BattleObstaclesChanged obsRem;
	obsRem.battleID = battle.getBattle()->getBattleID();
	obsRem.change = ObstacleChanges(obstacle.uniqueID, ObstacleChanges::EOperation::REMOVE);
	gameHandler->sendAndApply(obsRem);
}

void BattleFlowProcessor::tryUnbindStack(const CBattleInfoCallback & battle, const CStack * st)
{
	if (!st->alive() || !st->hasBonusOfType(BonusType::BIND_EFFECT))
		return;

	BonusList bl = *(st->getBonusesOfType(BonusType::BIND_EFFECT));
	auto adjacent = battle.battleAdjacentUnits(st);

	for (const auto & b : bl)
	{
		if(!b->parameters)
			continue;

		const int binderID = b->parameters->toNumber();
		const CStack * binder = battle.battleGetStackByID(binderID); //binding stack must be alive and adjacent
		if(binder && vstd::contains(adjacent, binder))
			continue;

		BattleSetStackProperty ssp;
		ssp.battleID = battle.getBattle()->getBattleID();
		ssp.which = BattleSetStackProperty::UNBIND;
		ssp.stackID = st->unitId();
		ssp.val = binderID;
		gameHandler->sendAndApply(ssp);
	}
}

void BattleFlowProcessor::removeGhosts(const CBattleInfoCallback & battle)
{
	BattleUnitsChanged removeGhosts;
	removeGhosts.battleID = battle.getBattle()->getBattleID();

	auto pendingGhosts = battle.battleGetStacksIf([](const CStack * stack){
		return stack->ghostPending;
	});

	for(const auto * stack : pendingGhosts)
		removeGhosts.changedStacks.emplace_back(stack->unitId(), UnitChanges::EOperation::REMOVE);

	if(!removeGhosts.changedStacks.empty())
		gameHandler->sendAndApply(removeGhosts);
}

void BattleFlowProcessor::removeBrokenBindings(const CBattleInfoCallback & battle)
{
	// binding unit could have been killed or moved away during last action
	for (const CStack * stack : battle.battleGetAllStacks())
		tryUnbindStack(battle, stack);
}

void BattleFlowProcessor::stackTurnTrigger(const CBattleInfoCallback & battle, const CStack *st)
{
	BattleTriggerEffect bte;
	bte.battleID = battle.getBattle()->getBattleID();
	bte.stackID = st->unitId();
	bte.effect = BonusType::NONE;
	bte.val = 0;
	bte.additionalInfo = 0;
	if (st->alive())
	{
		tryUnbindStack(battle, st);

		if (st->hasBonusOfType(BonusType::POISON) && !st->waited())
		{
			std::shared_ptr<const Bonus> b = st->getFirstBonus(Selector::source(BonusSource::SPELL_EFFECT, BonusSourceID(SpellID(SpellID::POISON))).And(Selector::type()(BonusType::STACK_HEALTH)));
			if (b) //TODO: what if not?...
			{
				bte.val = std::max (b->val - 10, -(st->valOfBonuses(BonusType::POISON)));
				if (bte.val < b->val) //(negative) poison effect increases - update it
				{
					bte.effect = BonusType::POISON;
					gameHandler->sendAndApply(bte);
				}
			}
		}
		if(st->hasBonusOfType(BonusType::MANA_DRAIN) && !st->drainedMana)
		{
			// a hypnotized wraith drains the opponent of the player controlling it
			const CGHeroInstance * opponentHero = battle.battleGetFightingHero(battle.otherSide(battle.playerToSide(battle.battleGetOwner(st))));
			if(opponentHero)
			{
				ui32 manaDrained = st->valOfBonuses(BonusType::MANA_DRAIN);
				vstd::amin(manaDrained, opponentHero->mana);
				if(manaDrained)
				{
					bte.effect = BonusType::MANA_DRAIN;
					bte.val = manaDrained;
					bte.additionalInfo = opponentHero->id.getNum(); //for sanity
					gameHandler->sendAndApply(bte);
				}
			}
		}
		if (st->hasBonusOfType(BonusType::FEARFUL))
		{
			int chance = st->valOfBonuses(BonusType::FEARFUL);
			ObjectInstanceID opponentArmyID = battle.battleGetArmyObject(battle.otherSide(st->unitSide()))->id;

			if (gameHandler->randomizer->rollCombatAbility(opponentArmyID, chance))
			{
				bte.effect = BonusType::FEARFUL;
				gameHandler->sendAndApply(bte);
			}
		}
		BonusList bl = *(st->getBonuses(Selector::type()(BonusType::ENCHANTER)));
		bl.remove_if([](const Bonus * b)
		{
			return b->subtype.as<SpellID>() == SpellID::NONE;
		});

		// a hypnotized enchanter does not wait for the cooldown of its owner
		BattleSide side = st->controllingSide();
		if(st->canCast())
		{
			bool cast = false;
			while(!bl.empty() && !cast)
			{
				// H3: spell is selected randomly using weights, among spells that can be cast
				std::vector<int> weights;
				for(const auto & candidate : bl)
					weights.push_back(enchanterParameters(*candidate).weight);

				int64_t selectedIndex = RandomGeneratorUtil::nextItemWeighted(weights, gameHandler->getRandomGenerator());
				if(selectedIndex < 0)
					break;

				auto bonus = bl[selectedIndex];
				auto spellID = bonus->subtype.as<SpellID>();
				const CSpell * spell = SpellID(spellID).toSpell();
				bl.remove_if([&bonus](const Bonus * b)
				{
					return b == bonus.get();
				});

				if (battle.battleGetEnchanterCounter(side) != 0 && enchanterParameters(*bonus).cooldown != 0)
					continue; // cooldown

				spells::BattleCast parameters(&battle, st, spells::Mode::ENCHANTER, spell);
				parameters.setSpellLevel(bonus->val);

				//todo: recheck effect level
				if(parameters.castIfPossible(gameHandler->spellcastEnvironment(), spells::Target(1, parameters.forceMassive ? spells::Destination() : spells::Destination(st))))
				{
					cast = true;

					int cooldown = enchanterParameters(*bonus).cooldown;
					if (cooldown != 0)
					{
						BattleSetStackProperty ssp;
						ssp.battleID = battle.getBattle()->getBattleID();
						ssp.which = BattleSetStackProperty::ENCHANTER_COUNTER;
						ssp.absolute = false;
						ssp.val = cooldown;
						ssp.stackID = st->unitId();
						gameHandler->sendAndApply(ssp);
					}
				}
			}
		}
	}
}

void BattleFlowProcessor::setActiveStack(const CBattleInfoCallback & battle, const battle::Unit * stack, BattleUnitTurnReason reason)
{
	assert(stack);

	BattleSetActiveStack sas;
	sas.battleID = battle.getBattle()->getBattleID();
	sas.stack = stack->unitId();
	sas.reason = reason;
	gameHandler->sendAndApply(sas);
}

