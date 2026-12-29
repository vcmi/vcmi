/*
 * MapFormatH3M.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "MapFormatH3M.h"

#include "CCastleEvent.h"
#include "CMap.h"
#include "HotaScriptConverter.h"
#include "MapReaderH3M.h"
#include "MapFormatSettings.h"

#include "../CCreatureHandler.h"
#include "../texts/CGeneralTextHandler.h"
#include "../CSkillHandler.h"
#include "../CStopWatch.h"
#include "../IGameSettings.h"
#include "../RiverHandler.h"
#include "../RoadHandler.h"
#include "../TerrainHandler.h"
#include "../GameLibrary.h"
#include "../constants/StringConstants.h"
#include "../entities/artifact/CArtHandler.h"
#include "../entities/hero/CHeroHandler.h"
#include "../entities/ResourceTypeHandler.h"
#include "../filesystem/CBinaryReader.h"
#include "../filesystem/Filesystem.h"
#include "../mapObjectConstructors/AObjectTypeHandler.h"
#include "../mapObjectConstructors/CObjectClassesHandler.h"
#include "../mapObjectConstructors/CommonConstructors.h"
#include "../mapObjects/CGCreature.h"
#include "../mapObjects/CGResource.h"
#include "../mapObjects/Quest.h"
#include "../mapObjects/MapObjects.h"
#include "../mapObjects/ObjectTemplate.h"
#include "../modding/ModScope.h"
#include "../networkPacks/Component.h"
#include "../networkPacks/ArtifactLocation.h"
#include "../texts/TextOperations.h"
#include "../spells/CSpellHandler.h"
#include "entities/hero/CHeroClass.h"
#include "modding/CModHandler.h"
#include "modding/ModDescription.h"

CMapLoaderH3M::CMapLoaderH3M(const std::string & mapName, const std::string & modName, const std::string & encodingName, CInputStream * stream)
	: inputStream(stream)
	, mapName(TextOperations::convertMapName(mapName))
	, modName(modName)
	, fileEncoding(encodingName)
{
	reader = std::make_unique<MapReaderH3M>(stream, this->mapName);
}

//must be instantiated in .cpp file for access to complete types of all member fields
CMapLoaderH3M::~CMapLoaderH3M() = default;

std::unique_ptr<CMap> CMapLoaderH3M::loadMap(IGameInfoCallback * cb)
{
	auto result = std::make_unique<CMap>(cb);
	map = result.get();
	mapHeader = result.get();
	init();
	return result;
}

std::unique_ptr<CMapHeader> CMapLoaderH3M::loadMapHeader()
{
	auto result = std::make_unique<CMapHeader>();
	mapHeader = result.get();
	readHeader();
	return result;
}

void CMapLoaderH3M::init()
{
	inputStream->seek(0);

	readHeader();
	readMapOptions();
	readHotaScripts();
	readAllowedArtifacts();
	readAllowedSpellsAbilities();
	readRumors();
	readPredefinedHeroes();
	readTerrain();
	readObjectTemplates();
	readObjects();
	readEvents();

	map->calculateGuardingGreaturePositions();
	afterRead();
	//map->banWaterContent(); //Not sure if force this for custom scenarios
}

void CMapLoaderH3M::readHeader()
{
	// Map version
	mapHeader->version = static_cast<EMapFormat>(reader->readUInt32());

	if (!LIBRARY->mapFormat->isSupported(mapHeader->version))
		throw std::runtime_error("Map '" + mapName + "': Unsupported map format! Format ID " + std::to_string(static_cast<int>(mapHeader->version)));

	if(mapHeader->version == EMapFormat::HOTA)
	{
		uint32_t hotaVersion = reader->readUInt32();

		const JsonNode & hotaFormat = LIBRARY->engineSettings()->getValue(EGameSettings::MAP_FORMAT_HORN_OF_THE_ABYSS);

		// hota mod versions that predate the maxVersion field are recognized by their own version instead
		int maxSupportedVersion = hotaFormat["maxVersion"].isNull()
			? (LIBRARY->modh->getModInfo("hota").getVersion() < CModVersion(1, 8, 0) ? 8 : 9)
			: hotaFormat["maxVersion"].Integer();

		if(hotaVersion > maxSupportedVersion)
			throw std::runtime_error("Map '" + mapName + "': Unsupported HotA map format version " + std::to_string(hotaVersion));

		features = MapFormatFeaturesH3M::find(mapHeader->version, hotaVersion);
		reader->setFormatLevel(features);

		if(features.levelHOTA8)
		{
			int hotaVersionMajor = reader->readUInt32();
			int hotaVersionMinor = reader->readUInt32();
			int hotaVersionPatch = reader->readUInt32();
			logGlobal->trace("Loading HotA map, version %d.%d.%d", hotaVersionMajor, hotaVersionMinor, hotaVersionPatch);
		}

		if(features.levelHOTA1)
		{
			bool isMirrorMap = reader->readBool();
			bool isArenaMap = reader->readBool();

			//TODO: HotA
			if (isMirrorMap)
				logGlobal->warn("Map '%s': Mirror maps are not yet supported!", mapName);

			if (isArenaMap)
				logGlobal->warn("Map '%s': Arena maps are not supported!", mapName);
		}

		if(features.levelHOTA2)
		{
			int32_t terrainTypesCount = reader->readUInt32();

			if (features.terrainsCount != terrainTypesCount)
				logGlobal->warn("Map '%s': Expected %d terrains, but %d found!", mapName, features.terrainsCount, terrainTypesCount);
			assert(features.terrainsCount == terrainTypesCount);
		}

		if(features.levelHOTA5)
		{
			int32_t townTypesCount = reader->readUInt32();
			int8_t allowedDifficultiesMask = reader->readInt8Checked(1, 31);

			// wrong assumption and this is not related to factions?
			// assert(features.factionsCount == townTypesCount);

			if (features.factionsCount != townTypesCount)
				logGlobal->warn("Map '%s': Expected %d factions, but %d found!", mapName, features.factionsCount, townTypesCount);

			mapHeader->allowedDifficulties = MapDifficultySet(allowedDifficultiesMask);
		}

		if(features.levelHOTA7)
		{
			bool canHireDefeatedHeroes = reader->readBool();
			if(map)
				map->overrideGameSetting(EGameSettings::HEROES_HIRE_DEFEATED, JsonNode(canHireDefeatedHeroes));
		}

		if(features.levelHOTA8)
		{
			bool forceMatchingVersion = reader->readBool();
			if (forceMatchingVersion)
				logGlobal->warn("Map '%s': This map is forced to use specific hota version!", mapName);
		}

		if(features.levelHOTA9)
		{
			// duplicates those script variables that are shared with the campaign, so that they can be read without loading the map
			uint32_t sharedVariablesCount = reader->readUInt32();

			for(uint32_t i = 0; i < sharedVariablesCount; ++i)
			{
				std::string variableName = readBasicString();
				int32_t variableUnknownA = reader->readInt32(); // unique ID or initial value
				uint8_t variableUnknownB = reader->readUInt8(); // one of the two campaign flags

				logGlobal->warn("Map '%s': Variable '%s' (%d, %d) shared with campaign is not implemented!", mapName, variableName, variableUnknownA, static_cast<int>(variableUnknownB));
			}
		}
	}
	else
	{
		features = MapFormatFeaturesH3M::find(mapHeader->version, 0);
		reader->setFormatLevel(features);
	}

	const MapIdentifiersH3M & identifierMapper = LIBRARY->mapFormat->getMapping(mapHeader->version);

	reader->setIdentifierRemapper(identifierMapper);

	// Read map name, description, dimensions,...
	mapHeader->areAnyPlayers = reader->readBool();
	mapHeader->height = mapHeader->width = reader->readInt32();
	mapHeader->mapLayers = reader->readBool() ? std::vector<MapLayerId>({MapLayerId::SURFACE, MapLayerId::UNDERGROUND}) : std::vector<MapLayerId>({MapLayerId::SURFACE});
	mapHeader->name.appendTextID(readLocalizedString("header.name"));
	mapHeader->description.appendTextID(readLocalizedString("header.description"));
	mapHeader->author.appendRawString("");
	mapHeader->authorContact.appendRawString("");
	mapHeader->mapVersion.appendRawString("");
	mapHeader->creationDateTime = 0;
	mapHeader->difficulty = static_cast<EMapDifficulty>(reader->readInt8Checked(0, 4));

	if(features.levelAB)
		mapHeader->levelLimit = reader->readInt8Checked(0, std::min(100u, LIBRARY->heroh->maxSupportedLevel()));
	else
		mapHeader->levelLimit = 0;

	readPlayerInfo();
	readVictoryLossConditions();
	readTeamInfo();
	readAllowedHeroes();
	readDisposedHeroes();
}

void CMapLoaderH3M::readPlayerInfo()
{
	for(int i = 0; i < mapHeader->players.size(); ++i)
	{
		auto & playerInfo = mapHeader->players[i];

		playerInfo.canHumanPlay = reader->readBool();
		playerInfo.canComputerPlay = reader->readBool();
		playerInfo.aiTactic = static_cast<EAiTactic>(reader->readInt8Checked(-1, 3));

		if(features.levelSOD)
			reader->skipUnused(1); //faction is selectable

		std::set<FactionID> allowedFactions;

		reader->readBitmaskFactions(allowedFactions, false);

		uint8_t isFactionRandom = reader->readUInt8();
		if (playerInfo.canAnyonePlay() && isFactionRandom > 1)
			logGlobal->warn("Map '%s': Player %d has invalid 'is faction random' flag set to %d, treating as random.", mapName, i, static_cast<int>(isFactionRandom));
		playerInfo.isFactionRandom = isFactionRandom > 0;

		if (allowedFactions.size() * 2 >= features.factionsCount)
		{
			// Map that allows most factions is assumed to ban the rest, so factions unknown to its format,
			// such as ones from mods or from newer HotA versions, remain available
			for (const auto & faction : reader->getFormatFactions())
				if (!allowedFactions.count(faction))
					playerInfo.allowedFactions.erase(faction);
		}
		else
		{
			if (playerInfo.canAnyonePlay() && allowedFactions.empty())
				logGlobal->warn("Map '%s': Player %d has no allowed factions to play! Ignoring.", mapName, i);
			else
				playerInfo.allowedFactions = allowedFactions;
		}

		playerInfo.hasMainTown = reader->readBool();
		if(playerInfo.hasMainTown)
		{
			if(features.levelAB)
			{
				playerInfo.generateHeroAtMainTown = reader->readBool();
				reader->skipUnused(1); // starting town type, unused
			}
			else
			{
				playerInfo.generateHeroAtMainTown = true;
			}

			playerInfo.posOfMainTown = reader->readInt3();
		}

		playerInfo.hasRandomHero = reader->readBool();
		playerInfo.mainCustomHeroId = reader->readHero();

		if(playerInfo.mainCustomHeroId != HeroTypeID::NONE)
		{
			playerInfo.mainCustomHeroPortrait = reader->readHeroPortrait();
			playerInfo.mainCustomHeroNameTextId = readLocalizedString(TextIdentifier("header", "player", i, "mainHeroName"));
		}

		if(features.levelAB)
		{
			reader->skipUnused(1); //Number of hero placeholders on map - unused
			size_t heroCount = reader->readUInt32();
			for(size_t pp = 0; pp < heroCount; ++pp)
			{
				SHeroName vv;
				vv.heroId = reader->readHero();
				vv.heroName = readLocalizedString(TextIdentifier("header", "heroNames", vv.heroId.getNum()));

				playerInfo.heroesNames.push_back(vv);
			}
		}
	}
}

void CMapLoaderH3M::readVictoryLossConditions()
{
	mapHeader->triggeredEvents.clear();
	mapHeader->victoryMessage.clear();
	mapHeader->defeatMessage.clear();

	auto vicCondition = static_cast<EVictoryConditionType>(reader->readInt8Strict(-1, 12));

	// flags that can't be changed in map editor for some conditions
	auto checkFixedFlag = [&](bool value, bool expected, const std::string & flagName)
	{
		if (value != expected)
			logGlobal->warn("Map '%s': Victory condition %d has unexpected value of '%s' flag!", mapName, static_cast<int>(vicCondition), flagName);
	};

	EventCondition victoryCondition(EventCondition::STANDARD_WIN);
	EventCondition defeatCondition(EventCondition::DAYS_WITHOUT_TOWN);
	defeatCondition.value = 7;

	TriggeredEvent standardVictory;
	standardVictory.effect.type = EventEffect::VICTORY;
	standardVictory.effect.toOtherMessage.appendTextID("core.genrltxt.5");
	standardVictory.identifier = "standardVictory";
	standardVictory.onFulfill.appendTextID("core.genrltxt.659");
	standardVictory.trigger = EventExpression(victoryCondition);

	TriggeredEvent standardDefeat;
	standardDefeat.effect.type = EventEffect::DEFEAT;
	standardDefeat.effect.toOtherMessage.appendTextID("core.genrltxt.8");
	standardDefeat.identifier = "standardDefeat";
	standardDefeat.onFulfill.appendTextID("core.genrltxt.7");
	standardDefeat.trigger = EventExpression(defeatCondition);

	// Specific victory conditions
	if(vicCondition == EVictoryConditionType::WINSTANDARD)
	{
		// create normal condition
		mapHeader->triggeredEvents.push_back(standardVictory);
		mapHeader->victoryIconIndex = 11;
		mapHeader->victoryMessage.appendTextID("core.vcdesc.0");
	}
	else
	{
		TriggeredEvent specialVictory;
		specialVictory.effect.type = EventEffect::VICTORY;
		specialVictory.identifier = "specialVictory";

		mapHeader->victoryIconIndex = static_cast<ui16>(vicCondition);

		bool allowNormalVictory = reader->readBool();
		bool appliesToAI = reader->readBool();

		switch(vicCondition)
		{
			case EVictoryConditionType::ARTIFACT:
			{
				checkFixedFlag(allowNormalVictory, true, "allowNormalVictory");
				EventCondition cond(EventCondition::HAVE_ARTIFACT);
				cond.objectType = reader->readArtifact();

				specialVictory.effect.toOtherMessage.appendTextID("core.genrltxt.281");
				specialVictory.onFulfill.appendTextID("core.genrltxt.280");
				specialVictory.trigger = EventExpression(cond);

				mapHeader->victoryMessage.appendTextID("core.vcdesc.1");
				break;
			}
			case EVictoryConditionType::GATHERTROOP:
			{
				EventCondition cond(EventCondition::HAVE_CREATURES);
				cond.objectType = reader->readCreature();
				cond.value = reader->readInt32();

				specialVictory.effect.toOtherMessage.appendTextID("core.genrltxt.277");
				specialVictory.onFulfill.appendTextID("core.genrltxt.276");
				specialVictory.trigger = EventExpression(cond);

				mapHeader->victoryMessage.appendTextID("core.vcdesc.2");
				break;
			}
			case EVictoryConditionType::GATHERRESOURCE:
			{
				EventCondition cond(EventCondition::HAVE_RESOURCES);
				cond.objectType = reader->readGameResID();
				cond.value = reader->readInt32();

				specialVictory.effect.toOtherMessage.appendTextID("core.genrltxt.279");
				specialVictory.onFulfill.appendTextID("core.genrltxt.278");
				specialVictory.trigger = EventExpression(cond);

				mapHeader->victoryMessage.appendTextID("core.vcdesc.3");
				break;
			}
			case EVictoryConditionType::BUILDCITY:
			{
				checkFixedFlag(appliesToAI, true, "appliesToAI");
				EventExpression::OperatorAll oper;
				EventCondition cond(EventCondition::HAVE_BUILDING);
				cond.position = reader->readInt3();
				cond.objectType = BuildingID::HALL_LEVEL(reader->readInt8Checked(0,3) + 1);
				oper.expressions.emplace_back(cond);
				cond.objectType = BuildingID::FORT_LEVEL(reader->readInt8Checked(0, 2));
				oper.expressions.emplace_back(cond);

				specialVictory.effect.toOtherMessage.appendTextID("core.genrltxt.283");
				specialVictory.onFulfill.appendTextID("core.genrltxt.282");
				specialVictory.trigger = EventExpression(oper);

				mapHeader->victoryMessage.appendTextID("core.vcdesc.4");
				break;
			}
			case EVictoryConditionType::BUILDGRAIL:
			{
				checkFixedFlag(allowNormalVictory, true, "allowNormalVictory");
				checkFixedFlag(appliesToAI, true, "appliesToAI");
				EventCondition cond(EventCondition::HAVE_BUILDING);
				cond.objectType = BuildingID(BuildingID::GRAIL);
				cond.position = reader->readInt3();
				if(cond.position.z > 2)
					cond.position = int3(-1, -1, -1);

				specialVictory.effect.toOtherMessage.appendTextID("core.genrltxt.285");
				specialVictory.onFulfill.appendTextID("core.genrltxt.284");
				specialVictory.trigger = EventExpression(cond);

				mapHeader->victoryMessage.appendTextID("core.vcdesc.5");
				break;
			}
			case EVictoryConditionType::BEATHERO:
			{
				if (!allowNormalVictory)
					logGlobal->debug("Map '%s': Has 'beat hero' as victory condition, but 'allow normal victory' not set. Ignoring", mapName);
				allowNormalVictory = true; // H3 behavior
				checkFixedFlag(appliesToAI, false, "appliesToAI");
				EventCondition cond(EventCondition::DESTROY);
				cond.objectType = MapObjectID(MapObjectID::HERO);
				cond.position = reader->readInt3();

				specialVictory.effect.toOtherMessage.appendTextID("core.genrltxt.253");
				specialVictory.onFulfill.appendTextID("core.genrltxt.252");
				specialVictory.trigger = EventExpression(cond);

				mapHeader->victoryMessage.appendTextID("core.vcdesc.6");
				break;
			}
			case EVictoryConditionType::CAPTURECITY:
			{
				EventCondition cond(EventCondition::CONTROL_CURRENT);
				cond.objectType = MapObjectID(MapObjectID::TOWN);
				cond.position = reader->readInt3();

				specialVictory.effect.toOtherMessage.appendTextID("core.genrltxt.250");
				specialVictory.onFulfill.appendTextID("core.genrltxt.249");
				specialVictory.trigger = EventExpression(cond);

				mapHeader->victoryMessage.appendTextID("core.vcdesc.7");
				break;
			}
			case EVictoryConditionType::BEATMONSTER:
			{
				checkFixedFlag(appliesToAI, true, "appliesToAI");
				EventCondition cond(EventCondition::DESTROY);
				cond.objectType = MapObjectID(MapObjectID::MONSTER);
				cond.position = reader->readInt3();

				specialVictory.effect.toOtherMessage.appendTextID("core.genrltxt.287");
				specialVictory.onFulfill.appendTextID("core.genrltxt.286");
				specialVictory.trigger = EventExpression(cond);

				mapHeader->victoryMessage.appendTextID("core.vcdesc.8");
				break;
			}
			case EVictoryConditionType::TAKEDWELLINGS:
			{
				EventExpression::OperatorAll oper;
				oper.expressions.emplace_back(EventCondition(EventCondition::CONTROL_CURRENT, 0, Obj(Obj::CREATURE_GENERATOR1)));
				oper.expressions.emplace_back(EventCondition(EventCondition::CONTROL_CURRENT, 0, Obj(Obj::CREATURE_GENERATOR4)));

				specialVictory.effect.toOtherMessage.appendTextID("core.genrltxt.289");
				specialVictory.onFulfill.appendTextID("core.genrltxt.288");
				specialVictory.trigger = EventExpression(oper);

				mapHeader->victoryMessage.appendTextID("core.vcdesc.9");
				break;
			}
			case EVictoryConditionType::TAKEMINES:
			{
				EventCondition cond(EventCondition::CONTROL_CURRENT);
				cond.objectType = MapObjectID(MapObjectID::MINE);

				specialVictory.effect.toOtherMessage.appendTextID("core.genrltxt.291");
				specialVictory.onFulfill.appendTextID("core.genrltxt.290");
				specialVictory.trigger = EventExpression(cond);

				mapHeader->victoryMessage.appendTextID("core.vcdesc.10");
				break;
			}
			case EVictoryConditionType::TRANSPORTITEM:
			{
				checkFixedFlag(allowNormalVictory, true, "allowNormalVictory");
				EventCondition cond(EventCondition::TRANSPORT);
				cond.objectType = reader->readArtifact8();
				cond.position = reader->readInt3();

				specialVictory.effect.toOtherMessage.appendTextID("core.genrltxt.293");
				specialVictory.onFulfill.appendTextID("core.genrltxt.292");
				specialVictory.trigger = EventExpression(cond);

				mapHeader->victoryMessage.appendTextID("core.vcdesc.11");
				break;
			}
			case EVictoryConditionType::HOTA_ELIMINATE_ALL_MONSTERS:
			{
				checkFixedFlag(appliesToAI, false, "appliesToAI");
				EventCondition cond(EventCondition::DESTROY);
				cond.objectType = MapObjectID(MapObjectID::MONSTER);

				specialVictory.effect.toOtherMessage.appendTextID("vcmi.map.victoryCondition.eliminateMonsters.toOthers");
				specialVictory.onFulfill.appendTextID("vcmi.map.victoryCondition.eliminateMonsters.toSelf");
				specialVictory.trigger = EventExpression(cond);

				mapHeader->victoryMessage.appendTextID("core.vcdesc.12");
				mapHeader->victoryIconIndex = 12;
				break;
			}
			case EVictoryConditionType::HOTA_SURVIVE_FOR_DAYS:
			{
				checkFixedFlag(appliesToAI, false, "appliesToAI");
				EventCondition cond(EventCondition::DAYS_PASSED);
				cond.value = reader->readUInt32();

				specialVictory.effect.toOtherMessage.appendTextID("vcmi.map.victoryCondition.daysPassed.toOthers");
				specialVictory.onFulfill.appendTextID("vcmi.map.victoryCondition.daysPassed.toSelf");
				specialVictory.trigger = EventExpression(cond);

				mapHeader->victoryMessage.appendTextID("core.vcdesc.13");
				mapHeader->victoryIconIndex = 13;
				break;
			}
			default:
				assert(0);
		}

		if(allowNormalVictory)
		{
			size_t playersOnMap = std::ranges::count_if(
				mapHeader->players,
				[](const PlayerInfo & info)
				{
					return info.canAnyonePlay();
				}
			);

			if(playersOnMap == 1)
			{
				logGlobal->warn("Map '%s': Only one player exists, but normal victory allowed!", mapName);
				allowNormalVictory = false; // makes sense? Not much. Works as H3? Yes!
			}
		}

		// if condition is human-only turn it into following construction: AllOf(human, condition)
		if(!appliesToAI)
		{
			EventExpression::OperatorAll oper;
			EventCondition notAI(EventCondition::IS_HUMAN);
			notAI.value = 1;
			oper.expressions.emplace_back(notAI);
			oper.expressions.push_back(specialVictory.trigger.get());
			specialVictory.trigger = EventExpression(oper);
		}

		// if normal victory allowed - add one more quest
		if(allowNormalVictory)
		{
			mapHeader->victoryMessage.appendRawString(" / ");
			mapHeader->victoryMessage.appendTextID("core.vcdesc.0");
			mapHeader->triggeredEvents.push_back(standardVictory);
		}
		mapHeader->triggeredEvents.push_back(specialVictory);
	}

	// Read loss conditions
	auto lossCond = static_cast<ELossConditionType>(reader->readInt8Strict(-1, 2));
	if(lossCond == ELossConditionType::LOSSSTANDARD)
	{
		mapHeader->defeatIconIndex = 3;
		mapHeader->defeatMessage.appendTextID("core.lcdesc.0");
	}
	else
	{
		TriggeredEvent specialDefeat;
		specialDefeat.effect.type = EventEffect::DEFEAT;
		specialDefeat.effect.toOtherMessage.appendTextID("core.genrltxt.5");
		specialDefeat.identifier = "specialDefeat";

		mapHeader->defeatIconIndex = static_cast<ui16>(lossCond);

		switch(lossCond)
		{
			case ELossConditionType::LOSSCASTLE:
			{
				EventExpression::OperatorNone noneOf;
				EventCondition cond(EventCondition::CONTROL);
				cond.objectType = Obj(Obj::TOWN);
				cond.position = reader->readInt3();

				noneOf.expressions.emplace_back(cond);
				specialDefeat.onFulfill.appendTextID("core.genrltxt.251");
				specialDefeat.trigger = EventExpression(noneOf);

				mapHeader->defeatMessage.appendTextID("core.lcdesc.1");
				break;
			}
			case ELossConditionType::LOSSHERO:
			{
				EventExpression::OperatorNone noneOf;
				EventCondition cond(EventCondition::CONTROL);
				cond.objectType = Obj(Obj::HERO);
				cond.position = reader->readInt3();

				noneOf.expressions.emplace_back(cond);
				specialDefeat.onFulfill.appendTextID("core.genrltxt.253");
				specialDefeat.trigger = EventExpression(noneOf);

				mapHeader->defeatMessage.appendTextID("core.lcdesc.2");
				break;
			}
			case ELossConditionType::TIMEEXPIRES:
			{
				EventCondition cond(EventCondition::DAYS_PASSED);
				cond.value = reader->readUInt16();

				specialDefeat.onFulfill.appendTextID("core.genrltxt.254");
				specialDefeat.trigger = EventExpression(cond);

				mapHeader->defeatMessage.appendTextID("core.lcdesc.3");
				break;
			}
		}
		// turn simple loss condition into complete one that can be evaluated later:
		// - any of :
		//   - days without town: 7
		//   - all of:
		//     - is human
		//     - (expression)

		EventExpression::OperatorAll allOf;
		EventCondition isHuman(EventCondition::IS_HUMAN);
		isHuman.value = 1;

		allOf.expressions.emplace_back(isHuman);
		allOf.expressions.push_back(specialDefeat.trigger.get());
		specialDefeat.trigger = EventExpression(allOf);

		mapHeader->triggeredEvents.push_back(specialDefeat);
	}
	mapHeader->triggeredEvents.push_back(standardDefeat);
}

void CMapLoaderH3M::readTeamInfo()
{
	mapHeader->howManyTeams = reader->readUInt8();
	if(mapHeader->howManyTeams > 0)
	{
		// Teams
		for(int i = 0; i < PlayerColor::PLAYER_LIMIT_I; ++i)
			mapHeader->players[i].team = TeamID(reader->readUInt8());
	}
	else
	{
		// No alliances
		for(int i = 0; i < PlayerColor::PLAYER_LIMIT_I; i++)
			if(mapHeader->players[i].canComputerPlay || mapHeader->players[i].canHumanPlay)
				mapHeader->players[i].team = TeamID(mapHeader->howManyTeams++);
	}
}

void CMapLoaderH3M::readAllowedHeroes()
{
	mapHeader->allowedHeroes = LIBRARY->heroh->getDefaultAllowed();

	if(features.levelHOTA0)
		reader->readBitmaskHeroesSized(mapHeader->allowedHeroes, false);
	else
		reader->readBitmaskHeroes(mapHeader->allowedHeroes, false);

	if(features.levelAB)
	{
		size_t placeholdersQty = reader->readUInt32();

		for (size_t i = 0; i < placeholdersQty; ++i)
		{
			auto heroID = reader->readHero();
			mapHeader->reservedCampaignHeroes.insert(heroID);
		}
	}
}

void CMapLoaderH3M::readDisposedHeroes()
{
	// Reading disposed heroes (20 bytes)
	if(features.levelSOD)
	{
		size_t disp = reader->readUInt8();
		mapHeader->disposedHeroes.resize(disp);
		for(size_t g = 0; g < disp; ++g)
		{
			mapHeader->disposedHeroes[g].heroId = reader->readHero();
			mapHeader->disposedHeroes[g].portrait = reader->readHeroPortrait();
			mapHeader->disposedHeroes[g].name = readLocalizedString(TextIdentifier("header", "heroes", mapHeader->disposedHeroes[g].heroId.getNum()));
			reader->readBitmaskPlayers(mapHeader->disposedHeroes[g].players, false);
		}
	}
}

void CMapLoaderH3M::readMapOptions()
{
	//omitting NULLS
	reader->skipZero(31);

	if(features.levelHOTA0)
	{
		bool allowSpecialMonths = reader->readBool();
		map->overrideGameSetting(EGameSettings::CREATURES_ALLOW_RANDOM_SPECIAL_WEEKS, JsonNode(allowSpecialMonths));
		reader->skipZero(3);
	}

	if(features.levelHOTA1)
	{
		// bit N refers to N-th combined artifact of the map format, in order of artifact identifiers
		std::vector<ArtifactID> combinedArtifacts;
		for(int32_t i = 0; i < features.artifactsCount; ++i)
		{
			ArtifactID artifact = reader->toArtifact(i);
			// artifacts of the format may be missing if the mod that provides them is not active
			if(artifact.hasValue() && artifact.getNum() < LIBRARY->arth->size() && artifact.toArtifact()->isCombined())
				combinedArtifacts.push_back(artifact);
		}

		int32_t combinedArtifactsCount = reader->readInt32();
		if(combinedArtifactsCount != combinedArtifacts.size())
			logGlobal->warn("Map '%s': Expected %d combined artifacts, but %d found!", mapName, combinedArtifacts.size(), combinedArtifactsCount);

		JsonNode disabledCombinations;
		for(int32_t i = 0; i < (combinedArtifactsCount + 7) / 8; ++i)
		{
			uint8_t mask = reader->readUInt8();
			for(int32_t bit = 0; bit < 8; ++bit)
			{
				size_t index = i * 8 + bit;
				if((mask & (1 << bit)) && index < combinedArtifacts.size())
					disabledCombinations.Vector().emplace_back(combinedArtifacts[index].toArtifact()->getJsonKey());
			}
		}

		if(!disabledCombinations.Vector().empty())
			map->overrideGameSetting(EGameSettings::ARTIFACTS_DISABLED_COMBINATIONS, disabledCombinations);
	}

	if(features.levelHOTA3)
	{
		const int32_t roundLimit = reader->readInt32();
		map->overrideGameSetting(EGameSettings::COMBAT_MAX_ROUNDS, JsonNode(roundLimit));
	}

	if(features.levelHOTA5)
	{
		for (int i = 0; i < PlayerColor::PLAYER_LIMIT_I; ++i)
		{
			mapHeader->players[i].heroRecruitmentForbidden = reader->readBool();
		}
	}

	const MapIdentifiersH3M & identifierMapper = LIBRARY->mapFormat->getMapping(mapHeader->version);
	map->overrideGameSettings(identifierMapper.getFormatSettings());
}

void CMapLoaderH3M::readHotaScripts()
{
	if(!features.levelHOTA9)
		return;

	bool eventsSystemActive = reader->readBool();
	if(!eventsSystemActive)
		return;

	scriptConverter = std::make_unique<HotaScriptConverter>(*reader, mapName,
		[this](const TextIdentifier & identifier){ return readLocalizedString(identifier); });

	scriptConverter->readScript();
}

void CMapLoaderH3M::readAllowedArtifacts()
{
	map->allowedArtifact = LIBRARY->arth->getDefaultAllowed();

	if(features.levelAB)
	{
		if(features.levelHOTA0)
			reader->readBitmaskArtifactsSized(map->allowedArtifact, true);
		else
			reader->readBitmaskArtifacts(map->allowedArtifact, true);
	}

	// ban combo artifacts
	if(!features.levelSOD)
	{
		for(auto const & artifact : LIBRARY->arth->getObjects())
			if(artifact->isCombined())
				map->allowedArtifact.erase(artifact->getId());
	}

	if(!features.levelAB)
	{
		map->allowedArtifact.erase(ArtifactID::VIAL_OF_DRAGON_BLOOD);
		map->allowedArtifact.erase(ArtifactID::ARMAGEDDONS_BLADE);
	}

	// Messy, but needed
	for(TriggeredEvent & event : map->triggeredEvents)
	{
		auto patcher = [&](EventCondition cond) -> EventExpression::Variant
		{
			if(cond.condition == EventCondition::HAVE_ARTIFACT || cond.condition == EventCondition::TRANSPORT)
			{
				map->allowedArtifact.erase(cond.objectType.as<ArtifactID>());
			}
			return cond;
		};

		event.trigger = event.trigger.morph(patcher);
	}
}

void CMapLoaderH3M::readAllowedSpellsAbilities()
{
	map->allowedSpells = LIBRARY->spellh->getDefaultAllowed();
	map->allowedAbilities = LIBRARY->skillh->getDefaultAllowed();

	if(features.levelSOD)
	{
		reader->readBitmaskSpells(map->allowedSpells, true);
		reader->readBitmaskSkills(map->allowedAbilities, true);
	}
}

void CMapLoaderH3M::readRumors()
{
	size_t rumorsCount = reader->readUInt32();
	if (rumorsCount >= 1000)
		logGlobal->warn("Map '%s': Map contains suspiciously large number of rumors: %d", mapName, rumorsCount);
	assert(rumorsCount < 1000);

	for(size_t it = 0; it < rumorsCount; it++)
	{
		Rumor ourRumor;
		ourRumor.name = readBasicString();
		ourRumor.text.appendTextID(readLocalizedString(TextIdentifier("header", "rumor", it, "text")));
		map->rumors.push_back(ourRumor);
	}
}

void CMapLoaderH3M::readPredefinedHeroes()
{
	if(!features.levelSOD)
		return;

	uint32_t heroesCount = features.heroesCount;

	if(features.levelHOTA0)
		heroesCount = reader->readUInt32();

	if(heroesCount > features.heroesCount)
		logGlobal->warn("Map '%s': Map contains %d predefined heroes, but only %d are supported!", mapName, heroesCount, features.heroesCount);

	const auto createPredefinedHero = [this](int heroID)
	{
		auto & handler = LIBRARY->objtypeh->getHandlerFor(Obj::HERO, HeroTypeID(heroID).toHeroType()->getHeroClass()->getIndex());
		auto object = handler.create(map->cb, handler.getTemplates().front());
		auto hero = std::dynamic_pointer_cast<CGHeroInstance>(object);
		hero->subID = heroID;
		return hero;
	};

	for(int heroID = 0; heroID < heroesCount; heroID++)
	{
		bool custom = reader->readBool();
		if(!custom)
			continue;

		auto hero = createPredefinedHero(heroID);

		bool hasExp = reader->readBool();
		if(hasExp)
		{
			hero->exp = reader->readUInt32();
		}
		else
		{
			hero->exp = 0;
		}

		bool hasSecSkills = reader->readBool();
		if(hasSecSkills)
		{
			uint32_t howMany = reader->readUInt32();
			if (howMany > 8)
				logGlobal->warn("Map '%s': Hero %d has suspiciously large number of secondary skills: %d", mapName, heroID, howMany);
			assert(howMany <= 8);
			hero->secSkills.resize(howMany);
			for(int yy = 0; yy < howMany; ++yy)
			{
				hero->secSkills[yy].first = reader->readSkill();
				hero->secSkills[yy].second = reader->readInt8Checked(1,3);
			}
		}

		loadArtifactsOfHero(hero.get());

		bool hasCustomBio = reader->readBool();
		if(hasCustomBio)
			hero->biographyCustomTextId = readLocalizedString(TextIdentifier("heroes", heroID, "biography"));

		// 0xFF is default, 00 male, 01 female
		hero->gender = static_cast<EHeroGender>(reader->readInt8Checked(-1, 1));

		bool hasCustomSpells = reader->readBool();
		if(hasCustomSpells)
			reader->readBitmaskSpells(hero->spells, false);

		bool hasCustomPrimSkills = reader->readBool();
		if(hasCustomPrimSkills)
		{
			for(int skillID = 0; skillID < GameConstants::PRIMARY_SKILLS; skillID++)
			{
				hero->pushPrimSkill(static_cast<PrimarySkill>(skillID), reader->readUInt8());
			}
		}
		map->addToHeroPool(hero);

		logGlobal->debug("Map '%s': Hero predefined in map: %s", mapName, hero->getHeroType()->getJsonKey());
	}

	if(features.levelHOTA5)
	{
		for(int heroID = 0; heroID < heroesCount; heroID++)
		{
			const bool alwaysAddSkills = reader->readBool();
			const bool cannotGainXP = reader->readBool();
			const int32_t level = reader->readInt32Checked(1, std::numeric_limits<int32_t>::max());

			auto * hero = map->tryGetFromHeroPool(HeroTypeID(heroID));

			if(!hero && (level > 1 || cannotGainXP))
			{
				auto heroObject = createPredefinedHero(heroID);
				map->addToHeroPool(heroObject);
				hero = heroObject.get();
			}

			if(hero)
			{
				if(level > 1)
				{
					hero->mapLevel = MapHeroLevel{static_cast<ui32>(level), alwaysAddSkills};
				}
				hero->cannotGainExperience = cannotGainXP;
			}
		}
	}
}

void CMapLoaderH3M::loadArtifactsOfHero(CGHeroInstance * hero)
{
	bool hasArtSet = reader->readBool();

	// True if artifact set is not default (hero has some artifacts)
	if(!hasArtSet)
		return;

	// Workaround - if hero has customized artifacts game should not attempt to add spellbook based on hero type
	hero->spells.insert(SpellID::SPELLBOOK_PRESET);

	if(!hero->artifactsWorn.empty() || !hero->artifactsInBackpack.empty())
	{
		logGlobal->debug("Map '%s': Hero %d at %s has set artifacts twice (in map properties and on adventure map instance). Using the latter set...", mapName, hero->getHeroTypeID().getNum(), hero->anchorPos().toString());

		hero->artifactsInBackpack.clear();
		hero->artifactsWorn.clear();
	}

	for(int i = 0; i < features.artifactSlotsCount; i++)
		loadArtifactToSlot(hero, i);

	// bag artifacts
	// number of artifacts in hero's bag
	size_t amount = reader->readUInt16();
	for(size_t i = 0; i < amount; ++i)
	{
		loadArtifactToSlot(hero, ArtifactPosition::BACKPACK_START + static_cast<int>(hero->artifactsInBackpack.size()));
	}
}

bool CMapLoaderH3M::loadArtifactToSlot(CGHeroInstance * hero, int slot)
{
	ArtifactID artifactID = reader->readArtifact();
	SpellID scrollSpell = SpellID::NONE;
	if (features.levelHOTA5)
		scrollSpell = reader->readSpell16();

	if(artifactID == ArtifactID::NONE)
		return false;

	const Artifact * art = artifactID.toEntity(LIBRARY);

	if(!art)
	{
		logGlobal->warn("Map '%s': Invalid artifact in hero's backpack, ignoring...", mapName);
		return false;
	}

	if(art->isBig() && slot >= ArtifactPosition::BACKPACK_START)
	{
		logGlobal->warn("Map '%s': A big artifact (war machine) in hero's backpack, ignoring...", mapName);
		return false;
	}

	// H3 bug workaround - Enemy hero on 3rd scenario of Good1.h3c campaign ("Long Live The Queen")
	// He has Shackles of War (normally - MISC slot artifact) in LEFT_HAND slot set in editor
	// Artifact seems to be missing in game, so skip artifacts that don't fit target slot
	if(ArtifactID(artifactID).toArtifact()->canBePutAt(hero, ArtifactPosition(slot)))
	{
		auto * artifact = map->createArtifact(artifactID, scrollSpell);
		map->putArtifactInstance(*hero, artifact->getId(), slot);
	}
	else
	{
		logGlobal->warn("Map '%s': Artifact '%s' can't be put at the slot %d", mapName, ArtifactID(artifactID).toArtifact()->getNameTranslated(), slot);
		return false;
	}

	return true;
}

void CMapLoaderH3M::readTerrain()
{
	map->initTerrain();

	// Read terrain
	int3 pos;
	for(pos.z = 0; pos.z < map->levels(); ++pos.z)
	{
		//OH3 format is [z][y][x]
		for(pos.y = 0; pos.y < map->height; pos.y++)
		{
			for(pos.x = 0; pos.x < map->width; pos.x++)
			{
				auto & tile = map->getTile(pos);
				tile.terrainType = reader->readTerrain();
				tile.terView = reader->readUInt8();
				tile.riverType = reader->readRiver();
				tile.riverDir = reader->readUInt8();
				tile.roadType = reader->readRoad();
				tile.roadDir = reader->readUInt8();
				tile.extTileFlags = reader->readUInt8();
			}
		}
	}
	map->calculateWaterContent();
}

void CMapLoaderH3M::readObjectTemplates()
{
	uint32_t defAmount = reader->readUInt32();

	originalTemplates.reserve(defAmount);
	remappedTemplates.reserve(defAmount);

	// Read custom defs
	for(int defID = 0; defID < defAmount; ++defID)
	{
		auto tmpl = reader->readObjectTemplate();
		originalTemplates.push_back(tmpl);

		auto remapped = std::make_shared<ObjectTemplate>(*tmpl);
		reader->remapTemplate(*remapped);
		remappedTemplates.push_back(remapped);

		if (!CResourceHandler::get()->existsResource(remapped->animationFile.addPrefix("SPRITES/")) &&
		   !CResourceHandler::get()->existsResource(remapped->animationFile.addPrefix("SPRITES/").toType<EResType::JSON>()))
			logMod->warn("Map '%s': Template animation %s of type (%d %d) is missing!", mapName, remapped->animationFile.getOriginalName(), remapped->id, remapped->subid );
	}
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readEvent(const int3 & mapPosition, const ObjectInstanceID & idToBeGiven)
{
	auto object = std::make_shared<CGEvent>(map->cb);

	readBoxContent(object.get(), mapPosition, idToBeGiven);

	reader->readBitmaskPlayers(object->availableFor, false);
	object->computerActivate = reader->readBool();
	object->removeAfterVisit = reader->readBool();

	reader->skipZero(4);

	if(features.levelHOTA3)
		object->humanActivate = reader->readBool();
	else
		object->humanActivate = true;

	readBoxHotaContent(object.get(), mapPosition, idToBeGiven);

	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readPandora(const int3 & mapPosition, const ObjectInstanceID & idToBeGiven)
{
	auto object = std::make_shared<CGPandoraBox>(map->cb);
	readBoxContent(object.get(), mapPosition, idToBeGiven);

	if(features.levelHOTA5)
		reader->skipZero(1); // Unknown value, always 0 so far

	readBoxHotaContent(object.get(), mapPosition, idToBeGiven);

	return object;
}

void CMapLoaderH3M::readBoxContent(CGPandoraBox * object, const int3 & mapPosition, const ObjectInstanceID & idToBeGiven)
{
	readMessageAndGuards(object->message, object, mapPosition, idToBeGiven);
	Rewardable::VisitInfo vinfo;
	auto & reward = vinfo.reward;

	reward.heroExperience = reader->readUInt32();
	reward.manaDiff = reader->readInt32();
	reward.manaOverflowFactor = 100;
	if(auto val = reader->readInt8Checked(-3, 3))
		reward.heroBonuses.push_back(std::make_shared<Bonus>(BonusDuration::ONE_BATTLE, BonusType::MORALE, BonusSource::OBJECT_INSTANCE, val, BonusSourceID(idToBeGiven)));
	if(auto val = reader->readInt8Checked(-3, 3))
		reward.heroBonuses.push_back(std::make_shared<Bonus>(BonusDuration::ONE_BATTLE, BonusType::LUCK, BonusSource::OBJECT_INSTANCE, val, BonusSourceID(idToBeGiven)));

	reader->readResources(reward.resources);
	for(int x = 0; x < GameConstants::PRIMARY_SKILLS; ++x)
		reward.primary.at(x) = reader->readUInt8();

	size_t gabn = reader->readUInt8(); //number of gained abilities
	for(size_t oo = 0; oo < gabn; ++oo)
	{
		auto rId = reader->readSkill();
		auto rVal = reader->readInt8Checked(1,3);

		reward.secondary[rId] = rVal;
	}
	size_t gart = reader->readUInt8(); //number of gained artifacts
	for(size_t oo = 0; oo < gart; ++oo)
	{
		ArtifactID grantedArtifact = reader->readArtifact();

		if (features.levelHOTA5)
		{
			SpellID scrollSpell = reader->readSpell16();
			if (grantedArtifact == ArtifactID::SPELL_SCROLL)
				reward.grantedScrolls.push_back(scrollSpell);
			else
				reward.grantedArtifacts.push_back(grantedArtifact);
		}
		else
			reward.grantedArtifacts.push_back(grantedArtifact);
	}

	size_t gspel = reader->readUInt8(); //number of gained spells
	for(size_t oo = 0; oo < gspel; ++oo)
		reward.spells.push_back(reader->readSpell());

	size_t gcre = reader->readUInt8(); //number of gained creatures
	for(size_t oo = 0; oo < gcre; ++oo)
	{
		auto rId = reader->readCreature("reward at " + mapPosition.toString());
		auto rVal = reader->readUInt16();

		reward.creatures.emplace_back(rId, rVal);
	}

	vinfo.visitType = Rewardable::EEventType::EVENT_FIRST_VISIT;
	object->configuration.info.push_back(vinfo);

	reader->skipZero(8);
}

void CMapLoaderH3M::readBoxHotaContent(CGPandoraBox * object, const int3 & mapPosition, const ObjectInstanceID & idToBeGiven)
{
	if(features.levelHOTA5)
	{
		int32_t movementMode = reader->readInt32Checked(0, 4); // Give, Take, Nullify, Set, Replenish
		int32_t movementAmount = reader->readInt32();

		auto & boxReward = object->configuration.info.back();

		switch (movementMode)
		{
			case 0: // Give
				boxReward.reward.movePoints = movementAmount;
				boxReward.reward.moveOverflowFactor = 100;
				break;
			case 1: // Take
				boxReward.reward.movePoints = -movementAmount;
				break;
			case 2: // Nullify
				boxReward.reward.movePercentage = 0;
				break;
			case 3: // Set
				boxReward.reward.movePercentage = 0;
				boxReward.reward.movePoints = movementAmount;
				boxReward.reward.moveOverflowFactor = 100;
				break;
			case 4: // Replenish
				boxReward.reward.movePoints = movementAmount;
				boxReward.reward.moveOverflowFactor = 0;
				break;
		}
	}

	if(features.levelHOTA6)
	{
		int32_t allowedDifficultiesMask = reader->readInt32Checked(1, 31);
		object->presentOnDifficulties = MapDifficultySet(allowedDifficultiesMask);
	}

	if (features.levelHOTA9)
	{
		bool usesEventSystem = reader->readBool();
		if(usesEventSystem)
			object->heroVisitScriptHandler = readEventHandler("heroEvents");
	}
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readMonster(const int3 & mapPosition, const ObjectInstanceID & objectInstanceID)
{
	auto object = std::make_shared<CGCreature>(map->cb);
	object->id = objectInstanceID;

	if(features.levelAB)
	{
		int32_t identifier = reader->readUInt32();
		questIdentifierToId[identifier] = objectInstanceID;
	}

	auto hlp = std::make_unique<CStackInstance>(map->cb);
	hlp->setCount(reader->readUInt16());

	//type will be set during initialization
	object->putStack(SlotID(0), std::move(hlp));

	//TODO: 0-4 is h3 range. 5 is hota extension for exact aggression?
	object->initialCharacter = static_cast<CGCreature::Character>(reader->readInt8Checked(0, 5));

	bool hasMessage = reader->readBool();
	if(hasMessage)
	{
		object->message.appendTextID(readLocalizedString(TextIdentifier("monster", mapPosition.x, mapPosition.y, mapPosition.z, "message")));
		reader->readResources(object->resources);
		object->gainedArtifact = reader->readArtifact();
	}
	object->neverFlees = reader->readBool();
	object->notGrowingTeam = reader->readBool();
	reader->skipZero(2);

	if(features.levelHOTA3)
	{
		//TODO: HotA

		// -1 = default, 1-10 = possible values range
		object->agression = reader->readInt32();
		// if true, monsters will only join for money
		object->joinOnlyForMoney = reader->readBool();
		// 100 = default, percent of monsters that will join on successful aggression check
		object->joiningPercentage = reader->readInt32();
		// Presence of upgraded stack, -1 = random, 0 = never, 1 = always
		int32_t upgradedPresence = reader->readInt32Checked(-1, 1);
		object->upgradedStackPresence = static_cast<CGCreature::UpgradedStackPresence>(upgradedPresence);
		// How many creature stacks will be present on battlefield, -1 = default
		object->stacksCount = reader->readInt32();
	}

	if (features.levelHOTA5)
	{
		// size may be defined by value of objects that monster guards. Value is garbage if flag is not set
		bool sizeByValue = reader->readBool();
		int32_t guardedValue = reader->readInt32();

		// same strength as for guards generated by random map generator with strong monsters
		constexpr int strongMonsters = 3;
		if (sizeByValue)
			object->targetAIValue = std::max<int64_t>(1, CGCreature::getGuardStrength(guardedValue, strongMonsters));
	}

	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readSign(const int3 & mapPosition)
{
	auto object = std::make_shared<CGSignBottle>(map->cb);
	object->message.appendTextID(readLocalizedString(TextIdentifier("sign", mapPosition.x, mapPosition.y, mapPosition.z, "message")));
	reader->skipZero(4);
	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readWitchHut(const int3 & position, std::shared_ptr<const ObjectTemplate> objectTemplate)
{
	auto object = readGeneric(position, objectTemplate);
	auto rewardable = std::dynamic_pointer_cast<CRewardableObject>(object);

	// AB and later maps have allowed abilities defined in H3M
	if(features.levelAB)
	{
		std::set<SecondarySkill> allowedAbilities;
		reader->readBitmaskSkills(allowedAbilities, false);

		if (rewardable)
		{
			if(allowedAbilities.size() != 1)
			{
				// Skills added by mods are unknown to the map, so treat them the same way as witch huts on random maps
				for(const auto & skill : LIBRARY->skillh->getDefaultAllowed())
				{
					if(skill.getNum() < features.skillsCount)
						continue;

					if(skill.toSkill()->hasTag("bannedForWitchHut"))
						continue;

					allowedAbilities.insert(skill);
				}
			}

			JsonNode variable;
			if (allowedAbilities.size() == 1)
			{
				variable.String() = LIBRARY->skills()->getById(*allowedAbilities.begin())->getJsonKey();
			}
			else
			{
				JsonVector anyOfList;
				for (auto const & skill : allowedAbilities)
				{
					JsonNode entry;
					entry.String() = LIBRARY->skills()->getById(skill)->getJsonKey();
					anyOfList.push_back(entry);
				}
				variable["anyOf"].Vector() = anyOfList;
			}

			variable.setModScope(ModScope::scopeGame()); // list may include skills from all mods
			rewardable->configuration.presetVariable("secondarySkill", "gainedSkill", variable);
		}
		else
		{
			logGlobal->warn("Map '%s': Failed to set allowed secondary skills to a Witch Hut at %s! Object is not rewardable!", mapName, position.toString());
		}
	}
	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readScholar(const int3 & position, std::shared_ptr<const ObjectTemplate> objectTemplate)
{
	enum class ScholarBonusType : int8_t {
		RANDOM = -1,
		PRIM_SKILL = 0,
		SECONDARY_SKILL = 1,
		SPELL = 2,
	};

	auto object = readGeneric(position, objectTemplate);
	auto rewardable = std::dynamic_pointer_cast<CRewardableObject>(object);

	uint8_t bonusTypeRaw = reader->readInt8Checked(-1, 2);
	auto bonusType = static_cast<ScholarBonusType>(bonusTypeRaw);
	auto bonusID = reader->readUInt8();

	if (rewardable)
	{
		switch (bonusType)
		{
			case ScholarBonusType::PRIM_SKILL:
			{
				JsonNode variable;
				variable.String() = NPrimarySkill::names[bonusID];
				variable.setModScope(ModScope::scopeGame());
				rewardable->configuration.presetVariable("primarySkill", "gainedStat", variable);
				rewardable->configuration.presetVariable("dice", "map", JsonNode(2));
				break;
			}
			case ScholarBonusType::SECONDARY_SKILL:
			{
				JsonNode variable;
				variable.String() = LIBRARY->skills()->getByIndex(bonusID)->getJsonKey();
				variable.setModScope(ModScope::scopeGame());
				rewardable->configuration.presetVariable("secondarySkill", "gainedSkill", variable);
				rewardable->configuration.presetVariable("dice", "map", JsonNode(1));
				break;
			}
			case ScholarBonusType::SPELL:
			{
				JsonNode variable;
				variable.String() = LIBRARY->spells()->getByIndex(bonusID)->getJsonKey();
				variable.setModScope(ModScope::scopeGame());
				rewardable->configuration.presetVariable("spell", "gainedSpell", variable);
				rewardable->configuration.presetVariable("dice", "map", JsonNode(0));
				break;
			}
			case ScholarBonusType::RANDOM:
				break;// No-op
			default:
				logGlobal->warn("Map '%s': Invalid Scholar settings! Ignoring...", mapName);
		}
	}
	else
	{
		logGlobal->warn("Map '%s': Failed to set reward parameters for a Scholar at %s! Object is not rewardable!", mapName, position.toString());
	}

	reader->skipZero(6);
	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readGarrison(const int3 & mapPosition, const ObjectInstanceID & idToBeGiven)
{
	auto object = std::make_shared<CGGarrison>(map->cb);

	setOwnerAndValidate(mapPosition, object.get(), reader->readPlayer32());
	readCreatureSet(object.get(), idToBeGiven, mapPosition);
	if(features.levelAB)
		object->removableUnits = reader->readBool();
	else
		object->removableUnits = true;

	reader->skipZero(8);
	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readArtifact(const int3 & mapPosition, std::shared_ptr<const ObjectTemplate> objectTemplate, const ObjectInstanceID & idToBeGiven)
{
	ArtifactID artID = ArtifactID::NONE; //random, set later
	auto object = std::make_shared<CGArtifact>(map->cb);

	readMessageAndGuards(object->message, object.get(), mapPosition, idToBeGiven);

	//specific artifact
	if(objectTemplate->id == Obj::ARTIFACT)
		artID = ArtifactID(objectTemplate->subid);

	if(features.levelHOTA5)
	{
		// 0 = no conditions, 1 = random condition, 2 = one of conditions selected by flags. Flags are garbage in other modes
		uint32_t pickupMode = reader->readInt32Checked(0, 2);
		uint8_t pickupFlags = reader->readUInt8();

		using Condition = CGArtifact::PickupCondition;
		static constexpr std::array flagToCondition = {
			Condition::GUARDS,
			Condition::WISDOM,
			Condition::LEADERSHIP,
			Condition::PRICE_TREASURE,
			Condition::PRICE_MINOR,
			Condition::PRICE_MAJOR,
			Condition::NONE
		};

		if (pickupMode == 1)
			object->possiblePickupConditions = { Condition::GUARDS, Condition::WISDOM, Condition::LEADERSHIP, Condition::PRICE_BY_CLASS, Condition::NONE };

		if (pickupMode == 2)
			for (size_t i = 0; i < flagToCondition.size(); ++i)
				if (pickupFlags & (1 << i))
					object->possiblePickupConditions.push_back(flagToCondition[i]);
	}

	if (artID.hasValue())
		object->setArtifactInstance(map->createArtifact(artID, SpellID::NONE));
	// else - random, will be initialized later
	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readScroll(const int3 & mapPosition, std::shared_ptr<const ObjectTemplate> objectTemplate, const ObjectInstanceID & idToBeGiven)
{
	auto object = std::make_shared<CGArtifact>(map->cb);
	readMessageAndGuards(object->message, object.get(), mapPosition, idToBeGiven);
	SpellID spellID = reader->readSpell32();

	object->setArtifactInstance(map->createArtifact(ArtifactID::SPELL_SCROLL, spellID.getNum()));
	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readResource(const int3 & mapPosition, std::shared_ptr<const ObjectTemplate> objectTemplate, const ObjectInstanceID & idToBeGiven)
{
	auto object = std::make_shared<CGResource>(map->cb);

	readMessageAndGuards(object->message, object.get(), mapPosition, idToBeGiven);

	object->amount = reader->readUInt32();

	if (objectTemplate->id != Obj::RANDOM_RESOURCE)
	{
		const auto & ourHandler = dynamic_cast<const ResourceInstanceConstructor &>(LIBRARY->objtypeh->getHandlerFor(objectTemplate->id, objectTemplate->subid));

		object->amount *= ourHandler.getAmountMultiplier();
	}

	reader->skipZero(4);
	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readMine(const int3 & mapPosition)
{
	auto object = std::make_shared<CGMine>(map->cb);
	setOwnerAndValidate(mapPosition, object.get(), reader->readPlayer32());
	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readAbandonedMine(const int3 & mapPosition)
{
	auto object = std::make_shared<CGMine>(map->cb);
	object->setOwner(PlayerColor::NEUTRAL);
	reader->readBitmaskResources(object->abandonedMineResources, false);

	if(features.levelHOTA5)
	{
		bool hasCustomGuards = reader->readBool();
		if (hasCustomGuards)
		{
			auto & guards = object->abandonedMineGuards;
			guards.creature = reader->readCreature32("abandoned mine at " + mapPosition.toString());
			guards.minAmount = reader->readInt32Checked(1, std::numeric_limits<int32_t>::max());
			guards.maxAmount = std::max(guards.minAmount, reader->readInt32Checked(1, std::numeric_limits<int32_t>::max()));
		}
		else
			reader->skipUnused(12);
	}
	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readDwelling(const int3 & position, std::shared_ptr<const ObjectTemplate> objectTemplate)
{
	auto object = readGeneric(position, objectTemplate);
	auto dwelling = std::dynamic_pointer_cast<CGDwelling>(object);

	PlayerColor owner = reader->readPlayer32();

	if(dwelling)
		setOwnerAndValidate(position, dwelling.get(), owner);

	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readDwellingRandom(const int3 & mapPosition, std::shared_ptr<const ObjectTemplate> objectTemplate)
{
	auto object = std::make_shared<CGDwelling>(map->cb);

	setOwnerAndValidate(mapPosition, object.get(), reader->readPlayer32());

	object->randomizationInfo = CGDwellingRandomizationInfo();

	bool hasFactionInfo = objectTemplate->id == Obj::RANDOM_DWELLING || objectTemplate->id == Obj::RANDOM_DWELLING_LVL;
	bool hasLevelInfo = objectTemplate->id == Obj::RANDOM_DWELLING || objectTemplate->id == Obj::RANDOM_DWELLING_FACTION;

	if (hasFactionInfo)
	{
		object->randomizationInfo->identifier = reader->readUInt32();

		if(object->randomizationInfo->identifier == 0)
			reader->readBitmaskFactions(object->randomizationInfo->allowedFactions, false);
	}
	else
		object->randomizationInfo->allowedFactions.insert(FactionID(objectTemplate->subid));

	if(hasLevelInfo)
	{
		object->randomizationInfo->minLevel = reader->readInt8Checked(0, 6) + 1;
		object->randomizationInfo->maxLevel = reader->readInt8Checked(0, 6) + 1;
	}
	else
	{
		object->randomizationInfo->minLevel = objectTemplate->subid;
		object->randomizationInfo->maxLevel = objectTemplate->subid;
	}

	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readShrine(const int3 & position, std::shared_ptr<const ObjectTemplate> objectTemplate)
{
	auto object = readGeneric(position, objectTemplate);
	auto rewardable = std::dynamic_pointer_cast<CRewardableObject>(object);

	SpellID spell = reader->readSpell32();

	if (rewardable)
	{
		if(spell != SpellID::NONE)
		{
			JsonNode variable;
			variable.String() = LIBRARY->spells()->getById(spell)->getJsonKey();
			variable.setModScope(ModScope::scopeGame()); // list may include spells from all mods
			rewardable->configuration.presetVariable("spell", "gainedSpell", variable);
		}
	}
	else
	{
		logGlobal->warn("Map '%s': Failed to set selected spell to a Shrine at %s! Object is not rewardable!", mapName, position.toString());
	}
	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readHeroPlaceholder(const int3 & mapPosition)
{
	auto object = std::make_shared<CGHeroPlaceholder>(map->cb);

	setOwnerAndValidate(mapPosition, object.get(), reader->readPlayer());

	HeroTypeID htid = reader->readHero(); //hero type id

	if(htid.getNum() == -1)
	{
		object->powerRank = reader->readUInt8();
		logGlobal->debug("Map '%s': Hero placeholder: by power at %s, owned by %s", mapName, mapPosition.toString(), object->getOwner().toString());
	}
	else
	{
		object->heroType = htid;
		logGlobal->debug("Map '%s': Hero placeholder: %s at %s, owned by %s", mapName, LIBRARY->heroh->getById(htid)->getJsonKey(), mapPosition.toString(), object->getOwner().toString());
	}

	if(features.levelHOTA5)
	{
		// army slots are only filled if this flag is set
		bool customizedStartingUnits = reader->readBool();

		for (int i = 0; i < 7; ++i)
		{
			int32_t unitAmount = reader->readInt32();
			CreatureID unitToGive = reader->readCreature32();

			if (customizedStartingUnits)
				object->startingArmy.emplace_back(unitToGive, unitAmount);
		}

		int32_t artifactsToGive	= reader->readInt32();
		if (artifactsToGive < 0)
			throw std::runtime_error("Map '" + mapName + "': Hero placeholder at " + mapPosition.toString() + " has negative number of artifacts: " + std::to_string(artifactsToGive));

		// technically legal, but not possible in h3
		if (artifactsToGive >= 100)
			logGlobal->warn("Map '%s': Hero placeholder at %s has suspiciously large number of artifacts: %d", mapName, mapPosition.toString(), artifactsToGive);
		assert(artifactsToGive < 100);

		for (int i = 0; i < artifactsToGive; ++i)
		{
			ArtifactID startingArtifact = reader->readArtifact();
			SpellID scrollSpell = reader->readSpell16();

			if (startingArtifact == ArtifactID::SPELL_SCROLL)
				object->startingScrolls.push_back(scrollSpell);
			else if (startingArtifact.hasValue())
				object->startingArtifacts.push_back(startingArtifact);
		}
	}

	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readGrail(const int3 & mapPosition)
{
	map->grailPos = mapPosition;
	map->grailRadius = reader->readInt32();
	return nullptr;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readHotaBattleLocation(const int3 & mapPosition)
{
	// Battle location for arena mode in HotA
	logGlobal->warn("Map '%s': Arena mode is not supported!", mapName);
	return nullptr;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readGeneric(const int3 & mapPosition, std::shared_ptr<const ObjectTemplate> objectTemplate)
{
	if(LIBRARY->objtypeh->knownSubObjects(objectTemplate->id).count(objectTemplate->subid))
		return LIBRARY->objtypeh->getHandlerFor(objectTemplate->id, objectTemplate->subid).create(map->cb, objectTemplate);

	logGlobal->warn("Map '%s': Unrecognized object %d:%d ('%s') at %s found!", mapName, objectTemplate->id.toEnum(), objectTemplate->subid, objectTemplate->animationFile.getOriginalName(), mapPosition.toString());
	return std::make_shared<CGObjectInstance>(map->cb);
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readQuestGuard(const int3 & mapPosition, std::shared_ptr<const ObjectTemplate> objectTemplate)
{
	auto object = readGeneric(mapPosition, objectTemplate);
	auto guard = std::dynamic_pointer_cast<QuestSource>(object);

	// quest must be read even if object is not recognized to keep stream position
	Quest unusedQuest;
	Quest & quest = guard ? guard->addQuest() : unusedQuest;
	readQuest(quest, mapPosition);
	readQuestTimeoutMessage(quest, mapPosition, 0);
	questsToResolve.erase(&unusedQuest);

	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readShipyard(const int3 & mapPosition, std::shared_ptr<const ObjectTemplate> objectTemplate)
{
	auto object = readGeneric(mapPosition, objectTemplate);
	setOwnerAndValidate(mapPosition, object.get(), reader->readPlayer32());
	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readLighthouse(const int3 & mapPosition, std::shared_ptr<const ObjectTemplate> objectTemplate)
{
	auto object = readGeneric(mapPosition, objectTemplate);
	setOwnerAndValidate(mapPosition, object.get(), reader->readPlayer32());
	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readBank(const int3 & mapPosition, std::shared_ptr<const ObjectTemplate> objectTemplate)
{
	auto object = readGeneric(mapPosition, objectTemplate);
	auto rewardable = std::dynamic_pointer_cast<CRewardableObject>(object);

	if(features.levelHOTA3)
	{
		// index of guards preset. -1 = random, 0-4 = index of possible guards settings
		int32_t guardsPresetIndex = reader->readInt32Checked(-1, 4);

		// presence of upgraded stack: -1 = random, 0 = never, 1 = always
		int8_t upgradedStackPresence = reader->readInt8Checked(-1, 1);

		// artifacts in reward, starting from relics. Slots past end of list, and ArtifactID::NONE entries, are random
		std::vector<ArtifactID> artifacts;
		int artNumber = reader->readUInt32();
		for(int yy = 0; yy < artNumber; ++yy)
			artifacts.push_back(reader->readArtifact32());

		if(rewardable && guardsPresetIndex != -1)
			rewardable->configuration.presetVariable("dice", "map", JsonNode(guardsPresetIndex));

		if(rewardable && upgradedStackPresence != -1)
			rewardable->configuration.presetVariable("map", "upgradedStack", JsonNode(upgradedStackPresence == 1));

		if(rewardable && !artifacts.empty())
		{
			JsonNode fixedArtifacts;
			for(const auto & artifact : artifacts)
				fixedArtifacts.Vector().push_back(artifact.hasValue() ? JsonNode(artifact.toArtifact()->getJsonKey()) : JsonNode());
			fixedArtifacts.setModScope(ModScope::scopeGame());
			rewardable->configuration.presetVariable("map", "artifacts", fixedArtifacts);
		}
	}

	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readRewardWithGarbage(const int3 & mapPosition, std::shared_ptr<const ObjectTemplate> objectTemplate)
{
	auto object = readGeneric(mapPosition, objectTemplate);
	auto rewardable = std::dynamic_pointer_cast<CRewardableObject>(object);

	if(features.levelHOTA5)
	{
		int32_t content = reader->readInt32();

		if(content != -1 && rewardable)
			rewardable->configuration.presetVariable("dice", "map", JsonNode(content));

		reader->skipUnused(4); // garbage data, usually -1, but sometimes uninitialized
	}
	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readPyramid(const int3 & mapPosition, std::shared_ptr<const ObjectTemplate> objectTemplate)
{
	auto object = readGeneric(mapPosition, objectTemplate);
	auto rewardable = std::dynamic_pointer_cast<CRewardableObject>(object);

	if(features.levelHOTA5)
	{
		int32_t content = reader->readInt32();
		int32_t spellRaw = reader->readInt32(); // garbage unless content selects spell reward

		if(content == 0 && rewardable)
		{
			SpellID spell = reader->toSpell(spellRaw);
			if(spell.hasValue())
				presetEntityVariable(*rewardable, "spell", "gainedSpell", spell.toSpell()->getJsonKey());
		}
	}
	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readRewardWithArtifact(const int3 & mapPosition, std::shared_ptr<const ObjectTemplate> objectTemplate, int artifactRewardIndex)
{
	auto object = readGeneric(mapPosition, objectTemplate);
	auto rewardable = std::dynamic_pointer_cast<CRewardableObject>(object);

	if(features.levelHOTA5)
	{
		int32_t content = reader->readInt32();
		int32_t artifactRaw = reader->readInt32(); // garbage unless content selects artifact reward. NOTE: might be 2 byte artifact + 2 bytes scroll spell

		if(content != -1 && rewardable)
		{
			rewardable->configuration.presetVariable("dice", "map", JsonNode(content));

			if(content == artifactRewardIndex)
			{
				ArtifactID artifact = reader->toArtifact(artifactRaw);
				if(artifact.hasValue())
					presetEntityVariable(*rewardable, "artifact", "gainedArtifact", artifact.toArtifact()->getJsonKey());
			}
		}
	}
	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readBlackMarket(const int3 & mapPosition, std::shared_ptr<const ObjectTemplate> objectTemplate)
{
	auto object = readGeneric(mapPosition, objectTemplate);
	auto market = std::dynamic_pointer_cast<CGBlackMarket>(object);

	if(features.levelHOTA5)
	{
		for (int i = 0; i < 7; ++i)
		{
			ArtifactID artifact = reader->readArtifact();
			reader->readSpell16(); // spell of a scroll. Not used by any known map

			if (artifact == ArtifactID::SPELL_SCROLL)
			{
				logGlobal->warn("Map '%s': Black Market at %s: option to sell scroll is not implemented", mapName, mapPosition.toString());
				artifact = ArtifactID::NONE;
			}

			if (market)
				market->startingArtifacts.push_back(artifact);
		}
	}
	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readUniversity(const int3 & mapPosition, std::shared_ptr<const ObjectTemplate> objectTemplate)
{
	auto object = readGeneric(mapPosition, objectTemplate);
	auto university = std::dynamic_pointer_cast<CGUniversity>(object);

	if(features.levelHOTA5)
	{
		// -1 = default offer, 0 = offer is rolled from allowed skills
		int32_t customized = reader->readInt32Checked(-1, 0);

		std::set<SecondarySkill> allowedSkills;
		reader->readBitmaskSkills(allowedSkills, false);

		if (customized == 0 && university)
			university->possibleSkills = allowedSkills;
	}
	return object;
}

CMapLoaderH3M::HotaRewardBlock CMapLoaderH3M::readHotaRewardBlock()
{
	HotaRewardBlock result;
	result.content = reader->readInt32();
	result.artifact = reader->readInt32();
	result.amountA = reader->readInt32();
	result.resourceA = reader->readInt8();
	result.amountB = reader->readInt32();
	result.resourceB = reader->readInt8();
	return result;
}

void CMapLoaderH3M::presetEntityVariable(CRewardableObject & object, const std::string & category, const std::string & name, const std::string & jsonKey)
{
	JsonNode variable;
	variable.String() = jsonKey;
	variable.setModScope(ModScope::scopeGame());
	object.configuration.presetVariable(category, name, variable);
}

void CMapLoaderH3M::presetResourceVariable(CRewardableObject & object, int8_t resourceRaw, int32_t amount, const std::string & suffix)
{
	GameResID resource = reader->toGameResID(resourceRaw);
	if(!resource.hasValue())
		return;

	presetEntityVariable(object, "resource", "gainedResource" + suffix, resource.toEntity(LIBRARY)->getJsonKey());
	object.configuration.presetVariable("number", "gainedAmount" + suffix, JsonNode(amount));
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readHotaGrave(const int3 & mapPosition, std::shared_ptr<const ObjectTemplate> objectTemplate)
{
	auto object = readGeneric(mapPosition, objectTemplate);
	auto rewardable = std::dynamic_pointer_cast<CRewardableObject>(object);

	if(features.levelHOTA5)
	{
		auto block = readHotaRewardBlock();

		if(block.content != -1 && rewardable)
		{
			ArtifactID artifact = reader->toArtifact(block.artifact);
			if(artifact.hasValue())
				presetEntityVariable(*rewardable, "artifact", "gainedArtifact", artifact.toArtifact()->getJsonKey());

			presetResourceVariable(*rewardable, block.resourceA, block.amountA, "");
		}
	}
	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readWagon(const int3 & mapPosition, std::shared_ptr<const ObjectTemplate> objectTemplate)
{
	auto object = readGeneric(mapPosition, objectTemplate);
	auto rewardable = std::dynamic_pointer_cast<CRewardableObject>(object);

	if(features.levelHOTA5)
	{
		auto block = readHotaRewardBlock();

		if(!rewardable)
			return object;

		switch(block.content)
		{
			case -1: // random
				break;
			case 0: // custom
			{
				ArtifactID artifact = reader->toArtifact(block.artifact);
				if (artifact.hasValue())
				{
					presetEntityVariable(*rewardable, "artifact", "gainedArtifact", artifact.toArtifact()->getJsonKey());
					rewardable->configuration.presetVariable("dice", "map", JsonNode(0));
				}
				else
				{
					presetResourceVariable(*rewardable, block.resourceA, block.amountA, "");
					rewardable->configuration.presetVariable("dice", "map", JsonNode(1));
				}
				break;
			}
			case 1: // empty
				rewardable->configuration.presetVariable("dice", "map", JsonNode(2));
				break;
			default:
				logGlobal->warn("Map '%s': Wagon at %s has unknown content %d! Using random.", mapName, mapPosition.toString(), block.content);
		}
	}
	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readRewardWithAmount(const int3 & mapPosition, std::shared_ptr<const ObjectTemplate> objectTemplate)
{
	auto object = readGeneric(mapPosition, objectTemplate);
	auto rewardable = std::dynamic_pointer_cast<CRewardableObject>(object);

	if(features.levelHOTA5)
	{
		auto block = readHotaRewardBlock();

		if(block.content != -1 && block.content != 0)
			logGlobal->warn("Map '%s': Object at %s has unknown content %d! Using random.", mapName, mapPosition.toString(), block.content);
		else if(block.content == 0 && rewardable)
			rewardable->configuration.presetVariable("number", "gainedAmount", JsonNode(block.amountA));
	}
	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readHotaTrapperLodge(const int3 & mapPosition, std::shared_ptr<const ObjectTemplate> objectTemplate)
{
	auto object = readGeneric(mapPosition, objectTemplate);
	auto rewardable = std::dynamic_pointer_cast<CRewardableObject>(object);

	if(features.levelHOTA9)
	{
		// -1 = random
		// 0 = gold
		// 1 = creatures
		int32_t content = reader->readInt32();
		int32_t goldAmount = reader->readInt32();
		int32_t creatureAmount = reader->readInt32();
		CreatureID creatureType = reader->readCreature32();

		if(content != -1)
		{
			if(rewardable)
			{
				JsonNode variable;
				variable.setModScope(ModScope::scopeGame());

				variable.String() = creatureType.toEntity(LIBRARY)->getJsonKey();
				rewardable->configuration.presetVariable("creature", "gainedCreature", variable);

				rewardable->configuration.presetVariable("dice", "map", JsonNode(content));
				rewardable->configuration.presetVariable("number", "gainedCreatureAmount", JsonNode(creatureAmount));
				rewardable->configuration.presetVariable("number", "gainedGoldAmount", JsonNode(goldAmount));
			}
		}
	}
	return object;
}


std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readLeanTo(const int3 & mapPosition, std::shared_ptr<const ObjectTemplate> objectTemplate)
{
	auto object = readGeneric(mapPosition, objectTemplate);
	auto rewardable = std::dynamic_pointer_cast<CRewardableObject>(object);

	if(features.levelHOTA5)
	{
		auto block = readHotaRewardBlock();

		if(block.content != -1 && rewardable)
		{
			rewardable->configuration.presetVariable("dice", "map", JsonNode(block.content));
			presetResourceVariable(*rewardable, block.resourceA, block.amountA, "");
		}
	}
	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readCampfire(const int3 & mapPosition, std::shared_ptr<const ObjectTemplate> objectTemplate)
{
	auto object = readGeneric(mapPosition, objectTemplate);
	auto rewardable = std::dynamic_pointer_cast<CRewardableObject>(object);

	if(features.levelHOTA5)
	{
		auto block = readHotaRewardBlock();

		if(block.content != -1 && rewardable)
		{
			rewardable->configuration.presetVariable("dice", "map", JsonNode(block.content));
			presetResourceVariable(*rewardable, block.resourceA, block.amountA, "A");
			presetResourceVariable(*rewardable, block.resourceB, block.amountB, "B");
		}
	}
	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readObject(MapObjectID id, MapObjectSubID subid, std::shared_ptr<const ObjectTemplate> objectTemplate, const int3 & mapPosition, const ObjectInstanceID & objectInstanceID)
{
	switch(id.toEnum())
	{
		case Obj::EVENT:
			return readEvent(mapPosition, objectInstanceID);

		case Obj::HERO:
		case Obj::RANDOM_HERO:
		case Obj::PRISON:
			return readHero(mapPosition, objectInstanceID);

		case Obj::MONSTER:
		case Obj::RANDOM_MONSTER:
		case Obj::RANDOM_MONSTER_L1:
		case Obj::RANDOM_MONSTER_L2:
		case Obj::RANDOM_MONSTER_L3:
		case Obj::RANDOM_MONSTER_L4:
		case Obj::RANDOM_MONSTER_L5:
		case Obj::RANDOM_MONSTER_L6:
		case Obj::RANDOM_MONSTER_L7:
			return readMonster(mapPosition, objectInstanceID);

		case Obj::OCEAN_BOTTLE:
		case Obj::SIGN:
			return readSign(mapPosition);

		case Obj::SEER_HUT:
			return readSeerHut(mapPosition, objectInstanceID);

		case Obj::WITCH_HUT:
			return readWitchHut(mapPosition, objectTemplate);
		case Obj::SCHOLAR:
			return readScholar(mapPosition, objectTemplate);

		case Obj::GARRISON:
		case Obj::GARRISON2:
			return readGarrison(mapPosition, objectInstanceID);

		case Obj::ARTIFACT:
		case Obj::RANDOM_ART:
		case Obj::RANDOM_TREASURE_ART:
		case Obj::RANDOM_MINOR_ART:
		case Obj::RANDOM_MAJOR_ART:
		case Obj::RANDOM_RELIC_ART:
			return readArtifact(mapPosition, objectTemplate, objectInstanceID);
		case Obj::SPELL_SCROLL:
			return readScroll(mapPosition, objectTemplate, objectInstanceID);

		case Obj::RANDOM_RESOURCE:
		case Obj::RESOURCE:
			return readResource(mapPosition, objectTemplate, objectInstanceID);
		case Obj::RANDOM_TOWN:
		case Obj::TOWN:
			return readTown(mapPosition, objectTemplate, objectInstanceID);

		case Obj::MINE:
			if (subid < 7)
				return readMine(mapPosition);
			else
				return readAbandonedMine(mapPosition);
		case Obj::ABANDONED_MINE:
			return readAbandonedMine(mapPosition);

		case Obj::CREATURE_GENERATOR1:
		case Obj::CREATURE_GENERATOR2:
		case Obj::CREATURE_GENERATOR3:
		case Obj::CREATURE_GENERATOR4:
			return readDwelling(mapPosition, objectTemplate);

		case Obj::SHRINE_OF_MAGIC_INCANTATION:
		case Obj::SHRINE_OF_MAGIC_GESTURE:
		case Obj::SHRINE_OF_MAGIC_THOUGHT:
			return readShrine(mapPosition, objectTemplate);

		case Obj::PANDORAS_BOX:
			return readPandora(mapPosition, objectInstanceID);

		case Obj::GRAIL:
			if (subid < 1000)
				return readGrail(mapPosition);
			else
				return readHotaBattleLocation(mapPosition);

		case Obj::RANDOM_DWELLING:
		case Obj::RANDOM_DWELLING_LVL:
		case Obj::RANDOM_DWELLING_FACTION:
			return readDwellingRandom(mapPosition, objectTemplate);

		case Obj::QUEST_GUARD:
			return readQuestGuard(mapPosition, objectTemplate);

		case Obj::SHIPYARD:
			return readShipyard(mapPosition, objectTemplate);

		case Obj::HERO_PLACEHOLDER:
			return readHeroPlaceholder(mapPosition);

		case Obj::LIGHTHOUSE:
			return readLighthouse(mapPosition, objectTemplate);

		case Obj::CREATURE_BANK:
		case Obj::DERELICT_SHIP:
		case Obj::DRAGON_UTOPIA:
		case Obj::CRYPT:
		case Obj::SHIPWRECK:
			return readBank(mapPosition, objectTemplate);

		case Obj::PYRAMID:
			return readPyramid(mapPosition, objectTemplate);

		case Obj::TREASURE_CHEST:
			return readRewardWithArtifact(mapPosition, objectTemplate, 3);

		case Obj::CORPSE:
			return readRewardWithArtifact(mapPosition, objectTemplate, 1);

		case Obj::WARRIORS_TOMB:
		case Obj::SHIPWRECK_SURVIVOR:
			return readRewardWithArtifact(mapPosition, objectTemplate, 0);

		case Obj::SEA_CHEST:
			return readRewardWithArtifact(mapPosition, objectTemplate, 2);

		case Obj::FLOTSAM:
		case Obj::TREE_OF_KNOWLEDGE:
			return readRewardWithGarbage(mapPosition, objectTemplate);

		case Obj::CAMPFIRE:
			return readCampfire(mapPosition, objectTemplate);

		case Obj::LEAN_TO:
			return readLeanTo(mapPosition, objectTemplate);

		case Obj::WAGON:
			return readWagon(mapPosition, objectTemplate);

		case Obj::BORDER_GATE:
			if (subid == 1000) // HotA hacks - Quest Gate
				return readQuestGuard(mapPosition, objectTemplate);
			if (subid == 1001) // HotA hacks - Grave
				return readHotaGrave(mapPosition, objectTemplate);
			return readGeneric(mapPosition, objectTemplate);

		case Obj::HOTA_CUSTOM_OBJECT_1:
			// 0 -> Ancient Lamp
			// 1 -> Sea Barrel
			// 2 -> Jetsam
			// 3 -> Vial of Mana
			if (subid == 0)
				return readRewardWithAmount(mapPosition, objectTemplate);
			if (subid == 1)
				return readLeanTo(mapPosition, objectTemplate);
			else
				return readRewardWithGarbage(mapPosition, objectTemplate);

		case Obj::HOTA_CUSTOM_OBJECT_2:
			if (subid == 0) // Seafaring Academy
				return readUniversity(mapPosition, objectTemplate);
			else
				return readGeneric(mapPosition, objectTemplate);

		case Obj::HOTA_CUSTOM_OBJECT_3:
			if (subid == 12) // Trapper Lodge?
				return readHotaTrapperLodge(mapPosition, objectTemplate);
			else
				return readGeneric(mapPosition, objectTemplate);

		case Obj::BLACK_MARKET:
			return readBlackMarket(mapPosition, objectTemplate);

		case Obj::UNIVERSITY:
			return readUniversity(mapPosition, objectTemplate);

		default: //any other object
			return readGeneric(mapPosition, objectTemplate);
	}
}

void CMapLoaderH3M::readObjects()
{
	uint32_t objectsCount = reader->readUInt32();

	for(uint32_t i = 0; i < objectsCount; ++i)
	{
		int3 mapPosition = reader->readInt3();
		bool positionValid = map->isInTheMap(mapPosition) || map->isInTheMap(mapPosition - int3(0,8,0)) || map->isInTheMap(mapPosition - int3(8,0,0)) || map->isInTheMap(mapPosition - int3(8,8,0));
		if (!positionValid)
			logGlobal->warn("Map '%s': Object at %s is located too far outside of the map!", mapName, mapPosition.toString());
		assert(positionValid);

		uint32_t defIndex = reader->readUInt32();
		if (defIndex >= originalTemplates.size())
			throw std::runtime_error("Map '" + mapName + "': Object at " + mapPosition.toString() + " uses invalid template " + std::to_string(defIndex));

		std::shared_ptr<ObjectTemplate> originalTemplate = originalTemplates.at(defIndex);
		std::shared_ptr<ObjectTemplate> remappedTemplate = remappedTemplates.at(defIndex);
		auto originalID = originalTemplate->id;
		auto originalSubID = originalTemplate->subid;
		reader->skipZero(5);

		ObjectInstanceID newObjectID = map->allocateUniqueInstanceID();
		auto newObject = readObject(originalID, originalSubID, remappedTemplate, mapPosition, newObjectID);

		if(!newObject)
			continue;

		newObject->setAnchorPos(mapPosition);
		newObject->ID = remappedTemplate->id;
		newObject->id = newObjectID;
		if(newObject->ID != Obj::HERO && newObject->ID != Obj::HERO_PLACEHOLDER && newObject->ID != Obj::PRISON)
		{
			newObject->subID = remappedTemplate->subid;
		}
		newObject->appearance = remappedTemplate;
		adjustOutdatedGarrisonTemplate(*newObject);

		if (newObject->isVisitable() && !map->isInTheMap(newObject->visitablePos()))
			logGlobal->error("Map '%s': Object at %s - outside of map borders!", mapName, mapPosition.toString());

		map->generateUniqueInstanceName(newObject.get());
		map->addNewObject(newObject);
	}
}

void CMapLoaderH3M::adjustOutdatedGarrisonTemplate(CGObjectInstance & object)
{
	// HotA 1.8 has moved graphics of water garrisons by one tile without renaming them, while maps made by older
	// versions keep the old template, so new graphics would be drawn one tile away from tiles that garrison occupies.
	// Template from config matches the graphics, and entrance is kept where the map author has placed it
	if(object.ID != Obj::GARRISON && object.ID != Obj::GARRISON2)
		return;

	if(!object.appearance->isVisitable())
		return;

	for(const auto & configTemplate : LIBRARY->objtypeh->getHandlerFor(object.ID, object.subID).getTemplates())
	{
		if(configTemplate->animationFile != object.appearance->animationFile || !configTemplate->isVisitable())
			continue;

		const int3 offsetChange = configTemplate->getVisitableOffset() - object.appearance->getVisitableOffset();
		if(offsetChange == int3())
			return;

		logGlobal->debug("Map '%s': Garrison at %s uses outdated template '%s', moving it by %s", mapName, object.anchorPos().toString(), object.appearance->animationFile.getOriginalName(), offsetChange.toString());
		object.setAnchorPos(object.anchorPos() + offsetChange);
		object.appearance = configTemplate;
		return;
	}
}

void CMapLoaderH3M::readCreatureSet(CArmedInstance * out, const ObjectInstanceID & idToBeGiven, const int3 & position)
{
	constexpr int unitsToRead = 7;
	out->id = idToBeGiven;
	const std::string creatureContext = "army at " + position.toString();

	for(int index = 0; index < unitsToRead; ++index)
	{
		CreatureID creatureID = reader->readCreature(creatureContext);
		int count = reader->readUInt16();

		// Empty slot
		if(creatureID == CreatureID::NONE)
			continue;

		if(count == 0)
		{
			logGlobal->warn("Map '%s': %s has stack without units in slot %d, removed", mapName, creatureContext, index);
			continue;
		}

		auto result = std::make_unique<CStackInstance>(map->cb);
		result->setCount(count);

		if(creatureID < CreatureID::NONE)
		{
			int value = -creatureID.getNum() - 2;
			assert(value >= 0 && value < 14);
			uint8_t level = value / 2;
			uint8_t upgrade = value % 2;

			//this will happen when random object has random army
			result->randomStack = CStackInstance::RandomStackInfo{level, upgrade};
		}
		else
		{
			result->setType(creatureID);
		}

		out->putStack(SlotID(index), std::move(result));
	}

	out->validTypes(true);
}

void CMapLoaderH3M::setOwnerAndValidate(const int3 & mapPosition, CGObjectInstance * object, const PlayerColor & owner)
{
	if(owner == PlayerColor::NEUTRAL)
	{
		object->setOwner(PlayerColor::NEUTRAL);
		return;
	}

	if(!owner.isValidPlayer())
	{
		object->setOwner(PlayerColor::NEUTRAL);
		logGlobal->warn("Map '%s': Object at %s - owned by invalid player %d! Will be set to neutral!", mapName, mapPosition.toString(), int(owner.getNum()));
		assert(0);
		return;
	}

	if(!mapHeader->players[owner.getNum()].canAnyonePlay())
	{
		object->setOwner(PlayerColor::NEUTRAL);
		logGlobal->warn("Map '%s': Object at %s - owned by non-existing player %d! Will be set to neutral!", mapName, mapPosition.toString(), int(owner.getNum())
		);
		return;
	}

	object->setOwner(owner);
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readHero(const int3 & mapPosition, const ObjectInstanceID & objectInstanceID)
{
	if(features.levelAB)
	{
		unsigned int identifier = reader->readUInt32();
		questIdentifierToId[identifier] = objectInstanceID;
	}

	PlayerColor owner = reader->readPlayer();
	HeroTypeID heroType = reader->readHero();

	//If hero of this type has been predefined, use that as a base.
	//Instance data will overwrite the predefined values where appropriate.
	std::shared_ptr<CGHeroInstance> object;

	if (heroType.hasValue())
		object = map->tryTakeFromHeroPool(heroType);

	if (!object)
	{
		object = std::make_shared<CGHeroInstance>(map->cb);
		object->subID = heroType.getNum();
	}

	setOwnerAndValidate(mapPosition, object.get(), owner);

	for(auto & elem : map->disposedHeroes)
	{
		if(elem.heroId == object->getHeroTypeID())
		{
			object->nameCustomTextId = elem.name;
			object->customPortraitSource = elem.portrait;
			break;
		}
	}

	bool hasName = reader->readBool();
	if(hasName)
		object->nameCustomTextId = readLocalizedString(TextIdentifier("heroes", object->getHeroTypeID().getNum(), "name"));

	if(hasName && !heroType.hasValue())
		logGlobal->warn("Map '%s': Random hero at %s has custom name, which may override names of other random heroes!", mapName, mapPosition.toString());

	if(features.levelSOD)
	{
		bool hasCustomExperience = reader->readBool();
		if(hasCustomExperience)
			object->exp = reader->readUInt32();
	}
	else
	{
		object->exp = reader->readUInt32();

		//0 means "not set" in <=AB maps
		if(!object->exp)
			object->exp = CGHeroInstance::UNINITIALIZED_EXPERIENCE;
	}

	bool hasPortrait = reader->readBool();
	if(hasPortrait)
		object->customPortraitSource = reader->readHeroPortrait();

	bool hasSecSkills = reader->readBool();
	if(hasSecSkills)
	{
		if(!object->secSkills.empty())
		{
			if(object->secSkills[0].first != SecondarySkill::NONE)
				logGlobal->debug("Map '%s': Hero %s subID=%d has set secondary skills twice (in map properties and on adventure map instance). Using the latter set...", mapName, object->getNameTextID(), object->subID);
			object->secSkills.clear();
		}

		uint32_t skillsCount = reader->readUInt32();
		if (skillsCount > 8)
			logGlobal->warn("Map '%s': Hero at %s has suspiciously large number of secondary skills: %d", mapName, mapPosition.toString(), skillsCount);
		assert(skillsCount <= 8);
		object->secSkills.resize(skillsCount);
		for(int i = 0; i < skillsCount; ++i)
		{
			object->secSkills[i].first = reader->readSkill();
			object->secSkills[i].second = reader->readInt8Checked(1,3);
		}
	}

	bool hasGarison = reader->readBool();
	if(hasGarison)
		readCreatureSet(object.get(), objectInstanceID, mapPosition);

	object->formation = static_cast<EArmyFormation>(reader->readInt8Checked(0, 1));

	loadArtifactsOfHero(object.get());
	object->patrol.patrolRadius = reader->readUInt8();
	object->patrol.patrolling = (object->patrol.patrolRadius != 0xff);

	if(features.levelAB)
	{
		bool hasCustomBiography = reader->readBool();
		if(hasCustomBiography)
			object->biographyCustomTextId = readLocalizedString(TextIdentifier("heroes", object->subID, "biography"));

		object->gender = static_cast<EHeroGender>(reader->readInt8Checked(-1, 1));
	}
	else
	{
		object->gender = EHeroGender::DEFAULT;
	}

	// Spells
	if(features.levelSOD)
	{
		bool hasCustomSpells = reader->readBool();
		if(hasCustomSpells)
		{
			if(!object->spells.empty())
			{
				object->spells.clear();
				logGlobal->debug("Map '%s': Hero %s subID=%d has spells set twice (in map properties and on adventure map instance). Using the latter set...", mapName, object->getNameTextID(), object->subID);
			}

			reader->readBitmaskSpells(object->spells, false);
			object->spells.insert(SpellID::PRESET); //placeholder "preset spells"
		}
	}
	else if(features.levelAB)
	{
		//we can read one spell
		SpellID spell = reader->readSpell();

		// workaround: VCMI uses 'PRESET' spell to indicate that spellbook has been preconfigured on map
		// but H3 uses 'PRESET' spell (-2) to indicate that game should give standard spell to hero
		if(spell == SpellID::NONE)
			object->spells.insert(SpellID::PRESET); //spellbook is preconfigured to be empty

		if (spell.hasValue())
			object->spells.insert(spell);
	}

	if(features.levelSOD)
	{
		bool hasCustomPrimSkills = reader->readBool();
		if(hasCustomPrimSkills)
		{
			auto ps = object->getAllBonuses(Selector::type()(BonusType::PRIMARY_SKILL).And(Selector::sourceType()(BonusSource::HERO_BASE_SKILL)), "");
			if(ps->size())
			{
				logGlobal->debug("Map '%s': Hero %d has set primary skills twice (in map properties and on adventure map instance). Using the latter set...", mapName, object->getHeroTypeID().getNum() );
				for(const auto & b : *ps)
					object->removeBonus(b);
			}

			for(int xx = 0; xx < GameConstants::PRIMARY_SKILLS; ++xx)
			{
				object->pushPrimSkill(static_cast<PrimarySkill>(xx), reader->readUInt8());
			}
		}
	}

	if (object->subID != MapObjectSubID())
		logGlobal->debug("Map '%s': Hero on map: %s at %s, owned by %s", mapName, object->getHeroType()->getJsonKey(), mapPosition.toString(), object->getOwner().toString());
	else
		logGlobal->debug("Map '%s': Hero on map: (random) at %s, owned by %s", mapName, mapPosition.toString(), object->getOwner().toString());

	reader->skipZero(16);

	if(features.levelHOTA5)
	{
		const bool alwaysAddSkills = reader->readBool();
		const bool cannotGainXP = reader->readBool();
		const int32_t level = reader->readInt32Checked(1, std::numeric_limits<int32_t>::max());

		if(level > 1)
		{
			object->mapLevel = MapHeroLevel{static_cast<ui32>(level), alwaysAddSkills};
		}
		object->cannotGainExperience = cannotGainXP;
	}
	return object;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readSeerHut(const int3 & position, const ObjectInstanceID & idToBeGiven)
{
	auto hut = std::make_shared<SeerHut>(map->cb);

	uint32_t questsCount = 1;

	if(features.levelHOTA3)
		questsCount = reader->readUInt32();

	int questIndex = 0;
	for(; questIndex < questsCount; ++questIndex)
		readSeerHutQuest(hut->addQuest(), position, idToBeGiven, questIndex);

	if(features.levelHOTA3)
	{
		uint32_t repeateableQuestsCount = reader->readUInt32();

		for(size_t i = 0; i < repeateableQuestsCount; ++i)
		{
			Quest & quest = hut->addQuest();
			readSeerHutQuest(quest, position, idToBeGiven, questIndex);
			quest.repeatedQuest = true;
			questIndex++;
		}
	}

	if(features.levelHOTA10 && reader->readBool())
		hut->seerNameTextID = readLocalizedString(TextIdentifier("seerHut", position.x, position.y, position.z, "name"));

	reader->skipZero(2);

	return hut;
}

enum class ESeerHutRewardType : uint8_t
{
	NOTHING = 0,
	EXPERIENCE = 1,
	MANA_POINTS = 2,
	MORALE = 3,
	LUCK = 4,
	RESOURCES = 5,
	PRIMARY_SKILL = 6,
	SECONDARY_SKILL = 7,
	ARTIFACT = 8,
	SPELL = 9,
	CREATURE = 10,
};

void CMapLoaderH3M::readSeerHutQuest(Quest & quest, const int3 & position, const ObjectInstanceID & idToBeGiven, const int & questIndex)
{
	EQuestMission missionType = EQuestMission::NONE;
	if(features.levelAB)
	{
		missionType = readQuest(quest, position, questIndex);
	}
	else
	{
		//RoE
		auto artID = reader->readArtifact();
		if(artID != ArtifactID::NONE)
		{
			//not none quest
			quest.mission.artifacts.push_back(artID);
			missionType = EQuestMission::ARTIFACT;
		}
		quest.lastDay = -1; //no timeout
	}

	if(missionType != EQuestMission::NONE)
	{
		readQuestTimeoutMessage(quest, position, questIndex);

		auto rewardType = static_cast<ESeerHutRewardType>(reader->readInt8Strict(0, 10));
		Rewardable::VisitInfo vinfo;
		auto & reward = vinfo.reward;
		switch(rewardType)
		{
			case ESeerHutRewardType::NOTHING:
			{
				// no-op
				break;
			}
			case ESeerHutRewardType::EXPERIENCE:
			{
				reward.heroExperience = reader->readUInt32();
				break;
			}
			case ESeerHutRewardType::MANA_POINTS:
			{
				reward.manaDiff = reader->readUInt32();
				reward.manaOverflowFactor = 100;
				break;
			}
			case ESeerHutRewardType::MORALE:
			{
				reward.heroBonuses.push_back(std::make_shared<Bonus>(BonusDuration::ONE_BATTLE, BonusType::MORALE, BonusSource::OBJECT_INSTANCE, reader->readInt8Checked(-3, 3), BonusSourceID(idToBeGiven)));
				break;
			}
			case ESeerHutRewardType::LUCK:
			{
				reward.heroBonuses.push_back(std::make_shared<Bonus>(BonusDuration::ONE_BATTLE, BonusType::LUCK, BonusSource::OBJECT_INSTANCE, reader->readInt8Checked(-3, 3), BonusSourceID(idToBeGiven)));
				break;
			}
			case ESeerHutRewardType::RESOURCES:
			{
				auto rId = reader->readGameResID();
				auto rVal = reader->readUInt32();

				reward.resources[rId] = rVal;
				break;
			}
			case ESeerHutRewardType::PRIMARY_SKILL:
			{
				auto rId = reader->readPrimary();
				auto rVal = reader->readUInt8();

				reward.primary.at(rId.getNum()) = rVal;
				break;
			}
			case ESeerHutRewardType::SECONDARY_SKILL:
			{
				auto rId = reader->readSkill();
				auto rVal = reader->readInt8Checked(1,3);

				reward.secondary[rId] = rVal;
				break;
			}
			case ESeerHutRewardType::ARTIFACT:
			{
				ArtifactID grantedArtifact = reader->readArtifact();
				if (features.levelHOTA5)
				{
					SpellID scrollSpell = reader->readSpell16();
					if (grantedArtifact == ArtifactID::SPELL_SCROLL)
						reward.grantedScrolls.push_back(scrollSpell);
					else
						reward.grantedArtifacts.push_back(grantedArtifact);
				}
				else
					reward.grantedArtifacts.push_back(grantedArtifact);
				break;
			}
			case ESeerHutRewardType::SPELL:
			{
				reward.spells.push_back(reader->readSpell());
				break;
			}
			case ESeerHutRewardType::CREATURE:
			{
				auto rId = reader->readCreature("seer hut at " + position.toString());
				auto rVal = reader->readUInt16();

				reward.creatures.emplace_back(rId, rVal);
				break;
			}
			default:
			{
				assert(0);
			}
		}

		vinfo.visitType = Rewardable::EEventType::EVENT_FIRST_VISIT;
		quest.reward = vinfo;
	}
	else
	{
		// missionType==255
		reader->skipZero(1);
	}
}

void CMapLoaderH3M::readQuestTimeoutMessage(Quest & quest, const int3 & position, int questIndex)
{
	if(!features.levelHOTA10)
		return;

	quest.timeoutTextID = readLocalizedString(TextIdentifier("quest", position.x, position.y, position.z, questIndex, "timeout"));
}

EQuestMission CMapLoaderH3M::readQuest(Quest & quest, const int3 & position, const int questIndex)
{
	auto missionId = static_cast<EQuestMission>(reader->readInt8Strict(0, 10));

	switch(missionId)
	{
		case EQuestMission::NONE:
			return missionId;
		case EQuestMission::PRIMARY_SKILL:
		{
			for(int x = 0; x < 4; ++x)
			{
				quest.mission.primary[x] = reader->readUInt8();
			}
			break;
		}
		case EQuestMission::LEVEL:
		{
			quest.mission.heroLevel = reader->readUInt32();
			break;
		}
		case EQuestMission::KILL_HERO:
		case EQuestMission::KILL_CREATURE:
		{
			questsToResolve[&quest] = reader->readUInt32();
			break;
		}
		case EQuestMission::ARTIFACT:
		{
			size_t artNumber = reader->readUInt8();
			for(size_t yy = 0; yy < artNumber; ++yy)
			{
				ArtifactID requiredArtifact = reader->readArtifact();

				if (features.levelHOTA5)
				{
					SpellID scrollSpell = reader->readSpell16();
					if (requiredArtifact == ArtifactID::SPELL_SCROLL)
						quest.mission.scrolls.push_back(scrollSpell);
					else
						quest.mission.artifacts.push_back(requiredArtifact);
				}
				else
					quest.mission.artifacts.push_back(requiredArtifact);

				map->allowedArtifact.erase(requiredArtifact); //these are unavailable for random generation
			}
			break;
		}
		case EQuestMission::ARMY:
		{
			size_t typeNumber = reader->readUInt8();
			quest.mission.creatures.resize(typeNumber);
			for(size_t hh = 0; hh < typeNumber; ++hh)
			{
				quest.mission.creatures[hh].setType(reader->readCreature("quest at " + position.toString()).toCreature());
				quest.mission.creatures[hh].setCount(reader->readUInt16());
			}
			break;
		}
		case EQuestMission::RESOURCES:
		{
			for(int x = 0; x < 7; ++x)
				quest.mission.resources[x] = reader->readUInt32();

			break;
		}
		case EQuestMission::HERO:
		{
			quest.mission.heroes.push_back(reader->readHero());
			break;
		}
		case EQuestMission::PLAYER:
		{
			quest.mission.players.push_back(reader->readPlayer());
			break;
		}
		case EQuestMission::HOTA_MULTI_PLACEHOLDER:
		{
			uint32_t missionSubID = reader->readUInt32();
			if (missionSubID >= 4)
				throw std::runtime_error("Map '" + mapName + "': Quest at " + position.toString() + " has unknown mission type " + std::to_string(missionSubID));

			if(missionSubID == 0)
			{
				missionId = EQuestMission::HOTA_HERO_CLASS;
				std::set<HeroClassID> heroClasses;
				reader->readBitmaskHeroClassesSized(heroClasses, false);
				for(auto & hc : heroClasses)
					quest.mission.heroClasses.push_back(hc);
				break;
			}
			if(missionSubID == 1)
			{
				missionId = EQuestMission::HOTA_REACH_DATE;
				quest.mission.daysPassed = reader->readUInt32() + 1;
				break;
			}
			if(missionSubID == 2)
			{
				missionId = EQuestMission::HOTA_GAME_DIFFICULTY;
				int32_t difficultyMask = reader->readInt32Checked(1, 31);
				quest.mission.allowedDifficulties = MapDifficultySet(static_cast<uint8_t>(difficultyMask));
				break;
			}
			if(missionSubID == 3)
			{
				missionId = EQuestMission::HOTA_SCRIPTED;
				quest.scriptHandler = readEventHandler("questEvents");
				break;
			}
			break;
		}
		default:
		{
			assert(0);
		}
	}

	quest.lastDay = reader->readInt32();

	if (questIndex!=0)
	{
		quest.firstVisitText.appendTextID(readLocalizedString(TextIdentifier("quest", position.x, position.y, position.z, questIndex, "firstVisit")));
		quest.nextVisitText.appendTextID(readLocalizedString(TextIdentifier("quest", position.x, position.y, position.z, questIndex, "nextVisit")));
		quest.completedText.appendTextID(readLocalizedString(TextIdentifier("quest", position.x, position.y, position.z, questIndex,  "completed")));
	}
	else
	{
		quest.firstVisitText.appendTextID(readLocalizedString(TextIdentifier("quest", position.x, position.y, position.z, "firstVisit")));
		quest.nextVisitText.appendTextID(readLocalizedString(TextIdentifier("quest", position.x, position.y, position.z, "nextVisit")));
		quest.completedText.appendTextID(readLocalizedString(TextIdentifier("quest", position.x, position.y, position.z,  "completed")));
	}
	return missionId;
}

std::shared_ptr<CGObjectInstance> CMapLoaderH3M::readTown(const int3 & position, std::shared_ptr<const ObjectTemplate> objectTemplate, const ObjectInstanceID & idToBeGiven)
{
	auto object = std::make_shared<CGTownInstance>(map->cb);
	if(features.levelAB)
	{
		object->identifier = reader->readUInt32();
		questIdentifierToId[object->identifier] = idToBeGiven;
	}

	setOwnerAndValidate(position, object.get(), reader->readPlayer());

	std::optional<FactionID> faction;
	if (objectTemplate->id == Obj::TOWN)
	{
		faction = FactionID(objectTemplate->subid);
		object->subID = objectTemplate->subid;
	}

	bool hasName = reader->readBool();
	if(hasName)
		object->setNameTextId(readLocalizedString(TextIdentifier("town", position.x, position.y, position.z, "name")));

	bool hasGarrison = reader->readBool();
	if(hasGarrison)
		readCreatureSet(object.get(), idToBeGiven, position);

	object->formation = static_cast<EArmyFormation>(reader->readInt8Checked(0, 1));

	bool hasCustomBuildings = reader->readBool();
	if(hasCustomBuildings)
	{
		std::set<BuildingID> builtBuildings;
		reader->readBitmaskBuildings(builtBuildings, faction);
		for(const auto & building : builtBuildings)
			object->addBuilding(building);
		reader->readBitmaskBuildings(object->forbiddenBuildings, faction);
	}
	// Standard buildings
	else
	{
		bool hasFort = reader->readBool();
		if(hasFort)
			object->addBuilding(BuildingID::FORT);

		//means that set of standard building should be included
		object->addBuilding(BuildingID::DEFAULT);
	}

	if(features.levelAB)
	{
		std::set<SpellID> spellsMask;

		reader->readBitmaskSpells(spellsMask, false);
		std::copy(spellsMask.begin(), spellsMask.end(), std::back_inserter(object->obligatorySpells));
	}

	{
		std::set<SpellID> spellsMask = LIBRARY->spellh->getDefaultAllowed(); // by default - include spells from mods

		reader->readBitmaskSpells(spellsMask, true);
		std::copy(spellsMask.begin(), spellsMask.end(), std::back_inserter(object->possibleSpells));
	}

	if(features.levelHOTA1)
		object->spellResearchAllowed = reader->readBool();

	if(features.levelHOTA5)
	{
		// 4 entries per faction, entry K is faction-specific building 18+K: 0 - default, 1 - built, 2 - banned
		uint32_t specialBuildingsSize = reader->readUInt32();

		for (int i = 0; i < specialBuildingsSize; ++i)
		{
			int8_t specialBuildingState = reader->readInt8Checked(0, 2);
			if (specialBuildingState == 0)
				continue;

			FactionID buildingFaction = reader->toFaction(i / 4);
			BuildingID building = reader->toBuilding(18 + i % 4, buildingFaction);
			if (building == BuildingID::NONE || (faction && *faction != buildingFaction))
				continue;

			// faction of random town is unknown until game start
			if (faction && specialBuildingState == 1)
				object->addBuilding(building);
			else if (faction)
				object->forbiddenBuildings.insert(building);
			else
				(specialBuildingState == 1 ? object->randomTownBuildings : object->randomTownForbiddenBuildings)[buildingFaction].insert(building);
		}
	}

	// Read castle events
	uint32_t eventsCount = reader->readUInt32();

	for(int eventID = 0; eventID < eventsCount; ++eventID)
	{
		CCastleEvent event;
		event.creatures.resize(7);

		readEventCommon(event, TextIdentifier("town", position.x, position.y, position.z, "event", eventID, "description"), "townEvents");

		if(features.levelHOTA5)
		{
			int32_t creatureGrowth8 = reader->readInt32();

			// bitmask with same layout as table of faction-specific buildings in town
			int32_t specialBuildingsSize = reader->readInt32();
			uint64_t specialBuildingsMask = reader->readUInt32();
			specialBuildingsMask |= static_cast<uint64_t>(reader->readUInt16()) << 32;

			for (int i = 0; i < std::min(specialBuildingsSize, 48); ++i)
			{
				if (!(specialBuildingsMask & (1ull << i)))
					continue;

				FactionID buildingFaction = reader->toFaction(i / 4);
				BuildingID building = reader->toBuilding(18 + i % 4, buildingFaction);
				if (building == BuildingID::NONE || (faction && *faction != buildingFaction))
					continue;

				if (faction)
					event.buildings.insert(building);
				else
					event.randomTownBuildings[buildingFaction].insert(building);
			}

			event.creatures.push_back(creatureGrowth8);
		}

		if(features.levelHOTA7)
			event.neutralAffected = reader->readBool();

		// New buildings
		reader->readBitmaskBuildings(event.buildings, faction);

		for(int i = 0; i < 7; ++i)
			event.creatures[i] = reader->readUInt16();

		reader->skipZero(4);

		// a script runs for a player, and it is not known what HotA does for a neutral town
		if(event.neutralAffected && !event.scriptHandler.empty())
			logGlobal->warn("Map '%s': scripted event of town at %s does not run while the town is neutral!", mapName, position.toString());

		object->events.push_back(event);
	}

	if(features.levelSOD)
	{
		object->alignmentToPlayer = PlayerColor::NEUTRAL; // "same as owner or random"

		 uint8_t alignment = reader->readUInt8();

		if(alignment != 255)
		{
			if(alignment < PlayerColor::PLAYER_LIMIT.getNum())
			{
				if (mapHeader->players[alignment].canAnyonePlay())
					object->alignmentToPlayer = PlayerColor(alignment);
				else
					logGlobal->warn("Map '%s': Alignment of town at %s is invalid! Player %d is not present on map!", mapName, position.toString(), static_cast<int>(alignment));
			}
			else
			{
				uint8_t invertedAlignment = alignment - PlayerColor::PLAYER_LIMIT.getNum();

				if(invertedAlignment < PlayerColor::PLAYER_LIMIT.getNum())
				{
					if (mapHeader->players[invertedAlignment].canAnyonePlay())
					{
						object->alignmentToPlayer = PlayerColor(invertedAlignment);
						object->alignmentExcludesPlayer = true;
					}
					else
						logGlobal->warn("Map '%s': Alignment of town at %s is invalid! Player %d is not present on map!", mapName, position.toString(), static_cast<int>(invertedAlignment));
				}
				else
				{
					logGlobal->warn("Map '%s': Alignment of town at %s is corrupted!!", mapName, position.toString());
				}
			}
		}
	}
	reader->skipZero(3);

	return object;
}

void CMapLoaderH3M::readEventCommon(CMapEvent & event, const TextIdentifier & messageID, const std::string & scriptBucket)
{
	event.name = readBasicString();
	event.message.appendTextID(readLocalizedString(messageID));

	reader->readResources(event.resources);

	reader->readBitmaskPlayers(event.players, false);
	if(features.levelSOD)
		event.humanAffected = reader->readBool();
	else
		event.humanAffected = true;

	event.computerAffected = reader->readBool();
	event.firstOccurrence = reader->readUInt16();
	event.nextOccurrence = reader->readUInt16();

	reader->skipZero(16);

	if (features.levelHOTA7)
	{
		int32_t affectedDifficulties = reader->readInt32Checked(1, 31);
		event.affectedDifficulties = MapDifficultySet(affectedDifficulties);
	}

	if(features.levelHOTA9)
	{
		bool usesEventSystem = reader->readBool();
		if(usesEventSystem)
			event.scriptHandler = readEventHandler(scriptBucket);
	}
}

void CMapLoaderH3M::readEvents()
{
	uint32_t eventsCount = reader->readUInt32();
	for(int eventID = 0; eventID < eventsCount; ++eventID)
	{
		CMapEvent event;
		readEventCommon(event, TextIdentifier("event", eventID, "description"), "playerEvents");

		// garbage bytes that were present in HOTA5 & HOTA6
		if (features.levelHOTA5 && !features.levelHOTA7)
			reader->skipUnused(14);

		map->events.push_back(event);
	}
}

void CMapLoaderH3M::readMessageAndGuards(MetaString & message, CArmedInstance * guards, const int3 & position, const ObjectInstanceID & idToBeGiven)
{
	bool hasMessage = reader->readBool();
	if(hasMessage)
	{
		message.appendTextID(readLocalizedString(TextIdentifier("guards", position.x, position.y, position.z, "message")));
		bool hasGuards = reader->readBool();
		if(hasGuards)
			readCreatureSet(guards, idToBeGiven, position);

		reader->skipZero(4);
	}
}

std::string CMapLoaderH3M::readEventHandler(const std::string & bucket)
{
	int32_t eventID = reader->readInt32();
	reader->readBool(); // TODO: 'synchronize objects' flag, not implemented

	if(!scriptConverter)
		logGlobal->warn("Map '%s': Event %d from '%s' is used, but event system is disabled!", mapName, eventID, bucket);

	return HotaScriptConverter::eventHandlerName(bucket, eventID);
}

std::string CMapLoaderH3M::readBasicString()
{
	return TextOperations::toUnicode(reader->readBaseString(), fileEncoding);
}

std::string CMapLoaderH3M::readLocalizedString(const TextIdentifier & stringIdentifier)
{
	std::string mapString = TextOperations::toUnicode(reader->readBaseString(), fileEncoding);

	if(mapString.empty())
		return "";

	TextIdentifier fullIdentifier("map", mapName, stringIdentifier.get());

	return mapRegisterLocalizedString(modName, *mapHeader, fullIdentifier, mapString);
}

void CMapLoaderH3M::afterRead()
{
	//convert main town positions for all players to actual object position, in H3M it is position of active tile

	for(auto & p : map->players)
	{
		int3 posOfMainTown = p.posOfMainTown;
		if(posOfMainTown.isValid() && map->isInTheMap(posOfMainTown))
		{
			const TerrainTile & t = map->getTile(posOfMainTown);

			const CGObjectInstance * mainTown = nullptr;

			for(ObjectInstanceID objID : t.visitableObjects)
			{
				const CGObjectInstance * object = map->getObject(objID);

				if(object->ID == Obj::TOWN || object->ID == Obj::RANDOM_TOWN)
				{
					mainTown = object;
					break;
				}
			}

			if(mainTown == nullptr)
				continue;

			p.posOfMainTown = posOfMainTown + mainTown->getVisitableOffset();
		}
	}

	for (auto & quest : questsToResolve)
		quest.first->mission.destroyedObjects.push_back(questIdentifierToId.at(quest.second));

	if (scriptConverter)
		scriptConverter->convert(map, questIdentifierToId);
}
