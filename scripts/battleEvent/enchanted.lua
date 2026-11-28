local Base = require("battleEvent/battleEvent")
local Script = setmetatable({}, {__index = Base})
Script.__index = Script

--- Keeps a spell permanently applied to its bearer, or to its whole side, by re-applying it
--- every round. Scripted equivalent of the ENCHANTED bonus.
---
--- Parameters:
---  val      - mastery level the effects are applied at
---  level    - mastery level, takes priority over val
---  spell    - spell whose effects are applied
---  massive  - true to affect every allied unit instead of only the bearer
---  duration - how many turns the effects last

--- Long enough that the effect accumulates rather than expiring between rounds. The effect may
--- still be permanent and last until the end of the battle.
local DEFAULT_DURATION = 50

function Script:targets(battle, unit)
	if not self.massive then
		return { unit }
	end

	-- a hypnotized bearer enchants the units of its current controller
	return battle:getUnitsIf(function(other)
		return not battle:isHostile(unit, other) and other:isValidTarget(false)
	end)
end

function Script:applyEnchantment(server, battle, unit)
	local spell = LIBRARY:getSpellByName(self.spell)

	if spell == nil then
		error("Unable to apply enchantment - unknown spell " .. tostring(self.spell))
	end

	-- the unit is enchanted by its own ability, so immunities are ignored
	local ignoreImmunity = true

	-- TODO - decide on which format to support in long-term: mastery in val (works with stack experience) or in level
	server:applySpellEffects(battle, unit, spell, self:targets(battle, unit),
		self.level or self.val or 0, self.duration or DEFAULT_DURATION, ignoreImmunity)
end

function Script:onBattleStart(server, battle, unit, other)
	self:applyEnchantment(server, battle, unit)
end

function Script:onRoundStart(server, battle, unit, other)
	self:applyEnchantment(server, battle, unit)
end

return Script
