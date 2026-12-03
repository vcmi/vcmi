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
	std::vector<AiRouter::DecisionOption> options; ///< the flat menu, end_turn last; value = the option's id
	std::map<std::string, JsonNode> actions; ///< option id -> the action to run, for every option of every group
	/// Kinds of action for a two-step pick, end_turn last: one hero's moves, or one town's building, recruiting,
	/// hiring or garrison actions; value = the group's key, description = what it holds
	std::vector<AiRouter::DecisionOption> groups;
	std::map<std::string, std::vector<AiRouter::DecisionOption>> groupOptions; ///< group key -> its options, at most maxOptions
};

/// Builds the menu from a protocol v2 "state": builds, recruits, hires, transfers and boats, each
/// hero's moves and exploration, at most maxOptions in all with end_turn last. When the options do
/// not fit, economy, moves and exploration take turns filling the flat menu. Also groups the options
/// by hero and by town for a two-step pick. Moves to objects we own other than towns
/// are left out (a second visit does nothing), and so are options in exclude (failed this turn, or
/// moves already made).
DecisionMenu buildAdventureMenu(const JsonNode & state, size_t maxOptions, const std::set<std::string> & exclude);

/// The state a decision model sees on the adventure map, as compact JSON without free text
JsonNode adventureDecisionState(const JsonNode & state);
/// The battle as a decision model sees it, as compact JSON without free text
JsonNode battleDecisionState(const JsonNode & battle);
