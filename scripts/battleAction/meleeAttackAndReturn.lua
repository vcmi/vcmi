--- Melee attack and return: a RETURN_AFTER_STRIKE unit strikes, then moves back to the position it attacked from
local Base = require("battleAction/meleeAttack")
local Script = setmetatable({}, {__index = Base})
Script.__index = Script

function Script:afterStrike(env, battle, action, strike)
	local unit = action.actor
	if not unit:isAlive()
		or unit:getPosition() == strike.startPosition
		or not unit:hasBonuses({ type = "RETURN_AFTER_STRIKE" })
		or unit:hasBonuses({ type = "NOT_ACTIVE" })
		or unit:hasBonuses({ type = "BIND_EFFECT" }) then
		return
	end

	-- speed lost during the attack shortens the way back; the path starts at the position to return to
	local path = battle:getPath(unit, strike.startPosition)
	local stepsLost = math.max(0, strike.startMovementRange - unit:getMovementRange())
	if stepsLost < path:size() then
		env:moveUnit(unit, path:at(stepsLost + 1))
	end
end

return Script
