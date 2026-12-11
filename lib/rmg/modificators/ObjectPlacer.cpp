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
#include "ObjectManager.h"
#include "RoadPlacer.h"
#include "../Functions.h"
#include "../CMapGenerator.h"
#include "../PandoraBoxTreasures.h"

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

	ui32 guardStrength = guard.value_or(handler.getRMGInfo().value);
	// Random dwelling of given level becomes a dwelling of the zone's faction (see ObjectManager::placeObject).
	// Without a guard from the template, guard it according to the value of that native dwelling
	if(!guard.has_value() && id.primaryID == Obj::RANDOM_DWELLING_LVL)
	{
		ui32 nativeValue = getRandomDwellingValue(map, zone.getTownType(), id.secondaryID); // objectLvl1 has index 0
		if(nativeValue)
			guardStrength = nativeValue;
	}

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

ObjectPlacer::ObjectList ObjectPlacer::createObjects(const ObjectConfig::RequiredObjectSet & set)
{
	ObjectList objects;

	for(const auto & [objid, info] : set.objects)
	{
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

	addPandoraBoxes(objects, set.pandoraBoxes);
	return objects;
}
