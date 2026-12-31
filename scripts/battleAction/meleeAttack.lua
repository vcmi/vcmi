--- Melee attack: the unit moves next to the unit on the hovered hex and strikes it
local Base = require("battleAction/unitAction")
local Texts = require("damageEstimationTexts")
local Script = setmetatable({}, {__index = Base})
Script.__index = Script

local DIRECTION = ENUM.HexDirection

--- Cursor for each side of the target the attacker comes from, pointing at the target
local directionCursors = {
	[DIRECTION.topLeft]     = "combatHitSouthEast",
	[DIRECTION.topRight]    = "combatHitSouthWest",
	[DIRECTION.right]       = "combatHitWest",
	[DIRECTION.bottomRight] = "combatHitNorthWest",
	[DIRECTION.bottomLeft]  = "combatHitNorthEast",
	[DIRECTION.left]        = "combatHitEast",
	[DIRECTION.top]         = "combatHitSouth",
	[DIRECTION.bottom]      = "combatHitNorth",
}

function Script:isAvailable(battle, unit, option)
	return battle:getTacticDistance() == 0 and unit:isMeleeAttacker()
end

--- Approaches to the hex that the unit can reach, before canStrikeFrom checks them
function Script:findApproaches(battle, unit, hex)
	return battle:getMeleeApproaches(unit, hex)
end

--- True if the attacker can strike the defender from the position
function Script:canStrikeFrom(battle, attacker, defender, from)
	return battle:isMeleeAttackPossible(attacker, defender, from)
end

--- True if the defender may retaliate
function Script:allowsRetaliation(battle, attacker, defender)
	return true
end

--- Units that the preview counts as struck, such as by breath or ATTACKS_ALL_ADJACENT. May include the unit on the target hex.
--- Overriding it changes only the preview: the server picks the struck units with the same rules as `getAttackedUnits`
function Script:getSplashUnits(battle, attacker, targetHex, from)
	return battle:getAttackedUnits(attacker, targetHex, from)
end

--- Estimated outcome of the strike at the defender from the position, with at most every creature of the defender killed
function Script:estimate(battle, attacker, defender, from, withRetaliation)
	return battle:estimateAttack(attacker, defender, from, false, withRetaliation)
end

--- Called after the strikes of the attack, before obstacles under an attacker that did not move are triggered.
--- `strike` holds `startPosition` and `startMovementRange` of the attacker before it moved. Does nothing by default
function Script:afterStrike(env, battle, action, strike)
end

function Script:getApproaches(battle, option, unit, hex)
	local defender = battle:getUnitByPos(hex, true)
	if not defender then
		return {}
	end

	local result = {}
	for _, approach in ipairs(self:findApproaches(battle, unit, hex)) do
		if self:canStrikeFrom(battle, unit, defender, approach.from) then
			table.insert(result, approach)
		end
	end
	return result
end

function Script:isMeleeAttackFrom(battle, option, unit, targetHex, attackFrom)
	local defender = battle:getUnitByPos(targetHex, true)
	return defender ~= nil and self:canStrikeFrom(battle, unit, defender, attackFrom)
end

function Script:preview(battle, option, context)
	if not context.legal then
		return { cursor = "combatBlocked" }
	end

	local attacker = context.actor
	local target = battle:getUnitByPos(context.hoveredHex, true)
	local from = context.approach.from

	local retaliated = self:allowsRetaliation(battle, attacker, target)
	local estimate = self:estimate(battle, attacker, target, from, retaliated)
	local estimation = estimate.attack
	local targetMayBeKilled = estimation.kills.max == target:getCount()

	-- breath and other multi-hex attacks also strike other units: their damage and kills are added to the estimate
	local affectedUnits = {}
	for _, unit in ipairs(self:getSplashUnits(battle, attacker, context.hoveredHex, from)) do
		if unit ~= target then
			table.insert(affectedUnits, unit)
			local splash = self:estimate(battle, attacker, unit, from, false).attack
			estimation.damage.min = estimation.damage.min + splash.damage.min
			estimation.damage.max = estimation.damage.max + splash.damage.max
			estimation.kills.min = estimation.kills.min + splash.kills.min
			estimation.kills.max = estimation.kills.max + splash.kills.max
		end
	end

	return {
		cursor = directionCursors[context.approach.direction],
		text = Texts.lines(Texts.meleeAttack(estimation, target), Texts.retaliation(estimate.retaliation, targetMayBeKilled)),
		shadedHexes = attacker:getHexes(from),
		affectedUnits = affectedUnits
	}
end

function Script:buildTarget(battle, option, context)
	if not context.approach then
		return nil
	end
	return { { hex = context.approach.from }, { hex = context.hoveredHex } }
end

function Script:validate(battle, action, problem)
	local attacker = action.actor
	if #action.target < 2 then
		self:addProblem(problem, "vcmi.battle.problem.attackNeedsTarget")
		return false
	end

	local attackFrom = action.target[1].hex
	local defender = self:getDestinationUnit(battle, action.target[2])
	if not defender then
		self:addProblem(problem, "vcmi.battle.problem.attackNeedsTarget")
		return false
	end

	-- a berserk unit attacks the nearest unit of either side
	local canAttackDefender
	if attacker:hasBonuses({ type = "ATTACKS_NEAREST_CREATURE" }) then
		canAttackDefender = defender ~= attacker and defender:isAlive() and not defender:isInvincible()
	else
		canAttackDefender = battle:canAttackUnit(attacker, defender)
	end

	if not canAttackDefender then
		self:addProblem(problem, "vcmi.battle.problem.cannotAttackTarget")
		return false
	end

	-- obstacles on the way are not checked: a unit stopped by one, such as a hidden mine, has still made its action
	if not battle:isReachable(attacker, attackFrom) then
		self:addProblem(problem, "vcmi.battle.problem.attackPositionUnreachable")
		return false
	end

	if not self:canStrikeFrom(battle, attacker, defender, attackFrom) then
		self:addProblem(problem, "vcmi.battle.problem.cannotStrikeFromPosition")
		return false
	end
	return true
end

function Script:apply(env, battle, action)
	local attacker = action.actor
	local targetHex = action.target[2].hex
	local defenderID = self:getDestinationUnit(battle, action.target[2]):unitID()
	local strike = { startPosition = attacker:getPosition(), startMovementRange = attacker:getMovementRange() }

	local movement = env:moveUnit(attacker, action.target[1].hex)

	-- the unit stepped on quicksand or a mine: the attack is cancelled, and the action counts as made
	if not movement.completed then
		return
	end

	-- handlers of the movement events may have killed, removed or displaced either unit
	local defender = battle:getUnitByID(defenderID)
	if not attacker:isAlive() or not defender or not defender:isAlive() or not self:canStrikeFrom(battle, attacker, defender, attacker:getPosition()) then
		return
	end

	env:meleeAttack(attacker, defender, targetHex, movement.distance, self:allowsRetaliation(battle, attacker, defender))
	self:afterStrike(env, battle, action, strike)

	-- attacking without moving still triggers the obstacle the unit stands on (e.g. moat damage);
	-- units that moved into the obstacle were already charged during the movement above
	if movement.distance == 0 then
		env:triggerObstaclesUnder(attacker)
	end
end

return Script
