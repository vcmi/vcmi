/*
 * PromptLibrary.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../../lib/json/JsonNode.h"

/// Prompts, observation line formats, limits and tool descriptions of model opponents, loaded from
/// config/ai/chat.json and the prompt files it names (D10: data, not code). Templates use
/// {{name}} for whole sections and {field} inside one-line formats; unknown names become empty.
class PromptLibrary
{
	JsonNode settings;
	std::map<std::string, std::string> prompts;

public:
	/// Loads config/ai/chat.json and its prompts from the game's file system. Missing files are
	/// reported in `problems` and leave empty prompts (the game still runs, on the fallback).
	static PromptLibrary load(std::vector<std::string> & problems);
	/// For tests: settings as in chat.json, prompts by name
	static PromptLibrary fromData(const JsonNode & settings, const std::map<std::string, std::string> & prompts);

	/// "version" from chat.json, written into every transcript line
	std::string version() const;
	const std::string & prompt(const std::string & name) const;
	/// A number from "limits", or fallback when unset
	double limit(const std::string & name, double fallback) const;
	/// A one-line format from "lines"
	std::string line(const std::string & name) const;
	/// A description from "tools"
	std::string toolDescription(const std::string & name) const;
	bool chatMessages() const;

	/// Replaces {{name}} with values[name]
	static std::string render(const std::string & text, const std::map<std::string, std::string> & values);
	/// Replaces {name} with values[name]
	static std::string fill(const std::string & format, const std::map<std::string, std::string> & values);

	/// Values of the rules prompt from a protocol v2 "game" object (PlayerView::describeGame): player,
	/// opponents, map_size, victory, defeat, days_without_town_rule, day_limit, hero_cap, hero_cost, buildings_per_day
	static std::map<std::string, std::string> gameValues(const JsonNode & game, const std::string & player);
};
