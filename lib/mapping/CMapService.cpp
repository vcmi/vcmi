/*
 * CMapService.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "CMapService.h"

#include "MapFormatSettings.h"

#include "../json/JsonUtils.h"
#include "../filesystem/Filesystem.h"
#include "../filesystem/CBinaryReader.h"
#include "../filesystem/CCompressedStream.h"
#include "../filesystem/CMemoryStream.h"
#include "../filesystem/CMemoryBuffer.h"
#include "../modding/CModHandler.h"
#include "../modding/ModDescription.h"
#include "../modding/ModScope.h"
#include "../GameLibrary.h"
#include "../TerrainHandler.h"
#include "../mapObjects/CGObjectInstance.h"

#include "CMap.h"
#include "MapFormat.h"

#include "MapFormatH3M.h"
#include "MapFormatJson.h"
#include "../callback/EditorCallback.h"


namespace
{
/// A map shipped by a mod is updated together with it, so the version of that mod the map was saved with is not a requirement
void ignoreVersionOfOriginMod(CMapHeader & header, const std::string & originMod)
{
	for(auto & [modID, info] : header.mods)
	{
		if(originMod == modID || boost::starts_with(originMod, modID + '.'))
			info.version = CModVersion();
	}
}

/// Logs visitable objects with entrance on impassable terrain, which a hero can reach only by being placed there, e.g. a starting hero in a town
void warnAboutObjectsOnImpassableTerrain(const CMap & map, const std::string & mapName)
{
	for(const auto & object : map.objects)
	{
		if(!object || !object->isVisitable() || !map.isInTheMap(object->visitablePos()))
			continue;

		if(!map.getTile(object->visitablePos()).getTerrain()->isPassable())
			logGlobal->warn("Map '%s': %s at %s has its entrance on impassable terrain!", mapName, object->instanceName, object->visitablePos().toString());
	}
}
}

std::unique_ptr<CMap> CMapService::loadMap(const ResourcePath & name, IGameInfoCallback * cb) const
{
	std::string modName = LIBRARY->modh->findResourceOrigin(name);
	std::string encoding = LIBRARY->modh->getResourceEncoding(name, modName);

	auto stream = getStreamFromFS(name);
	auto loader = getMapLoader(stream, name.getName(), modName, encoding);
	// If JSON loader, let it know whether this is editor callback
	if(auto jsonLoader = dynamic_cast<CMapLoaderJson*>(loader.get()))
		jsonLoader->setRunningInMapEditor(dynamic_cast<EditorCallback*>(cb) != nullptr);

	auto map = loader->loadMap(cb);
	warnAboutObjectsOnImpassableTerrain(*map, name.getName());
	// the editor saves the requirements back, so it keeps them as the map lists them
	if(!dynamic_cast<EditorCallback*>(cb))
		ignoreVersionOfOriginMod(*map, modName);
	return map;
}

std::unique_ptr<CMapHeader> CMapService::loadMapHeader(const ResourcePath & name, bool isEditor) const
{
	std::string modName = LIBRARY->modh->findResourceOrigin(name);
	std::string encoding = LIBRARY->modh->getResourceEncoding(name, modName);

	auto stream = getStreamFromFS(name);
	auto loader = getMapLoader(stream, name.getName(), modName, encoding);
	// default: not editor; callers may pass explicit overload if needed
	if(auto jsonLoader = dynamic_cast<CMapLoaderJson*>(loader.get()))
		jsonLoader->setRunningInMapEditor(false);

	auto header = loader->loadMapHeader();
	if(!isEditor)
		ignoreVersionOfOriginMod(*header, modName);
	return header;
}

std::optional<ModCompatibilityInfo> CMapService::loadMapMods(const ResourcePath & name) const
{
	std::string modName = LIBRARY->modh->findResourceOrigin(name);
	std::string encoding = LIBRARY->modh->getResourceEncoding(name, modName);

	auto stream = getStreamFromFS(name);
	auto loader = getMapLoader(stream, name.getName(), modName, encoding);
	if(auto jsonLoader = dynamic_cast<CMapLoaderJson*>(loader.get()))
		return jsonLoader->readMods();
	return std::nullopt;
}

std::unique_ptr<CMap> CMapService::loadMap(const uint8_t * buffer, int size, const std::string & name,  const std::string & modName, const std::string & encoding, IGameInfoCallback * cb) const
{
	auto stream = getStreamFromMem(buffer, size);
	auto loader = getMapLoader(stream, name, modName, encoding);
	if(auto jsonLoader = dynamic_cast<CMapLoaderJson*>(loader.get()))
		jsonLoader->setRunningInMapEditor(dynamic_cast<EditorCallback*>(cb) != nullptr);
	std::unique_ptr<CMap> map(loader->loadMap(cb));
	warnAboutObjectsOnImpassableTerrain(*map, name);
	std::unique_ptr<CMapHeader> header(map.get());

	//might be original campaign and require patch
	getMapPatcher(name)->patchMapHeader(header);
	header.release();

	if(!dynamic_cast<EditorCallback*>(cb))
		ignoreVersionOfOriginMod(*map, modName);
	return map;
}

std::unique_ptr<CMapHeader> CMapService::loadMapHeader(const uint8_t * buffer, int size, const std::string & name, const std::string & modName, const std::string & encoding) const
{
	auto stream = getStreamFromMem(buffer, size);
	auto loader = getMapLoader(stream, name, modName, encoding);
	if(auto jsonLoader = dynamic_cast<CMapLoaderJson*>(loader.get()))
		jsonLoader->setRunningInMapEditor(false);
	std::unique_ptr<CMapHeader> header = loader->loadMapHeader();

	//might be original campaign and require patch
	getMapPatcher(name)->patchMapHeader(header);
	ignoreVersionOfOriginMod(*header, modName);
	return header;
}

void CMapService::saveMap(const std::unique_ptr<CMap> & map, boost::filesystem::path fullPath) const
{
	CMemoryBuffer serializeBuffer;
	{
		CMapSaverJson saver(&serializeBuffer);
		saver.saveMap(map);
	}
	{
		boost::filesystem::remove(fullPath);
		std::ofstream tmp(fullPath.c_str(), std::ofstream::binary);

		tmp.write(reinterpret_cast<const char *>(serializeBuffer.getBuffer().data()), serializeBuffer.getSize());
		tmp.flush();
		tmp.close();
	}
}

std::unique_ptr<CInputStream> CMapService::getStreamFromFS(const ResourcePath & name)
{
	return CResourceHandler::get()->load(name);
}

std::unique_ptr<CInputStream> CMapService::getStreamFromMem(const uint8_t * buffer, int size)
{
	return std::unique_ptr<CInputStream>(new CMemoryStream(buffer, size));
}

std::unique_ptr<IMapLoader> CMapService::getMapLoader(std::unique_ptr<CInputStream> & stream, std::string mapName, std::string modName, std::string encoding)
{
	// Read map header
	CBinaryReader reader(stream.get());
	ui32 header = reader.readUInt32();
	reader.getStream()->seek(0);

	//check for ZIP magic. Zip files are VCMI maps
	switch(header)
	{
	case 0x06054b50:
	case 0x04034b50:
	case 0x02014b50:
		return std::unique_ptr<IMapLoader>(new CMapLoaderJson(stream.get(), mapName));
		break;
	default:
		// Check which map format is used
		// gzip header is 3 bytes only in size
		switch(header & 0xffffff)
		{
			// gzip header magic number, reversed for LE
			case 0x00088B1F:
				stream = std::unique_ptr<CInputStream>(new CCompressedStream(std::move(stream), true));
				return std::unique_ptr<IMapLoader>(new CMapLoaderH3M(mapName, modName, encoding, stream.get()));
			case static_cast<int>(EMapFormat::WOG) :
			case static_cast<int>(EMapFormat::AB)  :
			case static_cast<int>(EMapFormat::ROE) :
			case static_cast<int>(EMapFormat::SOD) :
			case static_cast<int>(EMapFormat::CHR) :
			case static_cast<int>(EMapFormat::HOTA) :
				return std::unique_ptr<IMapLoader>(new CMapLoaderH3M(mapName, modName, encoding, stream.get()));
			default :
				throw std::runtime_error("Unknown map format");
		}
	}
}

std::unique_ptr<IMapPatcher> CMapService::getMapPatcher(std::string scenarioName)
{
	boost::to_lower(scenarioName);
	logGlobal->debug("Request to patch map %s", scenarioName);
	return std::make_unique<CMapPatcher>(LIBRARY->mapFormat->mapOverrides(scenarioName));
}
