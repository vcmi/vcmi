-- Patch over `timed`: stores the caster's unit ID in BIND_EFFECT.addInfo when bind is cast
-- by a unit (not a hero), so the engine can later locate the binding unit.
-- Repeated bind by the same unit adds no second bonus.
local Script = setmetatable({}, {__index = Base})
Script.__index = Script

function Script:convertBonuses(mechanics)
	local converted = Base.convertBonuses(self, mechanics)
	if mechanics:getSpell():getJsonKey() == "core:bind" and not mechanics:getHeroCaster() then
		for _, nb in pairs(converted) do
			if nb.type == "BIND_EFFECT" then
				nb.addInfo = mechanics:getUnitCaster():unitID()
			end
		end
	end
	return converted
end

--- One BIND_EFFECT per binding unit, since each of them is checked separately on unbind
function Script:apply(mechanics, server, target)
	if mechanics:getSpell():getJsonKey() ~= "core:bind" or mechanics:getHeroCaster() then
		return Base.apply(self, mechanics, server, target)
	end

	local binderID = mechanics:getUnitCaster():unitID()
	local unbound = {}
	for _, dest in ipairs(target) do
		if dest.unit and not self:isBoundBy(dest.unit, binderID) then
			table.insert(unbound, dest)
		end
	end
	return Base.apply(self, mechanics, server, unbound)
end

function Script:isBoundBy(unit, binderID)
	local bonds = unit:getBonuses({type = "BIND_EFFECT"})
	for i = 1, bonds:size() do
		if bonds:getBonus(i):getParametersAsNumber() == binderID then
			return true
		end
	end
	return false
end

return Script
