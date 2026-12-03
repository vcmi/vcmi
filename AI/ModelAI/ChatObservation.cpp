/*
 * ChatObservation.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "ChatObservation.h"

#include "PromptLibrary.h"

#include "../AICore/ActionExecutor.h"
#include "../AICore/GameReference.h"
#include "../../lib/ai/AiTypes.h"

namespace
{
const std::vector<std::string> RESOURCE_ORDER = {"gold", "wood", "ore", "mercury", "sulfur", "crystal", "gems"};

std::string shortKey(const std::string & key)
{
	auto pos = key.rfind(':');
	return pos == std::string::npos ? key : key.substr(pos + 1);
}

std::string tileText(const JsonNode & tile)
{
	const auto & v = tile.Vector();
	if(v.size() != 3)
		return "?";
	return std::to_string(v[0].Integer()) + "," + std::to_string(v[1].Integer()) + "," + std::to_string(v[2].Integer());
}

std::string joinLines(const std::vector<std::string> & lines, const std::string & empty = "none")
{
	if(lines.empty())
		return empty;
	std::string text;
	for(const auto & line : lines)
		text += (text.empty() ? "" : "\n") + line;
	return text;
}

std::string armyText(const JsonNode & army)
{
	std::string text;
	for(const auto & stack : army.Vector())
		text += (text.empty() ? "" : ", ") + std::to_string(stack["count"].Integer()) + " " + shortKey(stack["creature"].String());
	return text.empty() ? "no troops" : text;
}

/// Another player's or a neutral army as far as it is seen: "10-19 blackDragon, 7 goldGolem"
std::string otherArmyText(const JsonNode & army)
{
	std::string text;
	for(const auto & stack : army.Vector())
	{
		const std::string count = stack["count"].isNull() ? stack["count_range"].String() : std::to_string(stack["count"].Integer());
		text += (text.empty() ? "" : ", ") + count + " " + shortKey(stack["creature"].String());
	}
	return text;
}

std::string primaryText(const JsonNode & primary)
{
	std::string text;
	for(const std::string name : {"attack", "defence", "spellpower", "knowledge"})
		if(!primary[name].isNull())
			text += (text.empty() ? "" : ", ") + name + " " + std::to_string(primary[name].Integer());
	return text;
}

/// ", guarded by 10-19 blackDragon (strength 61000)" for an army we can see, ", guarded (strength 61000)" otherwise
std::string defendersText(const JsonNode & object, const std::string & word, int64_t strength)
{
	const std::string army = otherArmyText(object["army"]);
	return ", " + word + (army.empty() ? "" : " by " + army) + " (strength " + std::to_string(strength) + ")";
}

std::string costText(const JsonNode & cost)
{
	std::string text;
	for(const auto & resource : RESOURCE_ORDER)
		if(cost[resource].Integer() > 0)
			text += (text.empty() ? "" : " ") + std::to_string(cost[resource].Integer()) + " " + resource;
	return text.empty() ? "free" : text;
}

std::string objectWhat(const JsonNode & object, const std::string & me)
{
	std::string what = object["type"].String();
	const std::string subtype = shortKey(object["subtype"].String());
	if(!subtype.empty() && subtype != what && subtype != "object")
		what += " (" + subtype + ")";
	const std::string owner = object["owner"].String();
	if(owner == me)
		what += " [ours]";
	else if(owner != "neutral" && !owner.empty())
		what += " [" + owner + "]";
	return what;
}

std::string daysText(int64_t turns)
{
	return std::to_string(turns) + "d";
}

/// "0d (uses 420 of 1560 movement)" for today, "2d" otherwise
std::string reachText(const JsonNode & reach, int64_t heroMovement)
{
	const int64_t turns = reach["turns"].Integer();
	if(turns != 0 || reach["movement_left"].isNull())
		return daysText(turns);
	return daysText(turns) + " (uses " + std::to_string(heroMovement - reach["movement_left"].Integer()) + " of " + std::to_string(heroMovement) + " movement)";
}
}

ChatObservation ChatObservation::build(const JsonNode & state, const PromptLibrary & prompts)
{
	ChatObservation result;
	const std::string me = state["player"].String();
	const int64_t day = state["day"].Integer();
	auto & values = result.values;
	values["day"] = std::to_string(day);
	values["week"] = std::to_string((day - 1) / 7 + 1);
	values["day_of_week"] = std::to_string((day - 1) % 7 + 1);
	values["player"] = me;

	std::string resources;
	for(const auto & resource : RESOURCE_ORDER)
		resources += (resources.empty() ? "" : ", ") + resource + " " + std::to_string(state["resources"][resource].Integer());
	values["resources"] = resources;
	std::string income;
	for(const auto & resource : RESOURCE_ORDER)
		if(resource == "gold" || state["income"][resource].Integer() != 0)
			income += (income.empty() ? "" : ", ") + resource + " " + std::to_string(state["income"][resource].Integer());
	values["income"] = income;
	const int64_t dayLimit = state["game"]["day_limit"].Integer();
	values["days_left"] = dayLimit > 0 ? "; the game ends after day " + std::to_string(dayLimit) : "";

	std::map<int64_t, int64_t> heroMovement;
	for(const auto & hero : state["heroes"].Vector())
	{
		result.heroStrength[hero["id"].Integer()] = hero["strength"].Integer();
		result.heroNames[hero["id"].Integer()] = hero["name"].String();
		heroMovement[hero["id"].Integer()] = hero["movement"].Integer();
	}
	std::map<int64_t, std::string> townNames;
	for(const auto & town : state["towns"].Vector())
		townNames[town["id"].Integer()] = town["name"].String();

	// Heroes
	std::vector<std::string> heroLines;
	for(const auto & hero : state["heroes"].Vector())
	{
		std::map<std::string, std::string> v;
		v["id"] = std::to_string(hero["id"].Integer());
		v["name"] = hero["name"].String();
		v["pos"] = tileText(hero["pos"]);
		v["level"] = std::to_string(hero["level"].Integer());
		v["movement"] = std::to_string(hero["movement"].Integer());
		v["mana"] = std::to_string(hero["mana"].Integer());
		v["army"] = armyText(hero["army"]);
		v["strength"] = std::to_string(hero["strength"].Integer());
		auto town = townNames.find(hero["in_town"].Integer());
		v["in_town"] = town == townNames.end() ? "" : hero["in_garrison"].Bool() ? ", in the garrison of " + town->second
			+ " (can't walk until swap_garrison takes it out)" : ", in " + town->second;
		if(hero["in_boat"].Bool())
			v["in_town"] += ", in a boat";
		heroLines.push_back(PromptLibrary::fill(prompts.line("hero"), v));

		if(hero["primary"].isNull())
			continue;
		std::vector<std::string> skills;
		for(const auto & skill : hero["skills"].Vector())
			skills.push_back(skill["level"].String() + " " + shortKey(skill["skill"].String()));
		std::vector<std::string> spells;
		for(const auto & spell : hero["spells"].Vector())
			spells.push_back(shortKey(spell.String()));
		std::vector<std::string> artifacts;
		for(const auto & artifact : hero["artifacts"].Vector())
			artifacts.push_back(shortKey(artifact.String()));
		std::map<std::string, std::string> details;
		details["primary"] = primaryText(hero["primary"]);
		details["skills"] = skills.empty() ? "none" : boost::algorithm::join(skills, ", ");
		details["spells"] = spells.empty() ? "none" : boost::algorithm::join(spells, ", ");
		details["artifacts"] = artifacts.empty() ? "none" : boost::algorithm::join(artifacts, ", ");
		heroLines.push_back(PromptLibrary::fill(prompts.line("heroDetails"), details));
	}
	values["heroes"] = joinLines(heroLines, "none (hire one in a town with a tavern)");

	// Towns: what can be built and recruited now (affordable), from the state's options
	std::map<int64_t, std::vector<std::string>> buildable;
	std::map<int64_t, std::vector<std::string>> recruitable;
	for(const auto & option : state["options"].Vector())
	{
		const std::string & type = option["type"].String();
		if(type == "build")
			buildable[option["town"].Integer()].push_back("#" + std::to_string(option["building"].Integer()));
		else if(type == "recruit")
			recruitable[option["town"].Integer()].push_back("#" + std::to_string(option["creature"].Integer()));
	}
	std::vector<std::string> townLines;
	for(const auto & town : state["towns"].Vector())
	{
		const int64_t townID = town["id"].Integer();
		std::map<std::string, std::string> v;
		v["id"] = std::to_string(townID);
		v["name"] = town["name"].String();
		v["faction"] = shortKey(town["faction"].String());
		v["pos"] = tileText(town["pos"]);
		v["garrison"] = armyText(town["garrison"]);
		const int64_t visiting = town["visiting_hero"].Integer();
		v["visiting"] = result.heroNames.count(visiting) ? ", visited by " + result.heroNames[visiting] + " (#" + std::to_string(visiting) + ")" : "";
		v["built_today"] = town["built_today"].Bool() ? ", already built today" : "";
		townLines.push_back(PromptLibrary::fill(prompts.line("town"), v));
		if(!town["hire_hero"].isNull())
		{
			std::vector<std::string> built;
			for(const auto & building : town["built"].Vector())
				built.push_back(shortKey(building.String()));
			std::map<std::string, std::string> builtValues;
			builtValues["buildings"] = built.empty() ? "nothing" : boost::algorithm::join(built, ", ");
			builtValues["hire"] = town["hire_hero"].String();
			townLines.push_back(PromptLibrary::fill(prompts.line("townBuilt"), builtValues));
		}

		const auto & affordable = buildable[townID];
		std::vector<std::string> buildings;
		std::vector<std::string> later;
		for(const auto & building : town["can_build"].Vector())
		{
			const std::string id = "#" + std::to_string(building["id"].Integer());
			std::string text = id + " " + shortKey(building["name"].String()) + " (" + costText(building["cost"]);
			if(!building["income_change"].isNull())
				text += "; daily income +" + costText(building["income_change"]);
			const JsonNode & dwelling = building["dwelling"];
			if(!dwelling.isNull())
				text += dwelling["upgrade"].Bool() ? "; lets the town recruit " + shortKey(dwelling["creature"].String())
					: "; " + std::to_string(dwelling["growth"].Integer()) + " " + shortKey(dwelling["creature"].String()) + " to recruit each week";
			text += ")";
			if(vstd::contains(affordable, id))
				buildings.push_back(text);
			else if(later.size() < 6)
				later.push_back(shortKey(building["name"].String()));
		}
		std::string buildText = buildings.empty() ? "nothing affordable" : boost::algorithm::join(buildings, ", ");
		if(!later.empty())
			buildText += "; not affordable yet: " + boost::algorithm::join(later, ", ");
		if(!town["built_today"].Bool())
			townLines.push_back(PromptLibrary::fill(prompts.line("townBuild"), {{"buildings", buildText}}));

		std::vector<std::string> creatures;
		for(const auto & offer : town["recruit"].Vector())
		{
			const std::string id = "#" + std::to_string(offer["creature_id"].Integer());
			if(offer["available"].Integer() <= 0)
				continue;
			creatures.push_back(id + " " + shortKey(offer["creature"].String()) + " x" + std::to_string(offer["available"].Integer())
				+ " (" + costText(offer["cost"]) + " each" + (vstd::contains(recruitable[townID], id) ? "" : ", not affordable") + ")");
		}
		if(!creatures.empty())
			townLines.push_back(PromptLibrary::fill(prompts.line("townRecruit"), {{"creatures", boost::algorithm::join(creatures, ", ")}}));

		ChatDestination home;
		home.tile = tileText(town["pos"]);
		home.object = townID;
		home.type = "town";
		home.owner = "ours";
		result.destinations[home.tile] = home;
	}
	values["towns"] = joinLines(townLines, "none (days in a row without a town: " + std::to_string(state["days_without_town"].Integer()) + ")");

	// Every known object, grouped by kind, nearest first within a kind
	const auto maxObjects = static_cast<size_t>(prompts.limit("maxObjects", 60));
	const auto maxPerKind = static_cast<size_t>(prompts.limit("maxPlacesPerKind", 8));
	struct Place
	{
		const JsonNode * object;
		int64_t turns; ///< fewest days of travel for any of our heroes; max() if none can reach it
		double cost;
		std::vector<std::string> reach;
	};
	auto placeOf = [&](const JsonNode & object)
	{
		Place place{&object, std::numeric_limits<int64_t>::max(), 0, {}};
		for(const auto & [heroID, heroReach] : object["reach"].Struct())
		{
			const int64_t turns = heroReach["turns"].Integer();
			if(turns < place.turns || (turns == place.turns && heroReach["cost"].Float() < place.cost))
			{
				place.turns = turns;
				place.cost = heroReach["cost"].Float();
			}
			const int64_t id = std::stoll(heroID);
			place.reach.push_back((result.heroNames.count(id) ? result.heroNames[id] : "#" + heroID) + " " + reachText(heroReach, heroMovement[id]));
		}
		return place;
	};
	auto nearer = [](const Place & a, const Place & b)
	{
		return a.turns < b.turns || (a.turns == b.turns && a.cost < b.cost);
	};
	auto placeReach = [](const Place & place)
	{
		return place.reach.empty() ? std::string("no hero of yours can reach it now") : boost::algorithm::join(place.reach, ", ");
	};
	auto addDestination = [&](const Place & place, int64_t strength)
	{
		if(place.reach.empty())
			return;
		const JsonNode & object = *place.object;
		const std::string owner = object["owner"].String();
		ChatDestination destination;
		destination.tile = tileText(object["pos"]);
		destination.object = object["id"].Integer();
		destination.type = object["type"].String();
		destination.owner = owner == me ? "ours" : owner;
		destination.strength = strength;
		result.destinations[destination.tile] = destination;
	};

	std::map<std::string, int64_t> mines;
	std::vector<std::string> threatLines;
	std::vector<Place> knownTowns;
	std::map<std::string, std::vector<Place>> byKind;
	for(const auto & object : state["objects"].Vector())
	{
		const std::string owner = object["owner"].String();
		const std::string type = object["type"].String();
		const bool enemy = owner != me && owner != "neutral" && !owner.empty();
		if(type == "hero" && owner == me)
			continue;
		if(type == "mine" && owner == me)
		{
			++mines[shortKey(object["subtype"].String())]; // a second visit does nothing; counted in Mines
			continue;
		}
		Place place = placeOf(object);
		if(type == "hero" && enemy)
		{
			result.visibleEnemyHeroes.insert(object["id"].Integer());
			std::map<std::string, std::string> v;
			v["what"] = "#" + std::to_string(object["id"].Integer()) + " hero [" + owner + "]"
				+ (object["hero_class"].isNull() ? "" : " (" + shortKey(object["hero_class"].String()) + ")");
			v["pos"] = tileText(object["pos"]);
			v["strength"] = std::to_string(object["strength"].Integer());
			const std::string army = otherArmyText(object["army"]);
			v["army"] = (army.empty() ? "army not seen" : army) + (object["primary"].isNull() ? "" : "; " + primaryText(object["primary"]));
			v["distance"] = placeReach(place);
			threatLines.push_back(PromptLibrary::fill(prompts.line("threat"), v));
			addDestination(place, object["strength"].Integer());
			continue;
		}
		if(type == "town")
		{
			if(owner != me)
				knownTowns.push_back(place);
			continue;
		}
		byKind[type].push_back(std::move(place));
	}

	std::vector<std::string> townListLines;
	std::stable_sort(knownTowns.begin(), knownTowns.end(), nearer);
	for(const auto & place : knownTowns)
	{
		const JsonNode & object = *place.object;
		const int64_t strength = object["strength"].Integer();
		std::map<std::string, std::string> v;
		v["place"] = "#" + std::to_string(object["id"].Integer()) + " " + objectWhat(object, me);
		v["pos"] = tileText(object["pos"]);
		v["strength"] = strength > 0 ? defendersText(object, "defended", strength) : ", no defenders";
		v["reach"] = placeReach(place);
		townListLines.push_back(PromptLibrary::fill(prompts.line("object"), v));
		addDestination(place, strength);
	}

	std::vector<std::string> placeLines;
	size_t listed = 0;
	for(auto & [kind, list] : byKind)
	{
		std::stable_sort(list.begin(), list.end(), nearer);
		for(size_t i = 0; i < list.size() && i < maxPerKind && listed < maxObjects; ++i, ++listed)
		{
			const Place & place = list[i];
			const JsonNode & object = *place.object;
			const std::string owner = object["owner"].String();
			const int64_t strength = owner == me ? 0 : object["strength"].Integer();
			std::map<std::string, std::string> v;
			v["place"] = "#" + std::to_string(object["id"].Integer()) + " " + objectWhat(object, me) + (object["visited"].Bool() ? " (visited)" : "");
			v["pos"] = tileText(object["pos"]);
			v["strength"] = strength > 0 ? defendersText(object, "guarded", strength) : "";
			v["reach"] = placeReach(place);
			placeLines.push_back(PromptLibrary::fill(prompts.line("object"), v));
			addDestination(place, strength);
		}
		if(list.size() > maxPerKind)
			placeLines.push_back("  (" + std::to_string(list.size() - maxPerKind) + " more " + kind + " further away)");
	}

	// Edges of the explored map, per hero and direction
	std::vector<std::string> frontierLines;
	const auto maxFrontier = static_cast<size_t>(prompts.limit("maxFrontierPerHero", 8));
	for(const auto & hero : state["heroes"].Vector())
	{
		size_t count = 0;
		for(const auto & spot : hero["frontier"].Vector())
		{
			if(count++ >= maxFrontier)
				break;
			const std::string tile = tileText(spot["pos"]);
			if(result.destinations.count(tile))
				continue;
			std::map<std::string, std::string> v;
			v["direction"] = spot["direction"].String();
			v["pos"] = tile;
			v["unexplored"] = std::to_string(spot["unexplored"].Integer());
			v["reach"] = hero["name"].String() + " " + reachText(spot, hero["movement"].Integer());
			frontierLines.push_back(PromptLibrary::fill(prompts.line("explore"), v));
			ChatDestination destination;
			destination.tile = tile;
			destination.type = "explore";
			destination.owner = "neutral";
			result.destinations[tile] = destination;
		}
	}
	values["known_towns"] = joinLines(townListLines);
	values["objects"] = joinLines(placeLines);
	values["frontier"] = joinLines(frontierLines, "none in reach");
	values["threats"] = joinLines(threatLines, "none in sight");

	std::string mineText;
	for(const auto & [kind, count] : mines)
		mineText += (mineText.empty() ? "" : ", ") + std::to_string(count) + " " + kind;
	values["mines"] = mineText.empty() ? "none" : mineText;
	return result;
}

namespace
{
JsonNode integerEnum(const std::set<int64_t> & values)
{
	JsonNode result;
	result.Vector();
	for(auto value : values)
		result.Vector().emplace_back(value);
	return result;
}

JsonNode functionTool(const std::string & name, const std::string & description, const JsonNode & properties, const std::vector<std::string> & required)
{
	JsonNode tool;
	tool["type"].String() = "function";
	tool["function"]["name"].String() = name;
	tool["function"]["description"].String() = description;
	JsonNode & parameters = tool["function"]["parameters"];
	parameters["type"].String() = "object";
	parameters["properties"] = properties;
	if(properties.isNull())
		parameters["properties"].Struct();
	parameters["required"].Vector();
	for(const auto & name : required)
		parameters["required"].Vector().emplace_back(name);
	return tool;
}

int64_t parseInt(const JsonNode & value, bool & ok)
{
	if(value.isNumber())
		return value.Integer();
	if(value.getType() == JsonNode::JsonType::DATA_STRING)
	{
		try
		{
			return std::stoll(value.String());
		}
		catch(const std::exception &)
		{
		}
	}
	ok = false;
	return 0;
}
}

JsonNode buildPlanTools(const JsonNode & state, const ChatObservation & observation, const PromptLibrary & prompts, bool offerLookup)
{
	// The values each parameter kind may take now
	std::map<std::string, std::set<int64_t>> allowed;
	std::set<std::string> offered; // action types the state's options include
	for(const auto & hero : state["heroes"].Vector())
		if(hero["movement"].Integer() > 0 && !hero["in_garrison"].Bool())
			allowed["move.hero"].insert(hero["id"].Integer());
	for(const auto & option : state["options"].Vector())
	{
		const std::string & type = option["type"].String();
		offered.insert(type);
		if(type == "build")
		{
			allowed["build.town"].insert(option["town"].Integer());
			allowed["build.building"].insert(option["building"].Integer());
		}
		else if(type == "recruit")
		{
			allowed["recruit.town"].insert(option["town"].Integer());
			allowed["recruit.creature"].insert(option["creature"].Integer());
		}
		else if(type == "recruit_hero")
			allowed["recruit_hero.town"].insert(option["town"].Integer());
		else if(type == "transfer_army")
		{
			allowed["transfer_army.town"].insert(option["town"].Integer());
			allowed["transfer_army.hero"].insert(option["hero"].Integer());
		}
		else if(type == "build_boat")
			allowed["build_boat.object"].insert(option["object"].Integer());
		else if(type == "exchange")
		{
			allowed["exchange.hero"].insert(option["hero"].Integer());
			allowed["exchange.other"].insert(option["other"].Integer());
		}
		else if(type == "swap_garrison")
			allowed["swap_garrison.town"].insert(option["town"].Integer());
		else if(type == "leave_army")
		{
			allowed["leave_army.town"].insert(option["town"].Integer());
			allowed["leave_army.hero"].insert(option["hero"].Integer());
		}
	}
	if(!allowed["move.hero"].empty() && !observation.destinations.empty())
		offered.insert("move");

	JsonNode tools;
	tools.Vector();
	{
		JsonNode properties;
		properties["intent"]["type"].String() = "string";
		properties["intent"]["description"].String() = "one plain sentence: what this turn is for";
		properties["notes"]["type"].String() = "string";
		properties["notes"]["description"].String() = "memory for later turns (replaces the previous notes)";
		tools.Vector().push_back(functionTool("note", prompts.toolDescription("note"), properties, {"intent", "notes"}));
	}
	if(offerLookup)
	{
		JsonNode properties;
		properties["kind"]["type"].String() = "string";
		for(const auto & kind : AICore::GameReference::lookupKinds())
			properties["kind"]["enum"].Vector().emplace_back(kind);
		properties["name"]["type"].String() = "string";
		properties["name"]["description"].String() = "its name, or its key as the summary writes it";
		std::set<int64_t> towns;
		for(const auto & town : state["towns"].Vector())
			towns.insert(town["id"].Integer());
		if(!towns.empty())
		{
			properties["town"]["type"].String() = "integer";
			properties["town"]["description"].String() = "for a building: the town whose building it is";
			properties["town"]["enum"] = integerEnum(towns);
		}
		tools.Vector().push_back(functionTool("lookup", prompts.toolDescription("lookup"), properties, {"kind", "name"}));
	}

	for(const auto & definition : AICore::ActionExecutor::definitions())
	{
		if(definition.type != "end_turn" && !offered.count(definition.type))
			continue;
		JsonNode properties;
		std::vector<std::string> required;
		bool usable = true;
		for(const auto & parameter : definition.parameters)
		{
			JsonNode & property = properties[parameter.name];
			property["description"].String() = parameter.description;
			const std::string key = definition.type + "." + parameter.name;
			if(parameter.kind == "tile")
			{
				property["type"].String() = "string";
				property["description"].String() = parameter.description + ", written x,y,z; one of the listed places or exploration tiles";
				for(const auto & [tile, destination] : observation.destinations)
					property["enum"].Vector().emplace_back(tile);
			}
			else if(parameter.kind == "count")
			{
				property["type"].String() = "integer";
				property["minimum"].Integer() = 1;
			}
			else if(parameter.kind == "index")
			{
				property["type"].String() = "integer";
				property["minimum"].Integer() = 0;
				property["maximum"].Integer() = 1;
			}
			else if(parameter.kind == "direction")
			{
				property["type"].String() = "string";
				for(const std::string value : {"give", "take", "none"})
					property["enum"].Vector().emplace_back(value);
			}
			else
			{
				property["type"].String() = "integer";
				auto values = allowed.find(key);
				if(values == allowed.end() || values->second.empty())
				{
					if(parameter.required)
						usable = false;
					continue;
				}
				property["enum"] = integerEnum(values->second);
			}
			if(parameter.required)
				required.push_back(parameter.name);
		}
		if(!usable)
			continue;
		if(definition.type == "move")
		{
			properties["accept_battle"]["type"].String() = "boolean";
			properties["accept_battle"]["description"].String() = prompts.toolDescription("move_accept_battle");
		}
		tools.Vector().push_back(functionTool(definition.type, definition.description, properties, required));
	}
	return tools;
}

PlanStep toPlanStep(const AiRouter::ToolCall & call, const ChatObservation & observation)
{
	PlanStep step;
	step.tool = call.name;
	step.callId = call.id;
	const JsonNode & args = call.arguments;
	if(args.getType() != JsonNode::JsonType::DATA_STRUCT && !args.isNull())
	{
		step.error = "arguments are not a JSON object";
		return step;
	}
	if(call.name == "note")
	{
		step.intent = args["intent"].String();
		step.notes = args["notes"].String();
		step.label = "note";
		return step;
	}
	if(call.name == "lookup")
	{
		const auto & kinds = AICore::GameReference::lookupKinds();
		if(!args["kind"].isString() || !vstd::contains(kinds, args["kind"].String()))
		{
			step.error = "'kind' must be one of " + boost::algorithm::join(kinds, ", ");
			return step;
		}
		if(!args["name"].isString() || args["name"].String().empty())
		{
			step.error = "'lookup' without 'name'";
			return step;
		}
		step.query["kind"] = args["kind"];
		step.query["name"] = args["name"];
		if(args["kind"].String() == "building")
		{
			bool ok = !args["town"].isNull();
			const int64_t town = parseInt(args["town"], ok);
			if(!ok)
			{
				step.error = "a building lookup needs 'town', one of your towns";
				return step;
			}
			step.query["town"].Integer() = town;
		}
		step.label = "lookup " + args["kind"].String() + " " + args["name"].String();
		return step;
	}
	const auto * definition = AICore::ActionExecutor::definition(call.name);
	if(!definition)
	{
		step.error = "unknown tool '" + call.name + "'";
		return step;
	}

	JsonNode action;
	action["type"].String() = call.name;
	for(const auto & parameter : definition->parameters)
	{
		const JsonNode & value = args[parameter.name];
		if(value.isNull())
		{
			if(parameter.required)
			{
				step.error = "'" + call.name + "' without '" + parameter.name + "'";
				return step;
			}
			continue;
		}
		if(parameter.kind == "tile")
		{
			std::vector<std::string> parts;
			const std::string text = value.String();
			boost::split(parts, text, boost::is_any_of(", "), boost::token_compress_on);
			JsonNode tile;
			bool ok = parts.size() == 3;
			for(const auto & part : parts)
			{
				try
				{
					tile.Vector().emplace_back(static_cast<int64_t>(std::stoll(part)));
				}
				catch(const std::exception &)
				{
					ok = false;
				}
			}
			if(!ok)
			{
				step.error = "'" + parameter.name + "' is not a tile x,y,z: " + text;
				return step;
			}
			action[parameter.name] = tile;
		}
		else if(parameter.kind == "direction")
		{
			if(!value.isString() || (value.String() != "give" && value.String() != "take" && value.String() != "none"))
			{
				step.error = "'" + parameter.name + "' must be give, take or none";
				return step;
			}
			action[parameter.name].String() = value.String();
		}
		else
		{
			bool ok = true;
			action[parameter.name].Integer() = parseInt(value, ok);
			if(!ok)
			{
				step.error = "'" + parameter.name + "' is not an integer";
				return step;
			}
		}
	}
	step.acceptBattle = args["accept_battle"].Bool();
	step.action = action;

	// A short label for prompts and transcripts
	if(call.name == "move")
	{
		const int64_t hero = action["hero"].Integer();
		std::string tile = args["to"].String();
		auto destination = observation.destinations.find(tile);
		std::string what = destination == observation.destinations.end() ? "" : " (" + destination->second.type
			+ (destination->second.object >= 0 ? " #" + std::to_string(destination->second.object) : "") + ")";
		auto name = observation.heroNames.find(hero);
		step.label = "move " + (name == observation.heroNames.end() ? "#" + std::to_string(hero) : name->second) + " to " + tile + what;
	}
	else
	{
		step.label = call.name;
		for(const auto & parameter : definition->parameters)
			if(!action[parameter.name].isNull())
				step.label += " " + parameter.name + "=" + action[parameter.name].toCompactString();
	}
	return step;
}

JsonNode compactConversation(const JsonNode & conversation)
{
	size_t lastUser = 0;
	const auto & messages = conversation.Vector();
	for(size_t i = 0; i < messages.size(); ++i)
		if(messages[i]["role"].String() == "user")
			lastUser = i;
	JsonNode result;
	result.Vector();
	for(size_t i = 0; i < messages.size(); ++i)
	{
		JsonNode message = messages[i];
		if(message["role"].String() == "user" && i != lastUser)
			message["content"].String() = "(a summary of the game at that point; the newest one is below)";
		result.Vector().push_back(message);
	}
	return result;
}
