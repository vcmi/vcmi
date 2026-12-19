/*
* QuestArtifact.cpp, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/

#include "StdInc.h"
#include "QuestArtifactPlacer.h"
#include "../CMapGenerator.h"
#include "../RmgMap.h"
#include "TreasurePlacer.h"
#include "../CZonePlacer.h"
#include "../../GameLibrary.h"
#include "../../entities/artifact/CArtHandler.h"
#include "../../mapObjectConstructors/AObjectTypeHandler.h"
#include "../../mapObjectConstructors/CObjectClassesHandler.h"
#include "../../mapObjects/MapObjects.h"

#include <vstd/RNG.h>

void QuestArtifactPlacer::process()
{
	const auto & distances = generator.getZonePlacer()->getDistanceMap().at(zone.getId());
	questArtTiers = targetZoneTiers(distances, [this](TRmgTemplateZoneId id)
	{
		return acceptsQuestArtifacts(*map.getZones().at(id));
	});
	logRmg->trace("Zone %d quest artifact targets: %d preferred, %d fallback",
		zone.getId(), questArtTiers.preferred.size(), questArtTiers.fallback.size());
	placeQuestArtifacts(zone.getRand());
}

void QuestArtifactPlacer::init()
{
	DEPENDENCY_ALL(TreasurePlacer);
}

bool QuestArtifactPlacer::acceptsQuestArtifacts(const Zone & zone)
{
	if(zone.getType() == ETemplateZoneType::WATER || zone.getType() == ETemplateZoneType::SEALED)
		return false;
	return !zone.getCustomObjects().isCategoryBanned(ObjectConfig::EObjectCategory::QUEST_ARTIFACT);
}

QuestArtifactPlacer::TargetZoneTiers QuestArtifactPlacer::targetZoneTiers(const std::map<int, size_t> & distances, const std::function<bool(TRmgTemplateZoneId)> & accepts)
{
	TargetZoneTiers tiers;
	for(const auto & [zoneId, distance] : distances)
	{
		if(!accepts(zoneId))
			continue;
		if(distance == 2)
			tiers.preferred.push_back(zoneId);
		else if(distance == 1)
			tiers.fallback.push_back(zoneId);
	}
	return tiers;
}

void QuestArtifactPlacer::addQuestArtifact(const ArtifactID& id, ui32 desiredValue)
{
	logRmg->trace("Need to place quest artifact %s (desired value %u)",
		LIBRARY->artifacts()->getById(id)->getNameTranslated(),
		desiredValue);
	RecursiveLock lock(externalAccessMutex);
	questArtifactsToPlace.push_back({id, desiredValue});
}

void QuestArtifactPlacer::removeQuestArtifact(const ArtifactID& id)
{
	logRmg->trace("Will not try to place quest artifact %s", LIBRARY->artifacts()->getById(id)->getNameTranslated());
	RecursiveLock lock(externalAccessMutex);
	vstd::erase_if(questArtifactsToPlace, [&id](const QuestArtifactRequest& request)
	{
		return request.id == id;
	});
}

void QuestArtifactPlacer::rememberPotentialArtifactToReplace(CGObjectInstance* obj, ui32 value)
{
	RecursiveLock lock(externalAccessMutex);
	artifactsToReplace.push_back({obj, value});
}

std::vector<CGObjectInstance*> QuestArtifactPlacer::getPossibleArtifactsToReplace() const
{
	RecursiveLock lock(externalAccessMutex);
	std::vector<CGObjectInstance*> result;
	result.reserve(artifactsToReplace.size());
	for (const auto& candidate : artifactsToReplace)
	{
		result.push_back(candidate.object);
	}
	return result;
}

CGObjectInstance * QuestArtifactPlacer::drawObjectToReplace(ui32 desiredValue)
{
	RecursiveLock lock(externalAccessMutex);

	if (artifactsToReplace.empty())
	{
		return nullptr;
	}

	auto bestIt = artifactsToReplace.end();
	ui32 bestDiff = std::numeric_limits<ui32>::max();
	for (auto it = artifactsToReplace.begin(); it != artifactsToReplace.end(); ++it)
	{
		const ui32 value = it->value;
		auto diff = std::abs(static_cast<int>(value) - static_cast<int>(desiredValue));
		if (diff < bestDiff)
		{
			bestDiff = diff;
			bestIt = it;
			if (diff == 0)
				break;
		}
	}

	if (bestIt == artifactsToReplace.end())
	{
		return nullptr;
	}

	auto* ret = bestIt->object;
	artifactsToReplace.erase(bestIt);
	return ret;
}

void QuestArtifactPlacer::placeQuestArtifacts(vstd::RNG & rand)
{
	for(const auto & questRequest : questArtifactsToPlace)
	{
		auto placeInZones = [this, &rand, &questRequest](std::vector<TRmgTemplateZoneId> zoneIds) -> bool
		{
			RandomGeneratorUtil::randomShuffle(zoneIds, rand);
			for(const auto zoneId : zoneIds)
			{
				auto targetZone = map.getZones().at(zoneId);
				auto * qap = targetZone->getModificator<QuestArtifactPlacer>();
				if(!qap)
					continue;

				auto objectToReplace = qap->drawObjectToReplace(questRequest.desiredValue);
				if(!objectToReplace)
					continue;

				logRmg->trace("Replacing %s at %s with the quest artifact %s (desired value %u)",
					objectToReplace->getObjectNameTextID(),
					objectToReplace->anchorPos().toString(),
					LIBRARY->artifacts()->getById(questRequest.id)->getNameTranslated(),
					questRequest.desiredValue);

				auto & handler = LIBRARY->objtypeh->getHandlerFor(Obj::ARTIFACT, questRequest.id);
				auto newObj = handler.create(map.mapInstance->cb, nullptr);
				auto templates = handler.getTemplates();
				newObj->appearance = templates.front();
				newObj->setAnchorPos(objectToReplace->anchorPos());
				mapProxy->insertObject(newObj);
				mapProxy->removeObject(objectToReplace);
				return true;
			}
			return false;
		};

		if(placeInZones(questArtTiers.preferred))
			continue;
		if(placeInZones(questArtTiers.fallback))
			continue;

		logRmg->error("Failed to place quest artifact %s from zone %d: no replaceable object in an accepting zone 1–2 steps away",
			LIBRARY->artifacts()->getById(questRequest.id)->getNameTranslated(),
			zone.getId());
	}
}

// TODO: Unused?
void QuestArtifactPlacer::dropReplacedArtifact(const CGObjectInstance* obj)
{
	RecursiveLock lock(externalAccessMutex);
	vstd::erase_if(artifactsToReplace, [obj](const ReplacementCandidate& candidate)
	{
		return candidate.object == obj;
	});
}

size_t QuestArtifactPlacer::getMaxQuestArtifactCount() const
{
	RecursiveLock lock(externalAccessMutex);
	return questArtifacts.size();
}

ArtifactID QuestArtifactPlacer::drawRandomArtifact()
{
	RecursiveLock lock(externalAccessMutex);
	if (!questArtifacts.empty())
	{
		RandomGeneratorUtil::randomShuffle(questArtifacts, zone.getRand());
		ArtifactID ret = questArtifacts.back();
		questArtifacts.pop_back();
		generator.banQuestArt(ret);
		return ret;
	}
	else
	{
		throw rmgException("No quest artifacts left for this zone!");
	}
}

void QuestArtifactPlacer::addRandomArtifact(const ArtifactID & artid)
{
	RecursiveLock lock(externalAccessMutex);
	questArtifacts.push_back(artid);
	generator.unbanQuestArt(artid);
}
