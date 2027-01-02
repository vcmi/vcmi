/*
 * BonusMigration.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "BonusMigration.h"

#include "Bonus.h"
#include "BonusParameters.h"
#include "Limiters.h"
#include "../GameLibrary.h"
#include "../constants/NumericConstants.h"
#include "../json/JsonNode.h"
#include <vcmi/Creature.h>
#include <vcmi/spells/Spell.h>
#include "../modding/IdentifierStorage.h"
#include "../modding/ModScope.h"

#include <span>

namespace
{

/// Identifiers may carry the scope of the mod that defined them, which says nothing about which
/// ability this is.
std::string withoutScope(const std::string & identifier)
{
	auto separator = identifier.find(':');
	return separator == std::string::npos ? identifier : identifier.substr(separator + 1);
}

ScriptID resolveScript(const std::string & name)
{
	auto index = LIBRARY->identifiers()->getIdentifier(ModScope::scopeGame(), "script", name, false);
	return index.has_value() ? ScriptID(*index) : ScriptID::NONE;
}

using NameMapping = std::pair<std::string_view, std::string_view>;

/// What `name` maps to, or an empty view when the table does not mention it. These tables are a
/// handful of entries each, read once per bonus at load, so a linear scan is what they are worth.
std::string_view lookup(std::span<const NameMapping> table, std::string_view name)
{
	auto entry = std::ranges::find(table, name, &NameMapping::first);

	return entry == table.end() ? std::string_view() : entry->second;
}

/// Name of the script each retired bonus type is now implemented by.
constexpr std::array<NameMapping, 9> retiredAbilities = {{
	{ "LIFE_DRAIN",       "lifeDrain" },
	{ "REBIRTH",          "rebirth" },
	{ "SOUL_STEAL",       "soulSteal" },
	{ "TRANSMUTATION",    "transmutation" },
	{ "SUMMON_GUARDIANS", "summonGuardians" },
	{ "ENCHANTED",        "enchanted" },
	{ "FIRE_SHIELD",      "fireShield" },
	{ "DESTRUCTION",      "destruction" },
	{ "DEATH_STARE",      "deathStare" },
}};

/// Situation each of the old death stare subtypes stood for.
constexpr std::array<NameMapping, 6> deathStareSituations = {{
	{ "deathStareGorgon",              "melee" },
	{ "deathStareCommander",           "commander" },
	{ "deathStareNoRangePenalty",      "ranged" },
	{ "deathStareRangePenalty",        "rangedDistancePenalty" },
	{ "deathStareObstaclePenalty",     "rangedWallPenalty" },
	{ "deathStareRangeObstaclePenalty","rangedDistanceAndWallPenalty" },
}};

std::string deathStareSituation(const std::string & subtype)
{
	std::string_view situation = lookup(deathStareSituations, subtype);

	return situation.empty() ? "melee" : std::string(situation);
}

/// Numeric subtype the retired ability used, as found in saves and configs from 1.3 or older.
std::string deathStareSituation(int32_t subtype)
{
	switch(subtype)
	{
		case 1:  return "commander";
		case 2:  return "ranged";
		case 3:  return "rangedDistancePenalty";
		case 4:  return "rangedWallPenalty";
		case 5:  return "rangedDistanceAndWallPenalty";
		default: return "melee";
	}
}

/// Retired abilities that have no conversion, and what to declare instead.
constexpr std::array<NameMapping, 1> retiredWithoutMigration = {{
	{ "ACID_BREATH", "a SPELL_AFTER_ATTACK bonus for the damage spell, plus SPECIFIC_SPELL_POWER for its damage" },
}};

/// ENCHANTED packed the mastery level and whether the whole side is affected into a single value.
int enchantedLevel(int value)
{
	return value > 3 ? value - 3 : value;
}

bool enchantedIsMassive(int value)
{
	return value > 3;
}

template<typename Entity>
std::string jsonKeyOf(const Entity * entity)
{
	return entity ? entity->getJsonKey() : std::string();
}

/// Bonus types that still work, but have a replacement new content should use instead.
constexpr std::array<NameMapping, 5> softDeprecated = {{
	{ "ON_COMBAT_EVENT",           "BATTLE_EVENT_TRIGGER with a battle event script" },
	{ "COMBAT_EVENT_TRIGGER",      "BATTLE_EVENT_TRIGGER" }, // MOD COMPATIBILITY: remove after 1.8 release
	{ "SPECIAL_SPELL_LEV",         "SPECIAL_SPELL_SCALING, or the spellScalingPercentage hero specialty" },
	{ "SPECIAL_ADD_VALUE_ENCHANT", "SPECIAL_PECULIAR_ENCHANT with per-tier values, or the spellFixedAdditive hero specialty" }
}};

/// Reports once per mod and bonus type - bonuses built by scripts are parsed on every cast,
/// including the many casts battle AI simulates
void warnOnce(const JsonNode & ability, const std::string & message)
{
	static std::mutex mutex;
	static std::set<std::pair<std::string, std::string>> reported;

	std::lock_guard lock(mutex);
	if(reported.emplace(ability.getModScope(), ability["type"].String()).second)
		logMod->warn("Mod '%s': %s", ability.getModScope(), message);
}

}

bool BonusMigration::migrateBonus(const JsonNode & ability, JsonNode & migrated)
{
	// BATTLE_NO_FLEEING is deprecated in 1.8 - it blocked retreating unconditionally, so its value is ignored
	if(withoutScope(ability["type"].String()) == "BATTLE_NO_FLEEING")
	{
		warnOnce(ability, "Bonus BATTLE_NO_FLEEING is deprecated. Use BATTLE_CAN_FLEE with negative value instead");

		migrated = ability;
		migrated["type"].String() = "BATTLE_CAN_FLEE";
		migrated["val"].Float() = -GameConstants::BATTLE_RETREAT_BLOCK;
		return true;
	}

	// HERO_GRANTS_ATTACKS is deprecated in 1.8 - it was ADDITIONAL_ATTACK applied only to the creature in its subtype
	if(withoutScope(ability["type"].String()) == "HERO_GRANTS_ATTACKS")
	{
		logMod->warn("Bonus HERO_GRANTS_ATTACKS is deprecated. Use ADDITIONAL_ATTACK with CREATURE_TYPE_LIMITER instead");

		JsonNode creatureLimiter;
		creatureLimiter["type"].String() = "CREATURE_TYPE_LIMITER";
		creatureLimiter["creature"] = ability["subtype"];

		migrated = ability;
		migrated["type"].String() = "ADDITIONAL_ATTACK";
		migrated.Struct().erase("subtype");

		JsonNode limiters;
		if(!ability["limiters"].isNull())
			limiters.Vector().push_back(ability["limiters"]);
		limiters.Vector().push_back(creatureLimiter);
		migrated["limiters"] = limiters;
		return true;
	}

	// NONEVIL_ALIGNMENT_MIX can not be converted here - it maps to two ALIGNMENT_MIX bonuses. It is handled by CArmedInstance instead
	if(withoutScope(ability["type"].String()) == "NONEVIL_ALIGNMENT_MIX")
	{
		warnOnce(ability, "Bonus NONEVIL_ALIGNMENT_MIX is deprecated. Use two ALIGNMENT_MIX bonuses with subtypes alignmentGood and alignmentNeutral instead");
		return false;
	}

	std::string_view script = lookup(retiredAbilities, withoutScope(ability["type"].String()));

	if(script.empty())
		return false;

	warnOnce(ability, "Bonus " + ability["type"].String() + " is deprecated and was converted to BATTLE_EVENT_TRIGGER with battle event script '" + std::string(script) + "'. See Bonus_Types.md for the new form");

	int value = ability["val"].Integer();

	// configs from 1.3 or older may give subtype as a number
	const JsonNode & subtype = ability["subtype"];
	if(subtype.isNumber())
		logMod->warn("Mod '%s': bonus %s has numeric subtype. Use subtype name instead", ability.getModScope(), ability["type"].String());
	const auto isSubtype = [&subtype](int number, std::string_view name)
	{
		return subtype.isNumber() ? subtype.Integer() == number : withoutScope(subtype.String()) == name;
	};

	// the old addInfo accepted both a bare value and a single-element array
	const JsonNode & addInfo = ability["addInfo"].isVector() ? ability["addInfo"][0] : ability["addInfo"];

	// the magnitude keeps living in val and only the rest of the ability becomes parameters, so that
	// limiters, updaters and the description still see it as an ordinary bonus value
	JsonNode parameters;
	if(script == "soulSteal")
	{
		parameters["permanent"].Bool() = !isSubtype(1, "soulStealBattle");
	}
	else if(script == "transmutation")
	{
		parameters["transmuteBy"].String() = isSubtype(0, "transmutationPerHealth") ? "health" : "count";
		// without a creature the script keeps the default of transmuting into the attacker's own
		if(!addInfo.isNull())
			parameters["creature"] = addInfo;
	}
	else if(script == "summonGuardians")
	{
		parameters["creature"] = ability["subtype"];
	}
	else if(script == "destruction")
	{
		parameters["killBy"].String() = isSubtype(0, "destructionKillPercentage") ? "percentage" : "count";
		parameters["amount"].Integer() = addInfo.Integer();
	}
	else if(script == "rebirth")
	{
		// rebirthSpecial guarantees resurrection of at least one creature.
		parameters["guaranteed"].Bool() = isSubtype(1, "rebirthSpecial");
	}
	else if(script == "deathStare")
	{
		parameters["situation"].String() = subtype.isNumber()
			? deathStareSituation(static_cast<int32_t>(subtype.Integer()))
			: deathStareSituation(withoutScope(subtype.String()));
		// without an override the script casts death stare itself
		if(!addInfo.isNull())
			parameters["spell"] = addInfo;
	}
	else if(script == "enchanted")
	{
		parameters["spell"] = ability["subtype"];
		parameters["massive"].Bool() = enchantedIsMassive(value);
	}

	// everything else the config says - duration, limiters, icon, description - still applies
	migrated = ability;
	migrated["type"].String() = "BATTLE_EVENT_TRIGGER";
	migrated["subtype"].String() = std::string(script);

	// mastery level stays in val, so stack experience can still raise it rank by rank
	if(script == "enchanted")
		migrated["val"].Integer() = enchantedLevel(value);

	// the script lives in whichever mod provides it, not in the mod being migrated
	migrated["subtype"].setModScope(ModScope::scopeGame());
	migrated["addInfo"] = parameters;

	return true;
}

void BonusMigration::warnIfRetired(const JsonNode & ability, const TextIdentifier & descriptionID)
{
	std::string_view replacement = lookup(retiredWithoutMigration, withoutScope(ability["type"].String()));

	if(!replacement.empty())
		logMod->warn("Bonus %s no longer does anything and was not converted - declare %s instead. Description: '%s'", ability["type"].String(), replacement, descriptionID.get());
}

void BonusMigration::warnIfDeprecated(const JsonNode & ability)
{
	std::string_view replacement = lookup(softDeprecated, withoutScope(ability["type"].String()));

	if(!replacement.empty())
		warnOnce(ability, "Bonus " + ability["type"].String() + " still works, but is deprecated. New content should use " + std::string(replacement) + " instead");
}

std::string_view BonusMigration::retiredAbilityScript(const std::string & bonusType)
{
	return lookup(retiredAbilities, withoutScope(bonusType));
}

void BonusMigration::migrateHeroGrantedAttacks(Bonus & bonus)
{
	auto creatureLimiter = std::make_shared<CCreatureTypeLimiter>();
	creatureLimiter->setCreature(bonus.subtype.as<CreatureID>());

	bonus.type = BonusType::ADDITIONAL_ATTACK;
	bonus.subtype = BonusSubtypeID();

	if(bonus.limiter)
		bonus.limiter = std::make_shared<AllOfLimiter>(std::vector<TLimiterPtr>{bonus.limiter, creatureLimiter});
	else
		bonus.limiter = creatureLimiter;
}

bool BonusMigration::migrateCombatAbility(Bonus & bonus)
{
	std::string scriptName;
	JsonNode parameters;

	switch(bonus.type)
	{
		case BonusType::UNUSED_LIFE_DRAIN:
			scriptName = "lifeDrain";
			break;

		case BonusType::UNUSED_SOUL_STEAL:
			scriptName = "soulSteal";
			parameters["permanent"].Bool() = bonus.subtype.getNum() != 1; // 1 was soulStealBattle
			break;

		case BonusType::UNUSED_TRANSMUTATION:
			scriptName = "transmutation";
			parameters["transmuteBy"].String() = bonus.subtype.getNum() == 0 ? "health" : "count"; // 0 was transmutationPerHealth
			if(bonus.parameters)
				parameters["creature"].String() = jsonKeyOf(bonus.parameters->toCreature().toEntity(LIBRARY));
			break;

		case BonusType::UNUSED_SUMMON_GUARDIANS:
			scriptName = "summonGuardians";
			parameters["creature"].String() = jsonKeyOf(bonus.subtype.as<CreatureID>().toEntity(LIBRARY));
			break;

		case BonusType::UNUSED_FIRE_SHIELD:
			scriptName = "fireShield";
			break;

		case BonusType::UNUSED_REBIRTH:
			scriptName = "rebirth";
			parameters["guaranteed"].Bool() = bonus.subtype.getNum() == 1; // 1 was rebirthSpecial
			break;

		case BonusType::UNUSED_DESTRUCTION:
			scriptName = "destruction";
			parameters["killBy"].String() = bonus.subtype.getNum() == 0 ? "percentage" : "count"; // 0 was destructionKillPercentage
			if(bonus.parameters)
				parameters["amount"].Integer() = bonus.parameters->toNumber();
			break;

		case BonusType::UNUSED_DEATH_STARE:
			scriptName = "deathStare";
			parameters["situation"].String() = deathStareSituation(bonus.subtype.getNum());
			if(bonus.parameters && bonus.parameters->toSpell() != SpellID::NONE)
				parameters["spell"].String() = jsonKeyOf(bonus.parameters->toSpell().toEntity(LIBRARY));
			break;

		case BonusType::UNUSED_ENCHANTED:
			scriptName = "enchanted";
			parameters["spell"].String() = jsonKeyOf(bonus.subtype.as<SpellID>().toEntity(LIBRARY));
			parameters["massive"].Bool() = enchantedIsMassive(bonus.val);
			bonus.val = enchantedLevel(bonus.val);
			break;

		default:
			return false;
	}

	ScriptID script = resolveScript(scriptName);

	// nothing provides the script this ability became, so leaving the bonus as the retired type it
	// already is - which the engine ignores - beats pointing it at no script at all
	if(!script.hasValue())
	{
		logMod->warn("Combat ability '%s' can not be converted - no such script is available!", scriptName);
		return false;
	}

	bonus.type = BonusType::BATTLE_EVENT_TRIGGER;
	bonus.subtype = BonusSubtypeID(script);
	bonus.parameters = std::make_shared<BonusParameters>(parameters);

	return true;
}
