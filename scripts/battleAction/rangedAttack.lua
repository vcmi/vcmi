--- Ranged attack: the unit shoots at the unit on the hovered hex, or at the hex itself with an area shot
local Base = require("battleAction/unitAction")
local Texts = require("damageEstimationTexts")
local Script = setmetatable({}, {__index = Base})
Script.__index = Script

local SPELL_LIKE_ATTACK = ENUM.SpellMode.spellLikeAttack

--- SPELL_LIKE_ATTACK bonus that makes the shots of the unit area attacks, or nil
function Script:getAreaShotAbility(unit)
	local abilities = unit:getBonuses({ type = "SPELL_LIKE_ATTACK" })
	if abilities:size() == 0 then
		return nil
	end
	return abilities:getBonus(1)
end

--- Spell of the area shots of the unit, or nil
function Script:getAreaShotSpell(unit)
	local ability = self:getAreaShotAbility(unit)
	if not ability or ability:getSubtype() == "" then
		return nil
	end
	return LIBRARY:getSpellByName(ability:getSubtype())
end

function Script:isAvailable(battle, unit, option)
	return battle:canShoot(unit)
end

function Script:getPriority(battle, option, unit, target)
	-- an area shot at an empty hex is only chosen when no other option is legal there,
	-- but before a unit spell, which falls back to 100 on such hexes
	if not target or not battle:isHostile(unit, target) or not target:isAlive() then
		return 99
	end
	return 4
end

function Script:preview(battle, option, context)
	if not context.legal then
		return { cursor = "combatBlocked" }
	end

	local shooter = context.actor
	local hex = context.hoveredHex
	local shotsLeft = shooter:getShotsLeft()
	local target = battle:getUnitByPos(hex, true)
	local result = { cursor = battle:hasShootingPenalty(shooter, hex) and "combatShootPenalty" or "combatShoot" }

	if not target then
		local spell = self:getAreaShotSpell(shooter)
		result.text = Texts.rangedAttack(battle:estimateSpellLikeAttack(shooter, spell, hex), spell:getNameTextID(), shotsLeft)
	else
		local estimation = battle:estimateAttack(shooter, target, nil, true, false).attack
		result.text = Texts.rangedAttackAt(estimation, target, shotsLeft)
	end

	local spell = self:getAreaShotSpell(shooter)
	if spell then
		local area = battle:getSpellArea(shooter, spell, SPELL_LIKE_ATTACK, self:getAreaShotAbility(shooter):getVal(), hex)
		result.shadedHexes = area.hexes
		result.affectedUnits = area.units
	end

	return result
end

function Script:buildTarget(battle, option, context)
	return { { hex = context.hoveredHex } }
end

function Script:validate(battle, action, problem)
	if #action.target == 0 then
		self:addProblem(problem, "vcmi.battle.problem.noDestination")
		return false
	end

	-- refuses a hex without a living, vulnerable enemy unless the shooter can target empty hexes
	local unit = action.actor
	local destination = action.target[1].hex
	if not battle:canShoot(unit, destination) then
		self:addProblem(problem, "vcmi.battle.problem.cannotShoot")
		return false
	end

	local destinationUnit = battle:getUnitByPos(destination, true)
	if battle:canTargetEmptyHex(unit) and (not destinationUnit or destinationUnit:isInvincible()) then
		return battle:canCastAt(unit, self:getAreaShotSpell(unit), SPELL_LIKE_ATTACK, { { hex = destination } }, problem)
	end
	return true
end

function Script:apply(env, battle, action)
	local unit = action.actor
	env:rangedAttack(unit, action.target[1].hex)
	env:triggerObstaclesUnder(unit)
end

return Script
