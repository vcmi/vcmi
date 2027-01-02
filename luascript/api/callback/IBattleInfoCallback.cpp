/*
 * IBattleInfoCallback.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "IBattleInfoCallback.h"
#include <vcmi/Creature.h>
#include <vcmi/Entity.h>

#include "../Enums.h"
#include "../../LuaStack.h"
#include "../../LuaCallWrapper.h"

#include "../battle/BattleHex.h"
#include "../battle/BattleHexArray.h"
#include "../battle/Obstacle.h"
#include "../battle/Unit.h"

#include "../../../lib/GameConstants.h"
#include "../../../lib/battle/Unit.h"
#include "../../../lib/battle/AccessibilityInfo.h"
#include "../../../lib/battle/CBattleInfoCallback.h"
#include "../../../lib/battle/CBattleInfoEssentials.h"
#include "../../../lib/battle/CObstacleInstance.h"
#include "../../../lib/battle/actions/BattleActionType.h"
#include "../../../lib/BattleFieldHandler.h"
#include "../../../lib/mapObjects/CGTownInstance.h"
#include "../../../lib/spells/CSpell.h"
#include "../../../lib/spells/ISpellMechanics.h"
#include "../../../lib/spells/Problem.h"

#include "../battle/BattleActionPayloads.h"
#include "../library/Spell.h"
#include "../spells/Problem.h"

namespace scripting::api
{

void IBattleInfoCallbackProxy::registerMethods(MethodRegistrar & R)
{
	R.method<&BattleCb::battleTacticDist>("getTacticDistance", {},
		"Returns the available tactic phase distance, or 0 if the tactic phase has ended.");
	R.cfunction<&IBattleInfoCallbackProxy::getAvailableHex>("getAvailableHex",
		{
			{"creature", "Creature",    "Creature template whose footprint is being placed."},
			{"side",     "BattleSide",  "Side whose deployment area to search."},
			{"hex",      "BattleHex?",  "Preferred origin hex; nil falls back to a side-appropriate default."}
		},
		{"BattleHex", "Empty hex closest to the desired location that fits the creature, or INVALID if none."},
		"Returns an empty hex next to desired location that the creature can be placed on.");
	R.cfunction<&IBattleInfoCallbackProxy::getUnitsIf>("getUnitsIf",
		{{"predicate", "fun(u: Unit): boolean", "Selector — called for each unit on the battlefield; unit is kept when it returns true."}},
		{"Unit[]", "Units for which the predicate returned true."},
		"Returns all units for which the predicate returns true.");
	R.function<&IBattleInfoCallbackProxy::isAccessibleForUnit>("isAccessibleForUnit",
		{
			{"unit", "Unit whose movement model is consulted."},
			{"hex",  "Hex to test for reachability."}
		}, {},
		"True if the given hex is reachable by the given unit either on current turn or on any future turns.");
	R.function<&IBattleInfoCallbackProxy::isAccessibleForNewUnit>("isAccessibleForNewUnit",
		{
			{"hex",      "Hex the unit would be placed on. For a double-wide creature this is its front hex."},
			{"creature", "Creature that would be placed there."},
			{"side",     "Battle side the unit would belong to, which decides where its second hex goes."}
		}, {},
		"True if a unit of the given creature could be placed on the given hex. Use before summoning "
		"a unit; unlike `isAccessibleForUnit` it needs no existing unit to ask about.");
	R.function<&IBattleInfoCallbackProxy::canAddUnit>("canAddUnit",
		{
			{"side", "Battle side that would receive the new unit."}
		}, {},
		"False if the side has reached the `combat.maxUnitsPerSide` limit. Check before summoning or cloning a unit.");
	R.function<&IBattleInfoCallbackProxy::getFieldWidth>("getFieldWidth", {},
		"Returns the number of hex columns on the battlefield, including the two edge columns that units cannot stand on.");
	R.function<&IBattleInfoCallbackProxy::hasPenaltyOnLine>("hasPenaltyOnLine",
		{
			{"from",      "Origin hex of the ranged attack."},
			{"dest",      "Target hex of the ranged attack."},
			{"checkWall", "Pass true to count crossing a wall as a penalty source."},
			{"checkMoat", "Pass true to count crossing a moat as a penalty source."}
		}, {},
		"True if a ranged attack along this line crosses a wall or moat (per the flags).");
	R.function<&IBattleInfoCallbackProxy::isMeleeAttackPossible>("isMeleeAttackPossible",
		{
			{"attacker",    "Unit that would strike."},
			{"defender",    "Unit that would be struck."},
			{"attackerHex", "Position the attacker would strike from, or nil for its current one."}
		}, {},
		"True if the attacker stands where it could hit the defender in melee. False for units that "
		"an area attack reached without being adjacent to them, such as a dragon breath's second target.");
	R.function<&IBattleInfoCallbackProxy::hasDistancePenalty>("hasDistancePenalty",
		{
			{"shooter",    "Unit making the ranged attack."},
			{"target",     "Unit being shot at."},
			{"shooterHex", "Hex to shoot from; nil uses where the shooter stands."},
			{"targetHex",  "Hex to shoot at; nil uses where the target stands."}
		}, {},
		"True if the shooter is too far from the target for a full-strength shot. "
		"Optionally, perform calculation assuming that units are at specified positions instead of their current ones.");
	R.function<&IBattleInfoCallbackProxy::hasWallPenalty>("hasWallPenalty",
		{
			{"shooter",    "Unit making the ranged attack."},
			{"target",     "Unit being shot at."},
			{"shooterHex", "Hex to shoot from; nil uses where the shooter stands."},
			{"targetHex",  "Hex to shoot at; nil uses where the target stands."}
		}, {},
		"True if a town wall stands between the shooter and the target. "
		"Optionally, perform calculation assuming that units are at specified positions instead of their current ones.");
	R.function<&IBattleInfoCallbackProxy::isToReverse>("isToReverse",
		{
			{"attacker",    "Unit that would strike."},
			{"defender",    "Unit that would be struck."},
			{"attackerHex", "Hex to strike from; nil uses where the attacker stands."},
			{"defenderHex", "Hex to strike at; nil uses where the defender stands."}
		}, {},
		"True if the attacker would have to turn around to strike the defender. "
		"Optionally, perform calculation assuming that units are at specified positions instead of their current ones.");
	R.function<&IBattleInfoCallbackProxy::getDefendedTown>("getDefendedTown",
		{"The besieged town, or nil when the battle is no siege."},
		"Returns the town being defended in this battle.");
	R.function<&IBattleInfoCallbackProxy::getUnitByPos>("getUnitByPos",
		{
			{"hex",       "Hex to inspect for a unit."},
			{"onlyAlive", "Pass true to skip dead-but-resurrectable stacks."}
		}, {},
		"Returns the unit covering the given hex, or nil.");
	R.function<&IBattleInfoCallbackProxy::getUnitByID>("getUnitByID",
		{{"id", "Unit ID, as Unit:unitID returns it."}}, {},
		"Returns the unit with the ID, dead or alive, or nil if the battle has none.");
	R.function<&IBattleInfoCallbackProxy::getUnitController>("getUnitController",
		{{"unit", "Unit whose controller is queried."}}, {},
		"Returns the player currently controlling the unit. Unlike Unit:getOwner, this accounts for "
		"Hypnotize, which hands a unit over to the opposing player.");
	R.function<&IBattleInfoCallbackProxy::isHostile>("isHostile",
		{
			{"actor",  "Unit that acts, e.g. attacks or casts a spell."},
			{"target", "Unit the action is aimed at."}
		}, {},
		"True if the actor treats the target as an enemy. Accounts for Hypnotize: a hypnotized unit "
		"fights its own army, which still counts it as one of their own.");
	R.function<&IBattleInfoCallbackProxy::getAllObstacles>("getAllObstacles", {},
		"Returns all obstacles on the battlefield, including ones hidden from the caller.");
	R.function<&IBattleInfoCallbackProxy::getObstaclesOnPos>("getObstaclesOnPos",
		{
			{"hex",          "Hex whose obstacles are queried."},
			{"onlyBlocking", "Pass true to limit results to obstacles that block movement."}
		}, {},
		"Returns the obstacles on the given hex, including ones hidden from the caller.");
	R.function<&IBattleInfoCallbackProxy::hasFortifications>("hasFortifications", {},
		"True if the battle is a siege with fortifications present.");
	R.function<&IBattleInfoCallbackProxy::hasMoat>("hasMoat", {},
		"True if the battlefield has a moat.");
	R.function<&IBattleInfoCallbackProxy::hasNativeStack>("hasNativeStack",
		{{"side", "Battle side to inspect (attacker or defender)."}}, {},
		"True if the given side has at least one native-terrain stack.");
	R.function<&IBattleInfoCallbackProxy::getAllPossibleHexes>("getAllPossibleHexes", {},
		"Returns every valid battlefield hex.");
	R.function<&IBattleInfoCallbackProxy::getWallState>("getWallState",
		{{"part", "Wall section to query."}}, {},
		"Returns the number of hitpoints that the given wall section has left, or nil if the town "
		"has no such section. Section with no hitpoints left has been destroyed.");
	R.function<&IBattleInfoCallbackProxy::isWallPartAttackable>("isWallPartAttackable",
		{{"part", "Wall section to test."}}, {},
		"True if the given wall section can be targeted by an attack.");
	R.function<&IBattleInfoCallbackProxy::wallPartToBattleHex>("wallPartToBattleHex",
		{{"part", "Wall section to look up."}}, {},
		"Returns the battle hex corresponding to the given wall section.");
	R.function<&IBattleInfoCallbackProxy::hexToWallPart>("hexToWallPart",
		{{"hex", "Hex to look up."}}, {},
		"Returns the wall section corresponding to the given battle hex.");
	R.function<&IBattleInfoCallbackProxy::getTowerShooterHex>("getTowerShooterHex",
		{{"part", "Wall section whose tower-shooter hex is queried."}}, {},
		"Returns the hex used by the tower shooter for the given wall section.");
	R.function<&IBattleInfoCallbackProxy::getAttackableWallParts>("getAttackableWallParts", {},
		"Returns the hexes of the wall sections that can be targeted by an attack.");
	R.function<&IBattleInfoCallbackProxy::toWhichHexMove>("toWhichHexMove",
		{
			{"unit", "Unit that moves."},
			{"hex",  "Hex the unit is to move to."}
		},
		{"Position the unit stands at after moving onto the hex, or an invalid hex if it can not reach it."},
		"Returns the position of a unit that moves onto the hex. A two-hex unit may stand with its front or back on it.");
	R.function<&IBattleInfoCallbackProxy::canShoot>("canShoot",
		{
			{"shooter", "Unit that would shoot."},
			{"hex",     "Hex to shoot at, or nil to ask whether the unit can shoot at all."}
		}, {},
		"True if the unit can shoot now: it is a shooter with shots left and no enemy next to it. With a hex given, the hex must also hold a living vulnerable enemy, unless the unit can target empty hexes.");
	R.function<&IBattleInfoCallbackProxy::canTargetEmptyHex>("canTargetEmptyHex",
		{{"shooter", "Unit that would shoot."}}, {},
		"True if the shots of the unit are area attacks that can be aimed at an empty hex.");
	R.function<&IBattleInfoCallbackProxy::hasShootingPenalty>("hasShootingPenalty",
		{
			{"shooter", "Unit that would shoot."},
			{"hex",     "Hex to shoot at."}
		}, {},
		"True if a shot of the unit at the hex has a distance or wall penalty.");
	R.function<&IBattleInfoCallbackProxy::estimateAttack>("estimateAttack",
		{
			{"attacker",        "Unit that attacks."},
			{"defender",        "Unit that is attacked."},
			{"attackerHex",     "Hex the attacker strikes from, or nil for its position. A melee attacker that moves there first deals the damage of the distance it moves."},
			{"ranged",          "True for a shot, false for a melee strike."},
			{"withRetaliation", "True to also estimate the retaliation."}
		},
		{"Estimated outcome of the attack, with at most every creature of the defender killed, and of the retaliation."},
		"Estimates the damage of one attack, and of the retaliation to it.");
	R.function<&IBattleInfoCallbackProxy::estimateSpellLikeAttack>("estimateSpellLikeAttack",
		{
			{"shooter", "Unit whose shot is an area attack."},
			{"spell",   "Spell of the area attack."},
			{"hex",     "Hex the shot is aimed at."}
		},
		{"Estimated outcome of the shot, summed over the units it hits."},
		"Estimates the damage of an area shot aimed at a hex.");
	R.function<&IBattleInfoCallbackProxy::getSpellArea>("getSpellArea",
		{
			{"caster", "Unit that casts the spell."},
			{"spell",  "Spell to cast."},
			{"mode",   "Way the spell is cast, from `ENUM.SpellMode`."},
			{"level",  "Mastery level of the spell."},
			{"hex",    "Hex the spell is aimed at."}
		},
		{"Hexes and units of the spell aimed at the hex."},
		"Returns what a spell of the unit aimed at the hex covers, for a preview.");
	R.function<&IBattleInfoCallbackProxy::isLongWeaponAttack>("isLongWeaponAttack",
		{
			{"attacker",    "Unit with a LONG_WEAPON bonus that would strike."},
			{"defender",    "Unit that would be struck."},
			{"attackerHex", "Position the attacker would strike from."}
		}, {},
		"True if the attacker could strike the defender from the position over one free hex between them.");
	R.function<&IBattleInfoCallbackProxy::getMeleeApproaches>("getMeleeApproaches",
		{
			{"unit", "Unit that would attack."},
			{"hex",  "Hex of the unit to attack."}
		},
		{"Approaches the unit can reach this turn, at most one per direction."},
		"Returns the hexes next to the hex that the unit can stop at to strike it, with the side of the hex each one is on.");
	R.function<&IBattleInfoCallbackProxy::getLongWeaponApproaches>("getLongWeaponApproaches",
		{
			{"unit", "Unit with a LONG_WEAPON bonus that would attack."},
			{"hex",  "Hex of the unit to attack."}
		},
		{"Approaches the unit can reach this turn, at most one per direction."},
		"Returns the hexes the unit can stop at to strike the hex over one free hex, with the side of the hex each one is on. In each direction, the unit's own position is preferred when it can strike from there.");
	R.function<&IBattleInfoCallbackProxy::getAttackedUnits>("getAttackedUnits",
		{
			{"attacker",    "Unit that would attack."},
			{"targetHex",   "Hex of the unit to attack."},
			{"attackerHex", "Position the attacker would strike from."}
		},
		{"Units that the melee attack strikes, which may include the unit on the target hex."},
		"Returns the units that a melee attack strikes, such as by breath or by an attack on all adjacent units, as the server picks them.");
	R.function<&IBattleInfoCallbackProxy::canAttackUnit>("canAttackUnit",
		{
			{"attacker", "Unit that would attack."},
			{"defender", "Unit that would be attacked."}
		}, {},
		"True if the attacker may attack the defender, which is a living vulnerable unit of the other side. Distance is not checked.");
	R.function<&IBattleInfoCallbackProxy::isReachable>("isReachable",
		{
			{"unit", "Unit that would move."},
			{"hex",  "Position to reach."}
		}, {},
		"True if the unit can reach the position this turn.");
	R.function<&IBattleInfoCallbackProxy::getPath>("getPath",
		{
			{"unit", "Unit that would move."},
			{"to",   "Position the path ends at."}
		},
		{"Positions of the path, starting at `to` and ending next to the position of the unit. Empty if there is no path."},
		"Returns the path of the unit from its position to another one, in reverse order.");
	R.function<&IBattleInfoCallbackProxy::hasHero>("hasHero",
		{{"side", "Battle side to inspect."}}, {},
		"True if the given side has a hero.");
	R.function<&IBattleInfoCallbackProxy::getFirstAidHealValue>("getFirstAidHealValue",
		{
			{"healer", "Unit that applies first aid. The skills of the hero of its army raise the value."},
			{"target", "Unit that would be healed."}
		}, {},
		"Returns the health that first aid of the healer restores to the target.");
	R.function<&IBattleInfoCallbackProxy::canCastAt>("canCastAt",
		{
			{"caster",  "Unit that would cast the spell."},
			{"spell",   "Spell to check."},
			{"mode",    "Way the spell would be cast, from `ENUM.SpellMode`."},
			{"target",  "Destinations the spell would be aimed at."},
			{"problem", "Receives the reason when the spell can not be cast, or nil."}
		}, {},
		"True if the unit can cast the spell at the target. Also true for units immune to the spell, on which it has no effect.");
	R.function<&IBattleInfoCallbackProxy::isReceptive>("isReceptive",
		{
			{"caster", "Unit that would cast the spell."},
			{"spell",  "Spell to check."},
			{"mode",   "Way the spell would be cast, from `ENUM.SpellMode`."},
			{"unit",   "Unit that would be affected."}
		}, {},
		"True if the spell cast by the unit would affect the given unit.");
}

BattleHexArray IBattleInfoCallbackProxy::getAttackableWallParts(const IBattleInfoCallback & object)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return cb.getAttackableWallParts();
}

bool IBattleInfoCallbackProxy::hasHero(const IBattleInfoCallback & object, BattleSide side)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return cb.battleHasHero(side);
}

int64_t IBattleInfoCallbackProxy::getFirstAidHealValue(const IBattleInfoCallback & object, const battle::Unit & healer, const battle::Unit & target)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return cb.getFirstAidHealValue(cb.battleGetOwnerHero(&healer), &target);
}

static std::unique_ptr<spells::Mechanics> getUnitSpellMechanics(const CBattleInfoCallback & battle, const battle::Unit & caster, const spells::Spell & spell, spells::Mode mode)
{
	const CSpell * spellObject = spell.getId().toSpell();
	const spells::BattleCast cast(&battle, &caster, mode, spellObject);
	return spellObject->battleMechanics(&cast);
}

bool IBattleInfoCallbackProxy::canCastAt(const IBattleInfoCallback & object, const battle::Unit & caster, const spells::Spell & spell, spells::Mode mode, const std::vector<battle::Destination> & target, spells::Problem * problem)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	const auto mechanics = getUnitSpellMechanics(cb, caster, spell, mode);
	if(problem)
		return mechanics->canBeCastAt(target, *problem);
	return mechanics->canBeCastAt(target);
}

bool IBattleInfoCallbackProxy::isReceptive(const IBattleInfoCallback & object, const battle::Unit & caster, const spells::Spell & spell, spells::Mode mode, const battle::Unit & unit)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return getUnitSpellMechanics(cb, caster, spell, mode)->isReceptive(&unit);
}

bool IBattleInfoCallbackProxy::isAccessibleForUnit(const IBattleInfoCallback & object, const battle::Unit & unit, BattleHex hex)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return cb.getAccessibility(&unit).accessible(hex, &unit);
}

bool IBattleInfoCallbackProxy::isAccessibleForNewUnit(const IBattleInfoCallback & object, BattleHex hex, const Creature & creature, BattleSide side)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return cb.getAccessibility().accessible(hex, creature.isDoubleWide(), side, side == BattleSide::DEFENDER);
}

bool IBattleInfoCallbackProxy::canAddUnit(const IBattleInfoCallback & object, BattleSide side)
{
	return dynamic_cast<const CBattleInfoCallback &>(object).battleCanAddUnit(side);
}

int IBattleInfoCallbackProxy::getFieldWidth(const IBattleInfoCallback &)
{
	return GameConstants::BFIELD_WIDTH;
}

bool IBattleInfoCallbackProxy::hasPenaltyOnLine(const IBattleInfoCallback & object, BattleHex from, BattleHex dest, bool checkWall, bool checkMoat)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return cb.battleHasPenaltyOnLine(from, dest, checkWall, checkMoat);
}

BattleHex IBattleInfoCallbackProxy::toWhichHexMove(const IBattleInfoCallback & object, const battle::Unit & unit, BattleHex hex)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return cb.toWhichHexMove(&unit, hex);
}

bool IBattleInfoCallbackProxy::canShoot(const IBattleInfoCallback & object, const battle::Unit & shooter, std::optional<BattleHex> hex)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return hex ? cb.battleCanShoot(&shooter, *hex) : cb.battleCanShoot(&shooter);
}

bool IBattleInfoCallbackProxy::canTargetEmptyHex(const IBattleInfoCallback & object, const battle::Unit & shooter)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return cb.battleCanTargetEmptyHex(&shooter);
}

bool IBattleInfoCallbackProxy::hasShootingPenalty(const IBattleInfoCallback & object, const battle::Unit & shooter, BattleHex hex)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return cb.battleHasShootingPenalty(&shooter, hex);
}

AttackEstimationPayload IBattleInfoCallbackProxy::estimateAttack(const IBattleInfoCallback & object, const battle::Unit & attacker, const battle::Unit & defender, std::optional<BattleHex> attackerHex, bool ranged, bool withRetaliation)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);

	if(attackerHex && !attackerHex->isValid())
		throw std::runtime_error("estimateAttack: attacker hex " + std::to_string(attackerHex->toInt()) + " is not on the battlefield");

	int distance = 0;
	if(!ranged && attackerHex)
		distance = cb.battleGetDistances(&attacker, attacker.getPosition())[attackerHex->toInt()];

	BattleAttackInfo attackInfo(&attacker, &defender, distance, ranged);
	if(attackerHex)
		attackInfo.attackerPos = *attackerHex;

	DamageEstimation retaliation{};
	DamageEstimation estimation = cb.battleEstimateDamage(attackInfo, withRetaliation ? &retaliation : nullptr);
	vstd::amin(estimation.kills.min, defender.getCount());
	vstd::amin(estimation.kills.max, defender.getCount());

	AttackEstimationPayload result;
	result.attack = DamageEstimationPayload(estimation);
	result.retaliation = DamageEstimationPayload(retaliation);
	return result;
}

DamageEstimationPayload IBattleInfoCallbackProxy::estimateSpellLikeAttack(const IBattleInfoCallback & object, const battle::Unit & shooter, const spells::Spell & spell, BattleHex hex)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return DamageEstimationPayload(cb.estimateSpellLikeAttackDamage(&shooter, spell.getId().toSpell(), hex));
}

SpellAreaPayload IBattleInfoCallbackProxy::getSpellArea(const IBattleInfoCallback & object, const battle::Unit & caster, const spells::Spell & spell, spells::Mode mode, int level, BattleHex hex)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	spells::BattleCast cast(&cb, &caster, mode, spell.getId().toSpell());
	cast.setSpellLevel(level);
	const auto mechanics = spell.getId().toSpell()->battleMechanics(&cast);

	ActionPreview preview;
	BattleActionType::addSpellArea(preview, *mechanics, hex);

	SpellAreaPayload result;
	result.hexes = preview.shadedHexes;
	for(const uint32_t unitID : preview.affectedUnits)
		result.units.push_back(cb.battleGetUnitByID(unitID));
	return result;
}

bool IBattleInfoCallbackProxy::isMeleeAttackPossible(const IBattleInfoCallback & object, const battle::Unit & attacker, const battle::Unit & defender, std::optional<BattleHex> attackerHex)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return cb.isMeleeAttackPossible(&attacker, &defender, attackerHex.value_or(BattleHex::INVALID));
}

bool IBattleInfoCallbackProxy::isLongWeaponAttack(const IBattleInfoCallback & object, const battle::Unit & attacker, const battle::Unit & defender, BattleHex attackerHex)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return cb.isLongWeaponAttack(&attacker, &defender, attackerHex);
}

static std::vector<ActionApproachPayload> toApproachPayloads(const std::vector<ActionApproach> & approaches)
{
	std::vector<ActionApproachPayload> result;
	for(const auto & approach : approaches)
		result.emplace_back(approach);
	return result;
}

std::vector<ActionApproachPayload> IBattleInfoCallbackProxy::getMeleeApproaches(const IBattleInfoCallback & object, const battle::Unit & unit, BattleHex hex)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return toApproachPayloads(BattleActionType::getReachableApproaches(cb, unit, hex, false));
}

std::vector<ActionApproachPayload> IBattleInfoCallbackProxy::getLongWeaponApproaches(const IBattleInfoCallback & object, const battle::Unit & unit, BattleHex hex)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return toApproachPayloads(BattleActionType::getReachableApproaches(cb, unit, hex, true));
}

std::vector<const battle::Unit *> IBattleInfoCallbackProxy::getAttackedUnits(const IBattleInfoCallback & object, const battle::Unit & attacker, BattleHex targetHex, BattleHex attackerHex)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	const CStack * stack = cb.battleGetStackByID(attacker.unitId(), false);
	if(!stack)
		throw std::runtime_error("getAttackedUnits: attacker " + attacker.getDescription() + " is not a stack of the battle");
	const battle::Units units = cb.getAttackedCreatures(stack, targetHex, false, attackerHex).first;
	return {units.begin(), units.end()};
}

bool IBattleInfoCallbackProxy::canAttackUnit(const IBattleInfoCallback & object, const battle::Unit & attacker, const battle::Unit & defender)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return cb.battleCanAttackUnit(&attacker, &defender);
}

bool IBattleInfoCallbackProxy::isReachable(const IBattleInfoCallback & object, const battle::Unit & unit, BattleHex hex)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return cb.battleGetAvailableHexes(&unit, false).contains(hex);
}

BattleHexArray IBattleInfoCallbackProxy::getPath(const IBattleInfoCallback & object, const battle::Unit & unit, BattleHex to)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return cb.getPath(unit.getPosition(), to, &unit).first;
}

bool IBattleInfoCallbackProxy::hasDistancePenalty(const IBattleInfoCallback & object, const battle::Unit & shooter, const battle::Unit & target, std::optional<BattleHex> shooterHex, std::optional<BattleHex> targetHex)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return cb.battleHasDistancePenalty(&shooter, shooterHex.value_or(shooter.getPosition()), targetHex.value_or(target.getPosition()));
}

bool IBattleInfoCallbackProxy::hasWallPenalty(const IBattleInfoCallback & object, const battle::Unit & shooter, const battle::Unit & target, std::optional<BattleHex> shooterHex, std::optional<BattleHex> targetHex)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return cb.battleHasWallPenalty(&shooter, shooterHex.value_or(shooter.getPosition()), targetHex.value_or(target.getPosition()));
}

const CGTownInstance * IBattleInfoCallbackProxy::getDefendedTown(const IBattleInfoCallback & object)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);

	return cb.battleGetDefendedTown();
}

bool IBattleInfoCallbackProxy::isToReverse(const IBattleInfoCallback & object, const battle::Unit & attacker, const battle::Unit & defender, std::optional<BattleHex> attackerHex, std::optional<BattleHex> defenderHex)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return cb.isToReverse(&attacker, &defender, attackerHex.value_or(attacker.getPosition()), defenderHex.value_or(defender.getPosition()));
}

int IBattleInfoCallbackProxy::getAvailableHex(lua_State * L)
{
	LuaStack S(L);

	const IBattleInfoCallback * object;
	S.getNonNull(1, object);

	const Creature * creature;
	BattleSide side;
	BattleHex hexVal;

	S.getNonNull(2, creature);
	S.get(3, side);

	if(lua_gettop(L) >= 4 && !lua_isnil(L, 4))
		S.get(4, hexVal);

	S.clear();
	BattleHex result = object->getAvailableHex(creature, side, hexVal);
	S.push(result);
	return 1;
}

const battle::Unit * IBattleInfoCallbackProxy::getUnitByPos(const IBattleInfoCallback & object, BattleHex hex, bool onlyAlive)
{
	return object.battleGetUnitByPos(hex, onlyAlive);
}

const battle::Unit * IBattleInfoCallbackProxy::getUnitByID(const IBattleInfoCallback & object, uint32_t id)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return cb.battleGetUnitByID(id);
}

PlayerColor IBattleInfoCallbackProxy::getUnitController(const IBattleInfoCallback & object, const battle::Unit & unit)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return cb.battleGetOwner(&unit);
}

bool IBattleInfoCallbackProxy::isHostile(const IBattleInfoCallback & object, const battle::Unit & actor, const battle::Unit & target)
{
	const auto & cb = dynamic_cast<const CBattleInfoCallback &>(object);
	return cb.battleMatchOwner(&actor, &target, false);
}

std::vector<std::shared_ptr<const CObstacleInstance>> IBattleInfoCallbackProxy::getAllObstacles(const IBattleInfoCallback & object)
{
	// spells may affect obstacles hidden from caster, such as enemy quicksand
	return object.battleGetAllObstacles(BattleSide::ALL_KNOWING);
}

std::vector<std::shared_ptr<const CObstacleInstance>> IBattleInfoCallbackProxy::getObstaclesOnPos(const IBattleInfoCallback & object, BattleHex hex, bool onlyBlocking)
{
	return object.battleGetAllObstaclesOnPos(hex, onlyBlocking, BattleSide::ALL_KNOWING);
}

bool IBattleInfoCallbackProxy::hasFortifications(const IBattleInfoCallback & object)
{
	return object.hasFortifications();
}

bool IBattleInfoCallbackProxy::hasMoat(const IBattleInfoCallback & object)
{
	return object.hasMoat();
}

bool IBattleInfoCallbackProxy::hasNativeStack(const IBattleInfoCallback & object, BattleSide side)
{
	return object.battleHasNativeStack(side);
}

BattleHexArray IBattleInfoCallbackProxy::getAllPossibleHexes(const IBattleInfoCallback &)
{
	BattleHexArray result;
	for(int i = 0; i < GameConstants::BFIELD_SIZE; i++)
		result.insert(BattleHex(static_cast<si16>(i)));
	return result;
}

std::optional<int> IBattleInfoCallbackProxy::getWallState(const IBattleInfoCallback & object, EWallPart part)
{
	EWallState state = object.battleGetWallState(part);
	if(state == EWallState::NONE)
		return std::nullopt;
	return static_cast<int>(state);
}

bool IBattleInfoCallbackProxy::isWallPartAttackable(const IBattleInfoCallback & object, EWallPart part)
{
	return object.isWallPartAttackable(part);
}

BattleHex IBattleInfoCallbackProxy::wallPartToBattleHex(const IBattleInfoCallback & object, EWallPart part)
{
	return object.wallPartToBattleHex(part);
}

EWallPart IBattleInfoCallbackProxy::hexToWallPart(const IBattleInfoCallback & object, BattleHex hex)
{
	return object.battleHexToWallPart(hex);
}

BattleHex IBattleInfoCallbackProxy::getTowerShooterHex(const IBattleInfoCallback & object, EWallPart part)
{
	return object.getTowerShooterHex(part);
}

int IBattleInfoCallbackProxy::getUnitsIf(lua_State * L)
{
	LuaStack S(L);

	const IBattleInfoCallback * object;
	S.getNonNull(1, object);

	if(!S.isFunction(2))
		throw LuaApiException("Invalid parameters passed into getUnitsIf!");

	battle::Units units = object->battleGetUnitsIf([&L](const battle::Unit * unit){
		LuaStack S2(L);
		lua_pushvalue(L, 2); // bring copy of the function to top of stack
		S2.push(unit);

		if (lua_pcall(L, 1, 1, 0) != LUA_OK) {
			// error() may be called with nil or a table
			const char * message = lua_tostring(L, S2.absindex(-1));
			std::string error = message ? message : luaL_typename(L, S2.absindex(-1));
			throw LuaApiException("Lua getUnitsIf callback failed with message: " + error);
		}

		bool result = lua_toboolean(L, S2.absindex(-1)) != 0;
		S2.restoreInitialTop();
		return result;
	});

	S.clear();
	S.push(units);
	return 1;
}

}
