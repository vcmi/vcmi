/*
 * ObjectManager.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "ObjectManager.h"
#include "../CMapGenerator.h"
#include "../TileInfo.h"
#include "../RmgMap.h"
#include "RoadPlacer.h"
#include "RiverPlacer.h"
#include "WaterAdopter.h"
#include "ConnectionsPlacer.h"
#include "TownPlacer.h"
#include "MinePlacer.h"
#include "ObjectPlacer.h"
#include "QuestArtifactPlacer.h"
#include "../../CCreatureHandler.h"
#include "../../mapObjectConstructors/AObjectTypeHandler.h"
#include "../../mapObjectConstructors/CObjectClassesHandler.h"
#include "../../mapObjects/army/CStackInstance.h"
#include "../../mapObjects/CGCreature.h"
#include "../../mapObjects/CGObjectInstance.h"
#include "../../mapObjects/CGDwelling.h"
#include "../../mapping/CMap.h"
#include "../../mapping/CMapEditManager.h"
#include "../Functions.h"
#include "../RmgObject.h"

#include <vstd/RNG.h>

namespace
{
bool isMonolith(const CGObjectInstance & object)
{
	return object.ID == Obj::MONOLITH_ONE_WAY_ENTRANCE
		|| object.ID == Obj::MONOLITH_ONE_WAY_EXIT
		|| object.ID == Obj::MONOLITH_TWO_WAY;
}
}

void ObjectManager::process()
{
	zone.fractalize();
	createRequiredObjects();
}

void ObjectManager::init()
{
	DEPENDENCY(WaterAdopter);

	//Monoliths can be placed by other zone, too
	// Consider only connected zones
	auto id = zone.getId();
	std::set<TRmgTemplateZoneId> connectedZones;
	for(const auto & c : map.getMapGenOptions().getMapTemplate()->getConnectedZoneIds())
	{
		// Only consider connected zones
		if (c.getZoneA() == id || c.getZoneB() == id)
		{
			connectedZones.insert(c.getZoneA());
			connectedZones.insert(c.getZoneB());
		}
	}
	auto zones = map.getZones();
	for (auto zoneId : connectedZones)
	{		
		auto * cp = zones.at(zoneId)->getModificator<ConnectionsPlacer>();
		if (cp)
		{
			dependency(cp);
		}
	}

	DEPENDENCY(TownPlacer); //Only secondary towns
	DEPENDENCY(MinePlacer);
	DEPENDENCY(ObjectPlacer);
	POSTFUNCTION(RoadPlacer);
	createDistancesPriorityQueue();
}

void ObjectManager::createDistancesPriorityQueue()
{
	RecursiveLock lock(zone.areaMutex);
	const auto tiles = zone.areaPossible()->getTilesVector();
	std::vector<std::pair<int3, float>> entries;
	entries.reserve(tiles.size());
	for(const auto & tile : tiles)
		entries.emplace_back(tile, map.getNearestObjectDistance(tile));
	tilesByDistance.reset(entries);
}

void ObjectManager::addRequiredObject(const RequiredObjectInfo & info)
{
	RecursiveLock lock(externalAccessMutex);
	requiredObjects.emplace_back(info);
}

void ObjectManager::addCloseObject(const RequiredObjectInfo & info)
{
	RecursiveLock lock(externalAccessMutex);
	closeObjects.emplace_back(info);
}

void ObjectManager::addNearbyObject(const RequiredObjectInfo & info)
{
	RecursiveLock lock(externalAccessMutex);
	nearbyObjects.emplace_back(info);
}

void ObjectManager::updateDistances(const rmg::Object & obj)
{
	updateDistancesFromTiles(obj.getArea().getTilesVector());
}

void ObjectManager::addFootprint(const rmg::Object & obj)
{
	const auto footprint = obj.getFootprint();
	std::lock_guard lock(footprintMutex);
	objectsFootprint.unite(footprint);
	if(obj.hasMultipleEntrances())
		multiEntranceFootprint.unite(footprint);
}

bool ObjectManager::keepsFootprintDistance(const rmg::Object & candidate, float minDistance) const
{
	const bool candidateHasMultipleEntrances = candidate.hasMultipleEntrances();
	std::lock_guard lock(footprintMutex);
	if(!candidateHasMultipleEntrances && multiEntranceFootprint.empty())
		return true;

	const auto footprint = candidate.getFootprint();
	return footprintKeepsDistance(footprint, candidateHasMultipleEntrances ? objectsFootprint : multiEntranceFootprint, minDistance);
}

void ObjectManager::updateDistances(const int3 & pos)
{
	updateDistancesFromTiles({pos});
}

void ObjectManager::updateDistancesFromTiles(const std::vector<int3> & source)
{
	// Workaround to avoid deadlock when accessed from other zone
	RecursiveLock lock(zone.areaMutex, std::try_to_lock);
	if (!lock.owns_lock())
	{
		// Unsolvable problem of mutual access
		return;
	}

	auto possible = zone.areaPossible();
	for(const auto & [tile, distance] : tilesByDistance.lowerTowards(source, [&possible](const int3 & tile)
	{
		return possible->contains(tile);
	}))
	{
		map.setNearestObjectDistance(tile, distance);
	}
}

const rmg::Area & ObjectManager::getVisitableArea() const
{
	RecursiveLock lock(externalAccessMutex);
	return objectsVisitableArea;
}

std::vector<CGObjectInstance*> ObjectManager::getMines() const
{
	std::vector<CGObjectInstance*> mines;

	RecursiveLock lock(externalAccessMutex);
	for(auto * object : objects)
	{
		if (object->ID == Obj::MINE)
		{
			mines.push_back(object);
		}
	}

	return mines;
}

int3 ObjectManager::findPlaceForObject(const rmg::Area & searchArea, rmg::Object & obj, const std::function<float(const int3)> & weightFunction, OptimizeType optimizer, float stopDistance) const
{
	return findPlaceForObject(searchArea, AREA_NO_FILTER, obj, weightFunction, optimizer, stopDistance);
}

int3 ObjectManager::findPlaceForObject(const rmg::Area & searchArea, const TileFilter & filter, rmg::Object & obj, const std::function<float(const int3)> & weightFunction, OptimizeType optimizer, float stopDistance) const
{
	RecursiveLock lock(zone.areaMutex);
	float bestWeight = 0.f;
	int3 result(-1, -1, -1);

	auto inSearchArea = [&searchArea, &filter](const int3 & tile)
	{
		return searchArea.contains(tile) && filter(tile);
	};
	auto objectFits = [&obj, &inSearchArea]() -> bool
	{
		const auto & area = obj.getArea().getTilesVector();
		if(!std::all_of(area.begin(), area.end(), inSearchArea))
			return false;
		const auto & accessible = obj.getAccessibleArea().getTilesVector();
		return std::any_of(accessible.begin(), accessible.end(), inSearchArea);
	};

	//Blocked area might not cover object position if it has an offset from (0,0)
	auto outsideTheMap = [this, &obj]() -> bool
	{
		for (const auto& oi : obj.instances())
		{
			if (!map.isOnMap(oi->getPosition(true)))
			{
				return true;
			}
		}
		return !obj.allEntrancesOnMap([this](const int3 & tile) { return map.isOnMap(tile); });
	};
	
	if(optimizer & OptimizeType::DISTANCE)
	{
		tilesByDistance.forEachFarthestFirst([&inSearchArea, &objectFits, &obj, &outsideTheMap, &weightFunction, &bestWeight, &result, optimizer, stopDistance](const int3 & tile, float distance)
		{
			if(distance < stopDistance)
				return false;

			if(!inSearchArea(tile))
				return true;

			obj.setPosition(tile);
			if(obj.getVisibleTop().y < 0 || !objectFits() || outsideTheMap())
				return true;

			float weight = weightFunction(tile);
			if(weight <= bestWeight)
				return true;

			bestWeight = weight;
			result = tile;
			return (optimizer & OptimizeType::WEIGHT) != 0;
		});
	}
	else
	{
		for(const auto & tile : searchArea.getTilesVector())
		{
			if(!filter(tile))
				continue;

			obj.setPosition(tile);

			if (obj.getVisibleTop().y < 0)
				continue;
					
			if(!objectFits())
				continue;

			if (outsideTheMap())
				continue;
			
			float weight = weightFunction(tile);
			if(weight > bestWeight)
			{
				bestWeight = weight;
				result = tile;
				if(!(optimizer & OptimizeType::WEIGHT))
					break;
			}
		}
	}
	
	if(result.isValid())
		obj.setPosition(result);
	return result;
}

int3 ObjectManager::findPlaceForObject(const rmg::Area & searchArea, rmg::Object & obj, si32 min_dist, OptimizeType optimizer, float stopDistance) const
{
	return findPlaceForObject(searchArea, obj, [this, min_dist, &obj](const int3 & tile)
	{
		float dist = map.getTileInfo(tile).getNearestObjectDistance();
		if(dist < min_dist)
			return -1.f;

		//Evaluate object tile which will be closest to another object
		return std::min(dist, distanceToNearestObject(obj, min_dist));
	}, optimizer, stopDistance);
}

float ObjectManager::distanceToNearestObject(const rmg::Object & obj, float minDistance) const
{
	float bestDistance = 10e9;
	for(const auto & t : obj.getArea().getTilesVector())
	{
		float distance = map.getTileInfo(t).getNearestObjectDistance();
		if(distance < minDistance)
			return -1.f;
		vstd::amin(bestDistance, distance);
	}

	if(!keepsFootprintDistance(obj, minDistance))
		return -1.f;

	return bestDistance;
}

float ObjectManager::placementDistance(const rmg::Object & obj, float minDistance, bool guarded, const rmg::Area & extraOpen) const
{
	float bestDistance = distanceToNearestObject(obj, minDistance);
	if(bestDistance < 0)
		return -1.f;

	if(guarded)
	{
		// Tiles the guard will block must not be free paths, extraOpen or object entrances
		const auto & guardedArea = obj.instances().back()->getAccessibleArea();
		const auto & visitableArea = getVisitableArea();
		const auto freePaths = zone.freePaths();
		for(const auto & t : obj.getAccessibleArea(true).getTilesVector())
		{
			if(guardedArea.contains(t))
				continue;
			if(extraOpen.contains(t) || visitableArea.contains(t) || freePaths->contains(t))
				return -1.f;
		}
	}

	return bestDistance;
}

rmg::Path ObjectManager::placeAndConnectObject(const rmg::Area & searchArea, rmg::Object & obj, si32 min_dist, bool isGuarded, bool onlyStraight, OptimizeType optimizer, float stopDistance, const PlacementPreference & preference) const
{
	return placeAndConnectObject(searchArea, AREA_NO_FILTER, obj, min_dist, isGuarded, onlyStraight, optimizer, stopDistance, preference);
}

rmg::Path ObjectManager::placeAndConnectObject(const rmg::Area & searchArea, const TileFilter & filter, rmg::Object & obj, si32 min_dist, bool isGuarded, bool onlyStraight, OptimizeType optimizer, float stopDistance, const PlacementPreference & preference) const
{
	return placeAndConnectObject(searchArea, filter, obj, [this, min_dist, isGuarded, &obj, &preference](const int3 & tile)
	{
		float d = placementDistance(obj, min_dist, isGuarded);
		if(d < 0)
			return -1.f;
		
		rmg::Area perimeter;
		rmg::Area areaToBlock;
		if (obj.isGuarded())
		{
			auto guardedArea = obj.instances().back()->getAccessibleArea();
			guardedArea.add(obj.instances().back()->getVisitablePosition());
			areaToBlock = obj.getAccessibleArea(true);
			areaToBlock.subtract(guardedArea);
		
			if (!areaToBlock.empty())
			{
				perimeter = areaToBlock;
				perimeter.unite(areaToBlock.getBorderOutside());
				//We could have added border around guard
				perimeter.subtract(guardedArea);
			}
		}
		else
		{
			perimeter = obj.getArea();
			perimeter.subtract(obj.getAccessibleArea());
			if (!perimeter.empty())
			{
				perimeter.unite(perimeter.getBorderOutside());
				perimeter.subtract(obj.getAccessibleArea());
			}
		}
		//Check if perimeter of the object intersects with more than one blocked areas

		auto tiles = perimeter.getTiles();
		vstd::erase_if(tiles, [this](const int3& tile) -> bool
		{
			//Out-of-map area also is an obstacle
			if (!map.isOnMap(tile))
				return false;
			return !(map.isBlocked(tile) || map.isUsed(tile));
		});

		if (!tiles.empty())
		{
			rmg::Area border(tiles);
			border.subtract(areaToBlock);
			if (!border.connected())
			{
				//We don't want to connect two blocked areas to create impassable obstacle
				return -1.f;
			}
		}

		if(preference)
			return preference(obj, tile);
		return d;
	}, isGuarded, onlyStraight, optimizer, stopDistance);
}

rmg::Path ObjectManager::placeAndConnectObject(const rmg::Area & searchArea, rmg::Object & obj, const std::function<float(const int3)> & weightFunction, bool isGuarded, bool onlyStraight, OptimizeType optimizer, float stopDistance) const
{
	return placeAndConnectObject(searchArea, AREA_NO_FILTER, obj, weightFunction, isGuarded, onlyStraight, optimizer, stopDistance);
}

rmg::Path ObjectManager::placeAndConnectObject(const rmg::Area & searchArea, const TileFilter & filter, rmg::Object & obj, const std::function<float(const int3)> & weightFunction, bool isGuarded, bool onlyStraight, OptimizeType optimizer, float stopDistance) const
{
	RecursiveLock lock(zone.areaMutex);
	// Held under our own lock for the whole call
	const auto & areaPossible = zone.areaPossible().get();
	const auto & freePaths = zone.freePaths().get();

	rmg::Tileset tried; //do not place again at these points
	auto untriedInFilter = [&tried, &filter](const int3 & tile)
	{
		return !tried.count(tile) && filter(tile);
	};

	while(true)
	{
		int3 pos = findPlaceForObject(searchArea, untriedInFilter, obj, weightFunction, optimizer, stopDistance);
		if(!pos.isValid())
		{
			return rmg::Path::invalid();
		}
		tried.insert(pos);

		auto accessibleArea = obj.getAccessibleArea(isGuarded).getSubarea([&areaPossible, &freePaths](const int3 & t)
		{
			return areaPossible.contains(t) || freePaths.contains(t);
		});
		//we should exclude tiles which will be covered
		if(isGuarded)
		{
			const auto & guardedArea = obj.instances().back()->getAccessibleArea();
			accessibleArea.intersect(guardedArea);
			accessibleArea.add(obj.instances().back()->getVisitablePosition());
		}

		rmg::Path path = rmg::Path::invalid();
		if (isGuarded)
		{
			const auto & guardedArea = obj.instances().back()->getAccessibleArea();
			const auto & unguardedArea = obj.getAccessibleArea(isGuarded);
			const int3 guardPosition = obj.instances().back()->getVisitablePosition();
			path = zone.searchPath(accessibleArea, onlyStraight, [&guardedArea, &unguardedArea, &obj, guardPosition](const int3 & t)
			{
				if(unguardedArea.contains(t) && !guardedArea.contains(t))
					return false;
				
				//guard position is always target
				if(guardPosition == t)
					return true;

				return !obj.getArea().contains(t);
			});
		}
		else
		{
			path = zone.searchPath(accessibleArea, onlyStraight, [&obj](const int3 & t)
			{
				return !obj.getArea().contains(t);
			});
		}
		
		if(path.valid())
		{
			return path;
		}
	}
}

bool ObjectManager::createMonoliths()
{
	// Special case for Junction zone only
	logRmg->trace("Creating Monoliths");
	for(const auto & objInfo : requiredObjects)
	{
		if (!isMonolith(*objInfo.obj))
		{
			continue;
		}

		rmg::Object rmgObject(objInfo.obj);
		rmgObject.setTemplate(zone.getTerrainType(), zone.getRand());
		bool guarded = addGuard(rmgObject, objInfo.guardStrength, true);

		Zone::Lock lock(zone.areaMutex);
		auto path = placeAndConnectObject(zone.areaPossible().get(), rmgObject, 3, guarded, false, OptimizeType::DISTANCE);
		
		if(!path.valid())
		{
			logRmg->error("Failed to fill zone %d due to lack of space", zone.getId());
			return false;
		}

		// Object must be placed first so that curved path won't go through occupied tiles
		placeObject(rmgObject, guarded, true, objInfo.createRoad);
		
		// Once it can be created, replace with curved path.
		replaceWithCurvedPath(path, zone, rmgObject.getVisitablePosition());
		
		zone.connectPath(path);
	}

	vstd::erase_if(requiredObjects, [](const auto & objInfo)
	{
		return isMonolith(*objInfo.obj);
	});
	return true;
}

bool ObjectManager::placeRequiredObject(const RequiredObjectInfo & info, const PlacementPreference & preference)
{
	rmg::Object rmgObject(info.obj);
	rmgObject.setTemplate(zone.getTerrainType(), zone.getRand());
	bool guarded = addGuard(rmgObject, info.guardStrength, isMonolith(*info.obj));

	Zone::Lock lock(zone.areaMutex);
	auto path = preference
		? placeAndConnectObject(zone.areaPossible().get(), rmgObject, 3, guarded, false, OptimizeType::WEIGHT, 0.f, preference)
		: placeAndConnectObject(zone.areaPossible().get(), rmgObject, 3, guarded, false, OptimizeType::DISTANCE);

	if(!path.valid())
	{
		logRmg->error("Failed to fill zone %d due to lack of space", zone.getId());
		return false;
	}

	placeObject(rmgObject, guarded, true, info.createRoad);
	if(info.createRoad)
	{
		// Once valid path can be created, replace with curved path
		replaceWithCurvedPath(path, zone, rmgObject.getVisitablePosition());
	}

	zone.connectPath(path);
	return true;
}

bool ObjectManager::createRequiredObjects()
{
	logRmg->trace("Creating required objects");
	
	RecursiveLock lock(externalAccessMutex); //In case someone adds more objects
	for(const auto & objInfo : requiredObjects)
	{
		PlacementPreference townSpread;
		if(objInfo.obj->ID == Obj::TOWN && zone.getTownsIgnoreGuards())
		{
			std::vector<const CGObjectInstance *> towns;
			for(auto * object : objects)
			{
				if(object->ID == Obj::TOWN)
					towns.push_back(object);
			}
			// Farthest from the towns already placed
			townSpread = [towns](const rmg::Object & obj, const int3 &)
			{
				float best = 10e9;
				for(const auto * town : towns)
					vstd::amin(best, static_cast<float>(obj.getVisitablePosition().dist2dSQ(town->visitablePos())));
				return best;
			};
		}

		if(!placeRequiredObject(objInfo, townSpread))
			return false;
	}

	// Within 12 tiles of the zone centre (the main town) if possible: any valid tile inside is equally likely,
	// otherwise the nearest valid tile outside
	const PlacementPreference nearCentre = [this](const rmg::Object & obj, const int3 &)
	{
		const float dist = obj.getArea().distanceSqr(zone.getPos());
		if(dist <= 12.f * 12.f)
			return 100000.f + static_cast<float>(zone.getRand().nextDouble(0, 1000));
		return 100000.f - dist;
	};
	for(const auto & objInfo : closeObjects)
	{
		if(!placeRequiredObject(objInfo, nearCentre))
			return false;
	}

	// Tiles of each target and of the nearby objects already placed next to it: one pile, which may touch itself
	std::map<const CGObjectInstance *, rmg::Area> pileAreas;
	for(const auto & nearby : nearbyObjects)
	{
		auto * targetObject = nearby.nearbyTarget;
		if (!targetObject || !targetObject->appearance)
		{
			continue;
		}

		rmg::Object rmgNearObject(nearby.obj);
		std::set<int3> blockedArea = targetObject->getBlockedPos();
		auto & pileArea = pileAreas.try_emplace(targetObject, rmg::Tileset(blockedArea.begin(), blockedArea.end())).first->second;
		rmg::Area areaForObject(rmg::Area(rmg::Tileset(blockedArea.begin(), blockedArea.end())).getBorderOutside());
		areaForObject.intersect(zone.areaPossible().get());
		{
			// Like treasure piles, the pile must not touch any other object, not even diagonally.
			// The zone's used area keeps visitable tiles that a connecting path has reset to free on the map.
			const auto used = zone.areaUsed();
			areaForObject = areaForObject.getSubarea([this, &pileArea, &used](const int3 & tile)
			{
				for(int dx = -1; dx <= 1; dx++)
				{
					for(int dy = -1; dy <= 1; dy++)
					{
						const int3 neighbour = tile + int3(dx, dy, 0);
						if(map.isOnMap(neighbour) && (map.isUsed(neighbour) || used->contains(neighbour)) && !pileArea.contains(neighbour))
							return false;
					}
				}
				return true;
			});
		}
		if(areaForObject.empty())
		{
			rmgNearObject.clear();
			continue;
		}

		rmgNearObject.setPosition(*RandomGeneratorUtil::nextItem(areaForObject.getTiles(), zone.getRand()));
		placeObject(rmgNearObject, false, false);
		updateDistancesAround(rmgNearObject);
		pileArea.unite(rmgNearObject.getArea());
		auto path = zone.searchPath(rmgNearObject.getVisitablePosition(), false);
		if (path.valid())
		{
			zone.connectPath(path);
		}
		else
		{
			for (auto* instance : rmgNearObject.instances())
			{
				logRmg->error("Failed to connect nearby object %s at %s",
					instance->object().getObjectNameTextID(), instance->getPosition(true).toString());
				mapProxy->removeObject(&instance->object());
			}
		}
	}
	
	//create object on specific positions
	//TODO: implement guards
	for (const auto &objInfo : instantObjects) //Unused ATM
	{
		rmg::Object rmgObject(objInfo.obj);
		rmgObject.setPosition(objInfo.pos);
		placeObject(rmgObject, false, true);
	}
	
	requiredObjects.clear();
	closeObjects.clear();
	nearbyObjects.clear();
	instantObjects.clear();
	
	return true;
}

size_t ObjectManager::getPlacedObjectsCount() const
{
	return placedObjectsCount.load();
}

void ObjectManager::updateDistancesAround(const rmg::Object & object)
{
	//Update distances in every adjacent zone (including this one) in case of wide connection

	std::set<TRmgTemplateZoneId> adjacentZones;
	auto objectArea = object.getArea();
	objectArea.unite(objectArea.getBorderOutside());

	for (auto tile : objectArea.getTilesVector())
	{
		if (map.isOnMap(tile))
		{
			adjacentZones.insert(map.getZoneID(tile));
		}
	}

	for (auto id : adjacentZones)
	{
		auto otherZone = map.getZones().at(id);
		if ((otherZone->getType() == ETemplateZoneType::WATER) == (zone.getType() == ETemplateZoneType::WATER))
		{
			// Do not update other zone if only one is water
			auto manager = otherZone->getModificator<ObjectManager>();
			if (manager)
			{
				manager->updateDistances(object);
				if (manager != this)
					manager->addFootprint(object);
			}
		}
	}
}

void ObjectManager::placeObject(rmg::Object & object, bool guarded, bool updateDistance, bool createRoad/* = false*/)
{	
	if (object.instances().size() == 1 && object.instances().front()->object().ID == Obj::MONSTER)
	{
		//Fix for HoTA offset - lonely guards
		
		auto monster = object.instances().front();
		if (!monster->object().appearance)
		{
			//Needed to determine visitable offset
			monster->setAnyTemplate(zone.getRand());
		}
		object.getPosition();
		auto visitableOffset = monster->object().getVisitableOffset();
		auto fixedPos = monster->getPosition(true) + visitableOffset;

		//Do not place guard outside the map
		vstd::abetween(fixedPos.x, visitableOffset.x, map.width() - 1);
		vstd::abetween(fixedPos.y, visitableOffset.y, map.height() - 1);
		int3 parentOffset = monster->getPosition(true) - monster->getPosition(false);
		monster->setPosition(fixedPos - parentOffset);
	}
	object.finalize(map, zone.getRand());

	{
		Zone::Lock lock(zone.areaMutex);

		zone.areaPossible()->subtract(object.getArea());
		bool keepVisitable = object.isVisitable() && zone.freePaths()->contains(object.getVisitablePosition());
		zone.freePaths()->subtract(object.getArea()); //just to avoid areas overlapping
		zone.areaUsed()->unite(object.getArea());
		if (keepVisitable)
		{
			zone.freePaths()->add(object.getVisitablePosition());
			zone.areaUsed()->erase(object.getVisitablePosition());
		}

		if(guarded) //We assume the monster won't be guarded
		{
			auto guardedArea = object.instances().back()->getAccessibleArea();
			if (object.isVisitable())
			{
				guardedArea.add(object.instances().back()->getVisitablePosition());
			}
			auto areaToBlock = object.getAccessibleArea(true);
			areaToBlock.subtract(guardedArea);
			zone.areaPossible()->subtract(areaToBlock);
			for(const auto & i : areaToBlock.getTilesVector())
				if(map.isOnMap(i) && map.isPossible(i))
					map.setOccupied(i, ETileType::BLOCKED);
		}
	}

	addFootprint(object);

	if (updateDistance)
	{
		placedObjectsCount++;
		updateDistancesAround(object);
	}
	
	// TODO: Add multiple tiles in one operation to avoid multiple invalidation
	for(auto * instance : object.instances())
	{
		if (instance->object().isVisitable())
		{
			objectsVisitableArea.unite(instance->getVisitableArea());
		}
		objects.push_back(&instance->object());
		if(auto * rp = zone.getModificator<RoadPlacer>())
		{
			if (instance->object().blockVisit && !instance->object().removable)
			{
				//Cannot be trespassed (Corpse)
				continue;
			}
			else if(instance->object().isVisitableFromTop())
			{
				//Passable objects
				rp->areaForRoads().add(instance->getVisitablePosition());
			}
			else if(!instance->object().isVisitableFromTop())
			{
				// Do not route road behind visitable tile
				auto borderAbove = instance->getBorderAbove();
				rp->areaIsolated().unite(borderAbove);
			}

			if (object.isGuarded())
			{
				// Do not route roads through guarded objects
				rp->areaVisitable().add(instance->getVisitablePosition());
			}
		}

		switch (instance->object().ID.toEnum())
		{
			case Obj::RANDOM_TREASURE_ART:
			case Obj::RANDOM_MINOR_ART: //In OH3 quest artifacts have higher value than normal arts
			case Obj::RANDOM_MAJOR_ART:
			case Obj::RANDOM_RELIC_ART:
			case Obj::PANDORAS_BOX:
			{
				if (auto * qap = zone.getModificator<QuestArtifactPlacer>())
				{
					qap->rememberPotentialArtifactToReplace(&instance->object(), instance->object().rmgValue);
				}
				break;
			}
			case Obj::RANDOM_DWELLING:
			case Obj::RANDOM_DWELLING_LVL:
			{
				auto * dwelling = dynamic_cast<CGDwelling *>(&instance->object());
				if (dwelling && !dwelling->randomizationInfo)
				{
					dwelling->randomizationInfo = CGDwellingRandomizationInfo();
					if (zone.getTownType() != ETownType::NEUTRAL)
						dwelling->randomizationInfo->allowedFactions.insert(zone.getTownType());
				}
				break;
			}
			default:
				break;
		}
	}

	if (createRoad)
	{
		if (auto* m = zone.getModificator<RoadPlacer>())
			m->addRoadNode(object.instances().front()->getVisitablePosition());
	}

	//TODO: Add road node to these objects:
	/*
	 	case Obj::MONOLITH_ONE_WAY_ENTRANCE:
	 	case Obj::RANDOM_TOWN:
		case Obj::MONOLITH_ONE_WAY_EXIT:
	*/

	switch(object.instances().front()->object().ID.toEnum())
	{
		case Obj::WATER_WHEEL:
			if (auto* m = zone.getModificator<RiverPlacer>())
				m->addRiverNode(object.instances().front()->getVisitablePosition());
			break;

		default:
			break;
	}
}

std::shared_ptr<CGCreature> ObjectManager::chooseGuard(si32 strength, bool zoneGuard)
{
	//precalculate actual (randomized) monster strength based on this post
	//http://forum.vcmi.eu/viewtopic.php?p=12426#12426
	
	if(!zoneGuard && zone.monsterStrength == EMonsterStrength::ZONE_NONE)
		return nullptr; //no guards inside this zone except for zone guards
	
	int mapMonsterStrength = map.getMapGenOptions().getMonsterStrength();
	int monsterStrength = (zoneGuard ? 0 : zone.monsterStrength - EMonsterStrength::ZONE_NORMAL) + mapMonsterStrength - 1; //array index from 0 to 4
	static const std::array<int, 5> value1{2500, 1500, 1000, 500, 0};
	static const std::array<int, 5> value2{7500, 7500, 7500, 5000, 5000};
	static const std::array<float, 5> multiplier1{0.5, 0.75, 1.0, 1.5, 1.5};
	static const std::array<float, 5> multiplier2{0.5, 0.75, 1.0, 1.0, 1.5};
	
	int strength1 = static_cast<int>(std::max(0.f, (strength - value1.at(monsterStrength)) * multiplier1.at(monsterStrength)));
	int strength2 = static_cast<int>(std::max(0.f, (strength - value2.at(monsterStrength)) * multiplier2.at(monsterStrength)));
	
	const si32 guardedValue = strength;
	strength = strength1 + strength2;
	if (strength < generator.getConfig().minGuardStrength)
		return nullptr; //no guard at all
	
	CreatureID creId = CreatureID::NONE;
	int amount = 0;
	std::vector<GuardCandidate> candidates;
	std::vector<CreatureID> possibleCreatures;
	for(auto const & cre : LIBRARY->creh->getObjects())
	{
		if(cre->special)
			continue;
		if(!cre->getAIValue()) //bug #2681
			continue;
		if(!vstd::contains(zone.getMonsterTypes(), cre->getFactionID()))
			continue;

		const GuardCandidate candidate{
			cre->getId(),
			cre->getAIValue(),
			static_cast<si32>(cre->getAIValue() * (cre->ammMin + cre->ammMax) / 2),
			static_cast<si32>(cre->getAIValue()) * 100
		};
		candidates.push_back(candidate);

		if((candidate.minStrength < strength) && (strength < candidate.maxStrength)) //at least one full monster. size between average size of given stack and 100
			possibleCreatures.push_back(candidate.id);
	}
	if(!possibleCreatures.empty())
	{
		creId = *RandomGeneratorUtil::nextItem(possibleCreatures, zone.getRand());
		amount = strength / creId.toEntity(LIBRARY)->getAIValue();
		if (amount >= 4)
			amount = static_cast<int>(amount * zone.getRand().nextDouble(0.75, 1.25));
	}
	else
	{
		creId = chooseFallbackGuard(strength, candidates);
		amount = guardStackSize(strength, creId.toEntity(LIBRARY)->getAIValue());
		logRmg->error("Zone %d: no allowed creature fits guard strength %d (guarded value %d), falling back to %d x %s",
			zone.getId(), strength, guardedValue, amount, creId.toEntity(LIBRARY)->getJsonKey());
	}
	
	auto & guardFactory = LIBRARY->objtypeh->getHandlerFor(Obj::MONSTER, creId);

	auto guard = std::dynamic_pointer_cast<CGCreature>(guardFactory.create(map.mapInstance->cb, nullptr));
	guard->initialCharacter = CGCreature::Character::HOSTILE;
	if(!zoneGuard)
		zone.getMonsterJoining().applyTo(*guard);
	auto hlp = std::make_unique<CStackInstance>(map.mapInstance->cb, creId, amount);
	//will be set during initialization
	guard->putStack(SlotID(0), std::move(hlp));
	return guard;
}

bool ObjectManager::addGuard(rmg::Object & object, si32 strength, bool zoneGuard)
{
	auto guard = chooseGuard(strength, zoneGuard);
	if(!guard)
		return false;
	
	// Prefer non-blocking tiles, if any
	auto entrableArea = object.getEntrableArea();
	if (entrableArea.empty())
	{
		entrableArea.add(object.getVisitablePosition());
	}

	rmg::Area entrableBorder = entrableArea.getBorderOutside();
	
	auto accessibleArea = object.getAccessibleArea();
	accessibleArea.erase_if([&](const int3 & tile)
	{
		return !entrableBorder.contains(tile);
	});
	
	if(accessibleArea.empty())
		return false;

	auto guardTiles = accessibleArea.getTilesVector();
	auto guardPos = *std::ranges::min_element(guardTiles, [&object](const int3 & l, const int3 & r)
	{
		auto p = object.getVisitablePosition();
		if(l.y > r.y)
			return true;
		
		if(l.y == r.y)
			return abs(l.x - p.x) < abs(r.x - p.x);
		
		return false;
	});
	
	auto & instance = object.addInstance(guard);
	instance.setAnyTemplate(zone.getRand()); //terrain is irrelevant for monsters, but monsters need some template now

	//Fix HoTA monsters with offset template
	auto visitableOffset = instance.object().getVisitableOffset();
	auto fixedPos = guardPos - object.getPosition() + visitableOffset;
	instance.setPosition(fixedPos);
		
	return true;
}

RequiredObjectInfo::RequiredObjectInfo():
	obj(nullptr),
	nearbyTarget(nullptr),
	guardStrength(0),
	createRoad(true)
{}

RequiredObjectInfo::RequiredObjectInfo(std::shared_ptr<CGObjectInstance> obj, ui32 guardStrength, bool createRoad, CGObjectInstance* nearbyTarget):
	obj(obj),
	nearbyTarget(nearbyTarget),
	guardStrength(guardStrength),
	createRoad(createRoad)
{}


