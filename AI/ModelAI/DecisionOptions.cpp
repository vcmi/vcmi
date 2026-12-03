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

#include "../../lib/constants/NumericConstants.h"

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

/// "10-19 blackDragon, 7 goldGolem": the army of a map object we don't own, as far as it is seen; keys and numbers only
std::string armyKeys(const JsonNode & army)
{
	std::string text;
	for(const auto & stack : army.Vector())
	{
		std::string count = stack["count"].isNull() ? stack["count_range"].String() : std::to_string(stack["count"].Integer());
		std::erase_if(count, [](char c){ return !std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '+'; });
		text += (text.empty() ? "" : ", ") + count + " " + safeKey(stack["creature"].String());
	}
	return text;
}

/// "1000 gold 5 wood", from a resource object; empty if all zero
std::string resourcesText(const JsonNode & resources)
{
	static const std::vector<std::string> ORDER = {"gold", "wood", "ore", "mercury", "sulfur", "crystal", "gems"};
	std::string text;
	for(const auto & resource : ORDER)
		if(resources[resource].Integer() != 0)
			text += (text.empty() ? "" : " ") + std::to_string(resources[resource].Integer()) + " " + resource;
	return text;
}

std::string tileText(const JsonNode & tile)
{
	const auto & v = tile.Vector();
	if(v.size() != 3)
		return "?";
	return std::to_string(v[0].Integer()) + "," + std::to_string(v[1].Integer()) + "," + std::to_string(v[2].Integer());
}

}

DecisionMenu buildAdventureMenu(const JsonNode & state, size_t maxOptions, const std::set<std::string> & exclude)
{
	const std::string me = state["player"].String();
	std::map<int64_t, const JsonNode *> heroes;
	for(const auto & hero : state["heroes"].Vector())
		heroes[hero["id"].Integer()] = &hero;
	std::map<int64_t, const JsonNode *> objects;
	for(const auto & object : state["objects"].Vector())
		objects[object["id"].Integer()] = &object;

	std::map<int64_t, const JsonNode *> towns;
	for(const auto & town : state["towns"].Vector())
		towns[town["id"].Integer()] = &town;

	std::vector<std::pair<AiRouter::DecisionOption, JsonNode>> economy;
	std::vector<std::pair<AiRouter::DecisionOption, JsonNode>> moves;
	std::vector<std::pair<AiRouter::DecisionOption, JsonNode>> exploring;
	std::optional<std::pair<AiRouter::DecisionOption, JsonNode>> endTurn;
	std::vector<std::string> groupOrder;
	std::map<std::string, std::vector<AiRouter::DecisionOption>> grouped;
	auto addToGroup = [&](const std::string & group, const AiRouter::DecisionOption & entry)
	{
		if(!grouped.count(group))
			groupOrder.push_back(group);
		grouped[group].push_back(entry);
	};
	auto strengthOf = [](const JsonNode * node, const std::string & key)
	{
		return node ? std::to_string((*node)[key].Integer()) : std::string("?");
	};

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
			std::string facts;
			for(const auto & town : state["towns"].Vector())
			{
				if(town["id"].Integer() != option["town"].Integer())
					continue;
				for(const auto & building : town["can_build"].Vector())
				{
					if(building["id"].Integer() != option["building"].Integer())
						continue;
					name = safeKey(building["name"].String());
					facts = "costs " + resourcesText(building["cost"]);
					if(!building["income_change"].isNull())
						facts += "; daily income " + resourcesText(building["income_change"]) + " more";
					const JsonNode & dwelling = building["dwelling"];
					if(!dwelling.isNull())
						facts += dwelling["upgrade"].Bool() ? "; lets the town recruit " + safeKey(dwelling["creature"].String())
							: "; " + std::to_string(dwelling["growth"].Integer()) + " " + safeKey(dwelling["creature"].String()) + " to recruit each week";
				}
			}
			entry.description = "build " + (name.empty() ? "building #" + std::to_string(option["building"].Integer()) : name) + " in town #"
				+ std::to_string(option["town"].Integer()) + (facts.empty() ? "" : " (" + facts + ")");
			economy.emplace_back(entry, action);
			addToGroup("build:t" + std::to_string(option["town"].Integer()), entry);
		}
		else if(type == "recruit")
		{
			std::string creature = "creature #" + std::to_string(option["creature"].Integer());
			std::string cost;
			for(const auto & town : state["towns"].Vector())
			{
				for(const auto & offer : town["recruit"].Vector())
				{
					if(offer["creature_id"].Integer() != option["creature"].Integer())
						continue;
					creature = safeKey(offer["creature"].String());
					cost = " (" + resourcesText(offer["cost"]) + " each";
					if(!offer["ai_value"].isNull())
						cost += "; adds strength " + std::to_string(offer["ai_value"].Integer() * option["amount"].Integer());
					cost += "; they join the town's garrison)";
				}
			}
			entry.description = "recruit " + std::to_string(option["amount"].Integer()) + " " + creature + " in town #" + std::to_string(option["town"].Integer()) + cost;
			economy.emplace_back(entry, action);
			addToGroup("recruit:t" + std::to_string(option["town"].Integer()), entry);
		}
		else if(type == "recruit_hero")
		{
			entry.description = "hire hero " + std::to_string(option["hero_index"].Integer()) + " of the tavern in town #" + std::to_string(option["town"].Integer()) + " (" + std::to_string(GameConstants::HERO_GOLD_COST) + " gold)";
			economy.emplace_back(entry, action);
			addToGroup("hire:t" + std::to_string(option["town"].Integer()), entry);
		}
		else if(type == "transfer_army")
		{
			auto town = towns.find(option["town"].Integer());
			auto hero = heroes.find(option["hero"].Integer());
			entry.description = "give the garrison of town #" + std::to_string(option["town"].Integer()) + " (strength "
				+ strengthOf(town == towns.end() ? nullptr : town->second, "garrison_strength") + ") to hero #" + std::to_string(option["hero"].Integer())
				+ " (strength " + strengthOf(hero == heroes.end() ? nullptr : hero->second, "strength") + ")";
			economy.emplace_back(entry, action);
			addToGroup("garrison:t" + std::to_string(option["town"].Integer()), entry);
		}
		else if(type == "exchange")
		{
			auto giver = heroes.find(option["hero"].Integer());
			auto taker = heroes.find(option["other"].Integer());
			entry.description = "hero #" + std::to_string(option["hero"].Integer()) + " (strength " + strengthOf(giver == heroes.end() ? nullptr : giver->second, "strength")
				+ ") walks to hero #" + std::to_string(option["other"].Integer()) + " (strength " + strengthOf(taker == heroes.end() ? nullptr : taker->second, "strength")
				+ ") and gives it its troops and artifacts";
			economy.emplace_back(entry, action);
			addToGroup("hero:h" + std::to_string(option["hero"].Integer()), entry);
		}
		else if(type == "swap_garrison")
		{
			entry.description = "swap the visiting and garrison heroes of town #" + std::to_string(option["town"].Integer());
			economy.emplace_back(entry, action);
			addToGroup("garrison:t" + std::to_string(option["town"].Integer()), entry);
		}
		else if(type == "leave_army")
		{
			entry.description = "leave hero #" + std::to_string(option["hero"].Integer()) + "'s weaker troops in town #" + std::to_string(option["town"].Integer());
			economy.emplace_back(entry, action);
			addToGroup("garrison:t" + std::to_string(option["town"].Integer()), entry);
		}
		else if(type == "build_boat")
		{
			entry.description = "build a boat at #" + std::to_string(option["object"].Integer());
			economy.emplace_back(entry, action);
			addToGroup("boat:o" + std::to_string(option["object"].Integer()), entry);
		}
		else if(type == "move")
		{
			const int64_t heroID = option["hero"].Integer();
			auto hero = heroes.find(heroID);
			const int64_t heroStrength = hero == heroes.end() ? 0 : (*hero->second)["strength"].Integer();
			const std::string heroText = "hero #" + std::to_string(heroID) + " (strength " + std::to_string(heroStrength) + ")";
			const int64_t turns = option["turns"].Integer();
			// Movement points left on arrival: on the target object's reach, or on the frontier tile
			JsonNode movementLeft;
			if(auto target = objects.find(option["target"].Integer()); option["target"].isNumber() && target != objects.end())
				movementLeft = (*target->second)["reach"][std::to_string(heroID)]["movement_left"];
			else if(hero != heroes.end())
				for(const auto & spot : (*hero->second)["frontier"].Vector())
					if(spot["pos"] == option["to"])
						movementLeft = spot["movement_left"];
			const int64_t heroMovement = hero == heroes.end() ? 0 : (*hero->second)["movement"].Integer();
			std::string travel = turns == 0 ? ", reached today" : ", reached in " + std::to_string(turns) + (turns == 1 ? " more day" : " more days");
			if(turns == 0 && movementLeft.isNumber())
				travel += " using " + std::to_string(heroMovement - movementLeft.Integer()) + " of " + std::to_string(heroMovement) + " movement";
			if(option["target_type"].String() == "explore")
			{
				std::string direction;
				if(hero != heroes.end())
				{
					for(const auto & spot : (*hero->second)["frontier"].Vector())
					{
						if(spot["pos"] != option["to"])
							continue;
						// "east", or "other level, east"
						const std::string & text = spot["direction"].String();
						const bool otherLevel = text.find(',') != std::string::npos;
						direction = safeKey(otherLevel ? text.substr(text.find(',') + 1) : text) + (otherLevel ? " on the other level" : "")
							+ ", " + std::to_string(spot["unexplored"].Integer()) + " unexplored tiles around it";
					}
				}
				entry.description = heroText + " explores towards " + tileText(option["to"]) + (direction.empty() ? "" : " (" + direction + ")") + travel;
				exploring.emplace_back(entry, action);
				addToGroup("hero:h" + std::to_string(heroID), entry);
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
				if(obj["visited"].Bool())
					what += " (visited)";
				const int64_t strength = owner == me ? 0 : obj["strength"].Integer();
				const std::string army = armyKeys(obj["army"]);
				if(strength > 0)
					guard = army.empty() ? ", defended by strength " + std::to_string(strength) + " (a battle)"
						: ", defended by " + army + " (strength " + std::to_string(strength) + ", a battle)";
			}
			entry.description = heroText + " goes to " + what + " #" + std::to_string(option["target"].Integer()) + " at " + tileText(option["to"]) + guard + travel;
			moves.emplace_back(entry, action);
			addToGroup("hero:h" + std::to_string(heroID), entry);
		}
	}

	// When the options do not fit, the groups take turns; the menu lists them group by group
	DecisionMenu menu;
	const size_t room = std::max<size_t>(maxOptions, 2) - (endTurn ? 1 : 0);
	const std::array<const std::vector<std::pair<AiRouter::DecisionOption, JsonNode>> *, 3> groups = {&economy, &moves, &exploring};
	std::array<size_t, 3> taken = {0, 0, 0};
	size_t total = 0;
	for(bool any = true; any && total < room;)
	{
		any = false;
		for(size_t g = 0; g < groups.size() && total < room; ++g)
		{
			if(taken[g] < groups[g]->size())
			{
				++taken[g];
				++total;
				any = true;
			}
		}
	}
	for(size_t g = 0; g < groups.size(); ++g)
	{
		for(size_t i = 0; i < taken[g]; ++i)
		{
			const auto & [entry, action] = (*groups[g])[i];
			menu.options.push_back(entry);
			menu.actions[entry.value] = action;
		}
	}
	if(endTurn)
	{
		menu.options.push_back(endTurn->first);
		menu.actions[endTurn->first.value] = endTurn->second;
	}

	// Two-step menus: every option is reachable through its group, so actions holds them all
	for(const auto * group : {&economy, &moves, &exploring})
		for(const auto & [entry, action] : *group)
			menu.actions[entry.value] = action;
	for(const auto & key : groupOrder)
	{
		auto & options = grouped[key];
		const std::string id = key.substr(key.find(':') + 2);
		auto count = [&](const std::string & one, const std::string & many)
		{
			return std::to_string(options.size()) + " " + (options.size() == 1 ? one : many);
		};
		std::string description;
		if(boost::algorithm::starts_with(key, "hero:"))
		{
			auto hero = heroes.find(std::stoll(id));
			description = "act with hero #" + id + (hero == heroes.end() ? "" : " (strength " + std::to_string((*hero->second)["strength"].Integer())
				+ ", " + std::to_string((*hero->second)["movement"].Integer()) + " movement left)") + ": " + count("place to go or hero to meet", "places to go or heroes to meet");
		}
		else if(boost::algorithm::starts_with(key, "build:"))
			description = "build in town #" + id + ": " + count("building", "buildings") + " possible now";
		else if(boost::algorithm::starts_with(key, "recruit:"))
			description = "recruit creatures in town #" + id + ": " + count("kind", "kinds") + " affordable now";
		else if(boost::algorithm::starts_with(key, "hire:"))
			description = "hire a hero in town #" + id + " (" + std::to_string(GameConstants::HERO_GOLD_COST) + " gold): " + count("hero", "heroes") + " in the tavern";
		else if(boost::algorithm::starts_with(key, "garrison:"))
			description = "move troops or heroes between town #" + id + "'s garrison and its heroes: " + count("way", "ways");
		else
			description = "build a boat at #" + id;
		if(options.size() > maxOptions)
			options.resize(maxOptions);
		menu.groups.push_back({key, description});
		menu.groupOptions[key] = options;
	}
	if(endTurn)
		menu.groups.push_back({endTurn->first.value, endTurn->first.description});
	return menu;
}

JsonNode adventureDecisionState(const JsonNode & state)
{
	const std::string me = state["player"].String();
	JsonNode result;
	result["day"] = state["day"];
	result["resources"] = state["resources"];
	result["income_per_day"] = state["income"];
	if(state["days_without_town"].Integer() > 0)
		result["days_without_town"] = state["days_without_town"];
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
		entry["built"].Vector();
		for(const auto & building : town["built"].Vector())
			entry["built"].Vector().emplace_back(safeKey(building.String()));
		entry["built_today"] = town["built_today"];
		entry["garrison_strength"] = town["garrison_strength"];
		entry["hire_hero"] = town["hire_hero"];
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
		if(!object["army"].Vector().empty())
			entry["army"].String() = armyKeys(object["army"]);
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
