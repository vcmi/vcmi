--- Move: the unit walks or flies to the hovered hex
local Base = require("battleAction/unitAction")
local Script = setmetatable({}, {__index = Base})
Script.__index = Script

function Script:isAvailable(battle, unit, option)
	if battle:getTacticDistance() > 0 then
		return true
	end
	return unit:canMove() and unit:getMovementRange() > 0
end

function Script:preview(battle, option, context)
	if not context.legal then
		return { cursor = "combatBlocked" }
	end

	local unit = context.actor
	local flying = unit:hasBonuses({ type = "FLYING" })

	return {
		cursor = flying and "combatFly" or "combatMove",
		-- 295 and 294 are "Fly %s here" and "Move %s here"
		text = { append = { flying and "core.genrltxt.295" or "core.genrltxt.294" }, replaceStrings = { unit:getCreature():getNameTextID(unit:getCount()) } },
		shadedHexes = unit:getHexes(battle:toWhichHexMove(unit, context.hoveredHex))
	}
end

function Script:buildTarget(battle, option, context)
	-- the hexes of the actor itself are valid destinations, but hovering the actor or any other unit selects another option
	if battle:getUnitByPos(context.hoveredHex, true) then
		return nil
	end
	return { { hex = battle:toWhichHexMove(context.actor, context.hoveredHex) } }
end

function Script:validate(battle, action, problem)
	if #action.target == 0 then
		self:addProblem(problem, "vcmi.battle.problem.noDestination")
		return false
	end

	if not battle:toWhichHexMove(action.actor, action.target[1].hex):isValid() then
		self:addProblem(problem, "vcmi.battle.problem.destinationUnreachable")
		return false
	end
	return true
end

function Script:apply(env, battle, action)
	local unit = action.actor
	env:moveUnit(unit, battle:toWhichHexMove(unit, action.target[1].hex))
end

return Script
