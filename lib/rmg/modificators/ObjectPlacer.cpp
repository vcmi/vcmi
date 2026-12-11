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

	placeRequiredObjects(*manager);
}

void ObjectPlacer::init()
{
	DEPENDENCY(TownPlacer);
	DEPENDENCY(ConnectionsPlacer);
	POSTFUNCTION(ObjectManager);
	POSTFUNCTION(RoadPlacer);
}

bool ObjectPlacer::placeRequiredObjects(ObjectManager & manager)
{
	std::vector<std::pair<std::shared_ptr<CGObjectInstance>, ui32>> requiredObjects;

	for(const auto & [objid, info] : zone.getCustomObjects().getRequiredObjects())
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
			
			auto object = handler.create(map.mapInstance->cb, nullptr);
			if (object->asOwnable() && object->tempOwner == PlayerColor::UNFLAGGABLE)
				object->setOwner(PlayerColor::NEUTRAL);		

			requiredObjects.emplace_back(object, guardStrength);
		}
	}

	const auto customObjects = zone.getCustomObjects();
	for(const auto & entry : customObjects.getRequiredRandomDwellings())
	{
		const auto & dwelling = entry.second;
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
			const auto & handler = LIBRARY->objtypeh->getHandlerFor(candidate.id);
			auto object = handler.create(map.mapInstance->cb, nullptr);
			if(object->asOwnable() && object->tempOwner == PlayerColor::UNFLAGGABLE)
				object->setOwner(PlayerColor::NEUTRAL);

			const ui32 guardStrength = dwelling.guard.value_or(dwellingValue(map, candidate));
			requiredObjects.emplace_back(object, guardStrength);
		}
	}

	for(const auto & [spell, info] : customObjects.getRequiredScrolls())
	{
		ui32 guardStrength = info.second.has_value()
			? info.second.value()
			: ObjectConfig::getDefaultScrollValue(spell, generator.getConfig().scrollValues);
		for(int i = 0; i < info.first; ++i)
			requiredObjects.emplace_back(createSpellScroll(map, spell), guardStrength);
	}

	// Built like customObjects.pandoraBoxes entries; like pool boxes, never in water zones
	if(zone.getType() != ETemplateZoneType::WATER)
	{
		const PandoraBoxTreasures pandoraBoxes(zone, map, generator.getConfig());
		const auto natives = TreasureRewards::nativeCreatures(zone.getTownType());
		for(const auto & [name, box] : customObjects.getRequiredPandoraBoxes())
		{
			if(!box.count)
				continue;
			for(const auto & oi : pandoraBoxes.customBoxes({box.config}, natives))
			{
				for(int i = 0; i < box.count; ++i)
					requiredObjects.emplace_back(oi.generateObject(), box.guard.value_or(oi.value));
			}
		}
	}

	//Shuffle objects to avoid patterns, but don't shuffle key objects like towns
	RandomGeneratorUtil::randomShuffle(requiredObjects, zone.getRand());
	for (const auto& obj : requiredObjects)
	{
		manager.addRequiredObject(RequiredObjectInfo(obj.first, obj.second));
	}

	return true;
}
