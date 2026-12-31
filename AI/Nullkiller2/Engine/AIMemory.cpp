/*
* AIMemory.cpp, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/
#include "../StdInc.h"

#include "AIMemory.h"

#include "../../../lib/json/JsonNode.h"

namespace NK2AI
{

void AIMemory::removeFromMemory(const CGObjectInstance * obj)
{
	vstd::erase_if_present(visitableObjs, obj->id);
	vstd::erase_if_present(alreadyVisited, obj->id);

	//TODO: Find better way to handle hero boat removal
	if(const auto * hero = dynamic_cast<const CGHeroInstance *>(obj))
	{
		removeOneWayPortalHero(hero->id);

		if(hero->inBoat())
		{
			vstd::erase_if_present(visitableObjs, hero->getBoat()->id);
			vstd::erase_if_present(alreadyVisited, hero->getBoat()->id);
		}
	}
	else
	{
		removeOneWayPortalObject(obj->id);
	}
}

void AIMemory::removeFromMemory(const ObjectIdRef obj)
{
	auto matchesId = [&](const ObjectInstanceID & objId) -> bool
	{
		return objId == obj.id;
	};

	vstd::erase_if(visitableObjs, matchesId);
	vstd::erase_if(alreadyVisited, matchesId);
	removeOneWayPortalHero(obj.id);
	removeOneWayPortalObject(obj.id);
}

void AIMemory::addSubterraneanGate(const CGObjectInstance * entrance, const CGObjectInstance * exit)
{
	knownSubterraneanGates[entrance] = exit;
	knownSubterraneanGates[exit] = entrance;

	logAi->trace("Found a pair of subterranean gates between %s and %s!", entrance->visitablePos().toString(), exit->visitablePos().toString());
}

void AIMemory::addVisitableObject(const CGObjectInstance * obj)
{
	visitableObjs.insert(obj->id);

	// All teleport objects seen automatically assigned to appropriate channels
	if(const auto * const teleportObj = dynamic_cast<const CGTeleport *>(obj))
	{
		CGTeleport::addToChannel(knownTeleportChannels, teleportObj);
	}
}

void AIMemory::markObjectVisited(const CGObjectInstance * obj)
{
	if(!obj)
		return;

	// TODO: maybe this logic belongs to CaptureObjects::shouldVisit
	if(const auto * rewardable = dynamic_cast<const CRewardableObject *>(obj))
	{
		if(rewardable->configuration.getVisitMode() == Rewardable::VISIT_HERO) //we may want to visit it with another hero
			return;

		if(rewardable->configuration.getVisitMode() == Rewardable::VISIT_BONUS) //or another time
			return;
	}

	if(obj->ID == Obj::MONSTER)
		return;

	// first visit only reveals the quest, the object stays a target until the quest is completed
	// unless its condition is hidden in the map script, then there is no way to tell when to return
	if(obj->asQuestSource() && obj->getVisitScriptHandler().empty())
		return;

	alreadyVisited.insert(obj->id);
}

void AIMemory::markObjectUnvisited(const CGObjectInstance * obj)
{
	vstd::erase_if_present(alreadyVisited, obj->id);
}

bool AIMemory::wasVisited(const CGObjectInstance * obj) const
{
	return vstd::contains(alreadyVisited, obj->id);
}

void AIMemory::removeInvisibleOrDeletedObjects(const CCallback & cc)
{
	auto shouldBeErased = [&](const ObjectInstanceID objId) -> bool
	{
		return !cc.tryGetObj(objId);
	};

	vstd::erase_if(visitableObjs, shouldBeErased);
	vstd::erase_if(alreadyVisited, shouldBeErased);
}

bool AIMemory::reserveOneWayPortal(ObjectInstanceID entrance, ObjectInstanceID hero)
{
	const auto reservation = oneWayPortalReservations.find(entrance);
	if(reservation != oneWayPortalReservations.end() && reservation->second != hero)
		return false;

	oneWayPortalReservations[entrance] = hero;
	logAi->debug("Reserved one-way portal %d for hero %d", entrance.getNum(), hero.getNum());
	return true;
}

void AIMemory::clearOneWayPortalReservation(ObjectInstanceID entrance)
{
	if(oneWayPortalReservations.erase(entrance))
		logAi->debug("Cleared reservation for one-way portal %d", entrance.getNum());
}

std::optional<ObjectInstanceID> AIMemory::getOneWayPortalReservation(ObjectInstanceID entrance) const
{
	const auto reservation = oneWayPortalReservations.find(entrance);
	if(reservation == oneWayPortalReservations.end())
		return std::nullopt;

	return reservation->second;
}

void AIMemory::recordOneWayPortalTraversal(ObjectInstanceID entrance, ObjectInstanceID exit, ObjectInstanceID hero, int day)
{
	clearOneWayPortalReservation(entrance);
	oneWayPortalLastTraversalDay[entrance] = day;
	oneWayPortalJourneys[hero] = {entrance, exit};
	oneWayPortalUnreturnedEntrances[hero].insert(entrance);

	logAi->info(
		"One-way portal probe: hero %d traveled from entrance %d to actual exit %d",
		hero.getNum(),
		entrance.getNum(),
		exit.getNum());
}

bool AIMemory::wasOneWayPortalProbed(ObjectInstanceID entrance) const
{
	return vstd::contains(oneWayPortalLastTraversalDay, entrance);
}

bool AIMemory::wasOneWayPortalProbedToday(ObjectInstanceID entrance, int day) const
{
	const auto traversal = oneWayPortalLastTraversalDay.find(entrance);
	return traversal != oneWayPortalLastTraversalDay.end() && traversal->second == day;
}

void AIMemory::markOneWayPortalBlocked(ObjectInstanceID entrance, int day)
{
	oneWayPortalBlockedDay[entrance] = day;
}

bool AIMemory::isOneWayPortalBlocked(ObjectInstanceID entrance, int day) const
{
	const auto blocked = oneWayPortalBlockedDay.find(entrance);
	return blocked != oneWayPortalBlockedDay.end() && blocked->second == day;
}

bool AIMemory::hasKnownOneWayPortalReturn(ObjectInstanceID entrance) const
{
	return vstd::contains(oneWayPortalsWithKnownReturn, entrance);
}

bool AIMemory::hasActiveOneWayPortalJourney(ObjectInstanceID entrance) const
{
	return vstd::contains_if(oneWayPortalJourneys, [entrance](const auto & journey)
	{
		return journey.second.first == entrance;
	});
}

std::vector<ObjectInstanceID> AIMemory::getUnreturnedOneWayPortalHeroes(ObjectInstanceID entrance) const
{
	std::vector<ObjectInstanceID> result;
	for(const auto & [hero, entrances] : oneWayPortalUnreturnedEntrances)
	{
		if(entrances.contains(entrance))
			result.push_back(hero);
	}
	return result;
}

std::optional<std::pair<ObjectInstanceID, ObjectInstanceID>> AIMemory::getOneWayPortalJourney(ObjectInstanceID hero) const
{
	const auto journey = oneWayPortalJourneys.find(hero);
	if(journey == oneWayPortalJourneys.end())
		return std::nullopt;

	return journey->second;
}

void AIMemory::completeOneWayPortalJourney(ObjectInstanceID hero)
{
	oneWayPortalJourneys.erase(hero);
}

void AIMemory::removeStaleOneWayPortalJourneys(const CCallback & cc)
{
	// a save can predate the hero leaving the exit, or its death during another player's turn
	vstd::erase_if(oneWayPortalJourneys, [&](const auto & journey)
	{
		const auto * hero = cc.getHero(journey.first);
		const auto * exit = cc.tryGetObj(journey.second.second);
		return !hero
			|| hero->getOwner() != cc.getPlayerID()
			|| (exit && hero->visitablePos() != exit->visitablePos());
	});
}

void AIMemory::markOneWayPortalReturn(ObjectInstanceID hero)
{
	const auto unreturned = oneWayPortalUnreturnedEntrances.find(hero);
	if(unreturned == oneWayPortalUnreturnedEntrances.end())
		return;

	for(const auto entrance : unreturned->second)
	{
		oneWayPortalsWithKnownReturn.insert(entrance);
		logAi->info(
			"Hero %d demonstrated a return to an owned town after probing one-way portal %d",
			hero.getNum(),
			entrance.getNum());
	}

	oneWayPortalJourneys.erase(hero);
	oneWayPortalUnreturnedEntrances.erase(unreturned);
}

void AIMemory::removeOneWayPortalHero(ObjectInstanceID hero)
{
	vstd::erase_if(oneWayPortalReservations, [&](const auto & reservation)
	{
		return reservation.second == hero;
	});
	oneWayPortalJourneys.erase(hero);
	oneWayPortalUnreturnedEntrances.erase(hero);
}

void AIMemory::resetOneWayPortalState()
{
	oneWayPortalReservations.clear();
	oneWayPortalLastTraversalDay.clear();
	oneWayPortalBlockedDay.clear();
	oneWayPortalJourneys.clear();
	oneWayPortalUnreturnedEntrances.clear();
	oneWayPortalsWithKnownReturn.clear();
}

void AIMemory::loadOneWayPortalState(const JsonNode & source)
{
	resetOneWayPortalState();

	// state written by another AI version may lack a field, which must not turn into the valid object ID 0
	const auto readObjectId = [](const JsonNode & value) -> std::optional<ObjectInstanceID>
	{
		if(value.getType() != JsonNode::JsonType::DATA_INTEGER || value.Integer() < 0)
			return std::nullopt;

		return ObjectInstanceID(static_cast<int32_t>(value.Integer()));
	};

	const auto loadObjectSet = [&readObjectId](const JsonNode & values, auto & destination)
	{
		for(const auto & value : values.Vector())
		{
			if(const auto object = readObjectId(value))
				destination.insert(*object);
		}
	};

	loadObjectSet(source["returnEntrances"], oneWayPortalsWithKnownReturn);

	for(const auto & value : source["lastTraversals"].Vector())
	{
		if(const auto entrance = readObjectId(value["entrance"]))
			oneWayPortalLastTraversalDay[*entrance] = static_cast<int>(value["day"].Integer());
	}

	for(const auto & value : source["journeys"].Vector())
	{
		const auto hero = readObjectId(value["hero"]);
		const auto entrance = readObjectId(value["entrance"]);
		const auto exit = readObjectId(value["exit"]);
		if(hero && entrance && exit)
			oneWayPortalJourneys[*hero] = {*entrance, *exit};
	}

	for(const auto & value : source["unreturnedEntrances"].Vector())
	{
		if(const auto hero = readObjectId(value["hero"]))
			loadObjectSet(value["entrances"], oneWayPortalUnreturnedEntrances[*hero]);
	}
}

void AIMemory::saveOneWayPortalState(JsonNode & destination) const
{
	destination.clear();

	const auto saveObjectSet = [](JsonNode & target, const auto & values)
	{
		for(const auto object : values)
			target.Vector().emplace_back(object.getNum());
	};

	saveObjectSet(destination["returnEntrances"], oneWayPortalsWithKnownReturn);

	for(const auto & [entrance, day] : oneWayPortalLastTraversalDay)
	{
		JsonNode value;
		value["entrance"].Integer() = entrance.getNum();
		value["day"].Integer() = day;
		destination["lastTraversals"].Vector().push_back(std::move(value));
	}

	for(const auto & [hero, journey] : oneWayPortalJourneys)
	{
		JsonNode value;
		value["hero"].Integer() = hero.getNum();
		value["entrance"].Integer() = journey.first.getNum();
		value["exit"].Integer() = journey.second.getNum();
		destination["journeys"].Vector().push_back(std::move(value));
	}

	for(const auto & [hero, entrances] : oneWayPortalUnreturnedEntrances)
	{
		JsonNode value;
		value["hero"].Integer() = hero.getNum();
		saveObjectSet(value["entrances"], entrances);
		destination["unreturnedEntrances"].Vector().push_back(std::move(value));
	}
}

void AIMemory::rememberHiddenGuard(const int3 & tile, uint64_t strength)
{
	hiddenGuards[tile] = strength;
}

void AIMemory::forgetHiddenGuard(const int3 & tile)
{
	hiddenGuards.erase(tile);
}

uint64_t AIMemory::getHiddenGuardStrength(const int3 & tile) const
{
	const auto guard = hiddenGuards.find(tile);
	return guard != hiddenGuards.end() ? guard->second : 0;
}

void AIMemory::loadHiddenGuards(const JsonNode & source)
{
	hiddenGuards.clear();

	for(const auto & value : source.Vector())
	{
		const int3 tile(value["x"].Integer(), value["y"].Integer(), value["z"].Integer());
		hiddenGuards[tile] = value["strength"].Integer();
	}
}

void AIMemory::saveHiddenGuards(JsonNode & destination) const
{
	destination.clear();

	for(const auto & [tile, strength] : hiddenGuards)
	{
		JsonNode value;
		value["x"].Integer() = tile.x;
		value["y"].Integer() = tile.y;
		value["z"].Integer() = tile.z;
		value["strength"].Integer() = strength;
		destination.Vector().push_back(std::move(value));
	}
}

void AIMemory::removeOneWayPortalObject(ObjectInstanceID object)
{
	oneWayPortalReservations.erase(object);
	oneWayPortalLastTraversalDay.erase(object);
	oneWayPortalBlockedDay.erase(object);
	oneWayPortalsWithKnownReturn.erase(object);

	vstd::erase_if(oneWayPortalJourneys, [&](const auto & journey)
	{
		return journey.second.first == object || journey.second.second == object;
	});
	vstd::erase_if(oneWayPortalUnreturnedEntrances, [&](auto & journey)
	{
		journey.second.erase(object);
		return journey.second.empty();
	});
}

std::vector<const CGObjectInstance *> AIMemory::visitableIdsToObjsVector(const CCallback & cc) const
{
	auto objs = std::vector<const CGObjectInstance *>();
	for(const ObjectInstanceID objId : visitableObjs)
	{
		if(const auto * obj = cc.getObjInstance(objId))
			objs.push_back(obj);
	}
	return objs;
}

std::set<const CGObjectInstance *> AIMemory::visitableIdsToObjsSet(const CCallback & cc) const
{
	auto objs = std::set<const CGObjectInstance *>();
	for(const ObjectInstanceID objId : visitableObjs)
	{
		if(const auto * obj = cc.getObjInstance(objId))
			objs.insert(obj);
	}
	return objs;
}

}
