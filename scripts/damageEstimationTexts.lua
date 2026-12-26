--- Status bar texts of damage and health estimates in action previews, as MetaString tables.
--- `estimation` is a DamageEstimation, and every range is a DamageRange
local Texts = {}

--- Appends the steps that replace `token` by the plural form of `baseTextID` for the amount, with its "%d" replaced by the amount or range.
--- The text of the token is in place before the next token is replaced, so its "%d" is the first one in the text
local function replacePlural(steps, token, amount, baseTextID)
	table.insert(steps, { token = token, textID = amount.max == 1 and baseTextID .. ".1" or baseTextID })

	if amount.min == amount.max then
		table.insert(steps, { token = "%d", number = amount.max })
	else
		table.insert(steps, { token = "%d", raw = amount.min .. " - " .. amount.max })
	end
end

local function attack(estimation, baseTextID, targetNameTextID, shotsLeft)
	local steps = { { textID = baseTextID }, { token = "%CREATURE", textID = targetNameTextID } }
	replacePlural(steps, "%DAMAGE", estimation.damage, "vcmi.battleWindow.damageEstimation.damage")
	replacePlural(steps, "%SHOTS", { min = shotsLeft, max = shotsLeft }, "vcmi.battleWindow.damageEstimation.shots")
	replacePlural(steps, "%KILLS", estimation.kills, "vcmi.battleWindow.damageEstimation.kills")
	return { steps = steps }
end

local function nameOf(unit)
	return unit:getCreature():getNameTextID(unit:getCount())
end

--- "Attack %CREATURE (%DAMAGE, %KILLS)."
function Texts.meleeAttack(estimation, target)
	local baseTextID = estimation.kills.max == 0 and "vcmi.battleWindow.damageEstimation.melee" or "vcmi.battleWindow.damageEstimation.meleeKills"
	return attack(estimation, baseTextID, nameOf(target), 0)
end

--- "Shoot %CREATURE (%SHOTS, %DAMAGE, %KILLS).", with the target named by a text ID
function Texts.rangedAttack(estimation, targetNameTextID, shotsLeft)
	local baseTextID = estimation.kills.max == 0 and "vcmi.battleWindow.damageEstimation.ranged" or "vcmi.battleWindow.damageEstimation.rangedKills"
	return attack(estimation, baseTextID, targetNameTextID, shotsLeft)
end

--- Ranged attack text of a shot at the unit
function Texts.rangedAttackAt(estimation, target, shotsLeft)
	return Texts.rangedAttack(estimation, nameOf(target), shotsLeft)
end

--- "May retaliate (%DAMAGE, %KILLS)." or "Will not retaliate."
function Texts.retaliation(estimation, mayBeKilled)
	if estimation.damage.max == 0 then
		return { steps = { { textID = "vcmi.battleWindow.damageRetaliation.never" } } }
	end

	local steps = {
		{ textID = mayBeKilled and "vcmi.battleWindow.damageRetaliation.may" or "vcmi.battleWindow.damageRetaliation.will" },
		{ textID = estimation.kills.max == 0 and "vcmi.battleWindow.damageRetaliation.damage" or "vcmi.battleWindow.damageRetaliation.damageKills" }
	}
	replacePlural(steps, "%DAMAGE", estimation.damage, "vcmi.battleWindow.damageEstimation.damage")
	replacePlural(steps, "%KILLS", estimation.kills, "vcmi.battleWindow.damageEstimation.kills")
	return { steps = steps }
end

--- Text of the "<baseTextID>.<index>" form for the amount of health, with "%d" replaced by the amount
function Texts.healthGain(amount, baseTextID)
	local pluralIndex = amount > 3 and 0 or math.max(1, math.min(amount, 2))
	return { steps = { { textID = baseTextID .. "." .. pluralIndex }, { token = "%d", number = amount } } }
end

--- Text with the steps of the texts one after another, each on its own line
function Texts.lines(...)
	local steps = {}
	for index, text in ipairs({ ... }) do
		if index > 1 then
			table.insert(steps, { lineBreak = true })
		end
		for _, step in ipairs(text.steps) do
			table.insert(steps, step)
		end
	end
	return { steps = steps }
end

return Texts
