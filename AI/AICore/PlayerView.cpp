/*
 * PlayerView.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "PlayerView.h"

#include "AICoreJson.h"
#include "ActionExecutor.h"
#include "GameReference.h"

#include "../../lib/CCreatureHandler.h"
#include "../../lib/CPlayerState.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/IGameSettings.h"
#include "../../lib/callback/CCallback.h"
#include "../../lib/CSkillHandler.h"
#include "../../lib/constants/StringConstants.h"
#include "../../lib/entities/artifact/CArtifact.h"
#include "../../lib/entities/hero/CHeroClass.h"
#include "../../lib/gameState/InfoAboutArmy.h"
#include "../../lib/spells/CSpellHandler.h"
#include "../../lib/entities/building/CBuilding.h"
#include "../../lib/entities/faction/CTown.h"
#include "../../lib/entities/hero/CHero.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/CGTownInstance.h"
#include "../../lib/mapObjects/IOwnableObject.h"
#include "../../lib/mapping/CMapHeader.h"
#include "../../lib/pathfinder/CGPathNode.h"
#include "../../lib/pathfinder/PathfinderCache.h"
#include "../../lib/texts/MetaString.h"

#include <numbers>

namespace AICore
{
PlayerView::PlayerView(CCallback & cc, PathfinderCache & paths)
	: cc(cc)
	, paths(paths)
{
}

JsonNode PlayerView::describeHero(const CGHeroInstance * hero) const
{
	JsonNode result;
	result["id"].Integer() = hero->id.getNum();
	result["name"].String() = hero->getHeroType()->getNameTranslated();
	result["type"].String() = hero->getHeroType()->getJsonKey();
	result["pos"] = tileToJson(hero->visitablePos());
	result["movement"].Integer() = hero->movementPointsRemaining();
	result["mana"].Integer() = hero->mana;
	result["level"].Integer() = hero->level;
	result["experience"].Integer() = hero->exp;
	result["army"] = armyToJson(*hero);
	result["strength"].Integer() = static_cast<int64_t>(hero->getArmyStrength());
	result["in_town"].Integer() = hero->getVisitedTown() ? hero->getVisitedTown()->id.getNum() : -1;
	result["in_boat"].Bool() = hero->inBoat();
	result["in_garrison"].Bool() = ActionExecutor::inGarrison(hero);

	for(size_t i = 0; i < NPrimarySkill::names.size(); ++i)
		result["primary"][NPrimarySkill::names[i]].Integer() = hero->getPrimSkillLevel(PrimarySkill(static_cast<int>(i)));
	result["skills"].Vector();
	for(const auto & [skill, level] : hero->secSkills)
	{
		JsonNode entry;
		entry["skill"].String() = skill.toSkill()->getJsonKey();
		entry["level"].String() = NSecondarySkill::levels.at(level);
		result["skills"].Vector().push_back(entry);
	}
	result["spells"].Vector();
	for(const auto & spell : hero->getSpellsInSpellbook())
		result["spells"].Vector().emplace_back(spell.toSpell()->getJsonKey());
	result["artifacts"].Vector();
	for(const auto & [position, slot] : hero->artifactsWorn)
		if(!slot.locked && slot.getArt())
			result["artifacts"].Vector().emplace_back(slot.getArt()->getType()->getJsonKey());
	return result;
}

JsonNode PlayerView::describeTown(const CGTownInstance * town) const
{
	JsonNode result;
	result["id"].Integer() = town->id.getNum();
	result["name"].String() = town->getObjectName().toString(LIBRARY->staticTexts());
	result["faction"].String() = town->getFaction()->getJsonKey();
	result["pos"] = tileToJson(town->visitablePos());
	result["built_today"].Bool() = town->built >= cc.getSettings().getInteger(EGameSettings::TOWNS_BUILDINGS_PER_TURN_CAP);
	result["visiting_hero"].Integer() = town->getVisitingHero() ? town->getVisitingHero()->id.getNum() : -1;
	result["garrison_hero"].Integer() = town->getGarrisonHero() ? town->getGarrisonHero()->id.getNum() : -1;
	result["has_shipyard"].Bool() = town->hasBuilt(BuildingID::SHIPYARD);
	result["garrison"] = armyToJson(*town);
	result["garrison_strength"].Integer() = static_cast<int64_t>(town->getArmyStrength());

	const std::string hireProblem = ActionExecutor::hireHeroProblem(cc, town);
	result["hire_hero"].String() = hireProblem.empty() ? "possible" : hireProblem;

	result["built"].Vector();
	for(const auto & buildingID : town->getBuildings())
	{
		auto it = town->getTown()->buildings.find(buildingID);
		if(it != town->getTown()->buildings.end())
			result["built"].Vector().emplace_back(it->second->getJsonKey());
	}

	result["can_build"].Vector();
	for(const auto & [buildingID, building] : town->getTown()->buildings)
	{
		if(town->hasBuilt(buildingID))
			continue;
		if(!ActionExecutor::canBuildNow(cc, town, buildingID))
			continue;
		JsonNode entry;
		entry["id"].Integer() = buildingID.getNum();
		entry["name"].String() = building->getJsonKey();
		entry["cost"] = resourcesToJson(building->resources);
		// Effects that are plain numbers: daily income it adds (an upgrade replaces what it upgrades), the creatures a dwelling adds per week
		TResources income = building->produce;
		if(building->upgrade != BuildingID::NONE)
			if(auto upgraded = town->getTown()->buildings.find(building->upgrade); upgraded != town->getTown()->buildings.end())
				income -= upgraded->second->produce;
		if(income.nonZero())
			entry["income_change"] = resourcesToJson(income);
		if(const auto * creature = GameReference::dwellingCreature(*town, buildingID))
		{
			entry["dwelling"]["creature"].String() = creature->getJsonKey();
			entry["dwelling"]["growth"].Integer() = creature->getGrowth();
			// lets the town recruit the upgraded creature; growth is the level's
			entry["dwelling"]["upgrade"].Bool() = BuildingID::getUpgradeNoFromDwelling(buildingID) > 0;
		}
		result["can_build"].Vector().push_back(entry);
	}

	result["recruit"].Vector();
	for(size_t level = 0; level < town->creatures.size(); ++level)
	{
		const auto & [available, creatureIDs] = town->creatures[level];
		if(creatureIDs.empty())
			continue;
		for(const auto & creatureID : creatureIDs)
		{
			const auto * creature = creatureID.toCreature();
			JsonNode entry;
			entry["level"].Integer() = static_cast<int64_t>(level);
			entry["creature"].String() = creature->getJsonKey();
			entry["creature_id"].Integer() = creatureID.getNum();
			entry["available"].Integer() = available;
			entry["cost"] = resourcesToJson(creature->getFullRecruitCost());
			entry["ai_value"].Integer() = creature->getAIValue(); // per creature, the unit of "strength"
			result["recruit"].Vector().push_back(entry);
		}
	}
	return result;
}

JsonNode PlayerView::describeState(const JsonNode & lastResult) const
{
	const PlayerColor playerID = *cc.getPlayerID();

	JsonNode state;
	state["type"].String() = "state";
	state["player"].String() = playerID.toString();
	state["day"].Integer() = cc.getCalendar().getCurrentDay();
	state["resources"] = resourcesToJson(cc.getResourceAmount());
	if(!lastResult.isNull())
		state["last_result"] = lastResult;

	const PlayerState * me = cc.getPlayerState(playerID);
	ResourceSet income;
	for(const auto * object : me->getOwnedObjects())
		if(const auto * ownable = object->asOwnable())
			income += ownable->dailyIncome();
	state["income"] = resourcesToJson(income);
	state["days_without_town"].Integer() = me->daysWithoutCastle.value_or(0);
	state["game"] = describeGame();

	auto heroes = cc.getHeroesInfo();
	state["heroes"].Vector();
	for(const auto * hero : heroes)
		state["heroes"].Vector().push_back(describeHero(hero));

	state["towns"].Vector();
	for(const auto * town : cc.getTownsInfo())
		state["towns"].Vector().push_back(describeTown(town));

	// Paths are computed once per hero and reused for every object below
	std::vector<std::pair<const CGHeroInstance *, std::shared_ptr<const CPathsInfo>>> heroPaths;
	for(const auto * hero : heroes)
		heroPaths.emplace_back(hero, paths.getPathsInfo(hero));

	// Exploration hints: per hero and per compass direction, the cheapest tile within 3 days that borders
	// unexplored fog, with how many unexplored tiles lie around it
	static const std::array<std::string, 8> DIRECTIONS = {"east", "southeast", "south", "southwest", "west", "northwest", "north", "northeast"};
	int3 mapDims = cc.getMapSize();
	auto hiddenAround = [&](const int3 & tile, int radius)
	{
		int hidden = 0;
		for(int dx = -radius; dx <= radius; ++dx)
		for(int dy = -radius; dy <= radius; ++dy)
		{
			int3 n(tile.x + dx, tile.y + dy, tile.z);
			if(cc.isInTheMap(n) && !cc.isVisible(n))
				++hidden;
		}
		return hidden;
	};
	for(size_t i = 0; i < heroPaths.size(); ++i)
	{
		const auto & [hero, heroPathsInfo] = heroPaths[i];
		const int3 from = hero->visitablePos();
		std::map<std::pair<int, size_t>, std::pair<float, int3>> best; // (level, direction) -> cheapest tile
		for(int z = 0; z < mapDims.z; ++z)
		for(int x = 0; x < mapDims.x; ++x)
		for(int y = 0; y < mapDims.y; ++y)
		{
			int3 tile(x, y, z);
			const CGPathNode * node = heroPathsInfo->getPathInfo(tile);
			if(!node || !node->reachable() || node->turns > 3 || tile == from)
				continue;
			if(node->accessible != EPathAccessibility::ACCESSIBLE || hiddenAround(tile, 1) == 0)
				continue;
			const double angle = std::atan2(static_cast<double>(tile.y - from.y), static_cast<double>(tile.x - from.x));
			const auto direction = static_cast<size_t>(std::lround(angle / (std::numbers::pi / 4) + 8)) % 8;
			auto key = std::make_pair(z, direction);
			auto it = best.find(key);
			if(it == best.end() || node->cost < it->second.first)
				best[key] = {node->cost, tile};
		}
		std::vector<std::pair<float, std::pair<size_t, int3>>> spots;
		for(const auto & [key, value] : best)
			spots.push_back({value.first, {key.second, value.second}});
		std::sort(spots.begin(), spots.end(), [](const auto & a, const auto & b){ return a.first < b.first; });
		JsonNode frontier;
		frontier.Vector();
		for(const auto & [cost, spot] : spots)
		{
			const auto & [direction, tile] = spot;
			JsonNode entry;
			entry["pos"] = tileToJson(tile);
			entry["cost"].Float() = cost;
			entry["turns"].Integer() = heroPathsInfo->getPathInfo(tile)->turns;
			entry["movement_left"].Integer() = heroPathsInfo->getPathInfo(tile)->moveRemains;
			entry["direction"].String() = tile.z != from.z ? "other level, " + DIRECTIONS[direction] : DIRECTIONS[direction];
			entry["unexplored"].Integer() = hiddenAround(tile, 3);
			frontier.Vector().push_back(entry);
		}
		state["heroes"].Vector()[i]["frontier"] = frontier;
	}

	// Every visible visitable object, with how far each of our heroes is from it
	state["objects"].Vector();
	std::set<ObjectInstanceID> seen;
	for(int z = 0; z < mapDims.z; ++z)
	for(int x = 0; x < mapDims.x; ++x)
	for(int y = 0; y < mapDims.y; ++y)
	{
		int3 tile(x, y, z);
		if(!cc.isVisible(tile))
			continue;
		for(const auto * obj : cc.getVisitableObjs(tile))
		{
			if(!obj || !seen.insert(obj->id).second)
				continue;
			if(obj->visitablePos() != tile)
				continue;

			JsonNode entry;
			entry["id"].Integer() = obj->id.getNum();
			entry["type"].String() = obj->getTypeName();
			entry["subtype"].String() = obj->getSubtypeName();
			entry["pos"] = tileToJson(tile);
			entry["owner"].String() = obj->getOwner().isValidPlayer() ? obj->getOwner().toString() : "neutral";
			if(obj->getOwner() != playerID && obj->wasVisited(playerID))
				entry["visited"].Bool() = true;
			// Army strength (sum of the creatures' AI values) of monsters, heroes, towns and guarded objects
			if(const auto * armed = dynamic_cast<const CArmedInstance *>(obj); armed && armed->stacksCount() > 0)
				entry["strength"].Integer() = static_cast<int64_t>(armed->getArmyStrength());
			if(obj->getOwner() != playerID)
				describeOtherArmy(obj, entry);

			JsonNode reach;
			reach.Struct();
			for(const auto & [hero, heroPathsInfo] : heroPaths)
			{
				const CGPathNode * node = heroPathsInfo->getPathInfo(tile);
				if(!node || !node->reachable() || hero->visitablePos() == tile)
					continue;
				JsonNode heroReach;
				heroReach["turns"].Integer() = node->turns;
				heroReach["cost"].Float() = node->cost;
				heroReach["movement_left"].Integer() = node->moveRemains; // on arrival, in the day the hero arrives
				reach[std::to_string(hero->id.getNum())] = heroReach;
			}
			entry["reach"] = reach;
			state["objects"].Vector().push_back(entry);
		}
	}

	return state;
}

void PlayerView::describeOtherArmy(const CGObjectInstance * obj, JsonNode & entry) const
{
	// What a player sees of the army in the game's windows; its strength is estimated from the same view
	std::optional<ArmyDescriptor> army;
	if(obj->ID == Obj::HERO)
	{
		InfoAboutHero info;
		if(cc.getHeroInfo(obj, info))
		{
			army = info.army;
			if(info.hclass)
				entry["hero_class"].String() = info.hclass->getJsonKey();
			if(info.details)
				for(size_t i = 0; i < NPrimarySkill::names.size() && i < info.details->primskills.size(); ++i)
					entry["primary"][NPrimarySkill::names[i]].Integer() = info.details->primskills[i];
		}
	}
	else if(obj->ID == Obj::TOWN || obj->ID == Obj::GARRISON || obj->ID == Obj::GARRISON2)
	{
		InfoAboutTown info;
		if(cc.getTownInfo(obj, info))
			army = info.army;
	}
	else if(obj->ID == Obj::MONSTER)
		army = ArmyDescriptor(dynamic_cast<const CArmedInstance *>(obj), false);

	if(!army)
		return;
	entry["army"] = armyDescriptorToJson(*army);
	if(!army->empty())
		entry["strength"].Integer() = army->getStrength();
}

JsonNode PlayerView::describeGame() const
{
	const PlayerColor playerID = *cc.getPlayerID();
	const CMapHeader * header = cc.getMapHeader();

	JsonNode game;
	game["map_size"].String() = std::to_string(header->width) + "x" + std::to_string(header->height) + (header->levels() > 1 ? ", " + std::to_string(header->levels()) + " levels" : "");
	game["victory"].String() = header->victoryMessage.toString(LIBRARY->staticTexts());
	game["defeat"].String() = header->defeatMessage.toString(LIBRARY->staticTexts());
	for(const auto & event : header->triggeredEvents)
	{
		if(event.effect.type != EventEffect::DEFEAT)
			continue;
		event.trigger.morph([&](const EventCondition & condition) -> EventExpression::Variant
		{
			if(condition.condition == EventCondition::DAYS_WITHOUT_TOWN)
				game["days_without_town_limit"].Integer() = condition.value;
			return condition;
		});
	}

	game["enemies"].Vector();
	game["allies"].Vector();
	for(const auto & color : PlayerColor::ALL_PLAYERS())
	{
		if(color == playerID || cc.getPlayerStatus(color) != EPlayerStatus::INGAME)
			continue;
		const bool ally = cc.getPlayerRelations(playerID, color) != PlayerRelations::ENEMIES;
		game[ally ? "allies" : "enemies"].Vector().emplace_back(color.toString());
	}

	// Same variable the server reads to end the game with no winner (see CGameHandler::endGameIfDayCapReached)
	if(const char * maxDays = std::getenv("VCMI_MAX_DAYS"); maxDays && std::atoi(maxDays) > 0)
		game["day_limit"].Integer() = std::atoi(maxDays);

	game["hero_cap"].Integer() = cc.getSettings().getInteger(EGameSettings::HEROES_PER_PLAYER_ON_MAP_CAP);
	game["hero_cost"].Integer() = GameConstants::HERO_GOLD_COST;
	game["buildings_per_day"].Integer() = cc.getSettings().getInteger(EGameSettings::TOWNS_BUILDINGS_PER_TURN_CAP);
	return game;
}
}
