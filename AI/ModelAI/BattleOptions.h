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

/// Turns a protocol v2 "battle" message (AICore::enumerateBattleTurn) into the few choices worth
/// showing a model: every shot; each melee target from the unit's own hex or its best one or two
/// other hexes; moves towards the nearest enemies; up to three targets per spell; wait and defend;
/// retreat only when the fight is clearly lost. Every choice is one of the message's options, so the
/// server accepts it. Pure function of the message, so it is easy to test.
std::vector<BattleChoice> pruneBattleOptions(const JsonNode & battle, size_t maxChoices);

/// One line per unit, for prompts
std::string describeBattleUnits(const JsonNode & battle);
/// The active unit, for prompts
std::string describeActiveUnit(const JsonNode & battle);
