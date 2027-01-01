/*
 * VisitActivities.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "VisitActivities.h"

#include "../../lib/gameState/CGameState.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/CGPandoraBox.h"
#include "../../lib/mapObjects/CGTownInstance.h"
#include "../../lib/mapObjects/TownBuildingInstance.h"
#include "../../lib/networkPacks/PacksForClient.h"
#include "../CGameHandler.h"
#include "../processors/TurnOrderProcessor.h"
#include "../processors/NewTurnProcessor.h"
#include "ActivityProcessor.h"

#include <vcmi/scripting/MapEventDispatcher.h>

ObjectInteractionActivity::ObjectInteractionActivity(CGameHandler * owner, const CGHeroInstance * Hero, ActivityType type)
	: Activity(owner, type)
	, visitingHero(Hero->id)
{
	addPlayer(Hero->tempOwner);
}

ObjectInteractionActivity::ObjectInteractionActivity(CGameHandler * owner, ActivityType type)
	: Activity(owner, type)
{
}

bool ObjectInteractionActivity::blocksPack(const CPackForServer * pack) const
{
	// All packs are blocked during the visit, except answers to questions, which may have
	// been asked by an activity that was since removed or buried. Blocking those would
	// leave client and server waiting for each other.
	return blockAllButReply(pack);
}

std::string ObjectInteractionActivity::toString() const
{
	if(visitState.isNull())
		return Activity::toString();

	return Activity::toString() + " [state " + visitState.toCompactString() + "]";
}

MapObjectVisitActivity::MapObjectVisitActivity(CGameHandler * owner, const CGObjectInstance * Obj, const CGHeroInstance * Hero)
	: ObjectInteractionActivity(owner, Hero, TYPE)
	, visitedObject(Obj->id)
	, removeObjectAfterVisit(false)
{
}

MapObjectVisitActivity::MapObjectVisitActivity(CGameHandler * owner)
	: ObjectInteractionActivity(owner, TYPE)
	, removeObjectAfterVisit(false)
{
}

StepResult MapObjectVisitActivity::advance()
{
	if(started)
		return StepResult::Done;

	started = true;
	startVisit();
	return StepResult::Continue;
}

void MapObjectVisitActivity::notifyVisitStarted() const
{
	HeroVisit hv;
	hv.objId = visitedObject;
	hv.heroId = visitingHero;
	hv.player = getPlayers().front();
	hv.starting = true;
	gh->sendAndApply(hv);
}

void MapObjectVisitActivity::startVisit()
{
	const auto * object = gh->gameInfo().getObj(visitedObject);
	const auto * hero = gh->gameState().getHero(visitingHero);

	if(!object || !hero)
		throw std::runtime_error("Visit started without its object or hero");

	notifyVisitStarted();

	// The object continues from here. A dialog or battle that it starts is pushed on top
	// of this routine, which resumes once that child is done.
	object->onVisitStarted(*gh);
	std::string scriptHandler = object->getVisitScriptHandler();
	auto * dispatcher = gh->gameState().getMapEventDispatcher();

	if(!scriptHandler.empty() && dispatcher)
	{
		// the script replaces onHeroVisit, which is where an event checks who may trigger it.
		// "Remove after visit" is not applied - map scripts remove the event themselves, often only on success
		const auto * event = dynamic_cast<const CGEvent *>(object);
		if(event && !event->isActivatableBy(hero))
			return;

		gh->runScriptedEvent(*dispatcher, hero->getOwner(), hero->id,
			[&](scripting::MapEventDispatcher & d){ return d.onObjectVisit(*gh, scriptHandler, object, hero); });
	}
	else
	{
		object->onHeroVisit(*gh, hero);
	}
}

void MapObjectVisitActivity::onChildCompleted(const ActivityPtr & child)
{
	const auto * object = gh->gameInfo().tryGetObj(visitedObject);
	const auto * hero = gh->gameState().getHero(visitingHero);

	// The object may have been removed by the visit itself. A dead hero is passed on
	// intentionally: objects such as CGCreature handle a battle won by the defender
	// and check the battle result instead of the hero.
	if(object)
		child->notifyObjectAboutRemoval(object, hero, std::exchange(visitState, {}));
}

void MapObjectVisitActivity::onAdded()
{
	owner->registerVisit(this);
}

void MapObjectVisitActivity::onLoaded()
{
	onAdded();
	notifyVisitStarted();
}

void MapObjectVisitActivity::onRemoval()
{
	owner->unregisterVisit(this);

	gh->objectVisitEnded(visitingHero, getPlayers().front());

	if(removeObjectAfterVisit)
		gh->removeObject(gh->gameState().getObjInstance(visitedObject), getPlayers().front());
}

TownBuildingVisitActivity::TownBuildingVisitActivity(CGameHandler * owner, const CGTownInstance * Obj, std::vector<const CGHeroInstance *> heroes, std::vector<BuildingID> buildingToVisit)
	: ObjectInteractionActivity(owner, heroes.front(), TYPE)
	, town(Obj->id)
{
	for (const auto * hero : heroes)
		for (const auto & building : buildingToVisit)
			visits.push_back({ hero->id, building });
}

TownBuildingVisitActivity::TownBuildingVisitActivity(CGameHandler * owner)
	: ObjectInteractionActivity(owner, TYPE)
{
}

void TownBuildingVisitActivity::onChildCompleted(const ActivityPtr & child)
{
	const auto * visitedTown = gh->gameInfo().getTown(town);
	const auto * hero = gh->gameState().getHero(visitingHero);

	// The town may have changed owner or the hero may have died in the meantime
	if(!visitedTown)
		return;

	// Activities are started by the building, not by the town - except before the first
	// building is reached, since the town queues its building visits and only then opens
	// its own dialogs, which end up above this routine
	const IObjectInterface * reportTo = visitedTown;

	auto building = visitedTown->rewardableBuildings.find(visitedBuilding);
	if(building != visitedTown->rewardableBuildings.end())
		reportTo = building->second.get();

	child->notifyObjectAboutRemoval(reportTo, hero, std::exchange(visitState, {}));
}

StepResult TownBuildingVisitActivity::advance()
{
	if(cursor >= visits.size())
		return StepResult::Done;

	const auto & visit = visits.at(cursor++);

	const auto * visitedTown = gh->gameInfo().getTown(town);
	const auto * hero = gh->gameState().getHero(visit.hero);

	// Either may be gone if an earlier building started a battle. Skip this pair and
	// continue with the remaining buildings.
	if(!visitedTown || !hero)
		return StepResult::Continue;

	auto building = visitedTown->rewardableBuildings.find(visit.building);
	if(building == visitedTown->rewardableBuildings.end())
		return StepResult::Continue;

	visitingHero = visit.hero;
	visitedBuilding = visit.building;
	building->second->onHeroVisit(*gh, hero);

	return StepResult::Continue;
}

TownVisitActivity::TownVisitActivity(CGameHandler * owner, const CGTownInstance * Obj, const std::vector<const CGHeroInstance *> & visitors)
	: ObjectInteractionActivity(owner, visitors.front(), TYPE)
	, town(Obj->id)
{
	for(const auto * hero : visitors)
		heroes.push_back(hero->id);
}

TownVisitActivity::TownVisitActivity(CGameHandler * owner)
	: ObjectInteractionActivity(owner, TYPE)
{
}

StepResult TownVisitActivity::advance()
{
	if(cursor >= heroes.size())
		return StepResult::Done;

	const auto * visitedTown = gh->gameInfo().getTown(town);
	const auto * hero = gh->gameState().getHero(heroes.at(cursor++));

	// Either may be gone, e.g. due to actions of another player during simultaneous turns
	if(!visitedTown || !hero || hero->getVisitedTown() != visitedTown)
		return StepResult::Continue;

	visitingHero = hero->id;
	visitedTown->onHeroVisit(*gh, hero);
	return StepResult::Continue;
}

void TownVisitActivity::onChildCompleted(const ActivityPtr & child)
{
	const auto * visitedTown = gh->gameInfo().getTown(town);
	const auto * hero = gh->gameState().getHero(visitingHero);

	if(visitedTown && hero)
		child->notifyObjectAboutRemoval(visitedTown, hero, std::exchange(visitState, {}));
}

TurnStartRoutine::TurnStartRoutine(CGameHandler * owner, PlayerColor player, ActivityPtr turnPause)
	: Activity(owner, TYPE)
	, turnPause(std::move(turnPause))
{
	addPlayer(player);
}

TurnStartRoutine::TurnStartRoutine(CGameHandler * owner)
	: Activity(owner, TYPE)
{
}

StepResult TurnStartRoutine::advance()
{
	if(turnPause)
	{
		owner->addActivity(std::exchange(turnPause, nullptr));
		return StepResult::Continue;
	}

	if(eventsHandled)
		return StepResult::Done;

	// Set in advance, since advance() is called again after a dialog opened by an event
	eventsHandled = true;
	gh->turnOrder->onTurnStartEventsStarted(getPlayers().front());
	gh->newTurnProcessor->handleTurnStartEvents(getPlayers().front());
	return StepResult::Continue;
}
