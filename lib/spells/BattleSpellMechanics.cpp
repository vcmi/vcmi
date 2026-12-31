/*
 * BattleSpellMechanics.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "BattleSpellMechanics.h"

#include "Problem.h"
#include "CSpell.h"

#include "../battle/IBattleState.h"
#include "../battle/CBattleInfoCallback.h"
#include "../battle/DamageEstimationTexts.h"
#include "../battle/Unit.h"
#include "../networkPacks/PacksForClientBattle.h"
#include "../networkPacks/SetStackEffect.h"
#include "../CStack.h"
#include "effects/Effect.h"

#include <vstd/RNG.h>

namespace spells
{

namespace SRSLPraserHelpers
{
	static int XYToHex(int x, int y)
	{
		return x + GameConstants::BFIELD_WIDTH * y;
	}

	static int XYToHex(std::pair<int, int> xy)
	{
		return XYToHex(xy.first, xy.second);
	}

	static int hexToY(int battleFieldPosition)
	{
		return battleFieldPosition/GameConstants::BFIELD_WIDTH;
	}

	static int hexToX(int battleFieldPosition)
	{
		int pos = battleFieldPosition - hexToY(battleFieldPosition) * GameConstants::BFIELD_WIDTH;
		return pos;
	}

	static std::pair<int, int> hexToPair(int battleFieldPosition)
	{
		return std::make_pair(hexToX(battleFieldPosition), hexToY(battleFieldPosition));
	}

	//moves hex by one hex in given direction
	//0 - left top, 1 - right top, 2 - right, 3 - right bottom, 4 - left bottom, 5 - left
	static std::pair<int, int> gotoDir(int x, int y, int direction)
	{
		switch(direction)
		{
		case 0: //top left
			return std::make_pair((y%2) ? x-1 : x, y-1);
		case 1: //top right
			return std::make_pair((y%2) ? x : x+1, y-1);
		case 2:  //right
			return std::make_pair(x+1, y);
		case 3: //right bottom
			return std::make_pair((y%2) ? x : x+1, y+1);
		case 4: //left bottom
			return std::make_pair((y%2) ? x-1 : x, y+1);
		case 5: //left
			return std::make_pair(x-1, y);
		default:
			throw std::runtime_error("Disaster: wrong direction in SRSLPraserHelpers::gotoDir!\n");
		}
	}

	static std::pair<int, int> gotoDir(std::pair<int, int> xy, int direction)
	{
		return gotoDir(xy.first, xy.second, direction);
	}

	static bool isGoodHex(std::pair<int, int> xy)
	{
		return xy.first >=0 && xy.first < GameConstants::BFIELD_WIDTH && xy.second >= 0 && xy.second < GameConstants::BFIELD_HEIGHT;
	}

	//helper function for rangeInHexes
	static std::set<ui16> getInRange(unsigned int center, int low, int high)
	{
		std::set<ui16> ret;
		if(low == 0)
		{
			ret.insert(center);
		}

		std::pair<int, int> mainPointForLayer[6]; //A, B, C, D, E, F points
		for(auto & elem : mainPointForLayer)
			elem = hexToPair(center);

		for(int it=1; it<=high; ++it) //it - distance to the center
		{
			for(int b=0; b<6; ++b)
				mainPointForLayer[b] = gotoDir(mainPointForLayer[b], b);

			if(it>=low)
			{
				std::pair<int, int> curHex;

				//adding lines (A-b, B-c, C-d, etc)
				for(int v=0; v<6; ++v)
				{
					curHex = mainPointForLayer[v];
					for(int h=0; h<it; ++h)
					{
						if(isGoodHex(curHex))
							ret.insert(XYToHex(curHex));
						curHex = gotoDir(curHex, (v+2)%6);
					}
				}

			} //if(it>=low)
		}

		return ret;
	}
}

BattleSpellMechanics::BattleSpellMechanics(const IBattleCast * event,
										   std::shared_ptr<effects::Effects> effects_,
										   std::shared_ptr<IReceptiveCheck> targetCondition_):
	BaseMechanics(event),
	effects(std::move(effects_)),
	targetCondition(std::move(targetCondition_))
{}

void BattleSpellMechanics::forEachEffect(const std::function<bool (const spells::effects::Effect &)> & fn) const
{
	if (!effects)
		return;

	effects->forEachEffect(getEffectLevel(), [&](const spells::effects::Effect * eff, bool & stop)
	{
		if(!eff)
			return;

		if(fn(*eff))
			stop = true;
	});
}

BattleSpellMechanics::~BattleSpellMechanics() = default;

void BattleSpellMechanics::applyEffects(ServerCallback * server, const Target & targets, bool indirect, bool ignoreImmunity) const
{
	auto callback = [&](const effects::Effect * effect, bool & stop)
	{
		if(indirect == effect->indirect)
		{
			if(ignoreImmunity)
			{
				effect->apply(server, this, targets);
			}
			else
			{
				Target filtered = effect->filterTarget(this, targets);
				effect->apply(server, this, filtered);
			}
		}
	};

	effects->forEachEffect(getEffectLevel(), callback);
}

bool BattleSpellMechanics::canBeCast(Problem & problem) const
{
	auto genProblem = battle()->battleCanCastSpell(caster, mode);
	// Orb of Inhibition (BLOCK_ALL_MAGIC) must not block level-0 creature abilities (death stare, acid breath, ...)
	if(genProblem == ESpellCastProblem::MAGIC_IS_BLOCKED && getSpellLevel() <= 0)
		genProblem = ESpellCastProblem::OK;
	if(genProblem != ESpellCastProblem::OK)
		return adaptProblem(genProblem, problem);

	switch(mode)
	{
	case Mode::HERO:
		{
			const auto * castingHero = dynamic_cast<const CGHeroInstance *>(caster); //todo: unify hero|creature spell cost
			if(!castingHero)
			{
				logGlobal->debug("CSpell::canBeCast: invalid caster");
				genProblem = ESpellCastProblem::NO_HERO_TO_CAST_SPELL;
			}
			else if(!castingHero->canCastThisSpell(owner))
				genProblem = ESpellCastProblem::HERO_DOESNT_KNOW_SPELL;
			else if(castingHero->mana < battle()->battleGetSpellCost(owner, castingHero)) //not enough mana
				genProblem = ESpellCastProblem::NOT_ENOUGH_MANA;
		}
		break;
	}

	if(genProblem != ESpellCastProblem::OK)
		return adaptProblem(genProblem, problem);

	if(!owner->isCombat())
		return adaptProblem(ESpellCastProblem::ADVMAP_SPELL_INSTEAD_OF_BATTLE_SPELL, problem);

	const PlayerColor player = caster->getCasterOwner();
	const BattleSide side = battle()->playerToSide(player);

	if(side == BattleSide::NONE)
		return adaptProblem(ESpellCastProblem::INVALID, problem);

	//Cursed Ground blocks magic of creatures - their active casts as well as passively triggered abilities
	bool castByCreature = (mode == Mode::CREATURE_ACTIVE || mode == Mode::ENCHANTER || mode == Mode::PASSIVE) && !caster->getHeroCaster();

	if(castByCreature && owner->isMagical())
	{
		const auto * unitCaster = battle()->battleGetUnitByID(caster->getCasterUnitId());

		if(unitCaster && unitCaster->hasBonusOfType(BonusType::BLOCK_CREATURE_MAGIC))
			return adaptProblem(ESpellCastProblem::MAGIC_IS_BLOCKED, problem);
	}

	//effect like Recanter's Cloak. Blocks also passive casting.
	//TODO: check any possible caster
	//like Orb of Inhibition, spell level limits never block level-0 creature abilities
	if(getSpellLevel() > 0 && (battle()->battleMaxSpellLevel(side) < getSpellLevel() || battle()->battleMinSpellLevel(side) > getSpellLevel()))
		return adaptProblem(ESpellCastProblem::SPELL_LEVEL_LIMIT_EXCEEDED, problem);

	return effects->applicable(problem, this);
}

bool BattleSpellMechanics::canCastAtTarget(const battle::Unit * target) const
{
	if(mode == Mode::HERO)
		return true;

	if(!target)
		return true;

	auto spell = getSpell();
	int range = caster->getEffectRange(spell);

	if(range <= 0)
		return true;

	auto casterStack = battle()->battleGetStackByID(caster->getCasterUnitId(), false);
	std::vector<BattleHex> casterPos = { casterStack->getPosition() };
	BattleHex casterWidePos = casterStack->occupiedHex();
	if(casterWidePos != BattleHex::INVALID)
		casterPos.push_back(casterWidePos);

	std::vector<BattleHex> destPos = { target->getPosition() };
	BattleHex destWidePos = target->occupiedHex();
	if(destWidePos != BattleHex::INVALID)
		destPos.push_back(destWidePos);
	
	int minDistance = std::numeric_limits<int>::max();
	for(auto & caster : casterPos)
		for(auto & dest : destPos)
		{
			int distance = BattleHex::getDistance(caster, dest);
			if(distance < minDistance)
				minDistance = distance;
		}

	if(minDistance > range)
		return false;
	
	return true;
}

bool BattleSpellMechanics::canBeCastAt(const Target & target) const
{
	spells::detail::ProblemImpl ignore;
	return canBeCastAt(target, ignore);
}

bool BattleSpellMechanics::canBeCastAt(const Target & target, Problem & problem) const
{
	if(!canBeCast(problem))
		return false;

	Target spellTarget = transformSpellTarget(target);

	const battle::Unit * mainTarget = nullptr;

	if(spellTarget.front().unitValue)
	{
		mainTarget = target.front().unitValue;
	}
	else if(spellTarget.front().hexValue.isValid())
	{
		mainTarget = battle()->battleGetUnitByPos(target.front().hexValue, true);
	}

	if(!canCastAtTarget(mainTarget))
		return false;

	if (!getSpell()->canCastOnSelf() && !getSpell()->canCastOnlyOnSelf())
	{
		if(mainTarget && mainTarget == caster)
			return false; // can't cast on self

		if(mainTarget && mainTarget->isInvincible() && getSpell()->isNegative())
			return false;
	}
	else if(getSpell()->canCastOnlyOnSelf())
	{
		if(!mainTarget || mainTarget != caster)
			return false; // can't cast on others
	}

	return effects->applicable(problem, this, target, spellTarget);
}

std::vector<const CStack *> BattleSpellMechanics::getAffectedStacks(const Target & target) const
{
	Target spellTarget = transformSpellTarget(target);

	Target all;

	effects->forEachEffect(getEffectLevel(), [&all, &target, &spellTarget, this](const effects::Effect * e, bool & stop)
	{
		Target one = e->transformTarget(this, target, spellTarget);
		vstd::concatenate(all, one);
	});

	// Spell-like attacks roll damage in target order.
	std::set<uint32_t> stackIds;

	for(const Destination & dest : all)
	{
		if(dest.unitValue && !dest.unitValue->isInvincible())
			stackIds.insert(dest.unitValue->unitId());
	}

	//FIXME: remove and return battle::Unit
	std::vector<const CStack *> stacks;
	stacks.reserve(stackIds.size());
	for(const auto id : stackIds)
		stacks.push_back(battle()->battleGetStackByID(id, false));
	return stacks;
}

void BattleSpellMechanics::cast(ServerCallback * server, const Target & target)
{
	BattleSpellCast sc;

	int spellCost = 0;

	sc.side = casterSide;
	sc.spellID = getSpellId();
	sc.battleID = battle()->getBattle()->getBattleID();
	sc.tile = target.at(0).hexValue;

	sc.castByHero = mode == Mode::HERO;
	if (mode != Mode::HERO)
		sc.casterStack = caster->getCasterUnitId();
	sc.manaGained = 0;

	sc.activeCast = false;
	affectedUnits.clear();

	const CGHeroInstance * otherHero = nullptr;
	{
		//check it there is opponent hero
		const BattleSide otherSide = battle()->otherSide(casterSide);

		if(battle()->battleHasHero(otherSide))
			otherHero = battle()->battleGetFightingHero(otherSide);
	}

	//calculate spell cost
	if(mode == Mode::HERO)
	{
		const auto * casterHero = dynamic_cast<const CGHeroInstance *>(caster);
		spellCost = battle()->battleGetSpellCost(owner, casterHero);

		if(nullptr != otherHero) //handle mana channel
		{
			int manaChannel = 0;
			for(const auto * stack : battle()->battleGetAllStacks(true)) //TODO: shouldn't bonus system handle it somehow?
			{
				// a hypnotized familiar channels mana to the player controlling it
				if(battle()->battleGetOwner(stack) == otherHero->tempOwner && stack->alive())
					vstd::amax(manaChannel, stack->valOfBonuses(BonusType::MANA_CHANNELING));
			}
			sc.manaGained = (manaChannel * spellCost) / 100;
		}
		sc.activeCast = true;
	}
	else if(mode == Mode::CREATURE_ACTIVE || mode == Mode::ENCHANTER)
	{
		spellCost = 1;
		sc.activeCast = true;
	}

	// H3: only one Enchanter casts, but all Enchanters of its side that can act play cast animation
	if(mode == Mode::ENCHANTER)
	{
		const auto * casterUnit = battle()->battleGetUnitByID(sc.casterStack);
		auto enchanters = battle()->battleGetUnitsIf([casterUnit](const battle::Unit * unit)
		{
			return unit != casterUnit
				&& unit->controllingSide() == casterUnit->controllingSide()
				&& unit->canMove()
				&& unit->hasBonusOfType(BonusType::ENCHANTER);
		});

		for(const auto * unit : enchanters)
			sc.supportingCasters.push_back(unit->unitId());
	}

	beforeCast(sc, *server->getRNG(), target);

	BattleLogMessage castDescription;
	castDescription.battleID = battle()->getBattle()->getBattleID();

	switch (mode)
	{
	case Mode::CREATURE_ACTIVE:
	case Mode::ENCHANTER:
	case Mode::HERO:
	case Mode::PASSIVE:
	case Mode::MAGIC_MIRROR:
		{
			MetaString line;
			caster->getCastDescription(owner, affectedUnits, line);
			if(!line.empty())
				castDescription.lines.push_back(line);
		}
		break;

	default:
		break;
	}

	// Capture target states before applying effects for the SPELL_HIT payload.
	std::vector<std::shared_ptr<const battle::CUnitState>> unitsBeforeCast;
	if(sc.activeCast)
	{
		unitsBeforeCast.reserve(affectedUnits.size());
		for(const auto * unit : affectedUnits)
			unitsBeforeCast.push_back(unit->acquireState());
	}

	// paid before any effect is applied, since the spell may change casts or mana of its own caster
	if(sc.activeCast)
	{
		caster->spendMana(server, spellCost);

		if(sc.manaGained > 0)
		{
			assert(otherHero);
			otherHero->spendMana(server, -sc.manaGained);
		}
	}

	doRemoveEffects(server, affectedUnits, std::bind(&BattleSpellMechanics::counteringSelector, this, _1));

	for(auto & unit : affectedUnits)
		sc.affectedCres.push_back(unit->unitId());

	if(!castDescription.lines.empty())
		server->apply(castDescription);

	server->apply(sc);

	for(auto & p : effectsToApply)
		p.first->apply(server, this, p.second);

	// send empty event to client
	// temporary(?) workaround to force animations to trigger
	StacksInjured fakeEvent;
	fakeEvent.battleID = battle()->getBattle()->getBattleID();
	server->apply(fakeEvent);

	// Notify after applying all effects. Only deliberate casts generate SPELL_HIT.
	if(sc.activeCast)
	{
		// Hero and unit IDs share a numeric range, so hero casts have no caster unit.
		const auto * casterUnit = sc.castByHero ? nullptr : battle()->battleGetUnitByID(sc.casterStack);

		server->spellHasHit(*battle(), *owner, casterUnit, unitsBeforeCast);
	}
}

void BattleSpellMechanics::beforeCast(BattleSpellCast & sc, vstd::RNG & rng, const Target & target)
{
	affectedUnits.clear();

	Target spellTarget = transformSpellTarget(target);

	std::vector <const battle::Unit *> resisted;

	resistantUnitIds.clear();
	if(isNegativeSpell() && isMagicalEffect())
	{
		//magic resistance
		for (const auto * unit : battle()->battleGetAllUnits(false))
		{
			const int prob = std::min(unit->magicResistance(), 100); //probability of resistance in %
			if(rng.nextInt(0, 99) < prob)
				resistantUnitIds.insert(unit->unitId());
		}
	}

	auto filterResisted = [&, this](const battle::Unit * unit) -> bool
	{
		return resistantUnitIds.contains(unit->unitId());
	};

	auto filterUnit = [&](const battle::Unit * unit)
	{
		if(filterResisted(unit))
			resisted.push_back(unit);
		else
			affectedUnits.push_back(unit);
	};

	if (!target.empty())
	{
		const battle::Unit * targetedUnit = battle()->battleGetUnitByPos(target.front().hexValue, true);
		if (isReflected(targetedUnit, rng)) {
			reflect(sc, rng, targetedUnit);
			return;
			}
	}

	//prepare targets
	effectsToApply = effects->prepare(this, target, spellTarget);

	auto unitTargets = collectTargets();

	//process them
	for(const auto * unit : unitTargets)
		filterUnit(unit);

	//and update targets
	for(auto & p : effectsToApply)
	{
		vstd::erase_if(p.second, [&](const Destination & d)
		{
			if(!d.unitValue)
				return false;
			return vstd::contains(resisted, d.unitValue);
		});
	}

	for(const auto * unit : resisted)
		sc.resistedCres.insert(unit->unitId());

	resistantUnitIds.clear();
}

bool BattleSpellMechanics::isReflected(const battle::Unit * unit, vstd::RNG & rng)
{
	if (unit == nullptr)
		return false;
	const std::vector<int> directSpellRange = { 0 };
	bool isDirectSpell = !isMassive() && owner -> getLevelInfo(getRangeLevel()).range == directSpellRange;
	bool spellIsReflectable = isDirectSpell && (mode == Mode::HERO || mode == Mode::MAGIC_MIRROR) && isNegativeSpell();
	bool targetCanReflectSpell = spellIsReflectable && unit->getAllBonuses(Selector::type()(BonusType::MAGIC_MIRROR))->size()>0;
	return targetCanReflectSpell && rng.nextInt(0, 99) < unit->valOfBonuses(BonusType::MAGIC_MIRROR);
}

void BattleSpellMechanics::reflect(BattleSpellCast & sc, vstd::RNG & rng, const battle::Unit * unit)
{
	auto otherSide = battle()->otherSide(unit->unitSide());
	auto newTarget = getRandomUnit(rng, otherSide);
	if (newTarget == nullptr)
		throw std::runtime_error("Failed to find random unit to reflect spell!");
	auto reflectedTo = newTarget->getPosition();

	mode = Mode::MAGIC_MIRROR;
	sc.reflectedCres.insert(unit->unitId());
	sc.tile = reflectedTo;

	if (!isReceptive(newTarget))
		sc.resistedCres.insert(newTarget->unitId());    //A spell can be reflected to then resisted by an immune unit. Consistent with the original game.

	beforeCast(sc, rng, { Destination(reflectedTo) });
}

const battle::Unit * BattleSpellMechanics::getRandomUnit(vstd::RNG & rng, const BattleSide & side)
{
	auto targets = battle()->getBattle()->getUnitsIf([&side](const battle::Unit * unit)
	{
		return unit->unitSide() == side && unit->isValidTarget(false) &&
			!unit->hasBonusOfType(BonusType::SIEGE_WEAPON);
	});
	return !targets.empty() ? (*RandomGeneratorUtil::nextItem(targets, rng)) : nullptr;
}

void BattleSpellMechanics::castEval(ServerCallback * server, const Target & target)
{
	affectedUnits.clear();
	//TODO: evaluate caster updates (mana usage etc.)
	//TODO: evaluate random values

	Target spellTarget = transformSpellTarget(target);

	effectsToApply = effects->prepare(this, target, spellTarget);

	auto unitTargets = collectTargets();

	auto selector = std::bind(&BattleSpellMechanics::counteringSelector, this, _1);

	std::copy(std::begin(unitTargets), std::end(unitTargets), std::back_inserter(affectedUnits));
	doRemoveEffects(server, affectedUnits, selector);

	for(auto & p : effectsToApply)
		p.first->apply(server, this, p.second);
}

battle::Units BattleSpellMechanics::collectTargets() const
{
	// preserve effect (e.g. chain-lightning hop) order while removing duplicates, so the client can
	// reconstruct the target sequence from BattleSpellCast::affectedCres
	battle::Units result;

	for(const auto & p : effectsToApply)
	{
		for(const Destination & d : p.second)
			if(d.unitValue && !vstd::contains(result, d.unitValue))
				result.push_back(d.unitValue);
	}

	return result;
}

void BattleSpellMechanics::doRemoveEffects(ServerCallback * server, const battle::Units & targets, const CSelector & selector)
{
	SetStackEffect sse;
	sse.battleID = battle()->getBattle()->getBattleID();

	for(const auto * unit : targets)
	{
		std::vector<Bonus> buffer;
		auto bl = unit->getBonuses(selector);

		for(const auto & item : *bl)
			buffer.emplace_back(*item);

		if(!buffer.empty())
			sse.toRemove.emplace_back(unit->unitId(), buffer);
	}

	if(!sse.toRemove.empty())
		server->apply(sse);
}

bool BattleSpellMechanics::counteringSelector(const Bonus * bonus) const
{
	if(bonus->source != BonusSource::SPELL_EFFECT)
		return false;

	for(const SpellID & id : owner->counteredSpells)
	{
		if(bonus->sid.as<SpellWithMasteryID>().getSpellID() == id)
			return true;
	}

	return false;
}

BattleHexArray BattleSpellMechanics::spellRangeInHexes(const BattleHex & centralHex) const
{
	using namespace SRSLPraserHelpers;

	BattleHexArray ret;
	std::vector<int> rng = owner->getLevelInfo(getRangeLevel()).range;

	for(auto & elem : rng)
	{
		std::set<ui16> curLayer = getInRange(centralHex.toInt(), elem, elem);
		//adding obtained hexes
		for(const auto & curLayer_it : curLayer)
			ret.insert(curLayer_it);
	}

	return ret;
}

Target BattleSpellMechanics::transformSpellTarget(const Target & aimPoint) const
{
	Target spellTarget;

	if(aimPoint.empty())
	{
		logGlobal->error("Aimed spell cast with no destination.");
	}
	else
	{
		const Destination & primary = aimPoint.at(0);
		BattleHex aimPointHex = primary.hexValue;

		//transform primary spell target with spell range (if it`s valid), leave anything else to effects

		if(aimPointHex.isValid())
		{
			auto spellRange = spellRangeInHexes(aimPointHex);
			for(const auto & hex : spellRange)
				spellTarget.push_back(Destination(hex));
		}
	}

	if(spellTarget.empty())
		spellTarget.push_back(Destination(BattleHex::INVALID));

	return spellTarget;
}

std::vector<AimType> BattleSpellMechanics::getTargetTypes() const
{
	auto ret = BaseMechanics::getTargetTypes();

	if(!ret.empty())
	{
		effects->forEachEffect(getEffectLevel(), [&](const effects::Effect * e, bool & stop)
		{
			e->adjustTargetTypes(ret, this);
			stop = ret.empty();
		});
	}

	return ret;
}

bool BattleSpellMechanics::isReceptive(const battle::Unit * target) const
{
	return targetCondition->isReceptive(this, target);
}

bool BattleSpellMechanics::isSmart() const
{
	return mode != Mode::MAGIC_MIRROR && BaseMechanics::isSmart();
}

bool BattleSpellMechanics::wouldResist(const battle::Unit * unit) const
{
	return resistantUnitIds.contains(unit->unitId());
}

BattleHexArray BattleSpellMechanics::rangeInHexes(const BattleHex & centralHex) const
{
	if(isMassive() || !centralHex.isValid())
		return BattleHexArray();

	Target aimPoint;
	aimPoint.push_back(Destination(centralHex));

	Target spellTarget = transformSpellTarget(aimPoint);

	BattleHexArray effectRange;

	effects->forEachEffect(getEffectLevel(), [&](const effects::Effect * effect, bool & stop)
	{
		if(!effect->indirect)
		{
			effect->adjustAffectedHexes(effectRange, this, spellTarget);
		}
	});

	return effectRange;
}

MetaString BattleSpellMechanics::describeEffectValue(MetaString text, const Target & aim, const std::string & healTextID) const
{
	const auto value = battle()->getSpellEffectValue(owner, caster, mode, aim);

	if(value->unitsDelta > 0)
	{
		text.appendRawString(" (+ " + std::to_string(value->unitsDelta) + " ");
		text.appendTextID(value->unitsDelta == 1 ? value->unitType->getNameSingularTextID() : value->unitType->getNamePluralTextID());
		text.appendRawString(")");
		return text;
	}

	if(value->hpDelta == 0)
		return text;

	text.appendRawString(" (");
	if(value->hpDelta > 0)
	{
		text.append(DamageEstimationTexts::healthGain(value->hpDelta, healTextID));
	}
	else
	{
		text.append(DamageEstimationTexts::plural({-value->hpDelta, -value->hpDelta}, "vcmi.battleWindow.damageEstimation.damage"));
		if(value->unitsDelta < 0)
		{
			text.appendRawString(", ");
			text.append(DamageEstimationTexts::plural({-value->unitsDelta, -value->unitsDelta}, "vcmi.battleWindow.damageEstimation.kills"));
		}
	}
	text.appendRawString(")");
	return text;
}

TargetStepDescription BattleSpellMechanics::describeTargetStep(const Target & partialTarget, const BattleHex & hoveredHex) const
{
	static const std::string healTextID = "vcmi.battleWindow.healValuePreview";

	const auto types = getTargetTypes();
	const size_t step = partialTarget.size();

	if(step >= types.size() || types.at(step) == AimType::NOTHING || !hoveredHex.isValid())
		return {};

	const battle::Unit * hoveredUnit = battle()->battleGetUnitOrCorpseByPos(hoveredHex);

	Target aim = partialTarget;
	aim.emplace_back(hoveredHex);

	// the unit is the last destination of a one-destination aim, so that an effect without a target of its own describes the hovered unit
	if(types.size() == 1 && hoveredUnit)
		aim.emplace_back(hoveredUnit);

	std::optional<effects::EffectTargetStep> described;
	effects->forEachEffect(getEffectLevel(), [&](const effects::Effect * e, bool & stop)
	{
		described = e->describeTargetStep(this, partialTarget, hoveredHex);
		stop = described.has_value();
	});

	if(described)
	{
		if(!described->healthGainTextID.empty())
			described->text = describeEffectValue(described->text, aim, described->healthGainTextID);
		return *described;
	}

	if(types.at(step) == AimType::CREATURE)
	{
		// "Cast %s on %s"
		MetaString text = MetaString::createFromTextID("core.genrltxt.27");
		text.replaceName(getSpellId());
		if(hoveredUnit)
			text.replaceName(hoveredUnit->creatureId(), hoveredUnit->getCount());
		return {"castSpell", describeEffectValue(text, aim, healTextID), MetaString::createFromTextID("core.genrltxt.23")};
	}

	// "Cast %s"
	MetaString text = MetaString::createFromTextID("core.genrltxt.26");
	text.replaceName(getSpellId());

	if(requiresClearTiles())
	{
		// "No room to place %s here"
		MetaString blockedText = MetaString::createFromTextID("core.genrltxt.181");
		blockedText.replaceName(getSpellId());
		return {"castSpell", text, blockedText};
	}

	return {"castSpell", describeEffectValue(text, aim, healTextID), {}};
}

Target BattleSpellMechanics::canonicalizeTarget(const Target & aim) const
{
	return transformSpellTarget(aim);
}

const Spell * BattleSpellMechanics::getSpell() const
{
	return owner;
}


}
