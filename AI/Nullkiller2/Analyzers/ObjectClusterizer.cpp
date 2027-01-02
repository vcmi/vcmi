/*
* DangerHitMapAnalyzer.cpp, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/
#include "StdInc.h"
#include "ObjectClusterizer.h"
#include "../Goals/ExecuteHeroChain.h"
#include "../AIGateway.h"
#include "../Engine/Nullkiller.h"
#include "../Helpers/DimensionDoorUtils.h"

namespace NK2AI
{

static std::vector<DimensionDoorExpansionReach> getDimensionDoorExpansionReach(
	const std::vector<const CGHeroInstance *> & heroes,
	const int3 & mapSize)
{
	std::vector<DimensionDoorExpansionReach> result;

	for(const auto * hero : heroes)
	{
		forEachDimensionDoorSpell(hero, [hero, &mapSize, &result](const CSpell * spell, const auto & mechanics, const DimensionDoorEffect * effect)
		{
			if(!hero->canCastThisSpell(spell) || hero->isSpellLevelBlocked(spell))
				return;

			const int manaCost = hero->getSpellCost(spell);
			if(manaCost <= 0 || hero->mana < manaCost)
				return;

			const int castsLimit = mechanics.getCastsLimit(hero, mapSize);
			const int castsByMana = hero->mana / manaCost;
			const int casts = castsLimit > 0 ? std::min(castsLimit, castsByMana) : castsByMana;

			if(casts <= 0)
				return;

			result.push_back({ hero->visitablePos(), effect->getRangeX(), effect->getRangeY(), casts });
		});
	}

	return result;
}

bool canReachWithDimensionDoor(
	const std::vector<DimensionDoorExpansionReach> & dimensionDoorReach,
	const int3 & destination)
{
	for(const auto & reach : dimensionDoorReach)
	{
		if(destination.z != reach.source.z)
			continue;

		const int distanceX = std::abs(destination.x - reach.source.x);
		const int distanceY = std::abs(destination.y - reach.source.y);

		if(distanceX <= reach.rangeX * reach.casts && distanceY <= reach.rangeY * reach.casts)
			return true;
	}

	return false;
}

void ObjectCluster::addObject(const CGObjectInstance * obj, const AIPath & path, float priority)
{
	ClusterObjects::accessor info;

	objects.insert(info, ClusterObjects::value_type(obj->id, ClusterObjectInfo()));

	if(info->second.priority < priority)
	{
		info->second.priority = priority;
		info->second.movementCost = path.movementCost() - path.firstNode().cost;
		info->second.danger = path.targetObjectDanger;
		info->second.turn = path.turn();
	}
}

const CGObjectInstance * ObjectCluster::calculateCenter(const CPlayerSpecificInfoCallback * cpsic) const
{
	auto tile = int3(0);
	float priority = 0;

	for(auto & pair : objects)
	{
		auto newPoint = cpsic->getObj(pair.first)->visitablePos();
		float newPriority = std::pow(pair.second.priority, 4); // lets make high priority targets more weghtful
		int3 direction = newPoint - tile;
		float priorityRatio = newPriority / (priority + newPriority);

		tile += direction * priorityRatio;
		priority += newPriority;
	}

	auto closestPair = *vstd::minElementByFun(objects, [&](const std::pair<ObjectInstanceID, ClusterObjectInfo> & pair) -> int
	{
		return cpsic->getObj(pair.first)->visitablePos().dist2dSQ(tile);
	});

	return cpsic->getObj(closestPair.first);
}

std::vector<const CGObjectInstance *> ObjectCluster::getObjects(const CPlayerSpecificInfoCallback * cpsic) const
{
	std::vector<const CGObjectInstance *> result;

	for(auto & pair : objects)
	{
		result.push_back(cpsic->getObj(pair.first));
	}

	return result;
}

std::vector<const CGObjectInstance *> ObjectClusterizer::getNearbyObjects() const
{
	return nearObjects.getObjects(aiNk->cc.get());
}

std::vector<const CGObjectInstance *> ObjectClusterizer::getFarObjects() const
{
	return farObjects.getObjects(aiNk->cc.get());
}

std::vector<std::shared_ptr<ObjectCluster>> ObjectClusterizer::getLockedClusters() const
{
	std::vector<std::shared_ptr<ObjectCluster>> result;

	for(auto & pair : blockedObjects)
	{
		result.push_back(pair.second);
	}

	return result;
}

std::optional<const CGObjectInstance *> ObjectClusterizer::getBlocker(const AIPathNodeInfo & node) const
{
	std::vector<const CGObjectInstance *> blockers = {};

	if(node.layer == EPathfindingLayer::LAND || node.layer == EPathfindingLayer::SAIL)
	{
		auto guardPos = aiNk->cc->getGuardingCreaturePosition(node.coord);

		if (aiNk->cc->isVisible(node.coord))
			blockers = aiNk->cc->getVisitableObjs(node.coord);

		if(guardPos.isValid() && aiNk->cc->isVisible(guardPos))
		{
			auto guard = aiNk->cc->getTopObj(aiNk->cc->getGuardingCreaturePosition(node.coord));

			if(guard)
			{
				blockers.insert(blockers.begin(), guard);
			}
		}
	}

	if(node.specialAction && node.actionIsBlocked)
	{
		auto blockerObject = node.specialAction->targetObject();

		if(blockerObject)
		{
			blockers.insert(blockers.begin(), blockerObject);
		}
	}

	if(blockers.empty())
		return std::optional< const CGObjectInstance *>();

	auto blocker = blockers.front();

	if(isObjectPassable(aiNk, blocker))
		return std::optional< const CGObjectInstance *>();

	if(!canInteractWithObject(aiNk, blocker))
		return std::optional< const CGObjectInstance * >();

	if(blocker->ID == Obj::GARRISON
		|| blocker->ID == Obj::GARRISON2)
	{
		if(dynamic_cast<const CArmedInstance *>(blocker)->estimateCombatValue() == 0)
			return std::optional< const CGObjectInstance *>();
		else
			return blocker;
	}

	if(blocker->ID == Obj::MONSTER
		|| blocker->ID == Obj::BORDERGUARD
		|| blocker->ID == Obj::BORDER_GATE
		|| blocker->ID == Obj::SHIPYARD
		|| (blocker->ID == Obj::QUEST_GUARD && node.actionIsBlocked))
	{
		return blocker;
	}

	auto danger = aiNk->dangerEvaluator->evaluateDanger(blocker);

	if(danger > 0 && blocker->isBlockedVisitable() && isObjectRemovable(aiNk, blocker))
	{
		return blocker;
	}

	return std::optional< const CGObjectInstance *>();
}

const CGObjectInstance * ObjectClusterizer::getBlocker(const AIPath & path) const
{
	for(auto node = path.nodes.rbegin(); node != path.nodes.rend(); node++)
	{
		// objects under the hero and guards of its tile do not block it from leaving the tile
		if(node->targetHero && node->coord == node->targetHero->visitablePos())
			continue;

		auto blocker = getBlocker(*node);

		if(blocker)
			return *blocker;
	}

	return nullptr;
}

void ObjectClusterizer::invalidate(ObjectInstanceID id)
{
	nearObjects.objects.erase(id);
	farObjects.objects.erase(id);
	invalidated.push_back(id);

	for(auto & c : blockedObjects)
	{
		c.second->objects.erase(id);
	}
}

void ObjectClusterizer::validateObjects()
{
	std::vector<ObjectInstanceID> toRemove;

	auto scanRemovedObjects = [this, &toRemove](const ObjectCluster & cluster)
	{
		for(auto & pair : cluster.objects)
		{
			if(!aiNk->cc->tryGetObj(pair.first))
				toRemove.push_back(pair.first);
		}
	};

	scanRemovedObjects(nearObjects);
	scanRemovedObjects(farObjects);

	for(auto & pair : blockedObjects)
	{
		if(!aiNk->cc->tryGetObj(pair.first) || pair.second->objects.empty())
			toRemove.push_back(pair.first);
		else
			scanRemovedObjects(*pair.second);
	}

	vstd::removeDuplicates(toRemove);

	for(auto id : toRemove)
	{
		onObjectRemoved(id);
	}
}

void ObjectClusterizer::onObjectRemoved(ObjectInstanceID id)
{
	invalidate(id);

	vstd::erase_if_present(invalidated, id);

	NK2AI::ClusterMap::accessor cluster;

	if(blockedObjects.find(cluster, id))
	{
		for(auto & unlocked : cluster->second->objects)
		{
			invalidated.push_back(unlocked.first);
		}

		blockedObjects.erase(cluster);
	}
}

bool ObjectClusterizer::shouldVisitObject(const CGObjectInstance * obj) const
{
	if(isObjectRemovable(aiNk, obj))
	{
		return true;
	}

	const int3 pos = obj->visitablePos();

	if((obj->ID != Obj::CREATURE_GENERATOR1 && vstd::contains(aiNk->memory->alreadyVisited, obj->id))
		|| obj->wasVisited(aiNk->playerID))
	{
		return false;
	}

	auto playerRelations = aiNk->cc->getPlayerRelations(aiNk->playerID, obj->tempOwner);

	if(playerRelations != PlayerRelations::ENEMIES && !isWeeklyRevisitable(aiNk->playerID, obj))
	{
		return false;
	}

	if(!canInteractWithObject(aiNk, obj))
	{
		return false;
	}

	//it may be hero visiting this obj
	//we don't try visiting object on which allied or owned hero stands
	// -> it will just trigger exchange windows and AI will be confused that obj behind doesn't get visited
	const CGObjectInstance * topObj = aiNk->cc->getTopObj(pos);

	if(!topObj)
		return false; // partly visible obj but its visitable pos is not visible.

	if(topObj->ID == Obj::HERO && aiNk->cc->getPlayerRelations(aiNk->playerID, topObj->tempOwner) != PlayerRelations::ENEMIES)
		return false;
	else
		return true; //all of the following is met
}

Obj ObjectClusterizer::IgnoredObjectTypes[] = {
		Obj::BOAT,
		Obj::EYE_OF_MAGI,
		Obj::MONOLITH_ONE_WAY_ENTRANCE,
		Obj::MONOLITH_ONE_WAY_EXIT,
		Obj::MONOLITH_TWO_WAY,
		Obj::SUBTERRANEAN_GATE,
		Obj::WHIRLPOOL,
		Obj::BUOY,
		Obj::SIGN,
		Obj::GARRISON,
		Obj::MONSTER,
		Obj::GARRISON2,
		Obj::BORDERGUARD,
		Obj::QUEST_GUARD,
		Obj::BORDER_GATE,
		Obj::REDWOOD_OBSERVATORY,
		Obj::CARTOGRAPHER,
		Obj::PILLAR_OF_FIRE
};

void ObjectClusterizer::clusterize()
{
	if(isUpToDate)
	{
		validateObjects();
	}

	if(isUpToDate && invalidated.empty())
		return;

	auto start = std::chrono::high_resolution_clock::now();

	logAi->debug("Begin object clusterization");

	std::vector<const CGObjectInstance *> objs;

	if(isUpToDate)
	{
		for(auto id : invalidated)
		{
			if(auto obj = aiNk->cc->tryGetObj(id))
				objs.push_back(obj);
		}

		invalidated.clear();
	}
	else
	{
		nearObjects.reset();
		farObjects.reset();
		blockedObjects.clear();
		invalidated.clear();

		objs = aiNk->memory->visitableIdsToObjsVector(*aiNk->cc);
	}

	tbb::parallel_for(
		tbb::blocked_range<size_t>(0, objs.size(), 256),
		[&](const tbb::blocked_range<size_t> & r)
		{
			auto priorityEvaluator = aiNk->priorityEvaluators->acquire();
			auto heroes = aiNk->cc->getHeroesInfo();
			auto dimensionDoorReach = getDimensionDoorExpansionReach(heroes, aiNk->cc->getMapSize());
			std::vector<AIPath> pathCache;

			for(int i = r.begin(); i != r.end(); i++)
			{
				clusterizeObject(objs[i], priorityEvaluator.get(), pathCache, heroes, dimensionDoorReach);
			}
		}
	);

	logAi->trace("Near objects count: %i", nearObjects.objects.size());
	logAi->trace("Far objects count: %i", farObjects.objects.size());

	for(auto pair : blockedObjects)
	{
		auto blocker = aiNk->cc->getObj(pair.first);

		logAi->trace("Cluster %s %s count: %i", blocker->getObjectNameTextID(), blocker->visitablePos().toString(), pair.second->objects.size());

#if NK2AI_TRACE_LEVEL >= 1
		for(auto obj : pair.second->getObjects(aiNk->cc.get()))
		{
			logAi->trace("Object %s %s", obj->getObjectNameTextID(), obj->visitablePos().toString());
		}
#endif
	}

	isUpToDate = true;

	logAi->trace("Clusterization complete in %ld", timeElapsed(start));
}

void ObjectClusterizer::clusterizeObject(
	const CGObjectInstance * obj,
	PriorityEvaluator * priorityEvaluator,
	std::vector<AIPath> & pathCache,
	const std::vector<const CGHeroInstance *> & heroes,
	const std::vector<DimensionDoorExpansionReach> & dimensionDoorReach)
{
	if(!shouldVisitObject(obj))
	{
#if NK2AI_TRACE_LEVEL >= 2
		logAi->trace("Skip object %s%s.", obj->getObjectNameTextID(), obj->visitablePos().toString());
#endif
		return;
	}

#if NK2AI_TRACE_LEVEL >= 2
	logAi->trace("Check object %s%s.", obj->getObjectNameTextID(), obj->visitablePos().toString());
#endif

	if(aiNk->isObjectGraphAllowed())
	{
		aiNk->pathfinder->calculateQuickPathsWithBlocker(pathCache, heroes, obj->visitablePos());

		if(canReachWithDimensionDoor(dimensionDoorReach, obj->visitablePos()))
		{
			std::vector<AIPath> fullPathInfo;
			aiNk->pathfinder->calculatePathInfo(fullPathInfo, obj->visitablePos(), false);
			vstd::concatenate(pathCache, fullPathInfo);
		}
	}
	else
		aiNk->pathfinder->calculatePathInfo(pathCache, obj->visitablePos(), false);

	if(pathCache.empty())
	{
#if NK2AI_TRACE_LEVEL >= 2
		logAi->trace("No paths found.");
#endif
		return;
	}

	std::sort(pathCache.begin(), pathCache.end(), [](const AIPath & p1, const AIPath & p2) -> bool
		{
			return p1.movementCost() < p2.movementCost();
		});

	if(vstd::contains(IgnoredObjectTypes, obj->ID))
	{
		farObjects.addObject(obj, pathCache.front(), 0);

#if NK2AI_TRACE_LEVEL >= 2
		logAi->trace("Object ignored. Moved to far objects with path %s", pathCache.front().toString());
#endif

		return;
	}

	std::set<const CGHeroInstance *> heroesProcessed;

	for(auto & path : pathCache)
	{
#if NK2AI_TRACE_LEVEL >= 2
		logAi->trace("ObjectClusterizer Checking path %s", path.toString());
#endif

		if(aiNk->heroManager->getHeroRoleOrDefaultInefficient(path.targetHero) == HeroRole::SCOUT)
		{
			// TODO: Mircea: Shouldn't this be linked with scoutHeroTurnDistanceLimit?
			// TODO: Mircea: Move to constant
			// if(path.movementCost() > 2.0f)
			if(path.movementCost() > aiNk->settings->getScoutHeroTurnDistanceLimit())
			{
#if NK2AI_TRACE_LEVEL >= 2
				logAi->trace("Path is too far %f", path.movementCost());
#endif
				continue;
			}
		}
		// TODO: Mircea: Move to constant
		else if(path.movementCost() > 4.0f && obj->ID != Obj::TOWN)
		{
			auto strategicalValue = valueEvaluator.getStrategicalValue(obj);

			if(strategicalValue < MINIMUM_STRATEGICAL_VALUE_NON_TOWN)
			{
#if NK2AI_TRACE_LEVEL >= 2
				logAi->trace("Object value is too low %f", strategicalValue);
#endif
				continue;
			}
		}

		if(!shouldVisit(aiNk, path.targetHero, obj))
		{
#if NK2AI_TRACE_LEVEL >= 2
			logAi->trace("Hero %s shouldn't visit %s", path.targetHero->getNameTextID(), obj->getObjectNameTextID());
#endif
			continue;
		}

		float priority = 0;

		if(path.nodes.size() > 1)
		{
			auto blocker = getBlocker(path);

			if(blocker)
			{
				if(vstd::contains(heroesProcessed, path.targetHero))
				{
#if NK2AI_TRACE_LEVEL >= 2
					logAi->trace("Hero %s is already processed.", path.targetHero->getNameTextID());
#endif
					continue;
				}

				heroesProcessed.insert(path.targetHero);

				const auto goal = Goals::sptr(Goals::ExecuteHeroChain(path, obj));
				const auto evaluationContext = priorityEvaluator->buildEvaluationContext(goal);
				for(int prio = PriorityEvaluator::PriorityTier::BUILDINGS; prio <= PriorityEvaluator::PriorityTier::MAX_PRIORITY_TIER; ++prio)
				{
					priority = std::max(priority, priorityEvaluator->evaluate(goal, prio, evaluationContext));
				}

				if (priority <= 0)
					continue;

				ClusterMap::accessor cluster;
				blockedObjects.insert(
					cluster,
					ClusterMap::value_type(blocker->id, std::make_shared<ObjectCluster>(blocker)));

				cluster->second->addObject(obj, path, priority);

#if NK2AI_TRACE_LEVEL >= 2
				logAi->trace("Path added to cluster %s%s", blocker->getObjectNameTextID(), blocker->visitablePos().toString());
#endif
				continue;
			}
		}

		heroesProcessed.insert(path.targetHero);

		const auto goal = Goals::sptr(Goals::ExecuteHeroChain(path, obj));
		const auto evaluationContext = priorityEvaluator->buildEvaluationContext(goal);
		for(int prio = PriorityEvaluator::PriorityTier::BUILDINGS; prio <= PriorityEvaluator::PriorityTier::MAX_PRIORITY_TIER; ++prio)
		{
			priority = std::max(priority, priorityEvaluator->evaluate(goal, prio, evaluationContext));
		}

		if (priority <= 0)
			continue;

		// TODO: Mircea: Move to constant
		bool interestingObject = path.turn() <= 2 || priority > 0;

		if(interestingObject)
		{
			nearObjects.addObject(obj, path, priority);
		}
		else
		{
			farObjects.addObject(obj, path, priority);
		}

#if NK2AI_TRACE_LEVEL >= 2
		logAi->trace("Path %s added to %s objects. Turn: %d, priority: %f",
			path.toString(),
			interestingObject ? "near" : "far",
			path.turn(),
			priority);
#endif
	}
}

}
