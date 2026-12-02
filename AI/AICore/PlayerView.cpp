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

#include "../../lib/CCreatureHandler.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/IGameSettings.h"
#include "../../lib/callback/CCallback.h"
#include "../../lib/entities/building/CBuilding.h"
#include "../../lib/entities/faction/CTown.h"
#include "../../lib/entities/hero/CHero.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/CGTownInstance.h"
#include "../../lib/pathfinder/CGPathNode.h"
#include "../../lib/pathfinder/PathfinderCache.h"
#include "../../lib/texts/MetaString.h"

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

	// Exploration hints: cheapest tiles each hero can reach (today or tomorrow) that border unexplored fog
	int3 mapDims = cc.getMapSize();
	for(size_t i = 0; i < heroPaths.size(); ++i)
	{
		const auto & [hero, heroPathsInfo] = heroPaths[i];
		std::vector<std::pair<float, int3>> candidates;
		for(int z = 0; z < mapDims.z; ++z)
		for(int x = 0; x < mapDims.x; ++x)
		for(int y = 0; y < mapDims.y; ++y)
		{
			int3 tile(x, y, z);
			const CGPathNode * node = heroPathsInfo->getPathInfo(tile);
			if(!node || !node->reachable() || node->turns > 1 || tile == hero->visitablePos())
				continue;
			if(node->accessible != EPathAccessibility::ACCESSIBLE)
				continue;
			int hidden = 0;
			for(int dx = -1; dx <= 1; ++dx)
			for(int dy = -1; dy <= 1; ++dy)
			{
				int3 n(x + dx, y + dy, z);
				if(cc.isInTheMap(n) && !cc.isVisible(n))
					++hidden;
			}
			if(hidden > 0)
				candidates.emplace_back(node->cost, tile);
		}
		std::sort(candidates.begin(), candidates.end(), [](const auto & a, const auto & b){ return a.first < b.first; });
		JsonNode frontier;
		frontier.Vector();
		for(size_t c = 0; c < candidates.size() && c < 5; ++c)
		{
			JsonNode entry;
			entry["pos"] = tileToJson(candidates[c].second);
			entry["cost"].Float() = candidates[c].first;
			entry["turns"].Integer() = heroPathsInfo->getPathInfo(candidates[c].second)->turns;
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
			// Army strength (sum of the creatures' AI values) of monsters, heroes, towns and guarded objects
			if(const auto * armed = dynamic_cast<const CArmedInstance *>(obj); armed && armed->stacksCount() > 0)
				entry["strength"].Integer() = static_cast<int64_t>(armed->getArmyStrength());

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
				reach[std::to_string(hero->id.getNum())] = heroReach;
			}
			entry["reach"] = reach;
			state["objects"].Vector().push_back(entry);
		}
	}

	return state;
}
}
