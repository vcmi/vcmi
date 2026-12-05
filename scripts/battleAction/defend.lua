--- Defend: the unit raises its defence until its next turn
local Base = require("battleAction/unitAction")
local Script = setmetatable({}, {__index = Base})
Script.__index = Script

--- Selected with the defend button of the battle window instead of on a hovered hex
function Script:isAvailable(battle, unit, option)
	return false
end

function Script:validate(battle, action, problem)
	return true
end

--- Defence bonus that lasts until the next turn of the unit
local function defenceBonus(valueType, value)
	return {
		type = "PRIMARY_SKILL",
		subtype = "primarySkill.defence",
		valueType = valueType,
		val = value,
		duration = "STACK_GETS_TURN",
		sourceType = "OTHER"
	}
end

--- Bonuses that defending gives the unit, and the defence they add
function Script:getDefenceBonuses(battle, unit)
	local stance = defenceBonus("ADDITIVE_VALUE", unit:getBonusesValue({ type = "DEFENSIVE_STANCE" }))
	local percentage = defenceBonus("PERCENT_TO_ALL", 20)

	local defence = unit:getBonuses({ type = "PRIMARY_SKILL", subtype = "defence" })
	local gained = defence:withBonuses({ percentage, stance }):totalValue() - defence:totalValue()

	-- 20% of a defence below 5 rounds down to nothing, so such a unit gets one point instead
	if gained == 0 then
		return { defenceBonus("ADDITIVE_VALUE", 1), stance }, 1
	end
	return { percentage, stance }, gained
end

function Script:apply(env, battle, action)
	local unit = action.actor
	local bonuses, gained = self:getDefenceBonuses(battle, unit)

	table.insert(bonuses, { type = "UNIT_DEFENDING", val = 0, duration = "STACK_GETS_TURN", sourceType = "OTHER" })
	env:updateUnitBonuses(unit, bonuses)

	local count = unit:getCount()
	-- 120 and 121 are the singular and plural forms of the same message
	env:addBattleLogLine({
		append = { count == 1 and "core.genrltxt.120" or "core.genrltxt.121" },
		replaceStrings = { unit:getCreature():getNameTextID(count) },
		replaceNumbers = { gained }
	})
	env:fireBattleEvent(ENUM.BattleEvent.defend, unit, nil, nil)
	env:triggerObstaclesUnder(unit)
end

return Script
