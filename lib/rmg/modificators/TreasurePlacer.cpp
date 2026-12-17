/*
 * TreasurePlacer.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "TreasurePlacer.h"
#include "../CRmgTemplate.h"
#include "../CMapGenerator.h"
#include "../Functions.h"
#include "../PandoraBoxTreasures.h"
#include "../SeerHutTreasures.h"
#include "ObjectManager.h"
#include "RoadPlacer.h"
#include "ConnectionsPlacer.h"
#include "../RmgMap.h"
#include "../TileInfo.h"
#include "../CZonePlacer.h"
#include "PrisonHeroPlacer.h"
#include "QuestArtifactPlacer.h"
#include "../../mapObjectConstructors/AObjectTypeHandler.h"
#include "../../mapObjectConstructors/CObjectClassesHandler.h"
#include "../../mapObjectConstructors/DwellingInstanceConstructor.h"
#include "../../mapObjects/CGHeroInstance.h"
#include "../../mapObjects/MiscObjects.h"
#include "../../CCreatureHandler.h"
#include "../../entities/faction/CFaction.h"
#include "../../entities/faction/CTown.h"
#include "../../mapping/CMap.h"
#include "../../mapping/CMapEditManager.h"
#include "../../spells/CSpellHandler.h"


#include <vstd/RNG.h>

#include <limits>
#include <set>

namespace
{
ui16 nativeDwellingRarity(const DwellingCandidate & dwelling)
{
	const auto rmgInfo = LIBRARY->objtypeh->getHandlerFor(dwelling.id).getRMGInfo();
	if(rmgInfo.value)
		return static_cast<ui16>(rmgInfo.rarity);
	return ObjectConfig::NATIVE_DWELLING_RARITY;
}

struct ActiveConcreteDwellings
{
	std::set<CompoundMapObjectID> ids;
	std::set<const CCreature *> creatures;
};

// Concrete dwellings configured for the zone's faction take precedence over randomDwellingLvl entries for their creature
ActiveConcreteDwellings activeConcreteDwellings(const ObjectConfig & config, FactionID zoneFaction)
{
	ActiveConcreteDwellings result;
	for(const auto & object : config.getConfiguredObjects())
	{
		if(!appliesToZoneFaction(object.getCompoundID(), zoneFaction))
			continue;
		if(const auto dwelling = findDwelling(object.getCompoundID()))
		{
			result.ids.insert(dwelling->id);
			result.creatures.insert(dwelling->creature);
		}
	}
	return result;
}

// Explicit ban state of a dwelling (exact subtype first, then its whole type), or nullopt when not configured
std::optional<bool> dwellingBan(const std::map<CompoundMapObjectID, bool> & bans, const CompoundMapObjectID & id)
{
	auto exact = bans.find(id);
	if(exact != bans.end())
		return exact->second;
	if(id.secondaryID != -1)
	{
		auto type = bans.find(CompoundMapObjectID(id.primaryID, -1));
		if(type != bans.end())
			return type->second;
	}
	return std::nullopt;
}
}

void TreasurePlacer::process()
{
	if (zone.getType() == ETemplateZoneType::SEALED)
		return;

	if (zone.getMaxTreasureValue() == 0)
	{
		//No treasures at all
		return;
	}

	creatures = TreasureRewards::nativeCreatures(zone.getTownType());

	// Get default objects
	addAllPossibleObjects();
	// Override with custom objects
	objects.patchWithZoneConfig(zone, this);
	addCustomPandoraBoxes();
	addCustomSpellScrolls();
	addCustomSeerHuts();
	addRandomDwellings();

	auto * m = zone.getModificator<ObjectManager>();
	if(m)
		createTreasures(*m);
}

void TreasurePlacer::init()
{
	maxPrisons = 0; //Should be in the constructor, but we use macro for that
	DEPENDENCY(ObjectManager);
	DEPENDENCY(ConnectionsPlacer);
	DEPENDENCY_ALL(PrisonHeroPlacer);
	DEPENDENCY(RoadPlacer);
}

void TreasurePlacer::addObjectToRandomPool(const ObjectInfo& oi)
{
	if (oi.templates.empty())
	{
		logRmg->error("Attempt to add ObjectInfo with no templates! Value: %d", oi.value);
		return;
	}
	if (!oi.generateObject)
	{
		logRmg->error("Attempt to add ObjectInfo with no generateObject function! Value: %d", oi.value);
		return;
	}
	if (!oi.maxPerZone)
	{
		logRmg->warn("Attempt to add ObjectInfo with 0 maxPerZone! Value: %d", oi.value);
		return;
	}
	RecursiveLock lock(externalAccessMutex);
	objects.addObject(oi);
}

void TreasurePlacer::addAllPossibleObjects()
{
	addCommonObjects();
	addDwellings();
	addPandoraBoxes();
	addSeerHuts();
	addPrisons();
	addScrolls();
}

void TreasurePlacer::addCommonObjects()
{
	//objects with these IDs are added elsewhere, see addAllPossibleObjects()
	std::set<MapObjectID> excludedIDs = {
		Obj::PRISON,
		Obj::CREATURE_GENERATOR1,
		Obj::CREATURE_GENERATOR4,
		Obj::SPELL_SCROLL,
		Obj::PANDORAS_BOX,
		Obj::SEER_HUT
	};
	for(auto primaryID : LIBRARY->objtypeh->knownObjects())
	{
		if(excludedIDs.find(primaryID) != excludedIDs.end())
			continue;
		for(auto secondaryID : LIBRARY->objtypeh->knownSubObjects(primaryID))
		{
			auto & handler = LIBRARY->objtypeh->getHandlerFor(primaryID, secondaryID);
			if(!handler.isStaticObject() && handler.getRMGInfo().value)
			{
				const auto & rmgInfo = handler.getRMGInfo();
				if(!rmgInfo.rarity && LIBRARY->objtypeh->getObjectHandlerName(primaryID) == "mine")
				{
					//Mines have an rmg value for their guards but no rarity: MinePlacer places them, they are not random treasure
					logRmg->debug("Mine %s has no rmg rarity, not added as treasure", handler.getJsonKey());
					continue;
				}
				if (rmgInfo.mapLimit || rmgInfo.value > zone.getMaxTreasureValue())
				{
					//Skip objects with per-map limit here
					continue;
				}
				ObjectInfo oi(primaryID, secondaryID);
				setBasicProperties(oi, CompoundMapObjectID(primaryID, secondaryID));

				oi.value = rmgInfo.value;
				oi.probability = rmgInfo.rarity;
				oi.maxPerZone = rmgInfo.zoneLimit;

				if(!oi.templates.empty())
					addObjectToRandomPool(oi);
			}
		}
	}
}

void TreasurePlacer::setBasicProperties(ObjectInfo & oi, CompoundMapObjectID objid) const
{
	oi.generateObject = [this, objid]() -> std::shared_ptr<CGObjectInstance>
	{
		auto obj = LIBRARY->objtypeh->getHandlerFor(objid).create(map.mapInstance->cb, nullptr);
		// adjust ownership for ownable objects (such as dwellings)
		if (obj->asOwnable() && obj->tempOwner == PlayerColor::UNFLAGGABLE)
			obj->setOwner(PlayerColor::NEUTRAL);		
		return obj;
	};
	oi.setTemplates(objid.primaryID, objid.secondaryID, zone.getTerrainType());
}

void TreasurePlacer::addPrisons()
{
	//Generate Prison on water only if it has a template
	auto prisonTemplates = LIBRARY->objtypeh->getHandlerFor(Obj::PRISON, 0).getTemplates(zone.getTerrainType());
	if (!prisonTemplates.empty())
	{
		PrisonHeroPlacer * prisonHeroPlacer = nullptr;
		for(auto & z : map.getZones())
		{
			prisonHeroPlacer = z.second->getModificator<PrisonHeroPlacer>();
		 	if (prisonHeroPlacer)
			{
				break;
			}
		}

		//prisons
		//levels 1, 5, 10, 20, 30
		static const int prisonsLevels = std::min(generator.getConfig().prisonExperience.size(), generator.getConfig().prisonValues.size());

		size_t prisonsLeft = getMaxPrisons();
		for (int i = prisonsLevels - 1; i >= 0; i--)
		{
			ObjectInfo oi(Obj::PRISON, 0); // Create new instance which will hold destructor operation

			oi.value = generator.getConfig().prisonValues[i];
			if (oi.value > zone.getMaxTreasureValue())
			{
				continue;
			}

			oi.generateObject = [i, this, prisonHeroPlacer]() -> std::shared_ptr<CGObjectInstance>
			{
				HeroTypeID hid = prisonHeroPlacer->drawRandomHero();
				auto & factory = LIBRARY->objtypeh->getHandlerFor(Obj::PRISON, 0);
				auto obj = std::dynamic_pointer_cast<CGHeroInstance>(factory.create(map.mapInstance->cb, nullptr));

				obj->setHeroType(hid); //will be initialized later
				obj->exp = generator.getConfig().prisonExperience[i];
				obj->setOwner(PlayerColor::NEUTRAL);

				return obj;
			};
			oi.destroyObject = [prisonHeroPlacer](CGObjectInstance& obj)
			{
				// Hero can be used again
				auto & hero = dynamic_cast<CGHeroInstance&>(obj);
				prisonHeroPlacer->restoreDrawnHero(hero.getHeroTypeID());
			};

			oi.setTemplates(Obj::PRISON, 0, zone.getTerrainType());
			oi.value = generator.getConfig().prisonValues[i];
			oi.probability = 30;

			//Distribute all allowed prisons, starting from the most valuable
			oi.maxPerZone = (std::ceil((float)prisonsLeft / (i + 1)));
			prisonsLeft -= oi.maxPerZone;
			if(!oi.templates.empty())
				addObjectToRandomPool(oi);
		}
	}
}

void TreasurePlacer::addDwellings()
{
	if(zone.getType() == ETemplateZoneType::WATER)
		return;

	for(const auto & dwelling : factionDwellings(zone.getTownType(), zone.getTerrainType()))
	{
		ObjectInfo oi(dwelling.id.primaryID, dwelling.id.secondaryID);
		setBasicProperties(oi, dwelling.id);

		auto rmgInfo = LIBRARY->objtypeh->getHandlerFor(dwelling.id).getRMGInfo();
		if(rmgInfo.value)
		{
			if(rmgInfo.value > zone.getMaxTreasureValue())
				continue;
			if(rmgInfo.zoneLimit != std::numeric_limits<ui32>::max())
				oi.maxPerZone = rmgInfo.zoneLimit;
		}
		oi.value = dwellingValue(map, dwelling);
		oi.probability = nativeDwellingRarity(dwelling);
		if(!oi.templates.empty())
			addObjectToRandomPool(oi);
	}
}

bool TreasurePlacer::applyCommonObjectDefaults(ObjectInfo & object, const RandomMapInfo & defaults)
{
	if(object.value == 0)
		object.value = defaults.value;
	if(object.probability == 0)
		object.probability = static_cast<ui16>(defaults.rarity);
	return object.value != 0 && object.probability != 0;
}

void TreasurePlacer::addRandomDwellings()
{
	if(zone.getType() == ETemplateZoneType::WATER)
		return;

	const auto config = zone.getCustomObjects();
	const auto terrain = zone.getTerrainType();
	const auto activeConcrete = activeConcreteDwellings(config, zone.getTownType());

	for(const auto & entry : config.getRandomDwellings())
	{
		const FactionID faction = entry.faction.value_or(zone.getTownType());
		auto candidates = dwellingCandidates(faction, entry.level, terrain, zone.getRand());
		if(candidates.empty())
		{
			logRmg->warn("RMG randomDwellingLvl objectLvl%d faction '%s' in zone %d has no matching dwelling; skipped",
				entry.level, FactionID::encode(faction.getNum()), zone.getId());
			continue;
		}

		std::set<CompoundMapObjectID> eraseIds;
		for(const auto & dwelling : factionDwellings(faction, terrain))
		{
			if(dwelling.creature->getLevel() == static_cast<int>(entry.level) && !activeConcrete.ids.count(dwelling.id))
				eraseIds.insert(dwelling.id);
		}
		vstd::erase_if(objects.getPossibleObjects(), [&eraseIds](const ObjectInfo & oi)
		{
			return eraseIds.count(oi.getCompoundID());
		});

		const auto & bans = config.getObjectBans();
		vstd::erase_if(candidates, [this, &bans, &entry, &activeConcrete](const DwellingCandidate & candidate)
		{
			if(activeConcrete.creatures.count(candidate.creature))
				return true;
			if(const auto ban = dwellingBan(bans, candidate.id))
				return *ban;

			const ui32 value = entry.value.value_or(dwellingValue(map, candidate));
			return value > zone.getMaxTreasureValue();
		});

		// Each alternative creature of the level gets the entry's full rarity and zone limit
		for(const auto & candidate : candidates)
		{
			ObjectInfo oi(candidate.id.primaryID, candidate.id.secondaryID);
			setBasicProperties(oi, candidate.id);
			oi.value = entry.value.value_or(dwellingValue(map, candidate));
			oi.probability = entry.rarity.value_or(ObjectConfig::NATIVE_DWELLING_RARITY);
			oi.maxPerZone = entry.zoneLimit ? entry.zoneLimit : std::numeric_limits<ui32>::max();
			addObjectToRandomPool(oi);
		}
	}
}

void TreasurePlacer::addScrolls()
{
	if(zone.getType() == ETemplateZoneType::WATER)
		return;

	ObjectInfo oi(Obj::SPELL_SCROLL, 0);

	for(int i = 0; i < generator.getConfig().scrollValues.size(); i++)
	{
		oi.generateObject = [i, this]() -> std::shared_ptr<CGObjectInstance>
		{
			std::vector<SpellID> out;
			
			for(auto spellID : LIBRARY->spellh->getDefaultAllowed())
			{
				if(map.isAllowedSpell(spellID) && spellID.toSpell()->getLevel() == i + 1)
					out.push_back(spellID);
			}
			return createSpellScroll(map, *RandomGeneratorUtil::nextItem(out, zone.getRand()));
		};
		oi.setTemplates(Obj::SPELL_SCROLL, 0, zone.getTerrainType());
		oi.value = generator.getConfig().scrollValues[i];
		oi.probability = 30;
		if(!oi.templates.empty())
			addObjectToRandomPool(oi);
	}
	
}

void TreasurePlacer::addPandoraBoxes()
{
	if(zone.getType() == ETemplateZoneType::WATER)
		return;

	for(const auto & oi : PandoraBoxTreasures(zone, map, generator.getConfig()).builtInBoxes(creatures))
		addObjectToRandomPool(oi);
}

void TreasurePlacer::addCustomPandoraBoxes()
{
	if(zone.getType() == ETemplateZoneType::WATER)
		return;

	for(const auto & oi : PandoraBoxTreasures(zone, map, generator.getConfig()).customBoxes(creatures))
		addObjectToRandomPool(oi);
}

void TreasurePlacer::addCustomSpellScrolls()
{
	if(zone.getType() == ETemplateZoneType::WATER)
		return;

	// getCustomObjects() returns a copy: keep it alive for the loop
	const auto customObjects = zone.getCustomObjects();
	for(const auto & scroll : customObjects.getSpellScrolls())
	{
		ObjectInfo oi(Obj::SPELL_SCROLL, 0);
		oi.setTemplates(Obj::SPELL_SCROLL, 0, zone.getTerrainType());
		oi.value = scroll.value.value_or(ObjectConfig::getDefaultScrollValue(scroll.spell, generator.getConfig().scrollValues));
		if(!oi.value)
		{
			logRmg->error("RMG spellScrolls entry for '%s' has no value and its spell level has no scrolls.value; skipped", SpellID::encode(scroll.spell.getNum()));
			continue;
		}
		oi.probability = scroll.rarity.value_or(30);
		oi.maxPerZone = scroll.zoneLimit ? scroll.zoneLimit : std::numeric_limits<ui32>::max();
		oi.generateObject = [this, spell = scroll.spell]() -> std::shared_ptr<CGObjectInstance>
		{
			return createSpellScroll(map, spell);
		};
		addObjectToRandomPool(oi);
	}
}

void TreasurePlacer::addSeerHuts()
{
	auto selection = SeerHutTreasures(zone, map, generator.getConfig()).select(creatures);
	for(const auto & oi : selection.builtIn)
		addObjectToRandomPool(oi);
	customSeerHuts = std::move(selection.custom);
}

void TreasurePlacer::addCustomSeerHuts()
{
	for(const auto & oi : customSeerHuts)
		addObjectToRandomPool(oi);
}

void TreasurePlacer::setMaxPrisons(size_t count)
{
	RecursiveLock lock(externalAccessMutex);
	maxPrisons = count;
}

size_t TreasurePlacer::getMaxPrisons() const
{
	RecursiveLock lock(externalAccessMutex);
	return maxPrisons;
}

bool TreasurePlacer::isGuardNeededForTreasure(int value)
{// no guard in a zone with "monsters: none" and for small treasures; water zones cen get monster strength ZONE_NONE elsewhere if needed
	return zone.monsterStrength != EMonsterStrength::ZONE_NONE && value > minGuardedValue;
}

std::vector<ObjectInfo*> TreasurePlacer::prepareTreasurePile(const CTreasureInfo& treasureInfo)
{
	std::vector<ObjectInfo*> objectInfos;
	int maxValue = treasureInfo.max;
	int minValue = treasureInfo.min;
	
	const ui32 desiredValue = zone.getRand().nextInt(minValue, maxValue);
	
	int currentValue = 0;
	bool hasLargeObject = false;
	while(currentValue <= static_cast<int>(desiredValue) - 100) //no objects with value below 100 are available
	{
		// FIXME: Pointer might be invalidated after this
		auto * oi = getRandomObject(desiredValue, currentValue, !hasLargeObject, objectInfos);
		if(!oi) //fail
			break;
		
		if(isVisitableFromTop(oi->templates))
		{
			objectInfos.push_back(oi);
		}
		else
		{
			objectInfos.insert(objectInfos.begin(), oi); //large object shall at first place
			hasLargeObject = true;
		}
		
		//remove from possible objects
		assert(oi->maxPerZone);
		oi->maxPerZone--;
		
		currentValue += oi->value;

		if (currentValue >= minValue)
		{
			// 50% chance to end right here
			if (zone.getRand().nextInt(0, 1) == 1)
				break;
		}
	}
	
	return objectInfos;
}

rmg::Object TreasurePlacer::constructTreasurePile(const std::vector<ObjectInfo*> & treasureInfos)
{
	rmg::Object rmgObject;
	for(const auto & oi : treasureInfos)
	{
		auto blockedArea = rmgObject.getArea();
		auto entrableArea = rmgObject.getEntrableArea();
		auto accessibleArea = rmgObject.getAccessibleArea();
		
		if(rmgObject.instances().empty())
		{
			rmgObject.setValue(0);
			accessibleArea.add(int3());
		}
		
		auto object = generateTreasureObject(*oi);
		if(!object)
			continue;

		//Put object in accessible area next to entrable area (excluding blockvis tiles)
		if (!entrableArea.empty())
		{
			auto entrableBorder = entrableArea.getBorderOutside();
			accessibleArea.erase_if([&](const int3 & tile)
			{
				return !entrableBorder.count(tile);
			});
		}

		auto & instance = rmgObject.addInstance(object);
		rmgObject.setValue(rmgObject.getValue() + oi->value);
		instance.onCleared = oi->destroyObject;

		if(!positionPileInstance(rmgObject, instance, std::move(accessibleArea), blockedArea))
		{
			//fail - fallback
			rmgObject.clear();
			return rmgObject;
		}
	}
	return rmgObject;
}

std::shared_ptr<CGObjectInstance> TreasurePlacer::generateTreasureObject(const ObjectInfo & oi)
{
	if (!oi.generateObject)
	{
		logRmg->error("ObjectInfo has no generateObject function! Templates: %d", oi.templates.size());
		return nullptr;
	}

	auto object = oi.generateObject();
	object->rmgValue = oi.value;
	if(oi.templates.empty())
	{
		logRmg->warn("Deleting randomized object with no templates: %s", object->getObjectNameTextID());
		if (oi.destroyObject)
			oi.destroyObject(*object);
		return nullptr;
	}

	auto templates = object->getObjectHandler().getMostSpecificTemplates(zone.getTerrainType());

	if (templates.empty())
	{
		throw rmgException(boost::str(boost::format("Did not find template for object (%d,%d) at %s") % object->ID.getNum() % object->subID.getNum() % zone.getTerrainType().encode(zone.getTerrainType().getNum())));
	}

	object->appearance = *RandomGeneratorUtil::nextItem(templates, zone.getRand());
	return object;
}

bool TreasurePlacer::positionPileInstance(rmg::Object & pile, rmg::Object::Instance & instance, rmg::Area accessibleArea, const rmg::Area & blockedArea)
{
	while(!accessibleArea.empty())
	{
		int3 nextPos = *RandomGeneratorUtil::nextItem(accessibleArea.getTilesVector(), zone.getRand());
		instance.setPosition(nextPos - pile.getPosition());
		
		auto instanceAccessibleArea = instance.getAccessibleArea();
		if(instance.getBlockedArea().getTilesVector().size() == 1 && instance.object().isVisitableFromTop() && !instance.object().isBlockedVisitable())
			instanceAccessibleArea.add(instance.getVisitablePosition());
		
		//Do not clean up after first object
		if(pile.instances().size() == 1)
			return true;

		if(!blockedArea.overlap(instance.getBlockedArea()) && accessibleArea.overlap(instanceAccessibleArea))
			return true;

		//fail - new position
		accessibleArea.erase(nextPos);
	}
	return false;
}

bool TreasurePlacer::isVisitableFromTop(const std::vector<std::shared_ptr<const ObjectTemplate>> & templates)
{
	return std::ranges::all_of(templates, [](const auto & t){ return LIBRARY->objtypeh->getHandlerFor(t->id, t->subid).isVisitableFromTop(); });
}

ObjectInfo * TreasurePlacer::getRandomObject(ui32 desiredValue, ui32 currentValue, bool allowLargeObjects, const std::vector<ObjectInfo*> & pile)
{
	std::vector<std::pair<ui32, ObjectInfo*>> thresholds; //handle complex object via pointer
	ui32 total = 0;
	
	//calculate actual treasure value range based on remaining value
	ui32 maxVal = desiredValue - currentValue;
	ui32 minValue = static_cast<ui32>(0.25f * (desiredValue - currentValue));
	
	for(ObjectInfo & oi : objects.getPossibleObjects()) //copy constructor turned out to be costly
	{
		if(oi.value > maxVal)
			break; //this assumes values are sorted in ascending order
		
		if(!isVisitableFromTop(oi.templates) && !allowLargeObjects)
			continue;

		if(!canJoinTreasurePile(oi, pile))
			continue;

		if(oi.value >= minValue && oi.maxPerZone > 0)
		{
			total += oi.probability;
			thresholds.emplace_back(total, &oi);
		}
	}
	
	if(thresholds.empty())
	{
		return nullptr;
	}
	else
	{
		int r = zone.getRand().nextInt(1, total);
		auto sorter = [](const std::pair<ui32, ObjectInfo *> & rhs, const ui32 lhs) -> bool 
		{
			return static_cast<int>(rhs.first) < lhs; 
		};

		//binary search = fastest
		auto it = std::lower_bound(thresholds.begin(), thresholds.end(), r, sorter);
		return it->second;
	}
}

float TreasurePlacer::guardedPileWeight(const ObjectManager & manager, const rmg::Object & pile, float minDistance, const rmg::Area & roads, const rmg::Area & nextToRoad, ui32 blockingGuardMaxValue)
{
	// Guard cannot be adjacent to road, but blocked side of an object could be
	if (pile.getValue() > blockingGuardMaxValue && nextToRoad.contains(pile.getGuardPos()))
	{
		return -1.f;
	}

	float bestDistance = manager.placementDistance(pile, minDistance, roads);
	if (bestDistance < 0)
		return -1.f;

	// Add huge penalty for objects hiding roads
	if (pile.getBorderAbove().overlap(roads))
		bestDistance /= 10.0f;

	return bestDistance;
}

bool TreasurePlacer::placePile(ObjectManager & manager, rmg::Object & pile, float minDistance, const rmg::Area & roads, const rmg::Area & nextToRoad, ui32 blockingGuardMaxValue)
{
	const bool guarded = pile.isGuarded();

	auto path = rmg::Path::invalid();

	{
		Zone::Lock lock(zone.areaMutex); //We are going to subtract this area

		// Guarded piles, and piles that cannot be removed, are not placed on roads
		const bool avoidRoads = guarded || !pile.getRemovableArea().contains(pile.getArea());
		const auto & searchArea = zone.areaPossible().get(); // live area, under our lock
		auto searchFilter = [this, minDistance, &roads, avoidRoads](const int3 & tile) -> bool
		{
			if (map.getNearestObjectDistance(tile) < minDistance)
				return false;
			return !(avoidRoads && roads.contains(tile));
		};

		if (guarded)
		{
			auto weight = [&manager, &pile, minDistance, &roads, &nextToRoad, blockingGuardMaxValue](const int3 &)
			{
				return guardedPileWeight(manager, pile, minDistance, roads, nextToRoad, blockingGuardMaxValue);
			};
			path = manager.placeAndConnectObject(searchArea, pile, weight, {.optimizer = ObjectManager::OptimizeType::BOTH, .stopDistance = minDistance, .filter = searchFilter});
		}
		else
		{
			path = manager.placeAndConnectObject(searchArea, pile, minDistance, {.optimizer = ObjectManager::OptimizeType::DISTANCE, .stopDistance = minDistance, .filter = searchFilter});
		}
	}

	if (!path.valid())
		return false;

	zone.connectPath(path);
	manager.placeObject(pile, guarded, true);
	// Record dump tiles from the placed map objects; querying rmg::Object areas here changes the generated map
	const auto * guard = guarded ? pile.instances().back() : nullptr;
	auto * qap = zone.getModificator<QuestArtifactPlacer>();
	for(auto * instance : pile.instances())
	{
		auto & target = instance == guard ? guards : treasureArea;
		for(const auto & tile : instance->object().getBlockedPos())
			target.add(tile);
		if(instance->object().isVisitable())
			target.add(instance->object().visitablePos());

		if(!qap)
			continue;
		switch(instance->object().ID.toEnum())
		{
			case Obj::RANDOM_TREASURE_ART:
			case Obj::RANDOM_MINOR_ART:
			case Obj::RANDOM_MAJOR_ART:
			case Obj::RANDOM_RELIC_ART:
			case Obj::PANDORAS_BOX:
				qap->rememberPotentialArtifactToReplace(&instance->object(), instance->object().rmgValue);
				break;
			default:
				break;
		}
	}
	return true;
}

void TreasurePlacer::createTreasures(ObjectManager& manager)
{
	int mapMonsterStrength = map.getMapGenOptions().getMonsterStrength();
	int monsterStrength = (zone.monsterStrength == EMonsterStrength::ZONE_NONE ? 0 : zone.monsterStrength + mapMonsterStrength - 1); //array index from 0 to 4; pick any correct value for ZONE_NONE, minGuardedValue won't be used in this case anyway
	static const int minGuardedValues[] = { 6500, 4167, 3000, 1833, 1333 };
	minGuardedValue = minGuardedValues[monsterStrength];
	const auto blockingGuardMaxValue = zone.getMaxTreasureValue() / 3;

	auto valueComparator = [](const CTreasureInfo& lhs, const CTreasureInfo& rhs) -> bool
	{
		return lhs.max > rhs.max;
	};

	auto restoreZoneLimits = [](const std::vector<ObjectInfo*>& treasurePile)
	{
		for (auto* oi : treasurePile)
		{
			oi->maxPerZone++;
		}
	};

	rmg::Area roads;
	auto rp = zone.getModificator<RoadPlacer>();
	if (rp)
	{
		roads = rp->getRoads();
	}
	rmg::Area nextToRoad(roads.getBorderOutside());

	//place biggest treasures first at large distance, place smaller ones inbetween
	auto treasureInfo = zone.getTreasureInfo();
	std::ranges::sort(treasureInfo, valueComparator);

	//sort treasures by ascending value so we can stop checking treasures with too high value
	objects.sortPossibleObjects();

	const size_t size = zone.area()->getTilesVector().size();
	// Objects placed so far, before any treasure of this zone: mines, towns, monoliths, connection guards
	const size_t preplacedObjects = manager.getPlacedObjectsCount();

	int totalDensity = 0;

	// Object of a pile with the most blocked tiles in any of its templates; the more valuable one of equal size
	auto largestObject = [](const std::vector<ObjectInfo *> & pile) -> ObjectInfo *
	{
		auto blockedTiles = [](const ObjectInfo * oi)
		{
			size_t result = 0;
			for (const auto & objectTemplate : oi->templates)
				vstd::amax(result, objectTemplate->getBlockedOffsets().size());
			return result;
		};
		return *std::ranges::max_element(pile, [&blockedTiles](const ObjectInfo * lhs, const ObjectInfo * rhs)
		{
			return std::make_pair(blockedTiles(lhs), lhs->value) < std::make_pair(blockedTiles(rhs), rhs->value);
		});
	};

	for (const auto & tier : treasureInfo)
	{
		//discard objects with too high value to be ever placed
		objects.discardObjectsAboveValue(tier.max);

		totalDensity += tier.density;

		// Density is the number of treasure piles the tier tries to place: one per 400 / density tiles
		const int DENSITY_CONSTANT = 400;
		const size_t count = (size * tier.density) / DENSITY_CONSTANT;

		const float minDistance = treasureMinDistance(tier.min, totalDensity, preplacedObjects, size);

		// Each pile is drawn and placed before the next one, so a pile that does not fit gives its objects back to the pool at once
		size_t placedObjects = 0;
		size_t placedPiles = 0;
		size_t drawnPiles = 0;
		size_t emptyPiles = 0;

		// Objects that leave the pool until the tier ends, with their zone limits kept here
		std::vector<std::pair<ObjectInfo *, ui32>> excludedFromTier;
		auto excludeFromTier = [&excludedFromTier](ObjectInfo * oi)
		{
			if (oi->maxPerZone == 0)
				return;
			excludedFromTier.emplace_back(oi, oi->maxPerZone);
			oi->maxPerZone = 0;
		};
		// How many failed piles of this tier each object was the largest object of
		const int MAX_FAILURES_AS_LARGEST = 10;
		std::map<ObjectInfo *, int> failuresAsLargest;

		while(drawnPiles < count && emptyPiles < count)
		{
			auto treasurePileInfos = prepareTreasurePile(tier);
			if (treasurePileInfos.empty())
			{
				emptyPiles++; //Exit potentially infinite loop for bad settings
				continue;
			}
			drawnPiles++;

			int value = std::accumulate(treasurePileInfos.begin(), treasurePileInfos.end(), 0,
				[](int v, const ObjectInfo* oi)
			{
				return v + oi->value;
			});

			bool placed = false;
			const ui32 maxPileGenerationAttempts = 2;
			for (ui32 attempt = 0; attempt < maxPileGenerationAttempts; attempt++)
			{
				auto rmgObject = constructTreasurePile(treasurePileInfos);
				if (rmgObject.instances().empty())
					continue;

				//guard treasure pile
				const bool standalonePile = std::ranges::any_of(treasurePileInfos, [](const ObjectInfo * oi)
				{
					return oi->isStandalone();
				});
				bool guarded = !standalonePile && isGuardNeededForTreasure(value);
				if (guarded)
					manager.addGuard(rmgObject, value);

				placed = placePile(manager, rmgObject, minDistance, roads, nextToRoad, blockingGuardMaxValue);
				if (!placed)
					rmgObject.clear(); // A dropped pile returns its prison heroes and quest artifacts to their pools
				break;
			}

			if (placed)
			{
				placedPiles++;
				placedObjects += treasurePileInfos.size();
			}
			else
			{
				restoreZoneLimits(treasurePileInfos);
				// An object that does not fit on its own leaves the pool for this tier: no pile containing it would fit either
				if (treasurePileInfos.size() == 1)
					excludeFromTier(treasurePileInfos.front());
				// The largest object of a failed pile is the likely cause: after too many such failures it leaves the pool for this tier
				else if (++failuresAsLargest[largestObject(treasurePileInfos)] >= MAX_FAILURES_AS_LARGEST)
					excludeFromTier(largestObject(treasurePileInfos));
			}
		}

		// Excluded objects return for lower tiers, where piles keep a smaller distance
		for (const auto & [oi, zoneLimit] : excludedFromTier)
			oi->maxPerZone = zoneLimit;

		logRmg->debug("Zone %d treasure tier %d-%d: requested %d piles, placed %d of %d piles with %d objects, minDistance %.2f, preplaced %d, area %d",
			zone.getId(), tier.min, tier.max, count, placedPiles, drawnPiles, placedObjects, minDistance, preplacedObjects, size);
	}
}

char TreasurePlacer::dump(const int3 & t)
{
	if(guards.contains(t))
		return '!';
	if(treasureArea.contains(t))
		return '$';
	
	return Modificator::dump(t);
}

std::string TreasurePlacer::dumpLegend() const
{
	return "! guard\n"
		"$ treasure\n"
		+ Modificator::dumpLegend();
}

void TreasurePlacer::ObjectPool::addObject(const ObjectInfo & info)
{
	if(info.probability == 0)
	{
		//getRandomObject cannot draw from candidates whose rarities sum to 0
		logRmg->warn("RMG object %s (value %d) has rarity 0 and is not added to the treasure pool", LIBRARY->objtypeh->getHandlerFor(info.getCompoundID()).getJsonKey(), info.value);
		return;
	}
	possibleObjects.push_back(info);
}

void TreasurePlacer::ObjectPool::updateObject(MapObjectID id, MapObjectSubID subid, ObjectInfo info)
{
	/*
	Handle separately:
		- Dwellings
		- Prisons
		- Seer huts (quests)
		- Pandora Boxes
	*/
	// FIXME: This will drop all templates
	customObjects.insert(std::make_pair(CompoundMapObjectID(id, subid), info));
}

void TreasurePlacer::ObjectPool::patchWithZoneConfig(const Zone & zone, TreasurePlacer * tp)
{
	// FIXME: Wycina wszystkie obiekty poza pandorami i dwellami :?

	// Copy standard objects if they are not already modified
	/*
	for (const auto & object : possibleObjects)
	{
		for (const auto & templ : object.templates)
		{
			// FIXME: Objects with same temmplates (Pandora boxes) are not added
			CompoundMapObjectID key(templ->id, templ->subid);
			if (!vstd::contains(customObjects, key))
			{
				customObjects[key] = object;
			}
		}
	}
	*/
	const auto config = zone.getCustomObjects();
	const FactionID zoneFaction = zone.getTownType();
	std::set<CompoundMapObjectID> configuredIds;
	std::vector<ObjectInfo> configuredObjects;
	for(const auto & object : config.getConfiguredObjects())
	{
		if(!appliesToZoneFaction(object.getCompoundID(), zoneFaction))
			continue;
		configuredIds.insert(object.getCompoundID());
		configuredObjects.push_back(object);
	}

	vstd::erase_if(possibleObjects, [&config, &configuredIds](const ObjectInfo & oi) -> bool
	{
		auto id = oi.getCompoundID();
		if(config.isObjectBanned(id) || configuredIds.count(id))
		{
			logRmg->debug("Removing object %d.%d from possible objects", id.primaryID, id.secondaryID);
			return true;
		}
		return false;
	});

	// FIXME: Access TreasurePlacer from ObjectPool
	for (auto & object : configuredObjects)
	{
		tp->setBasicProperties(object, object.getCompoundID());
		RandomMapInfo defaults = LIBRARY->objtypeh->getHandlerFor(object.getCompoundID()).getRMGInfo();
		if(const auto dwelling = findDwelling(object.getCompoundID()))
		{
			defaults.value = dwellingValue(tp->map, *dwelling);
			defaults.rarity = nativeDwellingRarity(*dwelling);
		}
		if(!TreasurePlacer::applyCommonObjectDefaults(object, defaults))
		{
			logRmg->error("RMG commonObjects entry for %d.%d has no value or rarity and the object has no rmg default; skipped", object.primaryID, object.secondaryID);
			continue;
		}
		addObject(object);
		logRmg->debug("Added custom object of type %d.%d", object.primaryID, object.secondaryID);
	}
	// TODO: Overwrite or add to possibleObjects

	// FIXME: Protect with mutex as well?
	/*
	for (const auto & customObject : customObjects)
	{
		addObject(customObject.second);
	}
	*/
	// TODO: Consider adding custom Pandora boxes with arbitrary content
}

std::vector<ObjectInfo> & TreasurePlacer::ObjectPool::getPossibleObjects()
{
	return possibleObjects;
}

void TreasurePlacer::ObjectPool::sortPossibleObjects()
{
	std::ranges::sort(possibleObjects, [](const ObjectInfo& oi1, const ObjectInfo& oi2) -> bool
	{
		return oi1.value < oi2.value;
	});
}

void TreasurePlacer::ObjectPool::discardObjectsAboveValue(ui32 value)
{
	vstd::erase_if(possibleObjects, [value](const ObjectInfo& oi) -> bool
	{
		return oi.value > value;
	});
}

