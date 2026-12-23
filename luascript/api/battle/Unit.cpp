/*
 * Unit.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"

#include "Unit.h"

#include "../../../lib/GameLibrary.h"
#include "../../../lib/battle/CUnitState.h"
#include "../library/BonusBearerBindings.h"
#include "../Registry.h"

#include "../library/Creature.h"
#include "../library/Spell.h"
#include "BattleHex.h"
#include "BattleHexArray.h"
#include "UnitState.h"

namespace scripting::api
{
using ::battle::IUnitInfo;
using ::battle::Unit;

void UnitProxy::registerMethods(MethodRegistrar & R)
{
	BonusBearerBindings<Unit>::registerMethods(R);

	R.method<&ACreature::getMinDamage, Unit>("getMinDamage",
		{{"ranged", "True for ranged attack value, false for melee."}}, {},
		"Returns the minimum damage one creature in the stack will deal.");
	R.method<&ACreature::getMaxDamage, Unit>("getMaxDamage",
		{{"ranged", "True for ranged attack value, false for melee."}}, {},
		"Returns the maximum damage one creature in the stack will deal.");
	R.method<&ACreature::getAttack, Unit>("getAttack",
		{{"ranged", "True for ranged attack value, false for melee."}}, {},
		"Returns the creature's attack stat.");
	R.method<&ACreature::getDefense, Unit>("getDefense",
		{{"ranged", "True for defense against ranged attacks, false for defense against melee."}}, {},
		"Returns the creature's defense stat.");
	R.method<&AFactionMember::luckVal, Unit>("getLuck", {},
		"Returns effective luck after caps and unit exclusions. Returns 0 when luck does not apply. "
		"Prefer this method to summing LUCK bonuses.");
	R.method<&AFactionMember::moraleVal, Unit>("getMorale", {},
		"Returns effective morale after caps and unit exclusions.");
	R.method<&Unit::alive>("isAlive", {},
		"True if the stack has at least one alive creature.");
	R.method<&Unit::isClone>("isClone", {},
		"True if this stack is a clone produced by a Clone spell.");
	R.method<&Unit::hasClone>("hasClone", {},
		"True if this stack has an alive clone summoned by a Clone spell.");
	R.method<&Unit::isDead>("isDead", {},
		"True if the stack has no remaining alive creatures.");
	R.method<&Unit::isGhost>("isGhost", {},
		"True if the stack was completely removed from the battlefield including its corpse.");
	R.method<&Unit::isValidTarget>("isValidTarget",
		{{"allowDead", "Pass true to count dead but resurrectable stacks as valid targets."}}, {},
		"True if the stack can be targeted by spells / attacks.");
	R.method<&Unit::isInvincible>("isInvincible", {},
		"True if the stack has invincibility (cannot be damaged or killed).");
	R.function<&UnitProxy::hasAbsoluteImmunity>("hasAbsoluteImmunity",
		{{"spell", "Spell to test absolute immunity against."}}, {},
		"True if the unit is absolutely immune to the given spell.");
	R.method<&Unit::isAddedInBattle>("isAddedInBattle", {},
		"True if the unit was added during battle, e.g. by a summon or transmutation, whether it is temporary or not.");
	R.method<&Unit::isTemporary>("isTemporary", {},
		"True if the unit is removed from its army once the battle is over, e.g. a summoned elemental.");
	R.method<&Unit::isAddedInBattle>("isSummoned", {},
		"DEPRECATED. Use isAddedInBattle, or isTemporary to check whether the unit is removed after battle. Same as isAddedInBattle.");
	R.method<&Unit::isCommander>("isCommander", {},
		"True if the stack is a hero's commander.");
	R.method<&ACreature::isLiving, Unit>("isLiving", {},
		"True if the stack is a living creature - not undead, not a golem-like non-living unit.");
	R.method<&IUnitInfo::unitOwner, Unit>("getOwner", {},
		"Returns the player owning this unit. A hypnotized unit keeps its owner; Battle:getUnitController returns who controls it.");
	R.method<&IUnitInfo::unitSlot, Unit>("getSlot", {},
		"Returns the army slot in the army this unit occupies. NOTE: All summoned units share the same slot");
	R.method<&IUnitInfo::unitSide, Unit>("getSide", {},
		"Returns the battle side (attacker or defender) this unit belongs to. A hypnotized unit keeps its side; use Battle:isHostile to tell friend from foe.");
	R.method<&Unit::getPosition>("getPosition", {},
		"Returns the battlefield hex occupied by the unit, or front hex for double-wide units");
	R.method<static_cast<BattleHex (Unit::*)() const>(&Unit::occupiedHex)>("getBackHex", {},
		"Returns the back hex of a double-wide unit, or an invalid hex for a single-hex unit");
	R.method<&Unit::getTotalHealth>("getTotalHealth", {},
		"Returns the total hit points across all creatures in the stack, including dead.");
	R.method<&Unit::getAvailableHealth>("getAvailableHealth", {},
		"Returns the current hit points of living creatures of this unit.");
	R.method<&Unit::getCount>("getCount", {},
		"Returns the number of creatures currently alive in the stack.");
	R.method<&Unit::getFirstHPleft>("getFirstHPleft", {},
		"Returns the health left of the first creature in the unit stack.");
	R.method<&Unit::isShooter>("isShooter", {},
		"True if the stack can shoot in general, even if out of ammo. See canShoot to check if unit can shoot right now.");
	R.method<&Unit::canShoot>("canShoot", {},
		"True if the stack can shoot now: it is a shooter and has shots left.");
	R.method<&Unit::canCast>("canCast", {},
		"True if the stack can cast its active spell this turn.");
	R.method<&Unit::getAbilitySpellLevel>("getAbilitySpellLevel",
		{
			{"abilityLevel", "Level that the ability of the unit gives the spell."},
			{"spell",        "Spell cast by the ability."}
		}, {},
		"Returns the mastery level at which the unit casts the spell of its ability.");
	R.method<&Unit::ableToRetaliate>("ableToRetaliate", {},
		"True when the unit is alive and has an unused retaliation this round. Attacker-side "
		"retaliation blocking is not considered.");
	R.method<&Unit::isTurret>("isTurret", {},
		"True if the stack is one of the towers of a besieged town.");
	R.function<&UnitProxy::getTurretPart>("getTurretPart",
		{"'keep', 'upper' or 'lower'; nil for non-turret units."},
		"Returns the tower position of a besieged-town stack.");
	R.method<&ACreature::getMaxHealth, Unit>("getMaxHealth", {},
		"Returns the maximum hit points of a single creature in the stack.");
	R.method<&Unit::coversPos>("coversPos",
		{{"position", "Battlefield hex to test against the unit's footprint."}}, {},
		"True if the unit currently covers the given hex (accounts for double-wide creatures).");
	R.function<&UnitProxy::getCreature>("getCreature", {},
		"Returns the Creature type of the units in this stack.");
	R.method<&Unit::unitBaseAmount, Unit>("getBaseAmount", {},
		"Returns the initial number of creatures this stack had at battle start.");
	R.function<&UnitProxy::getHexes>("getHexes",
		{{"position", "Position the unit would stand at, or nil for its current one."}}, {},
		"Returns the list of hexes the unit occupies at the position.");
	R.function<&UnitProxy::canMove>("canMove", {},
		"True if the unit may move this turn, which war machines and bound units can not.");
	R.function<&UnitProxy::getMovementRange>("getMovementRange", {},
		"Returns how many hexes the unit can move this turn.");
	R.method<&Unit::isMeleeAttacker>("isMeleeAttacker", {},
		"True if the unit attacks in melee, which war machines and units that only shoot do not.");
	R.function<&UnitProxy::getShotsLeft>("getShotsLeft", {},
		"Returns how many shots the unit has left.");
	R.function<&UnitProxy::getSurroundingHexes>("getSurroundingHexes", {},
		"Returns the hexes adjacent to the unit - six for a single-hex unit, eight for a double-wide one.");
	R.function<&UnitProxy::copy>("copy", {},
		"Returns a copy of the unit's state allowing copying or changing this unit via server calls.");
	R.method<&Unit::creatureLevel>("creatureLevel", {},
		"Returns the creature level (1..7) of the unit's type.");
	R.method<&Unit::unitLevel>("getLevel", {},
		"Returns the level of the stack itself, which for a commander is its own level rather than "
		"the tier of its creature. Use `creatureLevel` when the creature type is what matters.");
	R.method<&IUnitInfo::unitId, Unit>("unitID", {},
		"DEPRECATED. Returns the unit's internal numeric identifier.");
}

const Creature * UnitProxy::getCreature(const Unit & unit)
{
	return unit.creatureId().toEntity(LIBRARY);
}

std::optional<std::string> UnitProxy::getTurretPart(const Unit & unit)
{
	// a tower never moves, so the sentinel hex it was placed on is what tells the three apart
	switch(unit.getPosition().toInt())
	{
		case BattleHex::CASTLE_CENTRAL_TOWER: return "keep";
		case BattleHex::CASTLE_UPPER_TOWER:   return "upper";
		case BattleHex::CASTLE_BOTTOM_TOWER:  return "lower";
		default:                              return std::nullopt;
	}
}

BattleHexArray UnitProxy::getHexes(const Unit & unit, std::optional<BattleHex> position)
{
	return position ? unit.getHexes(*position) : unit.getHexes();
}

bool UnitProxy::canMove(const Unit & unit)
{
	return unit.canMove();
}

int UnitProxy::getMovementRange(const Unit & unit)
{
	return unit.getMovementRange(0);
}

int UnitProxy::getShotsLeft(const Unit & unit)
{
	return unit.acquireState()->shots.available();
}

BattleHexArray UnitProxy::getSurroundingHexes(const Unit & unit)
{
	return unit.getSurroundingHexes();
}

bool UnitProxy::hasAbsoluteImmunity(const Unit & unit, const spells::Spell & spell)
{
	return unit.hasAbsoluteImmunity(spell.getId());
}

LuaUnitState UnitProxy::copy(const Unit & unit)
{
	return LuaUnitState(unit.acquireState());
}

}
