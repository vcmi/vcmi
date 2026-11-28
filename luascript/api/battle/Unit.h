/*
 * Unit.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#pragma once

#include <vcmi/scripting/Service.h>
#include "../../../lib/battle/Unit.h"
#include <vcmi/spells/Spell.h>

#include "../../LuaWrapper.h"
#include "../MethodRegistrar.h"
#include "../library/Bonus.h"
#include "UnitState.h"

namespace scripting::api
{

class UnitProxy : public RawPointerWrapper<const ::battle::Unit, UnitProxy>
{
public:
	static constexpr std::string_view luaName = "Unit";
	static constexpr std::string_view luaDescription =
		"Represents a creature stack participating in the current battle. Provides access to the "
		"live battle state — position, owner, current health, applied bonuses, ability checks. "
		"To stage modifications, copy into a UnitState, edit it, then commit via server.";

	static void registerMethods(MethodRegistrar & R);

	static const Creature * getCreature(const ::battle::Unit & unit);
	static std::optional<std::string> getTurretPart(const ::battle::Unit & unit);
	static BattleHexArray getHexes(const ::battle::Unit & unit, std::optional<BattleHex> position);
	static bool canMove(const ::battle::Unit & unit);
	static int getMovementRange(const ::battle::Unit & unit);
	static int getShotsLeft(const ::battle::Unit & unit);
	static BattleHexArray getSurroundingHexes(const ::battle::Unit & unit);
	static bool hasAbsoluteImmunity(const ::battle::Unit & unit, const spells::Spell & spell);
	static LuaUnitState copy(const ::battle::Unit & unit);
};

}
