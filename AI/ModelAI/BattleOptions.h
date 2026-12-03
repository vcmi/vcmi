/*
 * BattleOptions.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../../lib/json/JsonNode.h"

/// A battle choice offered to a model: an id, a one-line description and the protocol v2 reply it
/// stands for ({"type": "melee", "target": 5, "from": 40}, ...).
struct BattleChoice
{
	std::string id; ///< e.g. "shoot:12", "melee:12:45", "move:40", "cast:15:40", "wait", "defend", "retreat"
	std::string description;
	JsonNode reply;
};

/// Turns a protocol v2 "battle" message (AICore::enumerateBattleTurn) into at most maxChoices
/// choices, without preferring any kind: every shot; each melee target from the unit's own hex and
/// the two nearest other hexes; up to four targets per spell, alternating enemy and own units; wait,
/// defend and retreat when allowed; six moves spread from the nearest to the furthest from the enemy.
/// When they do not fit, the kinds take turns. Every choice is one of the message's options, so the
/// server accepts it. Pure function of the message, so it is easy to test.
std::vector<BattleChoice> pruneBattleOptions(const JsonNode & battle, size_t maxChoices);

/// One line per unit, for prompts
std::string describeBattleUnits(const JsonNode & battle);
/// The abilities of each creature in the battle, one per line under the creature's name
std::string describeBattleAbilities(const JsonNode & battle);
/// The active unit, for prompts
std::string describeActiveUnit(const JsonNode & battle);
