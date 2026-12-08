/*
 * GameLibrary.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "GameLibrary.h"

#include "CBonusTypeHandler.h"
#include "battle/actions/BattleActionTypeHandler.h"
#include "CCreatureHandler.h"
#include "CConfigHandler.h"
#include "RoadHandler.h"
#include "RiverHandler.h"
#include "TerrainHandler.h"
#include "MapLayerHandler.h"
#include "entities/RumorTypeHandler.h"
#include "spells/SpellSchoolHandler.h"
#include "CSkillHandler.h"
#include "../luascript/LuaModule.h"
#include "entities/artifact/CArtHandler.h"
#include "entities/faction/CTownHandler.h"
#include "entities/hero/CHeroClassHandler.h"
#include "entities/hero/CHeroHandler.h"
#include "entities/ResourceTypeHandler.h"
#include "texts/CGeneralTextHandler.h"
#include "campaign/CampaignRegionsHandler.h"
#include "mapping/MapFormatSettings.h"
#include "modding/CModHandler.h"
#include "modding/IdentifierStorage.h"
#include "modding/LibraryLoadContext.h"
#include "modding/CModVersion.h"
#include "CStopWatch.h"
#include "VCMIDirs.h"
#include "filesystem/Filesystem.h"
#include "filesystem/CFilesystemLoader.h"
#include "filesystem/AdapterLoaders.h"
#include "rmg/CRmgTemplateStorage.h"
#include "mapObjectConstructors/CObjectClassesHandler.h"
#include "mapObjects/ObstacleSetHandler.h"
#include "mapping/CMapEditManager.h"
#include "spells/CSpellHandler.h"
#include "scripting/ScriptHandler.h"
#include "BattleFieldHandler.h"
#include "ObstacleHandler.h"
#include "GameSettings.h"
#include "LoadMemoryTrace.h"

#include <vcmi/scripting/Service.h>

const GameLibrary * LIBRARY = nullptr;



const ArtifactService * GameLibrary::artifacts() const
{
	return arth.get();
}

const CreatureService * GameLibrary::creatures() const
{
	return creh.get();
}

const FactionService * GameLibrary::factions() const
{
	return townh.get();
}

const HeroClassService * GameLibrary::heroClasses() const
{
	return heroclassesh.get();
}

const HeroTypeService * GameLibrary::heroTypes() const
{
	return heroh.get();
}

const ResourceTypeService * GameLibrary::resources() const
{
	return resourceTypeHandler.get();
}

const scripting::Service * GameLibrary::scripts() const
{
	return scriptHandler.get();
}

const spells::Service * GameLibrary::spells() const
{
	return spellh.get();
}

const SkillService * GameLibrary::skills() const
{
	return skillh.get();
}

const ITranslator * GameLibrary::staticTexts() const
{
	return generaltexth.get();
}

const IBonusTypeHandler * GameLibrary::getBth() const
{
	return bth.get();
}

const CIdentifierStorage * GameLibrary::identifiers() const
{
	return identifiersHandler.get();
}

const ScriptService * GameLibrary::scriptTypes() const
{
	return scriptTypeHandler.get();
}

const BattleFieldService * GameLibrary::battlefields() const
{
	return battlefieldsHandler.get();
}

const ObstacleService * GameLibrary::obstacles() const
{
	return obstacleHandler.get();
}

const IGameSettings * GameLibrary::engineSettings() const
{
	return settingsHandler.get();
}

const spells::SchoolService * GameLibrary::spellSchools() const
{
	return spellSchoolHandler.get();
}

void initializeBaseFilesystem(bool extractArchives, bool useTestPreset)
{
	CStopWatch loadTime;

	CResourceHandler::initialize();
	logGlobal->info("\tInitialization: %d ms", loadTime.getDiff());

	CResourceHandler::load("config/filesystem.json", extractArchives);
	logGlobal->info("\tData loading: %d ms", loadTime.getDiff());

	// Test preset discovers the vcmi-test fixtures mod from test/testdata/ instead of the
	// shipped Mods/ directory, so it is never scanned or shipped by the game itself.
	if(useTestPreset)
	{
		auto loader = std::make_unique<CFilesystemLoader>("MODS/", "test/testdata/", 64);
		dynamic_cast<CFilesystemList*>(CResourceHandler::get("initial"))->addLoader(std::move(loader), false);
	}

	settings.init("config/settings.json", "vcmi:settings");
	persistentStorage.init("config/persistentStorage.json", "");
	keyBindingsConfig.init("config/keyBindingsConfig.json", "");
	CGeneralTextHandler::detectInstallParameters();
}

std::unique_ptr<const GameLibrary> setGameLibrary(std::unique_ptr<const GameLibrary> library)
{
	std::unique_ptr<const GameLibrary> previous(LIBRARY);
	CResourceHandler::setCurrent(library ? &library->modh->getFilesystem() : nullptr);
	LIBRARY = library.release();
	return previous;
}

template <class Handler>
void createHandler(LibraryHandlerPtr<Handler> & handler)
{
	handler = std::make_unique<Handler>();
}

void GameLibrary::initializeFilesystem(const ModSnapshot & mods)
{
	CStopWatch loadTime;
	modh = std::make_unique<CModHandler>(mods);
	identifiersHandler = std::make_unique<CIdentifierStorage>(*modh);

	modh->loadModFilesystems();
	logGlobal->info("\tMod filesystems: %d ms", loadTime.getDiff());

	// Detect game data mode after filesystem is loaded
	const bool hasDemoMap = modh->getRootFilesystem().existsResource(ResourcePath("MAPS/H3DEMO.H3M"));
	gameDataMode = GameDataMode::SOD;
	if(CGeneralTextHandler::isRoEData())
	{
		if(hasDemoMap)
			gameDataMode = GameDataMode::DEMO_ROE;
		else
			gameDataMode = GameDataMode::ROE;
	}
	else if(hasDemoMap)
		gameDataMode = GameDataMode::DEMO_SOD;

	if(gameDataMode == GameDataMode::DEMO_ROE || gameDataMode == GameDataMode::DEMO_SOD)
		logGlobal->info("Game started with demo data");
	if(gameDataMode == GameDataMode::ROE || gameDataMode == GameDataMode::DEMO_ROE)
		logGlobal->info("Game started with RoE data");
}

GameLibrary::GameDataMode GameLibrary::getGameDataMode() const
{
	return gameDataMode;
}

bool GameLibrary::isRoeData() const
{
	return gameDataMode == GameDataMode::ROE || gameDataMode == GameDataMode::DEMO_ROE;
}

bool GameLibrary::isDemoData() const
{
	return gameDataMode == GameDataMode::DEMO_ROE || gameDataMode == GameDataMode::DEMO_SOD;
}

void GameLibrary::initializeLibrary()
{
	LibraryLoadContext context(*this);
	initializeLibrary(context);
}

void GameLibrary::initializeLibrary(LibraryLoadContext & context)
{
	loadMemoryTrace::checkpoint(logGlobal, "library.begin");
	createHandler(settingsHandler);
	modh->initializeConfig(context);
	loadMemoryTrace::checkpoint(logGlobal, "library.config.ready");

	generaltexth = std::make_unique<CGeneralTextHandler>(*modh);
	bth = std::make_unique<CBonusTypeHandler>(context);
	battleActionTypeHandler = std::make_unique<BattleActionTypeHandler>(context);
	createHandler(resourceTypeHandler);
	roadTypeHandler = std::make_unique<RoadTypeHandler>(context);
	riverTypeHandler = std::make_unique<RiverTypeHandler>(context);
	createHandler(terrainTypeHandler);
	createHandler(heroh);
	createHandler(heroclassesh);
	createHandler(arth);
	creh = std::make_unique<CCreatureHandler>(context);
	townh = std::make_unique<CTownHandler>(context);
	createHandler(biomeHandler);
	createHandler(objtypeh);
	createHandler(spellSchoolHandler);
	createHandler(spellh);
	createHandler(scriptTypeHandler);
	createHandler(skillh);
	terviewh = std::make_unique<CTerrainViewPatternConfig>(context.filesystem);
	createHandler(campaignRegions);
	createHandler(tplh); //templates need already resolved identifiers (refactor?)
	createHandler(battlefieldsHandler);
	createHandler(obstacleHandler);
	createHandler(mapLayerHandler);
	createHandler(rumorHandler);

	scriptHandler = std::make_unique<scripting::LuaModule>();
	scriptHandler->installScripting(*scriptTypeHandler);
	loadMemoryTrace::checkpoint(logGlobal, "library.mod-content.begin");
	modh->load(context);
	loadMemoryTrace::checkpoint(logGlobal, "library.mod-content.ready");

	mapFormat = std::make_unique<MapFormatSettings>(*this);

	creh->buildCombatValues(*this);
}

GameLibrary::GameLibrary()
	: instanceID([]()
	{
		static std::atomic<uint64_t> counter = 0;
		return ++counter;
	}())
{
}

uint64_t GameLibrary::getInstanceID() const
{
	return instanceID;
}
GameLibrary::~GameLibrary() = default;
