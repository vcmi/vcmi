/*
 * BonusMigration.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../texts/TextIdentifier.h"

class JsonNode;
struct Bonus;

/// Conversion of bonus types that no longer exist into whatever replaced them - most of them
/// combat abilities that became the BATTLE_EVENT_TRIGGER bonus running a battle event script. Keeps
/// existing content working without every mod having to be updated.
namespace BonusMigration
{
/// Rewrites a bonus config declaring a retired bonus into its replacement. Returns false and
/// leaves 'migrated' untouched when the config needs no conversion.
bool migrateBonus(const JsonNode & ability, JsonNode & migrated);

/// Same conversion, for a bonus restored from a save predating the ability becoming a script.
bool migrateCombatAbility(Bonus & bonus);

/// Converts a saved HERO_GRANTS_ATTACKS into ADDITIONAL_ATTACK limited to the creature it named.
void migrateHeroGrantedAttacks(Bonus & bonus);

/// Logs a warning for abilities that were retired without a conversion, so that content still
/// declaring them fails loudly rather than by quietly doing nothing.
void warnIfRetired(const JsonNode & ability, const TextIdentifier & descriptionID);

/// Logs a warning, once per mod, for bonus types that still work but have a better replacement.
void warnIfDeprecated(const JsonNode & ability);

/// Name of the battle event script that replaced this retired bonus type, or empty view if there is none
std::string_view retiredAbilityScript(const std::string & bonusType);
}
