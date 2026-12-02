/*
 * DecisionOptions.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "DecisionOptions.h"

namespace
{
std::string shortKey(const std::string & key)
{
	auto pos = key.rfind(':');
	return pos == std::string::npos ? key : key.substr(pos + 1);
}

/// Game keys are identifiers ("core:fort"); anything else is dropped so no free text gets through
std::string safeKey(const std::string & key)
{
	std::string result;
	for(char c : shortKey(key))
		if(std::isalnum(static_cast<unsigned char>(c)) || c == '_')
			result += c;
	return result.substr(0, 40);
}

std::string tileText(const JsonNode & tile)
{
	const auto & v = tile.Vector();
	if(v.size() != 3)
		return "?";
	return std::to_string(v[0].Integer()) + "," + std::to_string(v[1].Integer()) + "," + std::to_string(v[2].Integer());
}

std::string number(double value)
{
	return std::to_string(static_cast<int64_t>(std::round(value)));
}
}

DecisionMenu buildAdventureMenu(const JsonNode & state, size_t maxOptions, double engageRatio, const std::set<std::string> & exclude)
{
	const std::string me = state["player"].String();
	std::map<int64_t, const JsonNode *> heroes;
	for(const auto & hero : state["heroes"].Vector())
		heroes[hero["id"].Integer()] = &hero;
	std::map<int64_t, const JsonNode *> objects;
	for(const auto & object : state["objects"].Vector())
		objects[object["id"].Integer()] = &object;

	std::vector<std::pair<AiRouter::DecisionOption, JsonNode>> economy;
	std::vector<std::pair<AiRouter::DecisionOption, JsonNode>> moves;
	std::vector<std::pair<AiRouter::DecisionOption, JsonNode>> exploring;
	std::optional<std::pair<AiRouter::DecisionOption, JsonNode>> endTurn;

	for(const auto & option : state["options"].Vector())
	{
		const std::string id = option["id"].String();
		const std::string type = option["type"].String();
		if(id.empty() || exclude.count(id))
			continue;
		JsonNode action = option;
		action.Struct().erase("id");
		action.Struct().erase("desc");
		AiRouter::DecisionOption entry;
		entry.value = id;

		if(type == "end_turn")
		{
			entry.description = "end the turn";
			endTurn = std::make_pair(entry, action);
			continue;
		}
		if(type == "build")
		{
			std::string name;
			for(const auto & town : state["towns"].Vector())
				if(town["id"].Integer() == option["town"].Integer())
					for(const auto & building : town["can_build"].Vector())
						if(building["id"].Integer() == option["building"].Integer())
							name = safeKey(building["name"].String());
			entry.description = "build " + (name.empty() ? "building #" + std::to_string(option["building"].Integer()) : name) + " in town #" + std::to_string(option["town"].Integer());
			economy.emplace_back(entry, action);
		}
		else if(type == "recruit")
		{
			std::string creature = "creature #" + std::to_string(option["creature"].Integer());
			for(const auto & town : state["towns"].Vector())
				for(const auto & offer : town["recruit"].Vector())
					if(offer["creature_id"].Integer() == option["creature"].Integer())
						creature = safeKey(offer["creature"].String());
			entry.description = "recruit " + std::to_string(option["amount"].Integer()) + " " + creature + " in town #" + std::to_string(option["town"].Integer());
			economy.emplace_back(entry, action);
		}
		else if(type == "recruit_hero")
		{
			entry.description = "hire hero " + std::to_string(option["hero_index"].Integer()) + " of the tavern in town #" + std::to_string(option["town"].Integer()) + " (2500 gold)";
			economy.emplace_back(entry, action);
		}
		else if(type == "transfer_army")
		{
			entry.description = "give the garrison of town #" + std::to_string(option["town"].Integer()) + " to hero #" + std::to_string(option["hero"].Integer());
			economy.emplace_back(entry, action);
		}
		else if(type == "exchange")
		{
			entry.description = "hero #" + std::to_string(option["hero"].Integer()) + " gives its troops and artifacts to hero #" + std::to_string(option["other"].Integer());
			economy.emplace_back(entry, action);
		}
		else if(type == "swap_garrison")
		{
			entry.description = "swap the visiting and garrison heroes of town #" + std::to_string(option["town"].Integer());
			economy.emplace_back(entry, action);
		}
		else if(type == "leave_army")
		{
			entry.description = "leave hero #" + std::to_string(option["hero"].Integer()) + "'s weaker troops in town #" + std::to_string(option["town"].Integer());
			economy.emplace_back(entry, action);
		}
		else if(type == "build_boat")
		{
			entry.description = "build a boat at #" + std::to_string(option["object"].Integer());
			economy.emplace_back(entry, action);
		}
		else if(type == "move")
		{
			const int64_t heroID = option["hero"].Integer();
			auto hero = heroes.find(heroID);
			const int64_t heroStrength = hero == heroes.end() ? 0 : (*hero->second)["strength"].Integer();
			const std::string heroText = "hero #" + std::to_string(heroID) + " (strength " + std::to_string(heroStrength) + ")";
			if(option["target_type"].String() == "explore")
			{
				entry.description = heroText + " explores towards " + tileText(option["to"]) + ", cost " + number(option["cost"].Float());
				exploring.emplace_back(entry, action);
				continue;
			}
			std::string what = safeKey(option["target_type"].String());
			std::string guard;
			auto object = objects.find(option["target"].Integer());
			if(object != objects.end())
			{
				const JsonNode & obj = *object->second;
				const std::string owner = obj["owner"].String();
				// Our own mines, dwellings and the like give nothing on a second visit; our towns do
				if(owner == me && obj["type"].String() != "town")
					continue;
				if(!obj["subtype"].String().empty() && safeKey(obj["subtype"].String()) != what)
					what += " " + safeKey(obj["subtype"].String());
				what += owner == me ? " (ours)" : owner == "neutral" || owner.empty() ? "" : " (enemy " + safeKey(owner) + ")";
				const int64_t strength = owner == me ? 0 : obj["strength"].Integer();
				if(strength > 0)
				{
					if(static_cast<double>(strength) > engageRatio * static_cast<double>(heroStrength))
						continue; // a fight the hero would lose
					guard = ", defended by strength " + std::to_string(strength);
				}
			}
			entry.description = heroText + " goes to " + what + " #" + std::to_string(option["target"].Integer()) + " at " + tileText(option["to"]) + guard + ", cost " + number(option["cost"].Float());
			moves.emplace_back(entry, action);
		}
	}

	DecisionMenu menu;
	const size_t room = std::max<size_t>(maxOptions, 2) - (endTurn ? 1 : 0);
	auto add = [&](const std::vector<std::pair<AiRouter::DecisionOption, JsonNode>> & group)
	{
		for(const auto & [entry, action] : group)
		{
			if(menu.options.size() >= room)
				return;
			menu.options.push_back(entry);
			menu.actions[entry.value] = action;
		}
	};
	add(economy);
	add(moves);
	add(exploring);
	if(endTurn)
	{
		menu.options.push_back(endTurn->first);
		menu.actions[endTurn->first.value] = endTurn->second;
	}
	return menu;
}

JsonNode adventureDecisionState(const JsonNode & state)
{
	const std::string me = state["player"].String();
	JsonNode result;
	result["day"] = state["day"];
	result["resources"] = state["resources"];
	result["heroes"].Vector();
	for(const auto & hero : state["heroes"].Vector())
	{
		JsonNode entry;
		entry["id"] = hero["id"];
		entry["pos"] = hero["pos"];
		entry["movement"] = hero["movement"];
		entry["level"] = hero["level"];
		entry["strength"] = hero["strength"];
		result["heroes"].Vector().push_back(entry);
	}
	result["towns"].Vector();
	for(const auto & town : state["towns"].Vector())
	{
		JsonNode entry;
		entry["id"] = town["id"];
		entry["pos"] = town["pos"];
		entry["buildings"].Integer() = static_cast<int64_t>(town["built"].Vector().size());
		entry["built_today"] = town["built_today"];
		entry["garrison_strength"] = town["garrison_strength"];
		result["towns"].Vector().push_back(entry);
	}
	result["enemies"].Vector();
	for(const auto & object : state["objects"].Vector())
	{
		const std::string owner = object["owner"].String();
		const std::string type = object["type"].String();
		if(owner == me || owner == "neutral" || owner.empty() || (type != "hero" && type != "town"))
			continue;
		JsonNode entry;
		entry["type"].String() = safeKey(type);
		entry["id"] = object["id"];
		entry["pos"] = object["pos"];
		entry["strength"] = object["strength"];
		result["enemies"].Vector().push_back(entry);
	}
	return result;
}

JsonNode battleDecisionState(const JsonNode & battle)
{
	JsonNode result;
	result["my_side"].String() = safeKey(battle["my_side"].String());
	result["active"] = battle["active"];
	result["units"].Vector();
	for(const auto & unit : battle["units"].Vector())
	{
		JsonNode entry;
		entry["id"] = unit["id"];
		entry["creature"].String() = safeKey(unit["creature"].String());
		entry["mine"] = unit["mine"];
		entry["count"] = unit["count"];
		entry["health"] = unit["total_health"];
		entry["hex"] = unit["pos"];
		entry["speed"] = unit["speed"];
		entry["attack"] = unit["attack"];
		entry["defense"] = unit["defense"];
		entry["shooter"] = unit["shooter"];
		result["units"].Vector().push_back(entry);
	}
	return result;
}
