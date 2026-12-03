/*
 * PromptLibrary.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "PromptLibrary.h"

#include "../../lib/filesystem/Filesystem.h"

namespace
{
std::string replaceMarkers(const std::string & text, const std::string & open, const std::string & close, const std::map<std::string, std::string> & values)
{
	std::string result;
	result.reserve(text.size());
	size_t pos = 0;
	while(pos < text.size())
	{
		size_t start = text.find(open, pos);
		if(start == std::string::npos)
		{
			result.append(text, pos, std::string::npos);
			break;
		}
		size_t end = text.find(close, start + open.size());
		if(end == std::string::npos)
		{
			result.append(text, pos, std::string::npos);
			break;
		}
		const std::string name = text.substr(start + open.size(), end - start - open.size());
		// only plain names are markers; anything else (JSON in a prompt, say) is kept as is
		const bool plain = !name.empty() && std::all_of(name.begin(), name.end(), [](char c){ return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
		result.append(text, pos, start - pos);
		if(plain)
		{
			auto it = values.find(name);
			if(it != values.end())
				result += it->second;
		}
		else
			result.append(text, start, end + close.size() - start);
		pos = end + close.size();
	}
	return result;
}
}

PromptLibrary PromptLibrary::load(std::vector<std::string> & problems)
{
	PromptLibrary result;
	const JsonPath settingsPath = JsonPath::builtin("config/ai/chat");
	if(!CResourceHandler::get()->existsResource(settingsPath))
	{
		problems.push_back("config/ai/chat.json is missing");
		return result;
	}
	result.settings = JsonNode(settingsPath);
	for(const auto & [name, file] : result.settings["prompts"].Struct())
	{
		const TextPath path = TextPath::builtin(file.String());
		if(!CResourceHandler::get()->existsResource(path))
		{
			problems.push_back("prompt file " + file.String() + " is missing");
			continue;
		}
		auto [data, size] = CResourceHandler::get()->load(path)->readAll();
		result.prompts[name] = std::string(reinterpret_cast<const char *>(data.get()), size);
	}
	return result;
}

PromptLibrary PromptLibrary::fromData(const JsonNode & settings, const std::map<std::string, std::string> & prompts)
{
	PromptLibrary result;
	result.settings = settings;
	result.prompts = prompts;
	return result;
}

std::string PromptLibrary::version() const
{
	return settings["version"].String().empty() ? "unversioned" : settings["version"].String();
}

const std::string & PromptLibrary::prompt(const std::string & name) const
{
	static const std::string empty;
	auto it = prompts.find(name);
	return it == prompts.end() ? empty : it->second;
}

double PromptLibrary::limit(const std::string & name, double fallback) const
{
	const JsonNode & value = settings["limits"][name];
	return value.isNumber() ? value.Float() : fallback;
}

std::string PromptLibrary::line(const std::string & name) const
{
	return settings["lines"][name].String();
}

std::string PromptLibrary::toolDescription(const std::string & name) const
{
	return settings["tools"][name].String();
}

bool PromptLibrary::chatMessages() const
{
	const JsonNode & value = settings["chatMessages"];
	return value.isNull() || value.Bool();
}

std::string PromptLibrary::render(const std::string & text, const std::map<std::string, std::string> & values)
{
	return replaceMarkers(text, "{{", "}}", values);
}

std::string PromptLibrary::fill(const std::string & format, const std::map<std::string, std::string> & values)
{
	return replaceMarkers(format, "{", "}", values);
}

std::map<std::string, std::string> PromptLibrary::gameValues(const JsonNode & game, const std::string & player)
{
	auto joined = [](const JsonNode & list)
	{
		std::string text;
		for(const auto & entry : list.Vector())
			text += (text.empty() ? "" : ", ") + entry.String();
		return text;
	};
	auto sentence = [](std::string text)
	{
		while(!text.empty() && (text.back() == '.' || text.back() == ' '))
			text.pop_back();
		return text.empty() ? std::string("not stated") : text;
	};

	std::map<std::string, std::string> values;
	values["player"] = player;
	std::string opponents = "Enemies: " + (game["enemies"].Vector().empty() ? std::string("none") : joined(game["enemies"])) + ".";
	if(!game["allies"].Vector().empty())
		opponents += " Allies: " + joined(game["allies"]) + ".";
	values["opponents"] = opponents;
	values["map_size"] = game["map_size"].String().empty() ? "of unknown size" : game["map_size"].String() + " tiles";
	values["victory"] = sentence(game["victory"].String());
	values["defeat"] = sentence(game["defeat"].String());
	const int64_t daysWithoutTown = game["days_without_town_limit"].Integer();
	values["days_without_town_rule"] = game["days_without_town_limit"].isNull() ? ""
		: " A player who has no town for " + std::to_string(daysWithoutTown) + " days in a row also loses.";
	const int64_t dayLimit = game["day_limit"].Integer();
	values["day_limit"] = dayLimit > 0 ? "If nobody has won by the end of day " + std::to_string(dayLimit) + ", the game ends with no winner."
		: "There is no day limit.";
	values["hero_cap"] = std::to_string(game["hero_cap"].Integer());
	values["hero_cost"] = std::to_string(game["hero_cost"].Integer());
	const int64_t buildings = game["buildings_per_day"].Integer();
	values["buildings_per_day"] = std::to_string(buildings) + (buildings == 1 ? " structure" : " structures");
	return values;
}
