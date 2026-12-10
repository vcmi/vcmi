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

ObjectPlacer::ObjectList ObjectPlacer::createObjects(const ObjectConfig::RequiredObjectSet & set)
{
	ObjectList objects;

	for(const auto & [objid, info] : set.objects)
	{
		for(int i = 0; i < info.first; ++i)
		{
			auto secondaryID = objid.secondaryID;
			// Unspecified subtype - pick random subobject
			if(secondaryID == -1)
			{
				auto subObjects = LIBRARY->objtypeh->knownSubObjects(objid.primaryID);
				vstd::erase_if(subObjects, [&](MapObjectSubID subID)
				{
					return LIBRARY->objtypeh->getHandlerFor(objid.primaryID, subID).getTemplates(zone.getTerrainType()).empty();
				});
				if(subObjects.empty())
				{
					logRmg->error("No subobjects of object type %d have graphics for terrain of zone %d", objid.primaryID, zone.getId());
					continue;
				}
				secondaryID = *RandomGeneratorUtil::nextItem(subObjects, zone.getRand());
			}
			auto & handler = LIBRARY->objtypeh->getHandlerFor(objid.primaryID, secondaryID);

			ui32 guardStrength = info.second.has_value() ? info.second.value() : handler.getRMGInfo().value;
			// Random dwelling of given level becomes a dwelling of the zone's faction (see ObjectManager::placeObject).
			// Without a guard from the template, guard it according to the value of that native dwelling
			if(!info.second.has_value() && objid.primaryID == Obj::RANDOM_DWELLING_LVL)
			{
				ui32 nativeValue = getRandomDwellingValue(map, zone.getTownType(), secondaryID); // objectLvl1 has index 0
				if(nativeValue)
					guardStrength = nativeValue;
			}

			auto object = handler.create(map.mapInstance->cb, nullptr);
			if (object->asOwnable() && object->tempOwner == PlayerColor::UNFLAGGABLE)
				object->setOwner(PlayerColor::NEUTRAL);

			objects.emplace_back(object, guardStrength);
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

	// Built like customObjects.pandoraBoxes entries; like pool boxes, never in water zones
	if(zone.getType() != ETemplateZoneType::WATER)
	{
		const PandoraBoxTreasures pandoraBoxes(zone, map, generator.getConfig());
		const auto natives = TreasureRewards::nativeCreatures(zone.getTownType());
		for(const auto & [name, box] : set.pandoraBoxes)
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

	return objects;
}
