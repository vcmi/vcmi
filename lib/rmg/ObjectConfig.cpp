/*
 * ObjectConfig.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "ObjectInfo.h"
#include "ObjectConfig.h"

#include "../GameLibrary.h"
#include "../modding/IdentifierResolver.h"
#include "../mapObjectConstructors/CObjectClassesHandler.h"
#include "../mapObjectConstructors/AObjectTypeHandler.h"
#include "../mapObjectConstructors/IObjectInfo.h"
#include "../serializer/JsonSerializeFormat.h"
#include "../spells/CSpell.h"

#include <cctype>
#include <limits>
#include <string_view>

namespace
{
ObjectConfig::EObjectCategory getConfigurableCategory(const AObjectTypeHandler & handler)
{
	auto info = handler.getObjectInfo();

	if (info->hasGuards())
		return ObjectConfig::EObjectCategory::CREATURE_BANK;
	if (info->givesResources())
		return ObjectConfig::EObjectCategory::RESOURCE;
	if (info->givesArtifacts())
		return ObjectConfig::EObjectCategory::RANDOM_ARTIFACT;
	if (info->givesBonuses())
		return ObjectConfig::EObjectCategory::BONUS;

	return ObjectConfig::EObjectCategory::OTHER;
}

ObjectConfig::EObjectCategory getObjectCategory(CompoundMapObjectID id)
{
	using EObjectCategory = ObjectConfig::EObjectCategory;

	// Handlers whose category does not depend on the object itself
	static const std::map<std::string, EObjectCategory> categoryByHandler = {
		{ "dwelling", EObjectCategory::DWELLING },
		{ "randomDwelling", EObjectCategory::DWELLING },
		{ "bank", EObjectCategory::CREATURE_BANK },
		{ "market", EObjectCategory::OTHER },
		{ "hillFort", EObjectCategory::OTHER },
		{ "resource", EObjectCategory::RESOURCE },
		{ "randomResource", EObjectCategory::RESOURCE },
		{ "randomArtifact", EObjectCategory::RANDOM_ARTIFACT },
		{ "denOfThieves", EObjectCategory::OTHER },
		{ "lighthouse", EObjectCategory::BONUS },
		{ "magi", EObjectCategory::OTHER },
		{ "mine", EObjectCategory::RESOURCE_GENERATOR },
		{ "pandora", EObjectCategory::PANDORAS_BOX },
		{ "prison", EObjectCategory::OTHER },
		{ "questArtifact", EObjectCategory::QUEST_ARTIFACT },
		{ "seerHut", EObjectCategory::SEER_HUT },
		{ "siren", EObjectCategory::BONUS },
		{ "obelisk", EObjectCategory::OTHER },
	};

	auto name = LIBRARY->objtypeh->getObjectHandlerName(id.primaryID);

	if (name == "configurable")
		return getConfigurableCategory(LIBRARY->objtypeh->getHandlerFor(id.primaryID, id.secondaryID));

	if (name == "artifact")
		return id.primaryID == Obj::SPELL_SCROLL ? EObjectCategory::SPELL_SCROLL : EObjectCategory::QUEST_ARTIFACT;

	auto category = categoryByHandler.find(name);
	if (category != categoryByHandler.end())
		return category->second;

	return EObjectCategory::NONE;
}

bool categoryContains(const std::vector<ObjectConfig::EObjectCategory> & categories, ObjectConfig::EObjectCategory category)
{
	return vstd::contains(categories, category);
}

/// Ban evaluation of `bannedObjects` only (exact, then type-level). Categories are ignored.
bool bannedObjectsResolve(const std::map<CompoundMapObjectID, bool> & bans, const CompoundMapObjectID & objid)
{
	auto exact = bans.find(objid);
	if(exact != bans.end())
		return exact->second;

	if(objid.secondaryID != -1)
	{
		auto type = bans.find(CompoundMapObjectID(objid.primaryID, -1));
		if(type != bans.end())
			return type->second;
	}

	return false;
}

std::optional<ui16> parseRandomDwellingLevel(const std::string & subtype)
{
	std::string_view name = subtype;
	const auto colon = name.rfind(':');
	if(colon != std::string_view::npos)
		name = name.substr(colon + 1);

	static constexpr std::string_view prefix = "objectLvl";
	if(!name.starts_with(prefix))
		return std::nullopt;

	const auto rest = name.substr(prefix.size());
	if(rest.empty())
		return std::nullopt;

	for(unsigned char c : rest)
	{
		if(!std::isdigit(c))
			return std::nullopt;
	}

	unsigned long level = 0;
	try
	{
		level = std::stoul(std::string(rest));
	}
	catch(const std::out_of_range &)
	{
		return std::nullopt;
	}

	if(level < 1 || level > std::numeric_limits<ui16>::max())
		return std::nullopt;

	return static_cast<ui16>(level);
}

template<typename AddOnLoad>
void serializeRawJsonList(JsonSerializeFormat & handler, const std::string & key, const std::vector<JsonNode> & stored, AddOnLoad && addOnLoad)
{
	if(handler.saving)
	{
		if(!stored.empty())
		{
			JsonNode list;
			list.Vector() = stored;
			handler.serializeRaw(key, list, std::nullopt);
		}
	}
	else
	{
		for(const auto & entry : handler.getCurrent()[key].Vector())
			addOnLoad(entry);
	}
}

}

void ObjectConfig::setObjectBanned(const CompoundMapObjectID & objid, bool banned)
{
	bannedObjects[objid] = banned;

	logRmg->debug("%s object of type %d.%d", banned ? "Banned" : "Allowed", objid.primaryID, objid.secondaryID);
}

void ObjectConfig::addBannedCategory(EObjectCategory category)
{
	bannedObjectCategories.push_back(category);
}

void ObjectConfig::addCustomObject(const ObjectInfo & object, const CObjectClassesHandler & objects)
{
	customObjects.push_back(object);
	auto & lastObject = customObjects.back();
	lastObject.setAllTemplates(objects, object.primaryID, object.secondaryID);

	assert(lastObject.templates.size() > 0);
	logRmg->debug("Added custom object of type %d.%d", object.primaryID, object.secondaryID);
}

void ObjectConfig::addRequiredObject(const CompoundMapObjectID & objid, ui16 count, std::optional<ui32> guardLevel)
{
	requiredObjects.objects[objid] = std::pair{count, guardLevel};

	logRmg->debug("Added required object of type %d.%d, count: %d, guard level: %d",
		objid.primaryID, objid.secondaryID, count,
		guardLevel.has_value() ? std::to_string(guardLevel.value()) : "none");
}

void ObjectConfig::addRequiredObject(const CompoundMapObjectID & objid, std::pair<ui16, std::optional<ui32>> info)
{
	addRequiredObject(objid, info.first, info.second);
}

void ObjectConfig::clearRequiredObjects()
{
	requiredObjects.objects.clear();
}

void ObjectConfig::addPandoraBox(const JsonNode & entry)
{
	pandoraBoxes.push_back(entry);
}

void ObjectConfig::addSeerHut(const JsonNode & entry)
{
	seerHuts.push_back(entry);
}

const std::vector<JsonNode> & ObjectConfig::getSeerHuts() const
{
	return seerHuts;
}

void ObjectConfig::addSpellScroll(const SpellScrollInfo & scroll)
{
	spellScrolls.push_back(scroll);
}

const std::vector<ObjectConfig::SpellScrollInfo> & ObjectConfig::getSpellScrolls() const
{
	return spellScrolls;
}

void ObjectConfig::addRequiredScroll(SpellID spell, ui16 count, std::optional<ui32> guardLevel)
{
	requiredObjects.scrolls[spell] = std::pair{count, guardLevel};

	logRmg->debug("Added required spell scroll %d, count: %d, guard level: %s",
		spell.getNum(), count,
		guardLevel.has_value() ? std::to_string(guardLevel.value()) : "none");
}

const std::map<SpellID, std::pair<ui16, std::optional<ui32>>> & ObjectConfig::getRequiredScrolls() const
{
	return requiredObjects.scrolls;
}

void ObjectConfig::addRandomDwelling(const RandomDwellingInfo & dwelling)
{
	randomDwellings.push_back(dwelling);
}

const std::vector<ObjectConfig::RandomDwellingInfo> & ObjectConfig::getRandomDwellings() const
{
	return randomDwellings;
}

void ObjectConfig::addRequiredRandomDwelling(const RequiredRandomDwelling & dwelling)
{
	requiredObjects.randomDwellings[{dwelling.level, dwelling.faction}] = dwelling;

	logRmg->debug("Added required random dwelling level %d, count: %d, guard level: %s",
		dwelling.level, dwelling.count,
		dwelling.guard.has_value() ? std::to_string(dwelling.guard.value()) : "none");
}

const std::map<ObjectConfig::RequiredRandomDwellingKey, ObjectConfig::RequiredRandomDwelling> & ObjectConfig::getRequiredRandomDwellings() const
{
	return requiredObjects.randomDwellings;
}

void ObjectConfig::addRequiredPandoraBox(const std::string & name, const RequiredPandoraBox & box)
{
	requiredObjects.pandoraBoxes[name] = box;

	logRmg->debug("Added required Pandora box '%s', count: %d, guard level: %s",
		name, box.count,
		box.guard.has_value() ? std::to_string(box.guard.value()) : "none");
}

const std::map<std::string, ObjectConfig::RequiredPandoraBox> & ObjectConfig::getRequiredPandoraBoxes() const
{
	return requiredObjects.pandoraBoxes;
}

bool ObjectConfig::RequiredObjectSet::empty() const
{
	return objects.empty() && scrolls.empty() && pandoraBoxes.empty() && seerHuts.empty() && randomDwellings.empty();
}

void ObjectConfig::RequiredObjectSet::overrideWith(const RequiredObjectSet & overlay)
{
	for(const auto & [id, info] : overlay.objects)
		objects[id] = info;
	for(const auto & [spell, info] : overlay.scrolls)
		scrolls[spell] = info;
	for(const auto & [name, box] : overlay.pandoraBoxes)
		pandoraBoxes[name] = box;
	for(const auto & [name, hut] : overlay.seerHuts)
	{
		if(hut.count == 0)
			seerHuts.erase(name);
		else
			seerHuts[name] = hut;
	}
	for(const auto & [key, dwelling] : overlay.randomDwellings)
	{
		if(dwelling.count == 0)
			randomDwellings.erase(key);
		else
			randomDwellings[key] = dwelling;
	}
}

const ObjectConfig::RequiredObjectSet & ObjectConfig::getRequiredSet() const
{
	return requiredObjects;
}

const ObjectConfig::RequiredObjectSet & ObjectConfig::getCloseSet() const
{
	return closeObjects;
}

ui32 ObjectConfig::getDefaultScrollValue(SpellID spell, const std::vector<int> & scrollValues)
{
	const int32_t level = spell.toSpell()->getLevel();
	if(level < 1 || static_cast<size_t>(level) > scrollValues.size())
		return 0;
	return static_cast<ui32>(scrollValues[level - 1]);
}

void ObjectConfig::loadRandomDwelling(const JsonNode & objectConfig, IIdentifierResolver & resolver)
{
	const auto level = parseRandomDwellingLevel(objectConfig["subtype"].String());
	if(!level)
	{
		logMod->error("Mod '%s': RMG commonObjects randomDwellingLvl subtype '%s' is ignored: %s",
			objectConfig.getModScope(), objectConfig["subtype"].String(), objectConfig.toCompactString());
		return;
	}

	RandomDwellingInfo info;
	info.level = *level;
	const JsonNode & rmg = objectConfig["rmg"];
	if(!rmg["value"].isNull())
		info.value = static_cast<ui32>(rmg["value"].Integer());
	if(!rmg["rarity"].isNull())
		info.rarity = static_cast<ui16>(rmg["rarity"].Integer());
	info.zoneLimit = static_cast<ui32>(rmg["zoneLimit"].Integer());

	const JsonNode & factionNode = objectConfig["faction"];
	if(!factionNode.isString() || factionNode.String().empty())
	{
		addRandomDwelling(info);
		return;
	}

	resolver.requestIdentifierIfFound("faction", factionNode, [this, info](int factionIndex)
	{
		auto dwelling = info;
		dwelling.faction = FactionID(factionIndex);
		addRandomDwelling(dwelling);
	});
}

namespace
{
using CountAndGuard = std::pair<ui16, std::optional<ui32>>;

/// `value` is a count, or a struct with "count" and an optional "guard"
CountAndGuard readCountAndGuard(const JsonNode & value)
{
	if(value.isNumber())
		return {static_cast<ui16>(value.Integer()), std::nullopt};

	const auto & child = value.Struct();
	std::optional<ui32> guard;
	if(child.contains("guard"))
		guard = static_cast<ui32>(child.at("guard").Integer());
	return {static_cast<ui16>(child.at("count").Integer()), guard};
}

void loadPandoraBox(const std::string & name, const JsonNode & value, std::map<std::string, ObjectConfig::RequiredPandoraBox> & target, const std::string & key)
{
	if(!value["count"].isNumber())
	{
		logMod->error("Mod '%s': RMG %s Pandora box '%s' without \"count\" is ignored", value.getModScope(), key, name);
		return;
	}

	ObjectConfig::RequiredPandoraBox box;
	box.count = static_cast<ui16>(value["count"].Integer());
	if(!value["guard"].isNull())
		box.guard = static_cast<ui32>(value["guard"].Integer());
	box.config = value["config"];
	target[name] = box;
}

/// `spells` maps spell names to counts, as written under the spell scroll object
void requestScrolls(const JsonNode & spells, std::map<SpellID, CountAndGuard> & target, IIdentifierResolver & resolver)
{
	for(const auto & entry : spells.Struct())
	{
		resolver.requestIdentifierIfFound(spells.getModScope(), "spell", entry.first, [&target, value = entry.second](int spellIndex)
		{
			target[SpellID(spellIndex)] = readCountAndGuard(value);
		});
	}
}

/// `levels` maps objectLvl<N> subtypes to counts; a struct value may also name a "faction"
void requestRandomDwellings(const JsonNode & levels, std::map<ObjectConfig::RequiredRandomDwellingKey, ObjectConfig::RequiredRandomDwelling> & target, IIdentifierResolver & resolver)
{
	for(const auto & [subtype, value] : levels.Struct())
	{
		const auto level = parseRandomDwellingLevel(subtype);
		if(!level)
		{
			logMod->error("Mod '%s': RMG randomDwellingLvl subtype '%s' is ignored", levels.getModScope(), subtype);
			continue;
		}

		ObjectConfig::RequiredRandomDwelling dwelling;
		dwelling.level = *level;
		std::tie(dwelling.count, dwelling.guard) = readCountAndGuard(value);

		const JsonNode & factionNode = value.isStruct() ? value["faction"] : JsonNode();
		if(!factionNode.isString() || factionNode.String().empty())
		{
			target[{dwelling.level, dwelling.faction}] = dwelling;
			continue;
		}

		resolver.requestIdentifierIfFound(levels.getModScope(), "faction", factionNode.String(), [&target, dwelling](int factionIndex)
		{
			auto withFaction = dwelling;
			withFaction.faction = FactionID(factionIndex);
			target[{withFaction.level, withFaction.faction}] = withFaction;
		});
	}
}

/// `subObjects` maps subtype names of object type `typeName` to counts
void requestSubObjects(const std::string & typeName, int primaryID, const JsonNode & subObjects, std::map<CompoundMapObjectID, CountAndGuard> & target, IIdentifierResolver & resolver, const CObjectClassesHandler & objects)
{
	std::string jsonKey = objects.getJsonKey(primaryID);
	if(typeName == "artifact" || typeName == "core:artifact")
		jsonKey = "artifact";

	for(const auto & entry : subObjects.Struct())
	{
		resolver.requestIdentifierIfFound(subObjects.getModScope(), jsonKey, entry.first, [&target, primaryID, value = entry.second](int secondaryID)
		{
			target[CompoundMapObjectID(primaryID, secondaryID)] = readCountAndGuard(value);
		});
	}
}

/// Named required/close seer huts under `"seerHut": { "<name>": { count, guard, config } }`; children without `config` keep the subtype path
void requestSeerHuts(const std::string & typeName, int primaryID, const JsonNode & value, ObjectConfig::RequiredObjectSet & target, IIdentifierResolver & resolver, const CObjectClassesHandler & objects, const std::string & key)
{
	JsonNode subtypes;
	subtypes.setModScope(value.getModScope());
	for(const auto & [name, child] : value.Struct())
	{
		if(child.isStruct() && !child["config"].isNull())
			loadPandoraBox(name, child, target.seerHuts, key);
		else
			subtypes[name] = child;
	}
	if(!subtypes.Struct().empty())
		requestSubObjects(typeName, primaryID, subtypes, target.objects, resolver, objects);
}

/// `value` is a count of any subtype of `typeName`, or counts per subtype (per spell for scrolls)
void requestObject(const std::string & typeName, const JsonNode & value, ObjectConfig::RequiredObjectSet & target, IIdentifierResolver & resolver, const CObjectClassesHandler & objects, const std::string & key)
{
	resolver.requestIdentifierIfFound(value.getModScope(), "object", typeName, [&target, typeName, value, &resolver, &objects, key](int primaryID)
	{
		if(value.isNumber() || value.Struct().contains("count"))
			target.objects[CompoundMapObjectID(primaryID, -1)] = readCountAndGuard(value);
		else if(primaryID == Obj::SPELL_SCROLL)
			requestScrolls(value, target.scrolls, resolver);
		else if(primaryID == Obj::RANDOM_DWELLING_LVL)
			requestRandomDwellings(value, target.randomDwellings, resolver);
		else if(primaryID == Obj::SEER_HUT)
			requestSeerHuts(typeName, primaryID, value, target, resolver, objects, key);
		else
			requestSubObjects(typeName, primaryID, value, target.objects, resolver, objects);
	});
}

void loadObjectSet(const JsonNode & node, ObjectConfig::RequiredObjectSet & target, IIdentifierResolver & resolver, const CObjectClassesHandler & objects, const std::string & key)
{
	for(const auto & [name, value] : node.Struct())
	{
		if(value.isStruct() && !value["config"].isNull())
			loadPandoraBox(name, value, target.pandoraBoxes, key);
		else
			requestObject(name, value, target, resolver, objects, key);
	}
}
}

void ObjectConfig::serializeJson(JsonSerializeFormat & handler, const CObjectClassesHandler & objects)
{
	static const std::map<std::string, EObjectCategory> OBJECT_CATEGORY_STRINGS = {
		{ "other", EObjectCategory::OTHER},
		{ "all", EObjectCategory::ALL},
		{ "none", EObjectCategory::NONE},
		{ "creatureBank", EObjectCategory::CREATURE_BANK},
		{ "bonus", EObjectCategory::BONUS},
		{ "dwelling", EObjectCategory::DWELLING},
		{ "resource", EObjectCategory::RESOURCE},
		{ "resourceGenerator", EObjectCategory::RESOURCE_GENERATOR},
		{ "spellScroll", EObjectCategory::SPELL_SCROLL},
		{ "randomArtifact", EObjectCategory::RANDOM_ARTIFACT},
		{ "pandorasBox", EObjectCategory::PANDORAS_BOX},
		{ "questArtifact", EObjectCategory::QUEST_ARTIFACT},
		{ "seerHut", EObjectCategory::SEER_HUT}
	};

	if (handler.saving)
	{
		auto categoriesArray = handler.enterArray("bannedCategories");
		categoriesArray.syncSize(bannedObjectCategories, JsonNode::JsonType::DATA_STRING);
		
		for(size_t i = 0; i < bannedObjectCategories.size(); ++i)
		{
			for(const auto & [key, value] : OBJECT_CATEGORY_STRINGS)
			{
				if(value == bannedObjectCategories[i])
				{
					std::string categoryName = key;
					categoriesArray.serializeString(i, categoryName);
					break;
				}
			}
		}
	}
	else
	{
		const JsonNode & config = handler.getCurrent();
		const JsonNode & configBannedCategories = config["bannedCategories"];

		for(const auto & node : configBannedCategories.Vector())
		{
			auto it = OBJECT_CATEGORY_STRINGS.find(node.String());
			if(it != OBJECT_CATEGORY_STRINGS.end())
				addBannedCategory(it->second);
		}
	}

	if (handler.saving)
	{
		std::map<int, std::map<int, bool>> groupedBanned;
		for(const auto & [objid, banned] : bannedObjects)
		{
			groupedBanned[objid.primaryID][objid.secondaryID] = banned;
		}
		
		auto bannedObjectsStruct = handler.enterStruct("bannedObjects");
		
		for(const auto & [primaryID, secondaryIDs] : groupedBanned)
		{
			const std::string jsonKey = objects.getJsonKey(primaryID);
			
			if(secondaryIDs.size() == 1 && secondaryIDs.begin()->first == -1)
			{
				JsonNode flag(secondaryIDs.begin()->second);
				bannedObjectsStruct->serializeRaw(jsonKey, flag, std::nullopt);
			}
			else
			{
				auto objStruct = bannedObjectsStruct->enterStruct(jsonKey);
				for(const auto & [secondaryID, banned] : secondaryIDs)
				{
					if(secondaryID != -1)
					{
						auto & objectHandler = objects.getHandlerFor(MapObjectID(primaryID), MapObjectSubID(secondaryID));
						const std::string subtypeKey = objectHandler.getSubTypeName();
						JsonNode flag(banned);
						objStruct->serializeRaw(subtypeKey, flag, std::nullopt);
					}
				}
			}
		}
	}
	else
	{
		const JsonNode & config = handler.getCurrent();
		const JsonNode & configBannedObjects = config["bannedObjects"];
		auto & resolver = handler.getIdentifierResolver();

		for(const auto & node : configBannedObjects.Struct())
		{
			resolver.requestIdentifierIfFound(node.second.getModScope(), "object", node.first, [this, node, &resolver, &objects](int primaryID)
			{
				if (node.second.isBool())
				{
					setObjectBanned(CompoundMapObjectID(primaryID, -1), node.second.Bool());
				}
				else
				{
					for (const auto & subNode : node.second.Struct())
					{
						const std::string jsonKey = objects.getJsonKey(primaryID);

						resolver.requestIdentifierIfFound(node.second.getModScope(), jsonKey, subNode.first, [this, primaryID, subNode](int secondaryID)
						{
							setObjectBanned(CompoundMapObjectID(primaryID, secondaryID), subNode.second.Bool());
						});
					}
				}
			});
		}
	}

	if (handler.saving)
	{
		auto commonObjectsArray = handler.enterArray("commonObjects");
		commonObjectsArray.resize(customObjects.size() + randomDwellings.size(), JsonNode::JsonType::DATA_STRUCT);
		
		for(size_t i = 0; i < customObjects.size(); ++i)
		{
			auto objectStruct = commonObjectsArray.enterStruct(i);
			const auto & object = customObjects[i];
			
			std::string objectType = objects.getJsonKey(object.primaryID);
			objectStruct->serializeString("type", objectType);
			
			auto & handler = objects.getHandlerFor(MapObjectID(object.primaryID), MapObjectSubID(object.secondaryID));
			std::string subtypeName = handler.getSubTypeName();
			objectStruct->serializeString("subtype", subtypeName);
			
			int value = object.value;
			int rarity = object.probability;
			int zoneLimit = (object.maxPerZone == std::numeric_limits<int>::max()) ? 0 : object.maxPerZone;
			if(value || rarity || zoneLimit)
			{
				auto rmgStruct = objectStruct->enterStruct("rmg");
				if(value)
					rmgStruct->serializeInt("value", value);
				if(rarity)
					rmgStruct->serializeInt("rarity", rarity);
				if(zoneLimit)
					rmgStruct->serializeInt("zoneLimit", zoneLimit);
			}
		}

		for(size_t i = 0; i < randomDwellings.size(); ++i)
		{
			auto objectStruct = commonObjectsArray.enterStruct(customObjects.size() + i);
			const auto & dwelling = randomDwellings[i];

			std::string objectType = objects.getJsonKey(Obj::RANDOM_DWELLING_LVL);
			objectStruct->serializeString("type", objectType);
			std::string subtypeName = "objectLvl" + std::to_string(dwelling.level);
			objectStruct->serializeString("subtype", subtypeName);
			if(dwelling.faction.has_value())
			{
				std::string factionName = FactionID::encode(dwelling.faction->getNum());
				objectStruct->serializeString("faction", factionName);
			}
			if(dwelling.value.has_value() || dwelling.rarity.has_value() || dwelling.zoneLimit)
			{
				auto rmgStruct = objectStruct->enterStruct("rmg");
				if(dwelling.value.has_value())
				{
					ui32 value = *dwelling.value;
					rmgStruct->serializeInt("value", value);
				}
				if(dwelling.rarity.has_value())
				{
					ui16 rarity = *dwelling.rarity;
					rmgStruct->serializeInt("rarity", rarity);
				}
				if(dwelling.zoneLimit)
				{
					ui32 zoneLimit = dwelling.zoneLimit;
					rmgStruct->serializeInt("zoneLimit", zoneLimit);
				}
			}
		}
	}
	else
	{
		const JsonNode & config = handler.getCurrent();
		const JsonNode & configCommonObjects = config["commonObjects"];
		auto & resolver = handler.getIdentifierResolver();

		for (const auto & objectConfig : configCommonObjects.Vector())
		{
			if (!objectConfig["type"].isString() || objectConfig["type"].String().empty())
			{
				logMod->error("Mod '%s': RMG commonObjects entry without \"type\" is ignored: %s", objectConfig.getModScope(), objectConfig.toCompactString());
				continue;
			}

			auto rmg = objectConfig["rmg"].Struct();

			ObjectInfo object;

			object.value = rmg["value"].Integer();
			object.probability = rmg["rarity"].Integer();
			object.maxPerZone = rmg["zoneLimit"].Integer();
			if (object.maxPerZone == 0)
				object.maxPerZone = std::numeric_limits<int>::max();

			auto addObject = [this, &objects](ObjectInfo objectWithID)
			{
				addCustomObject(objectWithID, objects);
			};

			resolver.requestIdentifierIfFound("object", objectConfig["type"], [this, addObject, object, objectConfig, &resolver, &objects](int primaryID)
			{
				if(primaryID == Obj::RANDOM_DWELLING_LVL)
				{
					loadRandomDwelling(objectConfig, resolver);
					return;
				}

				auto objectWithType = object;
				objectWithType.primaryID = primaryID;
				if (objectConfig["subtype"].isNull())
				{
					objectWithType.secondaryID = 0;
					addObject(objectWithType);
					return;
				}

				resolver.requestIdentifierIfFound(objects.getJsonKey(primaryID), objectConfig["subtype"], [addObject, objectWithType](int secondaryID)
				{
					auto objectWithID = objectWithType;
					objectWithID.secondaryID = secondaryID;
					addObject(objectWithID);
				});
			});
		}
	}

	// Kept as written: rewards cannot be loaded yet, TreasurePlacer reads them during generation
	serializeRawJsonList(handler, "pandoraBoxes", pandoraBoxes, [this](const JsonNode & entry)
	{
		addPandoraBox(entry);
	});
	serializeRawJsonList(handler, "seerHuts", seerHuts, [this](const JsonNode & entry)
	{
		addSeerHut(entry);
	});

	if(handler.saving)
	{
		if(!spellScrolls.empty())
		{
			auto scrollsArray = handler.enterArray("spellScrolls");
			scrollsArray.syncSize(spellScrolls, JsonNode::JsonType::DATA_STRUCT);
			for(size_t i = 0; i < spellScrolls.size(); ++i)
			{
				auto objectStruct = scrollsArray.enterStruct(i);
				const auto & scroll = spellScrolls[i];
				std::string spellName = SpellID::encode(scroll.spell.getNum());
				objectStruct->serializeString("spell", spellName);
				if(scroll.value.has_value() || scroll.rarity.has_value() || scroll.zoneLimit)
				{
					auto rmgStruct = objectStruct->enterStruct("rmg");
					if(scroll.value.has_value())
					{
						ui32 value = *scroll.value;
						rmgStruct->serializeInt("value", value);
					}
					if(scroll.rarity.has_value())
					{
						ui16 rarity = *scroll.rarity;
						rmgStruct->serializeInt("rarity", rarity);
					}
					if(scroll.zoneLimit)
					{
						ui32 zoneLimit = scroll.zoneLimit;
						rmgStruct->serializeInt("zoneLimit", zoneLimit);
					}
				}
			}
		}
	}
	else
	{
		const JsonNode & configSpellScrolls = handler.getCurrent()["spellScrolls"];
		auto & resolver = handler.getIdentifierResolver();

		for(const auto & entry : configSpellScrolls.Vector())
		{
			if(!entry["spell"].isString() || entry["spell"].String().empty())
			{
				logMod->error("Mod '%s': RMG spellScrolls entry without \"spell\" is ignored: %s", entry.getModScope(), entry.toCompactString());
				continue;
			}

			SpellScrollInfo info;
			const JsonNode & rmg = entry["rmg"];
			if(!rmg["value"].isNull())
				info.value = static_cast<ui32>(rmg["value"].Integer());
			if(!rmg["rarity"].isNull())
				info.rarity = static_cast<ui16>(rmg["rarity"].Integer());
			info.zoneLimit = static_cast<ui32>(rmg["zoneLimit"].Integer());

			resolver.requestIdentifierIfFound("spell", entry["spell"], [this, info](int spellIndex)
			{
				auto scroll = info;
				scroll.spell = SpellID(spellIndex);
				addSpellScroll(scroll);
			});
		}
	}

	if(handler.saving)
	{
		saveObjectSet(handler, "requiredObjects", requiredObjects, objects);
		saveObjectSet(handler, "closeObjects", closeObjects, objects);
	}
	else
	{
		const JsonNode & config = handler.getCurrent();
		auto & resolver = handler.getIdentifierResolver();
		loadObjectSet(config["requiredObjects"], requiredObjects, resolver, objects, "requiredObjects");
		loadObjectSet(config["closeObjects"], closeObjects, resolver, objects, "closeObjects");
	}
}

void ObjectConfig::saveObjectSet(JsonSerializeFormat & handler, const std::string & key, const RequiredObjectSet & set, const CObjectClassesHandler & objects) const
{
	if(set.empty())
		return;

	auto setStruct = handler.enterStruct(key);
	for(const auto & [objId, info] : set.objects)
	{
		std::string jsonKey = objects.getJsonKey(objId.primaryID);
		auto entryStruct = setStruct->enterStruct(jsonKey);
		auto & objHandler = objects.getHandlerFor(objId);
		std::string jsonSubKey = objHandler.getJsonKey();
		auto subEntryStruct = setStruct->enterStruct(jsonSubKey);

		ui16 countVal = info.first;
		subEntryStruct->serializeInt("count", countVal);
		if (info.second.has_value())
		{
			ui32 guardVal = info.second.value();
			subEntryStruct->serializeInt("guard", guardVal);
		}
	}
	if(!set.scrolls.empty())
	{
		auto scrollStruct = setStruct->enterStruct(objects.getJsonKey(Obj::SPELL_SCROLL));
		for(const auto & [spell, info] : set.scrolls)
		{
			std::string spellKey = SpellID::encode(spell.getNum());
			auto spellStruct = scrollStruct->enterStruct(spellKey);
			ui16 countVal = info.first;
			spellStruct->serializeInt("count", countVal);
			if(info.second.has_value())
			{
				ui32 guardVal = info.second.value();
				spellStruct->serializeInt("guard", guardVal);
			}
		}
	}
	if(!set.randomDwellings.empty())
	{
		auto dwellingStruct = setStruct->enterStruct(objects.getJsonKey(Obj::RANDOM_DWELLING_LVL));
		for(const auto & dwelling : set.randomDwellings | std::views::values)
		{
			auto subStruct = dwellingStruct->enterStruct("objectLvl" + std::to_string(dwelling.level));
			ui16 countVal = dwelling.count;
			subStruct->serializeInt("count", countVal);
			if(dwelling.guard.has_value())
			{
				ui32 guardVal = dwelling.guard.value();
				subStruct->serializeInt("guard", guardVal);
			}
			if(dwelling.faction.has_value())
			{
				std::string factionName = FactionID::encode(dwelling.faction->getNum());
				subStruct->serializeString("faction", factionName);
			}
		}
	}
	for(const auto & [name, box] : set.pandoraBoxes)
	{
		JsonNode entry;
		entry["count"].Integer() = box.count;
		if(box.guard.has_value())
			entry["guard"].Integer() = box.guard.value();
		entry["config"] = box.config;
		setStruct->serializeRaw(name, entry, std::nullopt);
	}
	if(!set.seerHuts.empty())
	{
		auto seerStruct = setStruct->enterStruct(objects.getJsonKey(Obj::SEER_HUT));
		for(const auto & [name, hut] : set.seerHuts)
		{
			JsonNode entry;
			entry["count"].Integer() = hut.count;
			if(hut.guard.has_value())
				entry["guard"].Integer() = hut.guard.value();
			entry["config"] = hut.config;
			seerStruct->serializeRaw(name, entry, std::nullopt);
		}
	}
}

const std::vector<ObjectInfo> & ObjectConfig::getConfiguredObjects() const
{
	return customObjects;
}

const std::vector<JsonNode> & ObjectConfig::getPandoraBoxes() const
{
	return pandoraBoxes;
}

const std::map<CompoundMapObjectID, bool> & ObjectConfig::getObjectBans() const
{
	return bannedObjects;
}

const std::vector<ObjectConfig::EObjectCategory> & ObjectConfig::getBannedObjectCategories() const
{
	return bannedObjectCategories;
}

std::map<CompoundMapObjectID, std::pair<ui16, std::optional<ui32>>> ObjectConfig::getRequiredObjects() const
{
	return requiredObjects.objects;
}

bool ObjectConfig::isObjectBanned(const CompoundMapObjectID & objid) const
{
	auto exact = bannedObjects.find(objid);
	if(exact != bannedObjects.end())
		return exact->second;

	if(objid.secondaryID != -1)
	{
		auto type = bannedObjects.find(CompoundMapObjectID(objid.primaryID, -1));
		if(type != bannedObjects.end())
			return type->second;
	}

	if(categoryContains(bannedObjectCategories, EObjectCategory::ALL))
		return true;

	auto category = getObjectCategory(objid);
	if(category != EObjectCategory::NONE && categoryContains(bannedObjectCategories, category))
		return true;

	return false;
}

bool ObjectConfig::isCategoryBanned(EObjectCategory category) const
{
	return categoryContains(bannedObjectCategories, category)
		|| categoryContains(bannedObjectCategories, EObjectCategory::ALL);
}

void ObjectConfig::mergeRandomDwellings(ObjectConfig & result, const ObjectConfig & overlay)
{
	std::set<RequiredRandomDwellingKey> overrideDwellings;
	for(const auto & dwelling : overlay.randomDwellings)
		overrideDwellings.insert({dwelling.level, dwelling.faction});

	std::vector<RandomDwellingInfo> mergedDwellings;
	for(const auto & dwelling : result.randomDwellings)
	{
		if(!overrideDwellings.count({dwelling.level, dwelling.faction}))
			mergedDwellings.push_back(dwelling);
	}
	for(const auto & dwelling : overlay.randomDwellings)
		mergedDwellings.push_back(dwelling);
	result.randomDwellings = std::move(mergedDwellings);
}

ObjectConfig ObjectConfig::merge(const ObjectConfig & base, const ObjectConfig & overlay)
{
	ObjectConfig result = base;

	for(auto category : overlay.bannedObjectCategories)
	{
		if(!categoryContains(result.bannedObjectCategories, category))
			result.bannedObjectCategories.push_back(category);
	}

	for(const auto & [id, banned] : overlay.bannedObjects)
		result.bannedObjects[id] = banned;

	std::set<CompoundMapObjectID> overrideIds;
	for(const auto & object : overlay.customObjects)
		overrideIds.insert(object.getCompoundID());

	std::vector<ObjectInfo> mergedCustom;
	for(const auto & object : base.customObjects)
	{
		auto id = object.getCompoundID();
		if(overrideIds.count(id) || bannedObjectsResolve(overlay.bannedObjects, id))
			continue;
		mergedCustom.push_back(object);
	}
	for(const auto & object : overlay.customObjects)
		mergedCustom.push_back(object);
	result.customObjects = std::move(mergedCustom);

	result.requiredObjects.overrideWith(overlay.requiredObjects);
	result.closeObjects.overrideWith(overlay.closeObjects);

	// Template boxes first, then zone boxes; bans never remove them
	vstd::concatenate(result.pandoraBoxes, overlay.pandoraBoxes);
	vstd::concatenate(result.seerHuts, overlay.seerHuts);

	std::set<SpellID> overrideSpells;
	for(const auto & scroll : overlay.spellScrolls)
		overrideSpells.insert(scroll.spell);

	std::vector<SpellScrollInfo> mergedScrolls;
	for(const auto & scroll : base.spellScrolls)
	{
		if(!overrideSpells.count(scroll.spell))
			mergedScrolls.push_back(scroll);
	}
	for(const auto & scroll : overlay.spellScrolls)
		mergedScrolls.push_back(scroll);
	result.spellScrolls = std::move(mergedScrolls);

	mergeRandomDwellings(result, overlay);

	return result;
}
