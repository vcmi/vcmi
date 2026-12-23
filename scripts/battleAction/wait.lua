--- Wait: the unit acts again at the end of the round
local Base = require("battleAction/unitAction")
local Script = setmetatable({}, {__index = Base})
Script.__index = Script

--- Selected with the wait button of the battle window instead of on a hovered hex
function Script:isAvailable(battle, unit, option)
	return false
end

function Script:validate(battle, action, problem)
	return true
end

function Script:apply(env, battle, action)
	local unit = action.actor
	local count = unit:getCount()

	-- 136 and 137 are the singular and plural forms of the same message
	env:addBattleLogLine({
		append = { count == 1 and "core.genrltxt.136" or "core.genrltxt.137" },
		replaceStrings = { unit:getCreature():getNameTextID(count) }
	})
	env:fireBattleEvent(ENUM.BattleEvent.wait, unit, nil, nil)
	env:triggerObstaclesUnder(unit)
end

return Script
