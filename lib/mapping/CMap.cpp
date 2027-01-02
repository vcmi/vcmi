/*
 * CMap.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "CMap.h"

#include "CMapEditManager.h"
#include "CMapOperation.h"
#include "CCastleEvent.h"

#include "../CCreatureHandler.h"
#include "../CRandomGenerator.h"
#include "../CSkillHandler.h"
#include "../GameLibrary.h"
#include "../GameSettings.h"
#include "../MapLayerHandler.h"
#include "../RiverHandler.h"
#include "../RoadHandler.h"
#include "../TerrainHandler.h"

#include "../bonuses/Limiters.h"
#include "../callback/IGameInfoCallback.h"
#include "../entities/artifact/CArtHandler.h"
#include "../entities/hero/CHeroHandler.h"
#include "../gameState/CGameState.h"
#include "../mapObjects/CGHeroInstance.h"
#include "../mapObjects/CGTownInstance.h"
#include "../mapObjects/MiscObjects.h"
#include "../mapObjects/Quest.h"
#include "../mapObjects/ObjectTemplate.h"
#include "../serializer/JsonSerializeFormat.h"
#include "../spells/CSpellHandler.h"
#include "../texts/CGeneralTextHandler.h"

#include <vstd/RNG.h>

const CGHeroPlaceholder * CMap::findHeroPlaceholder(const int3 & position) const
{
	for(const auto * placeholder : getObjects<CGHeroPlaceholder>())
	{
		if(placeholder->coveringAt(position))
			return placeholder;
	}

	return nullptr;
}

const CGHeroPlaceholder * CMap::isHeroPlaceholderObjective(const EventCondition & condition) const
{
	if((condition.condition != EventCondition::CONTROL &&
		condition.condition != EventCondition::CONTROL_CURRENT &&
		condition.condition != EventCondition::DESTROY) ||
		condition.objectType.as<MapObjectID>() != Obj::HERO)
		return nullptr;

	return findHeroPlaceholder(condition.position);
}

void CMap::resolveHeroPlaceholderObjectives()
{
	for(TriggeredEvent & event : triggeredEvents)
	{
		auto patcher = [this, &event](EventCondition cond) -> EventExpression::Variant
		{
			if(const auto * placeholder = isHeroPlaceholderObjective(cond))
			{
				const std::string placeholderName = placeholder->heroType.has_value() ?
					placeholder->heroType->toHeroType()->getNameTranslated() :
					placeholder->instanceName;
				cond.objectType = MapObjectID(Obj::HERO_PLACEHOLDER);
				logGlobal->warn("Objective '%s': hero objective at %s points to hero placeholder '%s'; condition will remain unresolved until placeholder replacement is supported for normal maps",
					event.identifier, cond.position.toString(), placeholderName);
			}

			return cond;
		};

		event.trigger = event.trigger.morph(patcher);
	}
}

void Rumor::serializeJson(JsonSerializeFormat & handler)
{
	handler.serializeString("name", name);
	handler.serializeStruct("text", text);
}

CMapEvent::CMapEvent()
	: humanAffected(false)
	, computerAffected(false)
	, firstOccurrence(0)
	, nextOccurrence(0)
{

}

bool CMapEvent::occursToday(int currentDay) const
{
	if (disabled)
		return false;

	if (currentDay == firstOccurrence + 1)
		return true;

	if (nextOccurrence == 0)
		return false;

	if (currentDay < firstOccurrence)
		return false;

	return (currentDay - firstOccurrence - 1) % nextOccurrence == 0;
}

bool CMapEvent::affectsDifficulty(EMapDifficulty difficulty) const
{
	return affectedDifficulties.contains(difficulty);
}

bool CMapEvent::affectsPlayer(PlayerColor color, bool isHuman) const
{
	if (players.count(color) == 0)
		return false;

	if (!isHuman && !computerAffected)
		return false;

	if (isHuman && !humanAffected)
		return false;

	return true;
}

void CMapEvent::serializeJson(JsonSerializeFormat & handler)
{
	handler.serializeString("name", name);
	handler.serializeStruct("message", message);
	if (!handler.saving && handler.getCurrent()["players"].isNumber())
	{
		// compatibility for old maps
		int playersMask = 0;
		handler.serializeInt("players", playersMask);
		for (int i = 0; i < 8; ++i)
			if ((playersMask & (1 << i)) != 0)
				players.insert(PlayerColor(i));
	}
	else
	{
		handler.serializeIdArray("players", players);
	}
	handler.serializeInt("humanAffected", humanAffected);
	handler.serializeInt("computerAffected", computerAffected);
	handler.serializeInt("firstOccurrence", firstOccurrence);
	handler.serializeInt("nextOccurrence", nextOccurrence);
	resources.serializeJson(handler, "resources");
	handler.serializeString("scriptHandler", scriptHandler);
	affectedDifficulties.serializeJson(handler, "affectedDifficulties");

	// stored by instance name, since ids of objects change when objects deleted in the editor are dropped on saving
	std::vector<std::string> names;
	if(handler.saving)
	{
		for(const auto & id : deletedObjectsInstances)
			if(auto name = handler.encodeInstance(id.getNum()); !name.empty())
				names.push_back(name);
	}
	else
	{
		// maps saved by 1.8.0 and older store ids
		auto deletedObjects = handler.enterArray("deletedObjectsInstances");
		deletedObjects.serializeArray(deletedObjectsInstances);
	}

	auto deletedObjects = handler.enterArray("deletedObjects");
	deletedObjects.syncSize(names);
	for(size_t i = 0; i < names.size(); ++i)
		deletedObjects.serializeString(i, names[i]);

	if(!handler.saving)
		deletedObjectsNames = names;
}

void CCastleEvent::serializeJson(JsonSerializeFormat & handler)
{
	CMapEvent::serializeJson(handler);
	handler.serializeBool("neutralAffected", neutralAffected, false);

	// TODO: handler.serializeIdArray("buildings", buildings);
	{
		std::vector<BuildingID> temp(buildings.begin(), buildings.end());
		auto a = handler.enterArray("buildings");
		a.syncSize(temp);
		for(int i = 0; i < temp.size(); ++i)
		{
			int buildingID = temp[i].getNum();
			a.serializeInt(i, buildingID);
			buildings.insert(buildingID);
		}
	}

	{
		auto a = handler.enterArray("creatures");
		a.syncSize(creatures);
		for(int i = 0; i < creatures.size(); ++i)
			a.serializeInt(i, creatures[i]);
	}
}

TerrainTile::TerrainTile():
	riverType(River::NO_RIVER),
	roadType(Road::NO_ROAD),
	terView(0),
	riverDir(0),
	roadDir(0),
	extTileFlags(0)
{
}

bool TerrainTile::isClear(const TerrainTile * from) const
{
	return entrableTerrain(from) && !blocked();
}

ObjectInstanceID TerrainTile::topVisitableObj(bool excludeTop) const
{
	if(visitableObjects.empty() || (excludeTop && visitableObjects.size() == 1))
		return {};

	if(excludeTop)
		return visitableObjects[visitableObjects.size()-2];

	return visitableObjects.back();
}

ObjectInstanceID TerrainTile::objectVisitedBy(ObjectInstanceID heroID) const
{
	return topVisitableObj(topVisitableObj() == heroID);
}

EDiggingStatus TerrainTile::getDiggingStatus(const bool excludeTop) const
{
	if(isWater() || !getTerrain()->isPassable())
		return EDiggingStatus::WRONG_TERRAIN;

	int allowedBlocked = excludeTop ? 1 : 0;
	if(blockingObjects.size() > allowedBlocked || topVisitableObj(excludeTop).hasValue())
		return EDiggingStatus::TILE_OCCUPIED;
	else
		return EDiggingStatus::CAN_DIG;
}

CMap::CMap(IGameInfoCallback * cb)
	: GameCallbackHolder(cb)
	, grailPos(-1, -1, -1)
	, grailRadius(0)
	, waterMap(false)
	, uidCounter(0)
{
	heroesPool.resize(LIBRARY->heroh->size());
	allowedAbilities = LIBRARY->skillh->getDefaultAllowed();
	allowedArtifact = LIBRARY->arth->getDefaultAllowed();
	allowedSpells = LIBRARY->spellh->getDefaultAllowed();

	gameSettings = std::make_unique<GameSettings>();
	gameSettings->loadBase(LIBRARY->settingsHandler->getFullConfig());
}

CMap::~CMap()
{
	// Workaround for destruction order - parts are not "aware" of their composite artifact
	// As result, destruction of part of a composite artifact leads to a hanging pointer in combined artifact
	// Force-detach everything before executing actual deletion. Parts are attached only once loading
	// has finished, so detach from actual parents instead of the parts listed in artifact
	for (const auto & artifact : artInstances)
		if (artifact && artifact->hasParts())
			artifact->detachFromAll();
}

bool CMap::isHoleAt(const int3 & pos) const
{
	return holePositions.contains(pos);
}

bool CMap::canEverDigAt(const int3 & pos) const
{
	if(!isInTheMap(pos))
		return false;

	const TerrainTile & tile = getTile(pos);
	if(tile.isWater() || !tile.getTerrain()->isPassable())
		return false;

	// visitable objects, such as resources or monsters, might be removed later. Obstacles stay forever
	return std::ranges::all_of(tile.blockingObjects, [&tile](const ObjectInstanceID & id)
	{
		return vstd::contains(tile.visitableObjects, id);
	});
}

void CMap::hideObject(CGObjectInstance * obj)
{
	if(obj->ID == Obj::HOLE)
		holePositions.erase(obj->anchorPos());

	const int zVal = obj->anchorPos().z;
	for(int fx = 0; fx < obj->getWidth(); ++fx)
	{
		int xVal = obj->anchorPos().x - fx;
		for(int fy = 0; fy < obj->getHeight(); ++fy)
		{
			int yVal = obj->anchorPos().y - fy;
			if(xVal>=0 && xVal < width && yVal>=0 && yVal < height)
			{
				TerrainTile & curt = getTile(int3(xVal, yVal, zVal));
				curt.visitableObjects -= obj->id;
				curt.blockingObjects -= obj->id;
			}
		}
	}
}

void CMap::showObject(CGObjectInstance * obj)
{
	if(obj->ID == Obj::HOLE)
		holePositions.insert(obj->anchorPos());

	const int zVal = obj->anchorPos().z;
	for(int fx = 0; fx < obj->getWidth(); ++fx)
	{
		int xVal = obj->anchorPos().x - fx;
		for(int fy = 0; fy < obj->getHeight(); ++fy)
		{
			int yVal = obj->anchorPos().y - fy;
			if(xVal>=0 && xVal < width && yVal >= 0 && yVal < height)
			{
				TerrainTile & curt = getTile(int3(xVal, yVal, zVal));
				if(obj->visitableAt(int3(xVal, yVal, zVal)))
				{
					assert(!vstd::contains(curt.visitableObjects, obj->id));
					curt.visitableObjects.push_back(obj->id);
				}

				if(obj->blockingAt(int3(xVal, yVal, zVal)))
				{
					assert(!vstd::contains(curt.blockingObjects, obj->id));
					curt.blockingObjects.push_back(obj->id);
				}
			}
		}
	}
}


void CMap::calculateGuardingGreaturePositions()
{
	calculateGuardingGreaturePositions(int3(0,0,0), int3(width, height, levels()));
}

void CMap::calculateGuardingGreaturePositions(int3 topleft, int3 bottomright)
{
	int3 topleftReal = {
		std::max(0, topleft.x),
		std::max(0, topleft.y),
		std::max(0, topleft.z)
	};

	int3 bottomrightReal = {
		std::min(width,    bottomright.x + 1),
		std::min(height,   bottomright.y + 1),
		std::min<int>(levels(), bottomright.z + 1)
	};

	for(int z = topleftReal.z; z < bottomrightReal.z; z++)
	{
		for(int x = topleftReal.x; x < bottomrightReal.x; x++)
		{
			for(int y = topleftReal.y; y < bottomrightReal.y; y++)
			{
				guardingCreaturePositions[int3(x,y,z)] = guardingCreaturePosition(int3(x, y, z));
			}
		}
	}
}

CGHeroInstance * CMap::getHero(HeroTypeID heroID)
{
	for (const auto & objectID : heroesOnMap)
	{
		const auto hero = std::dynamic_pointer_cast<CGHeroInstance>(objects.at(objectID.getNum()));

		if (hero->getHeroTypeID() == heroID)
			return hero.get();
	}
	return nullptr;
}

const CGHeroInstance * CMap::getHero(HeroTypeID heroID) const
{
	for (const auto & objectID : heroesOnMap)
	{
		const auto hero = std::dynamic_pointer_cast<CGHeroInstance>(objects.at(objectID.getNum()));

		if (hero->getHeroTypeID() == heroID)
			return hero.get();
	}
	return nullptr;
}

bool CMap::isCoastalTile(const int3 & pos) const
{
	//todo: refactoring: extract neighbour tile iterator and use it in GameState
	static const int3 dirs[] = { int3(0,1,0),int3(0,-1,0),int3(-1,0,0),int3(+1,0,0),
					int3(1,1,0),int3(-1,1,0),int3(1,-1,0),int3(-1,-1,0) };

	if(!isInTheMap(pos))
	{
		logGlobal->error("Coastal check outside of map: %s", pos.toString());
		return false;
	}

	if(getTile(pos).isWater())
		return false;

	for(const auto & dir : dirs)
	{
		const int3 hlp = pos + dir;

		if(!isInTheMap(hlp))
			continue;
		const TerrainTile &hlpt = getTile(hlp);
		if(hlpt.isWater())
			return true;
	}

	return false;
}

bool CMap::canMoveBetween(const int3 &src, const int3 &dst) const
{
	const TerrainTile * dstTile = &getTile(dst);
	const TerrainTile * srcTile = &getTile(src);
	return checkForVisitableDir(src, dstTile, dst) && checkForVisitableDir(dst, srcTile, src);
}

bool CMap::checkForVisitableDir(const int3 & src, const TerrainTile * pom, const int3 & dst) const
{
	if (!pom->entrableTerrain()) //rock is never accessible
		return false;
	for(const auto & objID : pom->visitableObjects) //checking destination tile
	{
		if(!vstd::contains(pom->blockingObjects, objID)) //this visitable object is not blocking, ignore
			continue;

		if (src.y < dst.y && !getObject(objID)->isVisitableFromTop())
			return false;
	}
	return true;
}

int3 CMap::guardingCreaturePosition (int3 pos) const
{
	const int3 originalPos = pos;
	// Give monster at position priority.
	if (!isInTheMap(pos))
		return int3(-1, -1, -1);
	const TerrainTile &posTile = getTile(pos);
	if (posTile.visitable())
	{
		for (const auto & objID : posTile.visitableObjects)
		{
			const auto * object = getObject(objID);
			if (object->ID == Obj::MONSTER)
				return pos;
		}
	}

	// See if there are any monsters adjacent.
	bool water = posTile.isWater();

	pos -= int3(1, 1, 0); // Start with top left.
	for (int dx = 0; dx < 3; dx++)
	{
		for (int dy = 0; dy < 3; dy++)
		{
			if (isInTheMap(pos))
			{
				const auto & tile = getTile(pos);
				if (tile.visitable() && (tile.isWater() == water))
				{
					for (const auto & objID : tile.visitableObjects)
					{
						const auto * object = getObject(objID);
						if (object->ID == Obj::MONSTER  &&  checkForVisitableDir(pos, &posTile, originalPos)) // Monster being able to attack investigated tile
							return pos;
					}
				}
			}

			pos.y++;
		}
		pos.y -= 3;
		pos.x++;
	}

	return int3(-1, -1, -1);
}

const CGObjectInstance * CMap::getHeroAtTownEntrance(const CGTownInstance & town) const
{
	for(const auto & objectID : getTile(town.visitablePos()).visitableObjects)
	{
		const auto * object = getObject(objectID);
		if(object->ID == Obj::HERO || object->ID == Obj::RANDOM_HERO)
			return object;
	}
	return nullptr;
}

const CGObjectInstance * CMap::getObjectiveObjectFrom(const int3 & pos, Obj type)
{
	for(const auto & objID : getTile(pos).visitableObjects)
	{
		const auto * object = getObject(objID);
		if (object->ID == type)
			return object;
	}

	for(const auto & object : objects)
	{
		if(object && object->ID == type && object->anchorPos() == pos)
			return object.get();
	}

	logGlobal->error("Failed to find object of type %d at %s", type.getNum(), pos.toString());
	return nullptr;
}

void CMap::checkForObjectives()
{
	// NOTE: probably should be moved to MapFormatH3M.cpp
	for(TriggeredEvent & event : triggeredEvents)
	{
		auto patcher = [&](EventCondition cond) -> EventExpression::Variant
		{
			switch(cond.condition)
			{
				case EventCondition::HAVE_ARTIFACT:
					event.onFulfill.replaceTextID(cond.objectType.as<ArtifactID>().toEntity(LIBRARY)->getNameTextID());
					break;

				case EventCondition::HAVE_CREATURES:
					event.onFulfill.replaceTextID(cond.objectType.as<CreatureID>().toEntity(LIBRARY)->getNameSingularTextID());
					event.onFulfill.replaceNumber(cond.value);
					break;

				case EventCondition::HAVE_RESOURCES:
					event.onFulfill.replaceName(cond.objectType.as<GameResID>());
					event.onFulfill.replaceNumber(cond.value);
					break;

				case EventCondition::HAVE_BUILDING:
					if (isInTheMap(cond.position))
					{
						if(const auto * object = getObjectiveObjectFrom(cond.position, Obj::TOWN))
							cond.objectID = object->id;
						else
							logGlobal->warn("Objective '%s': failed to resolve town target for building objective at %s", event.identifier, cond.position.toString());
					}
					break;

				case EventCondition::CONTROL:
					if(event.effect.type == EventEffect::VICTORY)
						cond.condition = EventCondition::CONTROL_CURRENT;
					[[fallthrough]];
				case EventCondition::CONTROL_CURRENT:
					if(isInTheMap(cond.position))
					{
						const auto & type = cond.objectType.as<MapObjectID>();
						if(const auto * object = getObjectiveObjectFrom(cond.position, type))
						{
							cond.objectID = object->id;
						}
						else if (type == MapObjectID::HERO)	//HotA maps can put event conditions on an imprisoned hero
						{
							const CGObjectInstance * prison = getObjectiveObjectFrom(cond.position, MapObjectID::PRISON);
							if (prison)
								cond.objectID = prison->id;
						}
					}

					if(cond.objectID != ObjectInstanceID::NONE)
					{
						const auto * town = dynamic_cast<const CGTownInstance *>(objects[cond.objectID].get());
						if(town)
							event.onFulfill.replaceTextID(town->getNameTextID());
						const auto * hero = dynamic_cast<const CGHeroInstance *>(objects[cond.objectID].get());
						if(hero)
							event.onFulfill.replaceTextID(hero->getNameTextID());
					}
					break;

				case EventCondition::DESTROY:
					// Placeholder-targeted "defeat hero" objectives stay unresolved until normal-map placeholder replacement is supported.
					if(cond.objectType.as<MapObjectID>() == Obj::HERO_PLACEHOLDER)
						break;

					if(isInTheMap(cond.position))
					{
						if(const auto * object = getObjectiveObjectFrom(cond.position, cond.objectType.as<MapObjectID>()))
							cond.objectID = object->id;
						else
							logGlobal->warn("Objective '%s': failed to resolve destroy target of type %d at %s",
								event.identifier,
								cond.objectType.as<MapObjectID>().getNum(),
								cond.position.toString());
					}

					if(cond.objectID != ObjectInstanceID::NONE)
					{
						const auto * hero = dynamic_cast<const CGHeroInstance *>(objects[cond.objectID].get());
						if(hero)
							event.onFulfill.replaceTextID(hero->getNameTextID());
					}
					break;
				case EventCondition::TRANSPORT:
					if(const auto * object = getObjectiveObjectFrom(cond.position, Obj::TOWN))
						cond.objectID = object->id;
					else
						logGlobal->warn("Objective '%s': failed to resolve town target for transport objective at %s", event.identifier, cond.position.toString());
					break;
				//break; case EventCondition::DAYS_PASSED:
				//break; case EventCondition::IS_HUMAN:
				//break; case EventCondition::DAYS_WITHOUT_TOWN:
				//break; case EventCondition::STANDARD_WIN:
			}
			return cond;
		};
		event.trigger = event.trigger.morph(patcher);
	}
}

void CMap::eraseArtifactInstance(ArtifactInstanceID art)
{
	//TODO: handle for artifacts removed in map editor
	artInstances[art.getNum()] = nullptr;
}

void CMap::moveArtifactInstance(
	CArtifactSet & srcSet, const ArtifactPosition & srcSlot,
	CArtifactSet & dstSet, const ArtifactPosition & dstSlot)
{
	auto art = srcSet.getArt(srcSlot);
	removeArtifactInstance(srcSet, srcSlot);
	putArtifactInstance(dstSet, art->getId(), dstSlot);
}

void CMap::putArtifactInstance(CArtifactSet & set, ArtifactInstanceID artID, const ArtifactPosition & slot)
{
	auto artifact = artInstances.at(artID.getNum());

	artifact->addPlacementMap(set.putArtifact(slot, artifact.get()));
}

void CMap::removeArtifactInstance(CArtifactSet & set, const ArtifactPosition & slot)
{
	ArtifactInstanceID artID = set.getArtID(slot);
	auto artifact = artInstances.at(artID.getNum());
	assert(artifact);
	set.removeArtifact(slot);
	CArtifactSet::ArtPlacementMap partsMap;
	for(auto & part : artifact->getPartsInfo())
	{
		if(part.slot != ArtifactPosition::PRE_FIRST)
			partsMap.try_emplace(part.getArtifact(), ArtifactPosition::PRE_FIRST);
	}
	artifact->addPlacementMap(partsMap);
}

void CMap::generateUniqueInstanceName(CGObjectInstance * target)
{
	//this gives object unique name even if objects are removed later
	auto uid = uidCounter++;

	boost::format fmt("%s_%d");
	fmt % target->getTypeName() % uid;
	target->instanceName = fmt.str();
}

void CMap::addNewObject(std::shared_ptr<CGObjectInstance> obj)
{
	if (!obj->id.hasValue())
		obj->id = ObjectInstanceID(objects.size());

	if(obj->id != ObjectInstanceID(objects.size()) && objects.at(obj->id.getNum()) != nullptr)
		throw std::runtime_error("Invalid object instance id");

	if(obj->instanceName.empty())
		throw std::runtime_error("Object instance name missing");

	if (vstd::contains(instanceNames, obj->instanceName))
		throw std::runtime_error("Object instance name duplicated: "+obj->instanceName);

	if(const auto * teleport = dynamic_cast<const CGTeleport *>(obj.get()))
		teleport->warnIfNotVisitable();

	if (obj->id == ObjectInstanceID(objects.size()))
		objects.emplace_back(obj);
	else
		objects[obj->id.getNum()] = obj;

	instanceNames[obj->instanceName] = obj;
	showObject(obj.get());

	if(!specialTerrain.empty() && dynamic_cast<const CGTerrainPatch *>(obj.get()))
		calculateSpecialTerrain();

	//TODO: how about defeated heroes recruited again?

	obj->afterAddToMap(this);
}

void CMap::moveObject(ObjectInstanceID target, const int3 & dst)
{
	auto obj = objects.at(target).get();
	hideObject(obj);
	obj->setAnchorPos(dst);
	showObject(obj);
}

bool CMap::adjustToMapBounds(CGObjectInstance * obj)
{
	if(!obj || !obj->isVisitable())
		return false;

	const auto oldVisitablePos = obj->visitablePos();
	if(isInTheMap(oldVisitablePos))
		return false;

	int3 newVisitablePos = oldVisitablePos;
	newVisitablePos.x = std::clamp(newVisitablePos.x, 0, width - 1);
	newVisitablePos.y = std::clamp(newVisitablePos.y, 0, height - 1);

	if(!isInTheMap(newVisitablePos))
		return false;

	// Keep object shape unchanged by translating anchor with the clamped visitable tile delta.
	const int3 newAnchorPos = obj->anchorPos() + (newVisitablePos - oldVisitablePos);
	if(obj->id.hasValue() && obj->id.getNum() < objects.size() && objects.at(obj->id.getNum()).get() == obj)
		moveObject(obj->id, newAnchorPos);
	else
		obj->setAnchorPos(newAnchorPos);

	return true;
}

std::shared_ptr<CGObjectInstance> CMap::removeObject(ObjectInstanceID oldObject)
{
	auto obj = objects.at(oldObject);

	hideObject(obj.get());
	instanceNames.erase(obj->instanceName);
	obj->afterRemoveFromMap(this);

	//update indices

	auto iter = std::next(objects.begin(), obj->id.getNum());
	iter = objects.erase(iter);

	for(int i = obj->id.getNum(); iter != objects.end(); ++i, ++iter)
		(*iter)->id = ObjectInstanceID(i);

	for (auto & town : towns)
		if (town.getNum() >= obj->id)
			town = ObjectInstanceID(town.getNum()-1);

	for (auto & hero : heroesOnMap)
		if (hero.getNum() >= obj->id)
			hero = ObjectInstanceID(hero.getNum()-1);

	for(auto & tile : terrain)
	{
		for (auto & objectID : tile.blockingObjects)
			if (objectID.getNum() >= obj->id)
				objectID = ObjectInstanceID(objectID.getNum()-1);

		for (auto & objectID : tile.visitableObjects)
			if (objectID.getNum() >= obj->id)
				objectID = ObjectInstanceID(objectID.getNum()-1);
	}

	//TODO: Clean artifact instances (mostly worn by hero?) and quests related to this object
	//This causes crash with undo/redo in editor

	if(!specialTerrain.empty() && dynamic_cast<const CGTerrainPatch *>(obj.get()))
		calculateSpecialTerrain();

	return obj;
}

std::shared_ptr<CGObjectInstance> CMap::replaceObject(ObjectInstanceID oldObjectID, const std::shared_ptr<CGObjectInstance> & newObject)
{
	auto oldObject = objects.at(oldObjectID.getNum());

	if(oldObject)
	{
		hideObject(oldObject.get());
		instanceNames.erase(oldObject->instanceName);
		oldObject->afterRemoveFromMap(this);
	}

	newObject->id = oldObjectID;
	objects.at(oldObjectID.getNum()) = newObject;
	showObject(newObject.get());
	instanceNames[newObject->instanceName] = newObject;

	newObject->afterAddToMap(this);

	return oldObject;
}

std::shared_ptr<CGObjectInstance> CMap::eraseObject(ObjectInstanceID oldObjectID)
{
	auto oldObject = objects.at(oldObjectID.getNum());

	instanceNames.erase(oldObject->instanceName);
	objects.at(oldObjectID) = nullptr;
	hideObject(oldObject.get());
	oldObject->afterRemoveFromMap(this);

	return oldObject;
}

bool CMap::isHeroOnMap(const ObjectInstanceID &heroId) const {
	return vstd::contains(heroesOnMap, heroId);
}

void CMap::heroAddedToMap(const CGHeroInstance * hero)
{
	assert(!vstd::contains(heroesOnMap, hero->id));
	heroesOnMap.push_back(hero->id);
}

void CMap::heroRemovedFromMap(const CGHeroInstance * hero)
{
	assert(vstd::contains(heroesOnMap, hero->id));
	vstd::erase(heroesOnMap, hero->id);
}

void CMap::townAddedToMap(const CGTownInstance * town)
{
	assert(!vstd::contains(towns, town->id));
	towns.push_back(town->id);
}

void CMap::townRemovedFromMap(const CGTownInstance * town)
{
	assert(vstd::contains(towns, town->id));
	vstd::erase(towns, town->id);
}

bool CMap::isWaterMap() const
{
	return waterMap;
}

bool CMap::calculateWaterContent()
{
	size_t totalTiles = height * width * levels();
	size_t waterTiles = 0;

	for(auto & tile : terrain)
	{
		if (tile.isWater())
		{
			waterTiles++;
		}
	}

	if (waterTiles >= totalTiles / 100) //At least 1% of area is water
	{
		waterMap = true;
	}
	else
	{
		waterMap = false;
	}

	return waterMap;
}

void CMap::banWaterContent()
{
	banWaterHeroes(isWaterMap());
	banWaterArtifacts();
	banWaterSpells();
	banWaterSkills();
}

void CMap::banWaterSpells()
{
	vstd::erase_if(allowedSpells, [&](SpellID spell)
	{
		return spell.toSpell()->onlyOnWaterMap && !isWaterMap();
	});
}

void CMap::banWaterArtifacts()
{
	vstd::erase_if(allowedArtifact, [&](ArtifactID artifact)
	{
		return artifact.toArtifact()->onlyOnWaterMap && !isWaterMap();
	});
}

void CMap::banWaterSkills()
{
	vstd::erase_if(allowedAbilities, [&](SecondarySkill skill)
	{
		return skill.toSkill()->isOnlyOnWaterMap() && !isWaterMap();
	});
}

void CMapHeader::banWaterHeroes(bool isWaterMap)
{
	vstd::erase_if(allowedHeroes, [&](HeroTypeID hero)
	{
		return hero.toHeroType()->onlyOnWaterMap && !isWaterMap;
	});

	vstd::erase_if(allowedHeroes, [&](HeroTypeID hero)
	{
		return hero.toHeroType()->onlyOnMapWithoutWater && isWaterMap;
	});
}

void CMap::banHero(const HeroTypeID & id)
{
	if (!vstd::contains(allowedHeroes, id))
		logGlobal->warn("Attempt to ban hero %s, who is already not allowed", id.encode(id));
	allowedHeroes.erase(id);
}

void CMap::unbanHero(const HeroTypeID & id)
{
	if (vstd::contains(allowedHeroes, id))
		logGlobal->warn("Attempt to unban hero %s, who is already allowed", id.encode(id));
	allowedHeroes.insert(id);
}

void CMap::calculateSpecialTerrain()
{
	specialTerrain = MapTilesStorage<BattleField>(int3(width, height, levels()));
	std::fill(specialTerrain.begin(), specialTerrain.end(), BattleField::NONE);

	// first patch that covers a tile wins
	for(const auto & object : objects)
	{
		const auto * patch = dynamic_cast<const CGTerrainPatch *>(object.get());
		if(!patch || patch->getBattlefield() == BattleField::NONE)
			continue;

		for(int fy = 0; fy < patch->getHeight(); ++fy)
		{
			for(int fx = 0; fx < patch->getWidth(); ++fx)
			{
				const int3 tile = patch->anchorPos() - int3(fx, fy, 0);
				if(isInTheMap(tile) && patch->coveringAt(tile) && specialTerrain[tile] == BattleField::NONE)
					specialTerrain[tile] = patch->getBattlefield();
			}
		}
	}
}

void CMap::initTerrain()
{
	terrain = MapTilesStorage<TerrainTile>(int3(width, height, levels()));
	guardingCreaturePositions = MapTilesStorage<int3>(int3(width, height, levels()));
}

void CMap::addLevel(const MapLayerId & layerType)
{
	terrain.addLevel();
	guardingCreaturePositions.addLevel();
	mapLayers.push_back(layerType);

	int newLevel = levels() - 1;
	CTerrainSelection newTiles(this);
	newTiles.selectRange(MapRect(int3(0, 0, newLevel), width, height));

	// bypasses the undo stack: new tiles have no valid previous terrain that undo could restore
	CDrawTerrainOperation(this, newTiles, layerType.toEntity(LIBRARY)->getDefaultTerrain(), 0, &CRandomGenerator::getDefault()).execute();

	// newly appended tiles start default-constructed, which is not a valid "no guard" sentinel
	calculateGuardingGreaturePositions();
}

CMapEditManager * CMap::getEditManager()
{
	if(!editManager) editManager = std::make_unique<CMapEditManager>(this);
	return editManager.get();
}

void CMap::reindexObjects()
{
	// Only reindex at editor / RMG operations

	auto oldIndex = objects;

	objects.erase(std::remove(objects.begin(), objects.end(), nullptr), objects.end());

	std::sort(objects.begin(), objects.end(), [](const auto & lhs, const auto & rhs)
	{
		// Obstacles first, then visitable, at the end - removable

		if (!lhs->isVisitable() && rhs->isVisitable())
			return true;
		if (lhs->isVisitable() && !rhs->isVisitable())
			return false;

		// Special case for Windomill - draw on top of other objects
		if (lhs->ID != Obj::WINDMILL && rhs->ID == Obj::WINDMILL)
			return true;
		if (lhs->ID == Obj::WINDMILL && rhs->ID != Obj::WINDMILL)
			return false;

		if (!lhs->isRemovable() && rhs->isRemovable())
			return true;
		if (lhs->isRemovable() && !rhs->isRemovable())
			return false;

		return lhs->anchorPos().y < rhs->anchorPos().y;
	});

	// instanceNames don't change
	for (size_t i = 0; i < objects.size(); ++i)
		objects[i]->id = ObjectInstanceID(i);

	for (auto & town : towns)
		town = oldIndex.at(town.getNum())->id;

	for (auto & hero : heroesOnMap)
		hero = oldIndex.at(hero.getNum())->id;

	for(auto & tile : terrain)
	{
		for (auto & objectID : tile.blockingObjects)
			objectID = oldIndex.at(objectID.getNum())->id;

		for (auto & objectID : tile.visitableObjects)
			objectID = oldIndex.at(objectID.getNum())->id;
	}
}

const IGameSettings & CMap::getSettings() const
{
	return *gameSettings;
}

void CMap::overrideGameSetting(EGameSettings option, const JsonNode & input)
{
	return gameSettings->addOverride(option, input);
}

void CMap::overrideGameSettings(const JsonNode & input)
{
	return gameSettings->loadOverrides(input);
}

CArtifactInstance * CMap::createScroll(const SpellID & spellId)
{
	return createArtifact(ArtifactID::SPELL_SCROLL, spellId);
}

CArtifactInstance * CMap::createArtifactComponent(const ArtifactID & artId)
{
	auto art = artId.toArtifact();
	auto newArtifact = std::make_shared<CArtifactInstance>(cb, art);

	newArtifact->setId(ArtifactInstanceID(artInstances.size()));
	artInstances.push_back(newArtifact);

	for (const auto & bonus : art->instanceBonuses)
		newArtifact->addNewBonus(std::make_shared<Bonus>(*bonus, newArtifact->getId()));

	return newArtifact.get();
}

CArtifactInstance * CMap::createArtifact(const ArtifactID & artID, const SpellID & spellId)
{
	if(!artID.hasValue())
		throw std::runtime_error("Can't create empty artifact!");

	auto art = artID.toArtifact();

	auto artInst = createArtifactComponent(artID);
	if(art->isCombined() && !art->isFused())
	{
		for(const auto & part : art->getConstituents())
			artInst->addPart(createArtifact(part->getId(), spellId), ArtifactPosition::PRE_FIRST);
	}
	if(art->isGrowing())
	{
		auto bonus = std::make_shared<Bonus>();
		bonus->type = BonusType::ARTIFACT_GROWING;
		bonus->val = 0;
		artInst->addNewBonus(bonus);
	}
	if(art->isScroll())
	{
		artInst->addNewBonus(std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::SPELL,
													 BonusSource::ARTIFACT_INSTANCE, -1, BonusSourceID(ArtifactID(ArtifactID::SPELL_SCROLL)), BonusSubtypeID(spellId)));
	}
	if(art->isCharged())
	{
		auto bonus = std::make_shared<Bonus>();
		bonus->type = BonusType::ARTIFACT_CHARGE;
		bonus->sid = artInst->getId();
		bonus->val = 0;
		artInst->addNewBonus(bonus);
		artInst->addCharges(art->getDefaultStartCharges());
	}

	return artInst;
}

CArtifactInstance * CMap::getArtifactInstance(const ArtifactInstanceID & artifactID)
{
	return artInstances.at(artifactID.getNum()).get();
}

const CArtifactInstance * CMap::getArtifactInstance(const ArtifactInstanceID & artifactID) const
{
	return artInstances.at(artifactID.getNum()).get();
}

const std::vector<ObjectInstanceID> & CMap::getAllTowns() const
{
	return towns;
}

const std::vector<ObjectInstanceID> & CMap::getHeroesOnMap() const
{
	return heroesOnMap;
}

void CMap::addToHeroPool(std::shared_ptr<CGHeroInstance> hero)
{
	assert(hero->getHeroTypeID().isValid());
	assert(!vstd::contains(heroesOnMap, hero->id));
	assert(heroesPool.at(hero->getHeroTypeID().getNum()) == nullptr);

	heroesPool.at(hero->getHeroTypeID().getNum()) = hero;

	if (!hero->id.hasValue())
	{
		// reserve ID for this new hero, if needed (but don't actually add it since hero is not present on map)
		hero->id = ObjectInstanceID(objects.size());
		objects.push_back(nullptr);
	}
}

CGHeroInstance * CMap::tryGetFromHeroPool(HeroTypeID hero)
{
	return heroesPool.at(hero.getNum()).get();
}

std::shared_ptr<CGHeroInstance> CMap::tryTakeFromHeroPool(HeroTypeID hero)
{
	auto result = heroesPool.at(hero.getNum());
	heroesPool.at(hero.getNum()) = nullptr;
	return result;
}

std::vector<HeroTypeID> CMap::getHeroesInPool() const
{
	std::vector<HeroTypeID> result;
	for (const auto & hero : heroesPool)
	{
		if (!hero)
			continue;

		result.push_back(hero->getHeroTypeID());
		assert(heroesPool.at(hero->getHeroTypeID().getNum()) == hero);
	}

	return result;
}

CGObjectInstance * CMap::getObject(ObjectInstanceID obj)
{
	if (static_cast<size_t>(obj.getNum()) < objects.size())
		return objects.at(obj).get();
	return nullptr;
}

const CGObjectInstance * CMap::getObject(ObjectInstanceID obj) const
{
	if (static_cast<size_t>(obj.getNum()) < objects.size())
		return objects.at(obj).get();
	return nullptr;
}

ObjectInstanceID CMap::allocateUniqueInstanceID()
{
	objects.push_back(nullptr);
	return ObjectInstanceID(objects.size() - 1);
}

void CMap::parseUidCounter()
{
	int max_index = -1;

	auto updateMaxIndex = [&](const std::string & key)
	{
		const size_t pos = key.find_last_of('_');

		// Validate underscore position
		if (pos == std::string::npos || pos + 1 >= key.size()) {
			logGlobal->error("Instance name '%s' is not valid.", key);
			return;
		}

		const std::string index_part = key.substr(pos + 1);
		try {
			const int current_index = std::stoi(index_part);
			max_index = std::max(max_index, current_index);
		}
		catch (const std::invalid_argument&) {
			logGlobal->error("Instance name %s contains non-numeric index part: %s", key, index_part);
		}
		catch (const std::out_of_range&) {
			logGlobal->error("Instance name %s index part is overflow.", key);
		}
	};

	for (const auto & entry : instanceNames) {
		updateMaxIndex(entry.first);
	}

	for (const auto & hero : heroesPool) {
		if (hero && !hero->instanceName.empty()) {
			updateMaxIndex(hero->instanceName);
		}
	}

	// Directly set uidCounter using simplified logic
	uidCounter = max_index + 1;  // Automatically 0 when max_index = -1
}

void CMap::removeDecorativeTeleportsFromChannels()
{
	const auto isDecorative = [this](const ObjectInstanceID & id)
	{
		const auto & object = objects.at(id.getNum());
		return object && !object->isVisitable();
	};

	for(auto & channel : teleportChannels)
	{
		vstd::erase_if(channel.second->entrances, isDecorative);
		vstd::erase_if(channel.second->exits, isDecorative);
	}
}

void CMap::deserializeHeroPool(const std::vector<std::shared_ptr<CGHeroInstance> > & poolFromSave)
{
	heroesPool.resize(LIBRARY->heroh->size());
	for (const auto & hero : poolFromSave)
		if (hero)
			heroesPool.at(hero->getHeroTypeID().getNum()) = hero;
}

void CMap::rebuildInstanceNames()
{
	instanceNames.clear();
	for(const auto & object : objects)
		if(object)
			instanceNames[object->instanceName] = object;
}

