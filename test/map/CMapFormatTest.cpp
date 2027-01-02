/*
 * CMapFormatTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../../lib/filesystem/CMemoryBuffer.h"
#include "../../lib/filesystem/Filesystem.h"

#include "../../lib/callback/EditorCallback.h"
#include "../../lib/mapping/CMap.h"
#include "../../lib/mapping/MapFormatJson.h"
#include "../../lib/mapObjects/CGPandoraBox.h"
#include "../../lib/mapObjects/Quest.h"
#include "../../lib/mapObjects/CGTownInstance.h"
#include "../../lib/mapping/CCastleEvent.h"

#include "../../lib/VCMIDirs.h"

#include "../JsonComparer.h"

static void saveTestMap(CMemoryBuffer & serializeBuffer, const std::string & filename)
{
	auto path = VCMIDirs::get().userDataPath() / filename;
	boost::filesystem::remove(path);
	std::ofstream tmp(path.c_str(), std::ofstream::binary);

	tmp.write((const char *)serializeBuffer.getBuffer().data(), serializeBuffer.getSize());
	tmp.flush();
	tmp.close();
}

static JsonNode getFromArchive(CZipLoader & archive, const std::string & archiveFilename)
{
	JsonPath resource = JsonPath::builtin(archiveFilename);

	if(!archive.existsResource(resource))
		throw std::runtime_error(archiveFilename + " not found");

	auto data = archive.load(resource)->readAll();

	JsonNode res(reinterpret_cast<const std::byte *>(data.first.get()), data.second, resource.getName());

	return res;
}

static void addToArchive(CZipSaver & saver, const JsonNode & data, const std::string & filename)
{
	auto s = data.toString();
	std::unique_ptr<COutputStream> stream = saver.addFile(filename);

	if(stream->write((const ui8*)s.c_str(), s.size()) != s.size())
		throw std::runtime_error("CMapSaverJson::saveHeader() zip compression failed.");
}

static std::unique_ptr<CMap> loadOriginal(const JsonNode & header, const JsonNode & objects, const JsonNode & surface, const JsonNode & underground)
{
	CMemoryBuffer initialBuffer;

	std::shared_ptr<CIOApi> originalDataIO(new CProxyIOApi(&initialBuffer));

	{
		CZipSaver initialSaver(originalDataIO, "_");

		addToArchive(initialSaver, header, CMapFormatJson::HEADER_FILE_NAME);
		addToArchive(initialSaver, objects, CMapFormatJson::OBJECTS_FILE_NAME);
		addToArchive(initialSaver, surface, "surface_terrain.json");
		addToArchive(initialSaver, underground, "underground_terrain.json");
	}

	initialBuffer.seek(0);

	CMapLoaderJson initialLoader(&initialBuffer);

	// object handlers assert on a non-null callback in their factory
	static EditorCallback cb(nullptr);
	auto map = initialLoader.loadMap(&cb);
	cb.setMap(map.get());
	return map;
}

static void loadActual(CMemoryBuffer * serializeBuffer, const std::unique_ptr<CMap> & originalMap, JsonNode & header, JsonNode & objects, JsonNode & surface, JsonNode & underground)
{
	{
		CMapSaverJson saver(serializeBuffer);
		saver.saveMap(originalMap);
	}

	std::shared_ptr<CIOApi> actualDataIO(new CProxyROIOApi(serializeBuffer));
	CZipLoader actualDataLoader("", "_", actualDataIO);

	header = getFromArchive(actualDataLoader, CMapFormatJson::HEADER_FILE_NAME);
	objects = getFromArchive(actualDataLoader, CMapFormatJson::OBJECTS_FILE_NAME);
	surface = getFromArchive(actualDataLoader, "surface_terrain.json");
	underground = getFromArchive(actualDataLoader, "underground_terrain.json");
}

TEST(MapFormat, Objects)
{
	static const std::string MAP_DATA_PATH = "test/ObjectPropertyTest/";

	const JsonNode expectedHeader(JsonPath::builtin(MAP_DATA_PATH + CMapFormatJson::HEADER_FILE_NAME));
	const JsonNode expectedObjects(JsonPath::builtin(MAP_DATA_PATH + CMapFormatJson::OBJECTS_FILE_NAME));

	const JsonNode expectedSurface(JsonPath::builtin(MAP_DATA_PATH + "surface_terrain.json"));
	const JsonNode expectedUnderground(JsonPath::builtin(MAP_DATA_PATH + "underground_terrain.json"));

	std::unique_ptr<CMap> originalMap = loadOriginal(expectedHeader, expectedObjects, expectedSurface, expectedUnderground);

	CMemoryBuffer serializeBuffer;

	JsonNode actualHeader;
	JsonNode actualObjects;
	JsonNode actualSurface;
	JsonNode actualUnderground;

	loadActual(&serializeBuffer, originalMap, actualHeader, actualObjects, actualSurface, actualUnderground);

	saveTestMap(serializeBuffer, "test_object_property.vmap");

	{
		JsonComparer c(false);
		c.compare("hdr", actualHeader, expectedHeader);
		c.compare("obj", actualObjects, expectedObjects);
	}

	{
		JsonComparer c(true);
		c.compare("surface", actualSurface, expectedSurface);
		c.compare("underground", actualUnderground, expectedUnderground);
	}
}

TEST(MapFormat, Terrain)
{
	static const std::string MAP_DATA_PATH = "test/TerrainTest/";

	const JsonNode expectedHeader(JsonPath::builtin(MAP_DATA_PATH + CMapFormatJson::HEADER_FILE_NAME));
	const JsonNode expectedObjects(JsonPath::builtin(MAP_DATA_PATH + CMapFormatJson::OBJECTS_FILE_NAME));

	const JsonNode expectedSurface(JsonPath::builtin(MAP_DATA_PATH + "surface_terrain.json"));
	const JsonNode expectedUnderground(JsonPath::builtin(MAP_DATA_PATH + "underground_terrain.json"));

	std::unique_ptr<CMap> originalMap = loadOriginal(expectedHeader, expectedObjects, expectedSurface, expectedUnderground);

	CMemoryBuffer serializeBuffer;

	JsonNode actualHeader;
	JsonNode actualObjects;
	JsonNode actualSurface;
	JsonNode actualUnderground;

	loadActual(&serializeBuffer, originalMap, actualHeader, actualObjects, actualSurface, actualUnderground);

	saveTestMap(serializeBuffer, "test_terrain.vmap");

	{
		JsonComparer c(false);
		c.compare("hdr", actualHeader, expectedHeader);
		c.compare("obj", actualObjects, expectedObjects);
	}

	{
		JsonComparer c(true);
		c.compare("surface", actualSurface, expectedSurface);
		c.compare("underground", actualUnderground, expectedUnderground);
	}
}

// links of HotA map events, boxes and quests to the map script must survive saving as .vmap
TEST(MapFormat, ScriptHandlersRoundTrip)
{
	static const std::string MAP_DATA_PATH = "test/ObjectPropertyTest/";

	const JsonNode header(JsonPath::builtin(MAP_DATA_PATH + CMapFormatJson::HEADER_FILE_NAME));
	const JsonNode objects(JsonPath::builtin(MAP_DATA_PATH + CMapFormatJson::OBJECTS_FILE_NAME));
	const JsonNode surface(JsonPath::builtin(MAP_DATA_PATH + "surface_terrain.json"));
	const JsonNode underground(JsonPath::builtin(MAP_DATA_PATH + "underground_terrain.json"));

	const auto findObject = []<typename T>(CMap & map, const std::string & prefix) -> T *
	{
		for(auto * object : map.getObjects<T>())
			if(object->instanceName.starts_with(prefix))
				return object;
		return nullptr;
	};

	std::unique_ptr<CMap> original = loadOriginal(header, objects, surface, underground);
	auto * pandora = findObject.operator()<CGPandoraBox>(*original, "pandoraBox");
	auto * hut = findObject.operator()<SeerHut>(*original, "seerHut");
	ASSERT_NE(pandora, nullptr);
	ASSERT_NE(hut, nullptr);
	ASSERT_FALSE(hut->allQuests().empty());

	pandora->heroVisitScriptHandler = "heroEvents_1";
	hut->allQuestsEditor().front()->scriptHandler = "questEvents_2";
	original->events.emplace_back();
	original->events.back().scriptHandler = "playerEvents_3";
	original->events.back().affectedDifficulties = MapDifficultySet(1);
	original->scriptVariableDefinitions.push_back({"counter", JsonNode(5), true, false});

	CMemoryBuffer buffer;
	{
		CMapSaverJson saver(&buffer);
		saver.saveMap(original);
	}
	buffer.seek(0);

	static EditorCallback cb(nullptr);
	CMapLoaderJson loader(&buffer);
	auto loaded = loader.loadMap(&cb);

	auto * loadedPandora = findObject.operator()<CGPandoraBox>(*loaded, pandora->instanceName);
	auto * loadedHut = findObject.operator()<SeerHut>(*loaded, hut->instanceName);
	ASSERT_NE(loadedPandora, nullptr);
	ASSERT_NE(loadedHut, nullptr);
	EXPECT_EQ(loadedPandora->heroVisitScriptHandler, "heroEvents_1");
	EXPECT_EQ(loadedHut->allQuests().front()->scriptHandler, "questEvents_2");
	ASSERT_FALSE(loaded->events.empty());
	EXPECT_EQ(loaded->events.back().scriptHandler, "playerEvents_3");
	EXPECT_EQ(loaded->events.back().affectedDifficulties, MapDifficultySet(1));
	ASSERT_EQ(loaded->scriptVariableDefinitions.size(), 1u);
	EXPECT_EQ(loaded->scriptVariableDefinitions[0].name, "counter");
	EXPECT_EQ(loaded->scriptVariableDefinitions[0].initialValue.Integer(), 5);
	EXPECT_TRUE(loaded->scriptVariableDefinitions[0].persistInCampaign);
}

// ids of objects change on saving once an object was deleted in the editor, so events must refer to their targets by name
TEST(MapFormat, TimedEventTargetSurvivesDeletionOfEarlierObject)
{
	static const std::string MAP_DATA_PATH = "test/ObjectPropertyTest/";

	const JsonNode header(JsonPath::builtin(MAP_DATA_PATH + CMapFormatJson::HEADER_FILE_NAME));
	const JsonNode objects(JsonPath::builtin(MAP_DATA_PATH + CMapFormatJson::OBJECTS_FILE_NAME));
	const JsonNode surface(JsonPath::builtin(MAP_DATA_PATH + "surface_terrain.json"));
	const JsonNode underground(JsonPath::builtin(MAP_DATA_PATH + "underground_terrain.json"));

	std::unique_ptr<CMap> original = loadOriginal(header, objects, surface, underground);
	ASSERT_GT(original->objects.size(), 3u);

	// editor leaves an empty slot in place of deleted object, to keep ids for undo
	original->eraseObject(ObjectInstanceID(0));
	const auto * target = original->objects.at(2).get();
	ASSERT_NE(target, nullptr);
	const std::string targetName = target->instanceName;

	original->events.emplace_back();
	original->events.back().deletedObjectsInstances.push_back(target->id);
	auto * town = original->getObjects<CGTownInstance>().front();
	town->events.emplace_back();
	town->events.back().deletedObjectsInstances.push_back(target->id);
	const std::string townName = town->instanceName;

	CMemoryBuffer buffer;
	{
		CMapSaverJson saver(&buffer);
		saver.saveMap(original);
	}
	buffer.seek(0);

	static EditorCallback cb(nullptr);
	CMapLoaderJson loader(&buffer);
	auto loaded = loader.loadMap(&cb);

	const auto nameOf = [&loaded](const std::vector<ObjectInstanceID> & ids) -> std::string
	{
		if(ids.size() != 1 || !loaded->getObject(ids.front()))
			return {};
		return loaded->getObject(ids.front())->instanceName;
	};

	ASSERT_FALSE(loaded->events.empty());
	EXPECT_EQ(nameOf(loaded->events.back().deletedObjectsInstances), targetName);

	const CGTownInstance * loadedTown = nullptr;
	for(const auto * candidate : loaded->getObjects<CGTownInstance>())
		if(candidate->instanceName == townName)
			loadedTown = candidate;
	ASSERT_NE(loadedTown, nullptr);
	ASSERT_FALSE(loadedTown->events.empty());
	EXPECT_EQ(nameOf(loadedTown->events.back().deletedObjectsInstances), targetName);
}

// Map with an unknown spell in a box crashed the server once the box was opened, #8582
TEST(MapFormat, RewardDropsInvalidSpells)
{
	Rewardable::Reward reward;
	reward.spells = {SpellID::NONE, SpellID::FIREBALL, SpellID::PRESET};
	reward.grantedScrolls = {SpellID::NONE};

	reward.removeInvalidEntries("test");

	EXPECT_EQ(reward.spells, std::vector<SpellID>{SpellID::FIREBALL});
	EXPECT_TRUE(reward.grantedScrolls.empty());
}
