/*
* ObjectDistributor.cpp, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/

#include "StdInc.h"
#include "ObjectDistributor.h"

#include "../../GameLibrary.h"
#include "../RmgMap.h"
#include "../CMapGenerator.h"
#include "../CZonePlacer.h"
#include "../TreasureRewards.h"
#include "TreasurePlacer.h"
#include "PrisonHeroPlacer.h"
#include "QuestArtifactPlacer.h"
#include "TownPlacer.h"
#include "TerrainPainter.h"
#include "../../mapObjectConstructors/AObjectTypeHandler.h"
#include "../../mapObjectConstructors/CObjectClassesHandler.h"
#include "../../mapObjects/MapObjects.h"
#include "../Functions.h"
#include "../RmgObject.h"

#include <vstd/RNG.h>

void ObjectDistributor::process()
{
	distributeLimitedObjects();
	distributePrisons();
	distributeSeerHuts();
}

void ObjectDistributor::init()
{
	//All of the terrain types need to be determined
	DEPENDENCY_ALL(TerrainPainter);
	POSTFUNCTION(TreasurePlacer);
}

void ObjectDistributor::distributeLimitedObjects()
{
	// objects with these IDs need special placement / construction logic
	std::set<MapObjectID> excludedIDs = {
		Obj::CREATURE_GENERATOR1,
		Obj::CREATURE_GENERATOR4,
	};
	auto zones = map.getZones();

	for (auto primaryID : LIBRARY->objtypeh->knownObjects())
	{
		for (auto secondaryID : LIBRARY->objtypeh->knownSubObjects(primaryID))
		{
			auto & handler = LIBRARY->objtypeh->getHandlerFor(primaryID, secondaryID);
			if (!handler.isStaticObject() && handler.getRMGInfo().value)
			{
				auto rmgInfo = handler.getRMGInfo();

				//Skip objects which don't have global per-map limit here 
				if (rmgInfo.mapLimit)
				{
					if(excludedIDs.find(primaryID) != excludedIDs.end())
					{
						logRmg->error("ObjectDistributor: Object %s does not support per-map limit", handler.getJsonKey());
						continue;
					}

					//Count all zones where this object can be placed
					std::vector<std::shared_ptr<Zone>> matchingZones;

					for (const auto& it : zones)
					{
						if (!handler.getTemplates(it.second->getTerrainType()).empty() &&
							rmgInfo.value <= it.second->getMaxTreasureValue())
						{
							matchingZones.push_back(it.second);
						}
					}

					size_t numZones = matchingZones.size();
					if (!numZones)
						continue;

					auto rmgInfo = handler.getRMGInfo();

					RandomGeneratorUtil::randomShuffle(matchingZones, zone.getRand());
					for (auto& zone : matchingZones)
					{
						ObjectInfo oi(primaryID, secondaryID);
						
						oi.generateObject = [cb=map.mapInstance->cb, primaryID, secondaryID]()
						{
							return LIBRARY->objtypeh->getHandlerFor(primaryID, secondaryID).create(cb, nullptr);
						};
						
						oi.value = rmgInfo.value;
						oi.probability = rmgInfo.rarity;
						oi.setTemplates(primaryID, secondaryID, zone->getTerrainType());

						//Rounding up will make sure all possible objects are exhausted
						uint32_t mapLimit = rmgInfo.mapLimit.value();
						uint32_t maxPerZone = std::ceil(float(mapLimit) / numZones);

						//But not more than zone limit
						oi.maxPerZone = std::min(maxPerZone, rmgInfo.zoneLimit);
						numZones--;

						rmgInfo.setMapLimit(mapLimit - oi.maxPerZone);
						//Don't add objects with 0 count remaining
						if(oi.maxPerZone && !oi.templates.empty())
						{
							zone->getModificator<TreasurePlacer>()->addObjectToRandomPool(oi);
						}
					}
				}
			}
		}
	}
}

std::vector<size_t> ObjectDistributor::questArtifactBudgets(const std::vector<SeerHutTreasures::Reservation> & reservations, size_t available)
{
	const size_t n = reservations.size();
	std::vector<size_t> budgets(n, 0);
	if(!n)
		return budgets;

	for(size_t i = 0; i < n; ++i)
	{
		const size_t give = std::min(reservations[i].required, available);
		budgets[i] += give;
		available -= give;
	}
	for(size_t i = 0; i < n; ++i)
	{
		const size_t give = std::min(reservations[i].pool, available);
		budgets[i] += give;
		available -= give;
	}
	for(int i = static_cast<int>(n) - 1; i >= 0; --i)
	{
		const size_t local = static_cast<size_t>(std::ceil(static_cast<float>(available) / (i + 1)));
		available -= local;
		budgets[i] += local;
	}
	return budgets;
}

void ObjectDistributor::distributeSeerHuts()
{
	const auto & zoneMap = map.getZones();
	RmgMap::ZoneVector zones(zoneMap.begin(), zoneMap.end());
	RandomGeneratorUtil::randomShuffle(zones, zone.getRand());

	RmgMap::ZoneVector kept;
	kept.reserve(zones.size());
	for(const auto & entry : zones)
	{
		auto zonePtr = entry.second;
		auto * qap = zonePtr->getModificator<QuestArtifactPlacer>();
		if(!qap)
			continue; // water zones: silent

		const auto & distances = generator.getZonePlacer()->getDistanceMap().at(zonePtr->getId());
		const auto tiers = QuestArtifactPlacer::targetZoneTiers(distances, [&](TRmgTemplateZoneId id)
		{
			return QuestArtifactPlacer::acceptsQuestArtifacts(*map.getZones().at(id));
		});
		if(tiers.preferred.empty() && tiers.fallback.empty())
		{
			logRmg->warn("Zone %d gets no seer huts: no accepting zone 1–2 steps away for quest artifacts", zonePtr->getId());
			continue;
		}
		kept.push_back(entry);
	}

	std::vector<SeerHutTreasures::Reservation> reservations;
	reservations.reserve(kept.size());
	const auto & creatureValues = generator.getConfig().pandoraCreatureValues;
	for(const auto & entry : kept)
	{
		auto zonePtr = entry.second;
		reservations.push_back(SeerHutTreasures::reservation(
			zonePtr->getCustomObjects(),
			zonePtr->getTownType(),
			TreasureRewards::nativeCreatures(zonePtr->getTownType()),
			zonePtr->getMaxTreasureValue(),
			creatureValues));
	}

	const auto & possibleQuestArts = generator.getAllPossibleQuestArtifacts();
	const auto budgets = questArtifactBudgets(reservations, possibleQuestArts.size());

	auto artIt = possibleQuestArts.begin();
	for(size_t i = 0; i < kept.size(); ++i)
	{
		if(budgets[i] < reservations[i].required)
			logRmg->error("Zone %d required seer hut reservation cut from %d to %d quest artifacts",
				kept[i].second->getId(), static_cast<int>(reservations[i].required), static_cast<int>(budgets[i]));
		else if(budgets[i] < reservations[i].required + reservations[i].pool)
			logRmg->warn("Zone %d pool seer hut reservation cut: got %d of %d required+pool quest artifacts",
				kept[i].second->getId(), static_cast<int>(budgets[i]),
				static_cast<int>(reservations[i].required + reservations[i].pool));

		auto * qap = kept[i].second->getModificator<QuestArtifactPlacer>();
		for(size_t n = 0; n < budgets[i] && artIt != possibleQuestArts.end(); ++n, ++artIt)
			qap->addRandomArtifact(*artIt);
	}
}

void ObjectDistributor::distributePrisons()
{
	//Copy by value to random shuffle
	const auto & zoneMap = map.getZones();
	RmgMap::ZoneVector zones(zoneMap.begin(), zoneMap.end());

	RandomGeneratorUtil::randomShuffle(zones, zone.getRand());

	// TODO: Some shorthand for unique Modificator
	PrisonHeroPlacer * prisonHeroPlacer = nullptr;
	for(auto & z : map.getZones())
	{
		prisonHeroPlacer = z.second->getModificator<PrisonHeroPlacer>();
		if (prisonHeroPlacer)
		{
			break;
		}
	}

	if(!prisonHeroPlacer)
		throw rmgException("PrisonHeroPlacer is missing in all zones!");

	size_t allowedPrisons = prisonHeroPlacer->getPrisonsRemaining();
	for (int i = zones.size() - 1; i >= 0; i--)
	{
		auto zone = zones[i].second;
		auto * tp = zone->getModificator<TreasurePlacer>();
		if (tp)
		{
			tp->setMaxPrisons(std::ceil(float(allowedPrisons) / (i + 1)));
			allowedPrisons -= tp->getMaxPrisons();
		}
	}
}
