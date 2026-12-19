/*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/

#include "StdInc.h"
#include "ObjectPlacer.h"
#include "TownPlacer.h"
#include "ConnectionsPlacer.h"
#include "../../mapObjectConstructors/AObjectTypeHandler.h"
#include "../../mapObjectConstructors/CObjectClassesHandler.h"
#include "../../mapping/CMap.h"
#include "../../GameLibrary.h"
#include "ObjectDistributor.h"
#include "ObjectManager.h"
#include "RoadPlacer.h"
#include "../Functions.h"
#include "../CMapGenerator.h"
#include "../PandoraBoxTreasures.h"
#include "../SeerHutTreasures.h"
#include "../TreasureRewards.h"

#include <vstd/RNG.h>

void ObjectPlacer::process()
{
	if(zone.getType() == ETemplateZoneType::SEALED)
		return;

	auto * manager = zone.getModificator<ObjectManager>();
	if(!manager)
	{
		logRmg->error("ObjectManager doesn't exist for zone %d, skip modificator %s", zone.getId(), getName());
		return;
	}

	const auto customObjects = zone.getCustomObjects();

	auto required = createObjects(customObjects.getRequiredSet());
	RandomGeneratorUtil::randomShuffle(required, zone.getRand());
	for(const auto & obj : required)
		manager->addRequiredObject(RequiredObjectInfo(obj.first, obj.second));

	auto close = createObjects(customObjects.getCloseSet());
	RandomGeneratorUtil::randomShuffle(close, zone.getRand());
	for(const auto & obj : close)
		manager->addCloseObject(RequiredObjectInfo(obj.first, obj.second));
}

void ObjectPlacer::init()
{
	DEPENDENCY(TownPlacer);
	DEPENDENCY(ConnectionsPlacer);
	DEPENDENCY_ALL(ObjectDistributor);
	POSTFUNCTION(ObjectManager);
	POSTFUNCTION(RoadPlacer);
}

std::optional<ObjectPlacer::ObjectList::value_type> ObjectPlacer::createObject(CompoundMapObjectID id, std::optional<ui32> guard)
{
	// Unspecified subtype - pick random subobject
	if(id.secondaryID == -1)
	{
		auto subObjects = LIBRARY->objtypeh->knownSubObjects(id.primaryID);
		vstd::erase_if(subObjects, [this, &id](MapObjectSubID subID)
		{
			return LIBRARY->objtypeh->getHandlerFor(id.primaryID, subID).getTemplates(zone.getTerrainType()).empty();
		});
		if(subObjects.empty())
		{
			logRmg->error("No subobjects of object type %d have graphics for terrain of zone %d", id.primaryID, zone.getId());
			return std::nullopt;
		}
		id.secondaryID = *RandomGeneratorUtil::nextItem(subObjects, zone.getRand());
	}
	const auto & handler = LIBRARY->objtypeh->getHandlerFor(id.primaryID, id.secondaryID);

	const ui32 guardStrength = guard.value_or(handler.getRMGInfo().value);

	auto object = handler.create(map.mapInstance->cb, nullptr);
	if (object->asOwnable() && object->tempOwner == PlayerColor::UNFLAGGABLE)
		object->setOwner(PlayerColor::NEUTRAL);

	return std::make_pair(object, guardStrength);
}

void ObjectPlacer::addPandoraBoxes(ObjectList & objects, const std::map<std::string, ObjectConfig::RequiredPandoraBox> & boxes)
{
	// Built like customObjects.pandoraBoxes entries; like pool boxes, never in water zones
	if(zone.getType() == ETemplateZoneType::WATER)
		return;

	const PandoraBoxTreasures pandoraBoxes(zone, map, generator.getConfig());
	const auto natives = TreasureRewards::nativeCreatures(zone.getTownType());
	for(const auto & [name, box] : boxes)
	{
		if(!box.count)
			continue;
		for(const auto & oi : pandoraBoxes.customBoxes({box.config}, natives))
		{
			for(int i = 0; i < box.count; ++i)
				objects.emplace_back(oi.generateObject(), box.guard.value_or(oi.value));
		}
	}
}

void ObjectPlacer::addSeerHuts(ObjectList & objects, const std::map<std::string, ObjectConfig::RequiredSeerHut> & huts)
{
	if(zone.getType() == ETemplateZoneType::WATER || huts.empty())
		return;

	const SeerHutTreasures seerHuts(zone, map, generator.getConfig());
	const auto natives = TreasureRewards::nativeCreatures(zone.getTownType());
	for(const auto & [name, hut] : huts)
	{
		if(!hut.count)
			continue;
		for(const auto & oi : seerHuts.requiredHuts({{name, hut}}, natives))
			objects.emplace_back(oi.generateObject(), hut.guard.value_or(oi.value));
	}
}

void ObjectPlacer::addRandomDwellings(ObjectList & objects, const std::map<ObjectConfig::RequiredRandomDwellingKey, ObjectConfig::RequiredRandomDwelling> & dwellings)
{
	for(const auto & dwelling : dwellings | std::views::values)
	{
		if(!dwelling.count)
			continue;

		const FactionID faction = dwelling.faction.value_or(zone.getTownType());
		const auto candidates = dwellingCandidates(faction, dwelling.level, zone.getTerrainType(), zone.getRand());
		if(candidates.empty())
		{
			logRmg->error("RMG required randomDwellingLvl objectLvl%d faction '%s' in zone %d has no matching dwelling; skipped",
				dwelling.level, FactionID::encode(faction.getNum()), zone.getId());
			continue;
		}

		for(int i = 0; i < dwelling.count; ++i)
		{
			const auto & candidate = *RandomGeneratorUtil::nextItem(candidates, zone.getRand());
			if(auto object = createObject(candidate.id, dwelling.guard.value_or(dwellingValue(map, candidate))))
				objects.push_back(*object);
		}
	}
}

ObjectPlacer::ObjectList ObjectPlacer::createObjects(const ObjectConfig::RequiredObjectSet & set)
{
	ObjectList objects;

	for(const auto & [objid, info] : set.objects)
	{
		if(!appliesToZoneFaction(objid, zone.getTownType()))
		{
			logRmg->debug("Skipping object %d.%d in zone %d: dwelling faction is not the zone faction",
				objid.primaryID, objid.secondaryID, zone.getId());
			continue;
		}
		for(int i = 0; i < info.first; ++i)
		{
			if(auto object = createObject(objid, info.second))
				objects.push_back(*object);
		}
	}

	for(const auto & [spell, info] : set.scrolls)
	{
		ui32 guardStrength = info.second.has_value()
			? info.second.value()
			: ObjectConfig::getDefaultScrollValue(spell, generator.getConfig().scrollValues);
		for(int i = 0; i < info.first; ++i)
			objects.emplace_back(createSpellScroll(map, spell), guardStrength);
	}

	addRandomDwellings(objects, set.randomDwellings);
	addPandoraBoxes(objects, set.pandoraBoxes);
	addSeerHuts(objects, set.seerHuts);
	return objects;
}
