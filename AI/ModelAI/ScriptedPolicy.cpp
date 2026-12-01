/*
 * ScriptedPolicy.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "ScriptedPolicy.h"

namespace
{
// Object types worth walking to (VCMI object type names), as in greedy.py
const std::set<std::string> WANTED_ONCE = {"resource", "treasureChest", "artifact", "campfire", "scholar",
	"seaChest", "flotsam", "shipwreckSurvivor", "pandoraBox"};
const std::set<std::string> WANTED_TO_FLAG = {"mine", "creatureGeneratorCommon", "creatureGenerator1", "creatureGenerator4",
	"town", "lighthouse", "shipyard"};
const std::set<std::string> WANTED_WEEKLY = {"windmill", "waterWheel", "mysticalGarden"};

const std::vector<std::string> BUILD_PRIORITY = {"townHall", "fort", "dwellingLvl1", "dwellingLvl2", "dwellingLvl3",
	"cityHall", "citadel", "dwellingLvl4", "marketplace", "mageGuild1",
	"dwellingLvl5", "tavern", "castle", "dwellingLvl6", "capitol", "dwellingLvl7"};

bool affordable(const JsonNode & cost, const JsonNode & have)
{
	for(const auto & [resource, amount] : cost.Struct())
		if(have[resource].Integer() < amount.Integer())
			return false;
	return true;
}

std::string shortName(const std::string & key)
{
	auto pos = key.rfind(':');
	return pos == std::string::npos ? key : key.substr(pos + 1);
}

int64_t armySize(const JsonNode & army)
{
	int64_t total = 0;
	for(const auto & stack : army.Vector())
		total += stack["count"].Integer();
	return total;
}

std::string tileKey(const JsonNode & tile)
{
	std::string result;
	for(const auto & coordinate : tile.Vector())
		result += std::to_string(coordinate.Integer()) + "_";
	return result;
}

JsonNode moveAction(const JsonNode & hero, const JsonNode & to)
{
	JsonNode action;
	action["type"].String() = "move";
	action["hero"].Integer() = hero["id"].Integer();
	action["to"] = to;
	return action;
}
}

bool ScriptedPolicy::once(const std::string & key)
{
	return tried.insert(key).second;
}

const JsonNode * ScriptedPolicy::pickTarget(const JsonNode & hero, const JsonNode & objects, const std::string & me) const
{
	const JsonNode * best = nullptr;
	double bestCost = 0;
	const std::string heroKey = std::to_string(hero["id"].Integer());
	const int64_t army = armySize(hero["army"]);
	for(const auto & object : objects.Vector())
	{
		const JsonNode & reach = object["reach"][heroKey];
		if(reach.isNull() || reach["turns"].Integer() > 1)
			continue;
		if(doneObjects.count(object["id"].Integer()))
			continue;
		const std::string & kind = object["type"].String();
		const std::string & owner = object["owner"].String();
		bool wanted = WANTED_ONCE.count(kind) || WANTED_WEEKLY.count(kind)
			|| (WANTED_TO_FLAG.count(kind) && owner != me)
			|| (kind == "hero" && owner != me && owner != "neutral" && army > 60)
			|| (kind == "monster" && army > 40);
		if(!wanted)
			continue;
		if(!best || reach["cost"].Float() < bestCost)
		{
			best = &object;
			bestCost = reach["cost"].Float();
		}
	}
	return best;
}

JsonNode ScriptedPolicy::chooseAction(const JsonNode & state)
{
	if(state["day"].Integer() != day)
	{
		day = state["day"].Integer();
		tried.clear();
	}

	const std::string me = state["player"].String();
	const JsonNode & resources = state["resources"];

	for(const auto & town : state["towns"].Vector())
	{
		const int64_t townID = town["id"].Integer();
		if(!town["built_today"].Bool())
		{
			std::map<std::string, const JsonNode *> options;
			for(const auto & building : town["can_build"].Vector())
				if(affordable(building["cost"], resources))
					options[shortName(building["name"].String())] = &building;
			for(const auto & name : BUILD_PRIORITY)
			{
				auto it = options.find(name);
				if(it == options.end())
					continue;
				const int64_t buildingID = (*it->second)["id"].Integer();
				if(once("build:" + std::to_string(townID) + ":" + std::to_string(buildingID)))
				{
					JsonNode action;
					action["type"].String() = "build";
					action["town"].Integer() = townID;
					action["building"].Integer() = buildingID;
					return action;
				}
			}
		}

		std::vector<const JsonNode *> offers;
		for(const auto & offer : town["recruit"].Vector())
			offers.push_back(&offer);
		std::stable_sort(offers.begin(), offers.end(), [](const JsonNode * a, const JsonNode * b){ return (*a)["level"].Integer() > (*b)["level"].Integer(); });
		for(const auto * offer : offers)
		{
			if((*offer)["available"].Integer() <= 0 || !affordable((*offer)["cost"], resources))
				continue;
			const int64_t creature = (*offer)["creature_id"].Integer();
			if(once("recruit:" + std::to_string(townID) + ":" + std::to_string(creature) + ":" + std::to_string((*offer)["available"].Integer())))
			{
				JsonNode action;
				action["type"].String() = "recruit";
				action["town"].Integer() = townID;
				action["creature"].Integer() = creature;
				action["amount"].Integer() = (*offer)["available"].Integer();
				return action;
			}
		}
	}

	const auto & towns = state["towns"].Vector();
	const auto & heroes = state["heroes"].Vector();
	auto hasTavern = [](const JsonNode & town)
	{
		for(const auto & building : town["built"].Vector())
			if(shortName(building.String()) == "tavern")
				return true;
		return false;
	};
	if(!towns.empty() && heroes.size() < 3 && resources["gold"].Integer() >= 4000 && towns.front()["visiting_hero"].Integer() == -1 && hasTavern(towns.front()))
	{
		if(once("recruit_hero:" + std::to_string(towns.front()["id"].Integer())))
		{
			JsonNode action;
			action["type"].String() = "recruit_hero";
			action["town"].Integer() = towns.front()["id"].Integer();
			return action;
		}
	}

	std::map<int64_t, const JsonNode *> townsByID;
	for(const auto & town : towns)
		townsByID[town["id"].Integer()] = &town;
	for(const auto & hero : heroes)
	{
		auto town = townsByID.find(hero["in_town"].Integer());
		if(town == townsByID.end() || (*town->second)["garrison"].Vector().empty())
			continue;
		if(once("transfer_army:" + std::to_string(town->first) + ":" + std::to_string(hero["id"].Integer())))
		{
			JsonNode action;
			action["type"].String() = "transfer_army";
			action["town"].Integer() = town->first;
			action["hero"].Integer() = hero["id"].Integer();
			return action;
		}
	}

	std::vector<const JsonNode *> heroesByMovement;
	for(const auto & hero : heroes)
		heroesByMovement.push_back(&hero);
	std::stable_sort(heroesByMovement.begin(), heroesByMovement.end(), [](const JsonNode * a, const JsonNode * b){ return (*a)["movement"].Integer() > (*b)["movement"].Integer(); });

	int64_t garrison = 0;
	for(const auto & town : towns)
		garrison += armySize(town["garrison"]);

	for(const auto * heroPtr : heroesByMovement)
	{
		const JsonNode & hero = *heroPtr;
		if(hero["movement"].Integer() <= 0)
			continue;
		const std::string heroKey = std::to_string(hero["id"].Integer());

		// Go home to collect troops waiting in the garrison
		if(garrison >= std::max<int64_t>(10, armySize(hero["army"]) / 2))
		{
			for(const auto & town : towns)
			{
				const JsonNode * reach = nullptr;
				for(const auto & object : state["objects"].Vector())
					if(object["id"].Integer() == town["id"].Integer())
						reach = &object["reach"][heroKey];
				if(reach && !reach->isNull() && (*reach)["turns"].Integer() == 0 && !town["garrison"].Vector().empty())
					if(once("home:" + heroKey + ":" + std::to_string(town["id"].Integer())))
						return moveAction(hero, town["pos"]);
			}
		}

		if(const JsonNode * target = pickTarget(hero, state["objects"], me))
		{
			if(once("move:" + heroKey + ":" + std::to_string((*target)["id"].Integer())))
			{
				if(WANTED_ONCE.count((*target)["type"].String()))
					doneObjects.insert((*target)["id"].Integer());
				JsonNode action = moveAction(hero, (*target)["pos"]);
				action["target"].Integer() = (*target)["id"].Integer();
				return action;
			}
		}

		for(const auto & spot : hero["frontier"].Vector())
			if(once("explore:" + heroKey + ":" + tileKey(spot["pos"])))
				return moveAction(hero, spot["pos"]);

		// Nothing left on this landmass: take a visible boat
		if(!hero["in_boat"].Bool())
		{
			const JsonNode * boat = nullptr;
			for(const auto & object : state["objects"].Vector())
			{
				const JsonNode & reach = object["reach"][heroKey];
				if(object["type"].String() != "boat" || reach.isNull() || reach["turns"].Integer() != 0)
					continue;
				if(!boat || reach["cost"].Float() < (*boat)["reach"][heroKey]["cost"].Float())
					boat = &object;
			}
			if(boat && once("boat:" + heroKey + ":" + std::to_string((*boat)["id"].Integer())))
				return moveAction(hero, (*boat)["pos"]);
		}
	}

	JsonNode endTurn;
	endTurn["type"].String() = "end_turn";
	return endTurn;
}
