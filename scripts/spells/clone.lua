local Base = require("spells/unitEffect")
local Script = setmetatable({}, {__index = Base})
Script.__index = Script

-- H3 order: hexes in front of the unit first
local ATTACKER_DIRECTIONS = { "copyToNorthEast", "copyToEast", "copyToSouthEast", "copyToSouthWest", "copyToWest", "copyToNorthWest" }
local DEFENDER_DIRECTIONS = { "copyToNorthWest", "copyToWest", "copyToSouthWest", "copyToSouthEast", "copyToEast", "copyToNorthEast" }
local MAX_DISTANCE = 10

function Script:isReceptive(mechanics, unit)
	if unit:getCreature():getLevel() > self.maxTier then return false end
	return Base.isReceptive(self, mechanics, unit)
end

function Script:isValidTarget(mechanics, unit)
	if unit:isClone()  then return false end
	if unit:hasClone() then return false end
	if not unit:isValidTarget(false) then return false end
	return self:findCloneHex(mechanics:getBattle(), unit) ~= nil
end

function Script:applicableGeneral(mechanics, problem)
	if not mechanics:getBattle():canAddUnit(mechanics:getCasterSide()) then
		problem:addCustom({ append = { "vcmi.battleWindow.unitLimitReached" } })
		return false
	end
	return Base.applicableGeneral(self, mechanics, problem)
end

--- First position for a clone with its back hex on a straight line from `source`, between `first` and `last` steps away, or nil
function Script:findHexOnLine(battle, original, source, direction, first, last)
	local creature = original:getCreature()
	local side = original:getSide()
	local forward = side == ENUM.BattleSide.attacker and "copyToEast" or "copyToWest"

	local backHex = source
	for step = 1, last do
		backHex = backHex[direction](backHex)
		if not backHex:isAvailable() then return nil end -- also stops at row ends, past which hexes continue on the next row

		if step >= first then
			local position = creature:isDoubleWide() and backHex[forward](backHex) or backHex
			if battle:isAccessibleForNewUnit(position, creature, side) then return position end
		end
	end
	return nil
end

--- Position for a clone of the unit according to H3 rules, or nil if there is no room near it
function Script:findCloneHex(battle, original)
	local directions = original:getSide() == ENUM.BattleSide.attacker and ATTACKER_DIRECTIONS or DEFENDER_DIRECTIONS

	-- H3 order: hexes around the back hex of a two-hex unit, then around its front hex
	local sources = { original:getPosition() }
	if original:getCreature():isDoubleWide() then table.insert(sources, 1, original:getBackHex()) end

	for distance = 1, MAX_DISTANCE do
		for sourceIndex, source in ipairs(sources) do
			for _, direction in ipairs(directions) do
				-- H3 quirk: horizontal neighbours of the first source are only checked together with the second ring
				local isDelayed = sourceIndex == 1 and (direction == "copyToEast" or direction == "copyToWest")
				if distance > 1 or not isDelayed then
					local first = (isDelayed and distance == 2) and 1 or distance
					local position = self:findHexOnLine(battle, original, source, direction, first, distance)
					if position then return position end
				end
			end
		end
	end
	return nil
end

function Script:apply(mechanics, server, target)
	local battle = mechanics:getBattle()
	for _, dest in ipairs(target) do
		if not battle:canAddUnit(mechanics:getCasterSide()) then break end
		local unit = dest.unit
		if unit == nil then goto continue end
		if unit:getCount() < 1 then goto continue end

		local creature = unit:getCreature()
		local hex = self:findCloneHex(battle, unit)
		if hex == nil then goto continue end -- room can be taken by clones of previous targets

		local cloneUnit = server:addUnit(battle, {
			count    = unit:getCount(),
			type     = creature,
			side     = mechanics:getCasterSide(),
			position = hex,
			summoned = true
		})
		if cloneUnit == nil then break end

		local cloneState = cloneUnit:copy()
		cloneState:setCloned(true)
		server:changeUnit(battle, cloneState)

		local originalState = unit:copy()
		originalState:setClone(cloneUnit)
		server:changeUnit(battle, originalState)

		server:addUnitBonus(battle, cloneUnit, {
			duration          = ENUM.BonusDuration.nTurns,
			type              = "NONE",
			sourceType        = ENUM.BonusSource.spellEffect,
			val               = 0,
			sourceID          = mechanics:getSpell():getJsonKey(),
			sourceSecondaryID = mechanics:getEffectLevel(),
			turns             = mechanics:getEffectDuration()
		}, true)

		::continue::
	end
end

return Script
