/*
 * ChatObservation.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../../lib/json/JsonNode.h"

class PromptLibrary;

namespace AiRouter
{
struct ToolCall;
}

/// A tile a chat model may send a hero to: a listed place, an exploration tile or one of our towns
struct ChatDestination
{
	std::string tile; ///< "x,y,z"
	int64_t object = -1; ///< map object id, -1 for exploration tiles
	std::string type; ///< VCMI object type name, or "explore"
	std::string owner; ///< "neutral", "ours" or a player colour
	int64_t strength = 0; ///< army strength of what defends it, 0 if nothing
};

/// What a chat model sees of one protocol v2 "state": the sections of the turn prompt (compact
/// text, not object dumps) and the values its tools may use. Built from the state only, so it can
/// be computed with the game-state lock released, and tested without a game.
struct ChatObservation
{
	/// Template values: day, week, day_of_week, days_left, player, resources, income, mines, heroes, towns,
	/// known_towns, threats, objects, frontier
	std::map<std::string, std::string> values;
	std::map<std::string, ChatDestination> destinations; ///< by tile
	std::map<int64_t, int64_t> heroStrength;
	std::map<int64_t, std::string> heroNames;
	std::set<int64_t> visibleEnemyHeroes;

	static ChatObservation build(const JsonNode & state, const PromptLibrary & prompts);
};

/// One step of a plan, converted from a tool call
struct PlanStep
{
	std::string tool; ///< tool name, e.g. "move", "note", "lookup", "end_turn"
	std::string callId; ///< id of the tool call, to send its result back
	JsonNode action; ///< ActionExecutor action; null for "note" and "lookup"
	bool acceptBattle = false;
	std::string intent; ///< "note" only
	std::string notes; ///< "note" only
	JsonNode query; ///< "lookup" only: kind, name, and town for a building
	std::string error; ///< not empty if the call could not be converted
	std::string label; ///< one line for transcripts and prompts
};

/// The tools of a planning call, generated from AICore::ActionExecutor::definitions(): one per
/// action type, with the values the state allows as enums (heroes, towns, affordable buildings and
/// recruits from the state's options, the destinations above), plus "note". Action types the state
/// offers nothing for are left out. With offerLookup, also "lookup" (game data; answered without an action).
JsonNode buildPlanTools(const JsonNode & state, const ChatObservation & observation, const PromptLibrary & prompts, bool offerLookup);

/// Converts a tool call of a planning reply into a plan step (never throws; errors in .error)
PlanStep toPlanStep(const AiRouter::ToolCall & call, const ChatObservation & observation);

/// The messages to send for a day's next call: every user message but the last is replaced by a
/// short line, so only the newest summary is sent in full (replies and tool results are kept)
JsonNode compactConversation(const JsonNode & conversation);
