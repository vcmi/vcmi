--- Long weapon attack: a LONG_WEAPON unit strikes the unit on the hovered hex over one free hex between them
local Base = require("battleAction/meleeAttack")
local Script = setmetatable({}, {__index = Base})
Script.__index = Script

function Script:findApproaches(battle, unit, hex)
	return battle:getLongWeaponApproaches(unit, hex)
end

function Script:canStrikeFrom(battle, attacker, defender, from)
	return battle:isLongWeaponAttack(attacker, defender, from)
end

--- The defender is out of reach of its own strike
function Script:allowsRetaliation(battle, attacker, defender)
	return false
end

return Script
