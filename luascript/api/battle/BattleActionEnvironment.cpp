/*
 * BattleActionEnvironment.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "BattleActionEnvironment.h"

#include "Unit.h"
#include "../library/Spell.h"

#include "../../LuaStack.h"
#include "../../../lib/battle/Unit.h"
#include "../../../lib/bonuses/Bonus.h"
#include "../../../lib/spells/CSpell.h"

#include <vstd/RNG.h>

namespace scripting::api
{

void BattleActionEnvironmentProxy::registerMethods(MethodRegistrar & R)
{
	R.method<&IBattleActionEnvironment::meleeAttack>("meleeAttack",
		{
			{"attacker",    "Unit that strikes."},
			{"defender",    "Unit that is struck."},
			{"targetHex",   "Hex of the defender that is struck, which decides the units hit by breath and similar abilities."},
			{"distance",    "Number of hexes the attacker moved before the attack."},
			{"retaliation", "True if the defender may retaliate."}
		}, {},
		"Makes the strikes of a melee attack, with first strike and extra attacks, and retaliation if it is allowed.");
	R.method<&IBattleActionEnvironment::rangedAttack>("rangedAttack",
		{
			{"attacker",    "Unit that shoots."},
			{"destination", "Hex the unit shoots at."}
		}, {},
		"Makes the shots of a ranged attack at the hex, with first strike, ranged retaliation and extra shots.");
	R.function<&BattleActionEnvironmentProxy::castSpell>("castSpell",
		{
			{"caster", "Unit whose ability casts the spell."},
			{"spell",  "Spell to cast."},
			{"mode",   "Way the spell is cast, from `ENUM.SpellMode`."},
			{"level",  "Mastery level of the spell."},
			{"target", "Destinations the spell is aimed at."}
		}, {},
		"Casts the spell of the unit at the target, with its animation, its effects and the battle log line.");
	R.function<&BattleActionEnvironmentProxy::fireBattleEvent>("fireBattleEvent",
		{
			{"event", "Event to fire, from `ENUM.BattleEvent`."},
			{"unit",  "Unit the event happens to."},
			{"other", "Other unit of the event, or nil."},
			{"spell", "Spell the event is about, or nil."}
		}, {},
		"Runs the battle event scripts of the unit and of every other unit reacting to the event.");
	R.function<&BattleActionEnvironmentProxy::moveUnit>("moveUnit",
		{
			{"unit",        "Unit that moves."},
			{"destination", "Position the unit moves to."}
		},
		{"How far the unit moved, and whether it got there."},
		"Moves the unit to the position, stopping early at obstacles on the way. Fires the battle events of the move, which scripts handle with `onBeforeMove` and `onAfterMove`.");
	R.method<&IBattleActionEnvironment::triggerObstaclesUnder>("triggerObstaclesUnder",
		{{"unit", "Unit whose hexes are checked."}}, {},
		"Triggers the obstacles on the hexes the unit occupies.");
	R.method<&IBattleActionEnvironment::useShots>("useShots",
		{
			{"unit",   "Unit that spends the shots."},
			{"amount", "Number of shots to spend."}
		}, {},
		"Spends shots of the unit. Does nothing if the unit has unlimited ammunition, such as from an Ammo Cart.");
	R.function<&BattleActionEnvironmentProxy::rngInt>("rngInt",
		{
			{"low",  "Inclusive lower bound."},
			{"high", "Inclusive upper bound."}
		},
		{"Random integer in [low, high]."},
		"Returns a random integer from the random generator of the server.");
	R.function<&BattleActionEnvironmentProxy::addBattleLogLine>("addBattleLogLine",
		{{"line", "Text of the line."}}, {},
		"Adds a line to the battle log of every client.");
	R.function<&BattleActionEnvironmentProxy::updateUnitBonuses>("updateUnitBonuses",
		{
			{"unit",    "Unit that receives the bonuses."},
			{"bonuses", "Bonuses to add."}
		}, {},
		"Adds the bonuses to the unit.");
}

void BattleActionEnvironmentProxy::castSpell(IBattleActionEnvironment & object, const battle::Unit & caster, const spells::Spell & spell, spells::Mode mode, int level, const std::vector<battle::Destination> & target)
{
	object.castSpell(caster, spell.getId().toSpell(), mode, level, target);
}

void BattleActionEnvironmentProxy::fireBattleEvent(IBattleActionEnvironment & object, BattleEventType event, const battle::Unit & unit, const battle::Unit * other, const spells::Spell * spell)
{
	object.fireBattleEvent(event, &unit, other, spell ? spell->getId().toSpell() : nullptr);
}

UnitMoveResultPayload BattleActionEnvironmentProxy::moveUnit(IBattleActionEnvironment & object, const battle::Unit & unit, BattleHex destination)
{
	const UnitMoveResult result = object.moveUnit(unit, destination);
	UnitMoveResultPayload payload;
	payload.distance = result.distance;
	payload.completed = result.completed;
	return payload;
}

int64_t BattleActionEnvironmentProxy::rngInt(IBattleActionEnvironment & object, int64_t low, int64_t high)
{
	return object.getRandom().nextInt64(low, high);
}

void BattleActionEnvironmentProxy::addBattleLogLine(IBattleActionEnvironment & object, const LuaMetaString & line)
{
	object.addBattleLogLine(line.toMetaString());
}

void BattleActionEnvironmentProxy::updateUnitBonuses(IBattleActionEnvironment & object, const battle::Unit & unit, const std::vector<BonusDescriptor> & bonuses)
{
	std::vector<Bonus> result;
	for(const auto & bonus : bonuses)
		result.push_back(bonus.toBonus());
	object.updateUnitBonuses(unit, result);
}

}
