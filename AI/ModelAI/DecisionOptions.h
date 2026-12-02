/*
 * DecisionOptions.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../../lib/ai/AiTypes.h"

/// What a decision model chooses from on the adventure map: the state's options with
/// descriptions made only of ids, game keys and numbers. Decision models don't treat their input
/// as hostile, so no free text goes in: no hero, town or player names, no map texts, no chat.
struct DecisionMenu
{
	std::vector<AiRouter::DecisionOption> options; ///< value = the option's id
	std::map<std::string, JsonNode> actions; ///< option id -> the action to run
};

/// Builds the menu from a protocol v2 "state": builds, recruits, hires, transfers and boats first,
/// then each hero's moves (cheapest first) and exploration, then end_turn, at most maxOptions in
/// all. Moves onto an army stronger than engageRatio times the hero's are left out (decision
/// models can't weigh a fight they can't win; the strategy rule decides for them), and so are moves
/// to objects we already own other than towns. Options in exclude (failed this turn, or moves
/// already made) are left out too.
DecisionMenu buildAdventureMenu(const JsonNode & state, size_t maxOptions, double engageRatio, const std::set<std::string> & exclude);

/// The state a decision model sees on the adventure map, as compact JSON without free text
JsonNode adventureDecisionState(const JsonNode & state);
/// The battle as a decision model sees it, as compact JSON without free text
JsonNode battleDecisionState(const JsonNode & battle);
