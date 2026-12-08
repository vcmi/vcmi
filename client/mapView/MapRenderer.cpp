/*
 * MapRenderer.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "MapRenderer.h"

#include "IMapRendererContext.h"
#include "mapHandler.h"

#include "../CPlayerInterface.h"
#include "../CServerHandler.h"
#include "../GameInstance.h"
#include "../Client.h"
#include "../GameEngine.h"
#include "render/CAnimation.h"
#include "render/Canvas.h"
#include "render/IImage.h"
#include "render/IRenderHandler.h"
#include "render/Colors.h"
#include "render/Graphics.h"

#include "../../lib/CConfigHandler.h"
#include "../../lib/IGameSettings.h"
#include "../../lib/callback/CCallback.h"
#include "../../lib/gameState/CGameState.h"
#include "../../lib/RiverHandler.h"
#include "../../lib/RoadHandler.h"
#include "../../lib/TerrainHandler.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/MapObjectDrawOrder.h"
#include "../../lib/mapObjects/MiscObjects.h"
#include "../../lib/mapObjects/ObjectTemplate.h"
#include "../../lib/mapping/CMap.h"
#include "../../lib/mapping/TerrainTile.h"
#include "../../lib/memory/MemoryBudget.h"
#include "../../lib/pathfinder/CGPathNode.h"

struct NeighborTilesInfo
{
	//567
	//3 4
	//012
	std::bitset<8> d;

	NeighborTilesInfo(IMapRendererContext & context, const int3 & pos)
	{
		auto checkTile = [&](int dx, int dy)
		{
			return context.isVisible(pos + int3(dx, dy, 0));
		};

		// sides
		d[1] = checkTile(0, +1);
		d[3] = checkTile(-1, 0);
		d[4] = checkTile(+1, 0);
		d[6] = checkTile(0, -1);

		// corners - select visible image if either corner or adjacent sides are visible
		d[0] = d[1] || d[3] || checkTile(-1, +1);
		d[2] = d[1] || d[4] || checkTile(+1, +1);
		d[5] = d[3] || d[6] || checkTile(-1, -1);
		d[7] = d[4] || d[6] || checkTile(+1, -1);
	}

	bool areAllHidden() const
	{
		return d.none();
	}

	int getBitmapID() const
	{
		//NOTE: some images have unused in VCMI pair (same blockmap but a bit different look)
		// 0-1, 2-3, 4-5, 11-13, 12-14
		static const int visBitmaps[256] = {
			-1,  34,   4,   4,  22,  23,   4,   4,  36,  36,  38,  38,  47,  47,  38,  38, //16
			 3,  25,  12,  12,   3,  25,  12,  12,   9,   9,   6,   6,   9,   9,   6,   6, //32
			35,  39,  48,  48,  41,  43,  48,  48,  36,  36,  38,  38,  47,  47,  38,  38, //48
			26,  49,  28,  28,  26,  49,  28,  28,   9,   9,   6,   6,   9,   9,   6,   6, //64
			 0,  45,  29,  29,  24,  33,  29,  29,  37,  37,   7,   7,  50,  50,   7,   7, //80
			13,  27,  44,  44,  13,  27,  44,  44,   8,   8,  10,  10,   8,   8,  10,  10, //96
			 0,  45,  29,  29,  24,  33,  29,  29,  37,  37,   7,   7,  50,  50,   7,   7, //112
			13,  27,  44,  44,  13,  27,  44,  44,   8,   8,  10,  10,   8,   8,  10,  10, //128
			15,  17,  30,  30,  16,  19,  30,  30,  46,  46,  40,  40,  32,  32,  40,  40, //144
			 2,  25,  12,  12,   2,  25,  12,  12,   9,   9,   6,   6,   9,   9,   6,   6, //160
			18,  42,  31,  31,  20,  21,  31,  31,  46,  46,  40,  40,  32,  32,  40,  40, //176
			26,  49,  28,  28,  26,  49,  28,  28,   9,   9,   6,   6,   9,   9,   6,   6, //192
			 0,  45,  29,  29,  24,  33,  29,  29,  37,  37,   7,   7,  50,  50,   7,   7, //208
			13,  27,  44,  44,  13,  27,  44,  44,   8,   8,  10,  10,   8,   8,  10,  10, //224
			 0,  45,  29,  29,  24,  33,  29,  29,  37,  37,   7,   7,  50,  50,   7,   7, //240
			13,  27,  44,  44,  13,  27,  44,  44,   8,   8,  10,  10,   8,   8,  10,  10  //256
		};

		return visBitmaps[d.to_ulong()]; // >=0 -> partial hide, <0 - full hide
	}
};

MapTileStorage::MapTileStorage(size_t capacity)
	: animations(capacity)
	, groupCounts(capacity)
{
}

void MapTileStorage::load(size_t index, const AnimationPath & filename, EImageBlitMode blitMode)
{
	for(auto & rotation : groupCounts[index])
		rotation.clear();

	auto & terrainAnimations = animations[index];

	for(auto & entry : terrainAnimations)
	{
		if (!filename.empty())
			entry = ENGINE->renderHandler().loadAnimation(filename, blitMode);
	}

	if (terrainAnimations[1])
		terrainAnimations[1]->verticalFlip();

	if (terrainAnimations[3])
		terrainAnimations[3]->verticalFlip();

	if (terrainAnimations[2])
		terrainAnimations[2]->horizontalFlip();

	if (terrainAnimations[3])
		terrainAnimations[3]->horizontalFlip();
}

std::shared_ptr<IImage> MapTileStorage::find(size_t fileIndex, size_t rotationIndex, size_t imageIndex, size_t groupIndex)
{
	const auto & animation = animations[fileIndex][rotationIndex];
	if (animation)
		return animation->getImage(imageIndex, groupIndex);
	else
		return nullptr;
}

int MapTileStorage::computeGroupCount(size_t fileIndex, size_t rotationIndex, size_t imageIndex) const
{
	const auto & animation = animations[fileIndex][rotationIndex];
	if (animation)
		for(int i = 0;; i++)
			if(animation->size(i) <= imageIndex)
				return i;
	return 1;
}

int MapTileStorage::groupCount(size_t fileIndex, size_t rotationIndex, size_t imageIndex)
{
	auto & cached = groupCounts[fileIndex][rotationIndex];

	if (cached.size() <= imageIndex)
		cached.resize(imageIndex + 1, -1);

	if (cached[imageIndex] < 0)
		cached[imageIndex] = computeGroupCount(fileIndex, rotationIndex, imageIndex);

	return cached[imageIndex];
}

MapRendererTerrain::MapRendererTerrain()
	: storage(LIBRARY->terrainTypeHandler->size())
{
	logGlobal->debug("Loading map terrains");
	for(const auto & terrain : LIBRARY->terrainTypeHandler->getObjects())
		storage.load(terrain->getIndex(), AnimationPath::builtin(terrain->tilesFilename.getName() + (terrain->paletteAnimation.size() ? "_Shifted": "")), EImageBlitMode::OPAQUE);
	logGlobal->debug("Done loading map terrains");
}

void MapRendererTerrain::renderTile(IMapRendererContext & context, Canvas & target, const int3 & coordinates)
{
	const TerrainTile & mapTile = context.getMapTile(coordinates);

	int32_t terrainIndex = mapTile.getTerrainID().getNum();
	int32_t imageIndex = mapTile.terView;
	int32_t rotationIndex = mapTile.extTileFlags % 4;

	int groupCount = storage.groupCount(terrainIndex, rotationIndex, imageIndex);
	const auto & image = storage.find(terrainIndex, rotationIndex, imageIndex, groupCount > 1 ? context.terrainImageIndex(groupCount) : 0);

	assert(image);
	if (!image)
	{
		logGlobal->error("Failed to find image %d for terrain %s on tile %s", imageIndex, mapTile.getTerrain()->getNameTranslated(), coordinates.toString());
		return;
	}

	target.draw(image, Point(0, 0));
}

uint8_t MapRendererTerrain::checksum(IMapRendererContext & context, const int3 & coordinates)
{
	const TerrainTile & mapTile = context.getMapTile(coordinates);

	if(!mapTile.getTerrain()->paletteAnimation.empty())
		return context.terrainImageIndex(250);
	return 0xff - 1;
}

MapRendererRiver::MapRendererRiver()
	: storage(LIBRARY->riverTypeHandler->size())
{
	logGlobal->debug("Loading map rivers");
	for(const auto & river : LIBRARY->riverTypeHandler->getObjects())
		storage.load(river->getIndex(), AnimationPath::builtin(river->tilesFilename.getName() + (river->paletteAnimation.size() ? "_Shifted": "")), EImageBlitMode::COLORKEY);
	logGlobal->debug("Done loading map rivers");
}

void MapRendererRiver::renderTile(IMapRendererContext & context, Canvas & target, const int3 & coordinates)
{
	const TerrainTile & mapTile = context.getMapTile(coordinates);

	if(!mapTile.hasRiver())
		return;

	int32_t terrainIndex = mapTile.getRiverID().getNum();
	int32_t imageIndex = mapTile.riverDir;
	int32_t rotationIndex = (mapTile.extTileFlags >> 2) % 4;

	int groupCount = storage.groupCount(terrainIndex, rotationIndex, imageIndex);
	const auto & image = storage.find(terrainIndex, rotationIndex, imageIndex, groupCount > 1 ? context.terrainImageIndex(groupCount) : 0);

	target.draw(image, Point(0, 0));
}

uint8_t MapRendererRiver::checksum(IMapRendererContext & context, const int3 & coordinates)
{
	const TerrainTile & mapTile = context.getMapTile(coordinates);

	if(!mapTile.getRiver()->paletteAnimation.empty())
		return context.terrainImageIndex(250);
	return 0xff-1;
}

MapRendererRoad::MapRendererRoad()
	: storage(LIBRARY->roadTypeHandler->size())
{
	logGlobal->debug("Loading map roads");
	for(const auto & road : LIBRARY->roadTypeHandler->getObjects())
		storage.load(road->getIndex(), road->tilesFilename, EImageBlitMode::COLORKEY);
	logGlobal->debug("Done loading map roads");
}

void MapRendererRoad::renderTile(IMapRendererContext & context, Canvas & target, const int3 & coordinates)
{
	const int3 coordinatesAbove = coordinates - int3(0, 1, 0);

	if(context.isInMap(coordinatesAbove))
	{
		const TerrainTile & mapTileAbove = context.getMapTile(coordinatesAbove);
		if(mapTileAbove.hasRoad())
		{
			int32_t terrainIndex = mapTileAbove.getRoadID().getNum();
			int32_t imageIndex = mapTileAbove.roadDir;
			int32_t rotationIndex = (mapTileAbove.extTileFlags >> 4) % 4;

			const auto & image = storage.find(terrainIndex, rotationIndex, imageIndex);
			target.draw(image, Point(0, 0), Rect(0, 16, 32, 16));
		}
	}

	const TerrainTile & mapTile = context.getMapTile(coordinates);
	if(mapTile.hasRoad())
	{
		int32_t terrainIndex = mapTile.getRoadID().getNum();
		int32_t imageIndex = mapTile.roadDir;
		int32_t rotationIndex = (mapTile.extTileFlags >> 4) % 4;

		const auto & image = storage.find(terrainIndex, rotationIndex, imageIndex);
		target.draw(image, Point(0, 16), Rect(0, 0, 32, 16));
	}
}

uint8_t MapRendererRoad::checksum(IMapRendererContext & context, const int3 & coordinates)
{
	return 0;
}

MapRendererBorder::MapRendererBorder()
{
	animation = ENGINE->renderHandler().loadAnimation(AnimationPath::builtin("EDG"), EImageBlitMode::OPAQUE);
}

size_t MapRendererBorder::getIndexForTile(IMapRendererContext & context, const int3 & tile)
{
	assert(!context.isInMap(tile));

	int3 size = context.getMapSize();

	if(tile.x < -1 || tile.x > size.x || tile.y < -1 || tile.y > size.y)
		return std::abs(tile.x) % 4 + 4 * (std::abs(tile.y) % 4);

	if(tile.x == -1 && tile.y == -1)
		return 16;

	if(tile.x == size.x && tile.y == -1)
		return 17;

	if(tile.x == size.x && tile.y == size.y)
		return 18;

	if(tile.x == -1 && tile.y == size.y)
		return 19;

	if(tile.y == -1)
		return 20 + (tile.x % 4);

	if(tile.x == size.x)
		return 24 + (tile.y % 4);

	if(tile.y == size.y)
		return 28 + (tile.x % 4);

	if(tile.x == -1)
		return 32 + (tile.y % 4);

	//else - visible area, no renderable border
	assert(0);
	return 0;
}

void MapRendererBorder::renderTile(IMapRendererContext & context, Canvas & target, const int3 & coordinates)
{
	if (context.showBorder())
	{
		const auto & image = animation->getImage(getIndexForTile(context, coordinates));
		target.draw(image, Point(0, 0));
	}
	else
	{
		target.drawColor(Rect(0,0,32,32), Colors::BLACK);
	}
}

uint8_t MapRendererBorder::checksum(IMapRendererContext & context, const int3 & coordinates)
{
	return 0;
}

MapRendererFow::MapRendererFow()
{
	fogOfWarFullHide = ENGINE->renderHandler().loadAnimation(AnimationPath::builtin("TSHRC"), EImageBlitMode::OPAQUE);
	fogOfWarPartialHide = ENGINE->renderHandler().loadAnimation(AnimationPath::builtin("TSHRE"), EImageBlitMode::SIMPLE);

	static const std::vector<int> rotations = {22, 15, 2, 13, 12, 16, 28, 17, 20, 19, 7, 24, 26, 25, 30, 32, 27};

	size_t size = fogOfWarPartialHide->size(0); //group size after next rotation

	for(const int rotation : rotations)
	{
		fogOfWarPartialHide->duplicateImage(0, rotation, 0);
		fogOfWarPartialHide->verticalFlip(size, 0);
		size++;
	}
}

void MapRendererFow::renderTile(IMapRendererContext & context, Canvas & target, const int3 & coordinates, const NeighborTilesInfo & neighborInfo)
{
	assert(!context.isVisible(coordinates));

	int retBitmapID = neighborInfo.getBitmapID(); // >=0 -> partial hide, <0 - full hide
	if(retBitmapID < 0)
	{
		// generate a number that is predefined for each tile,
		// but appears random to break visible pattern in large areas of fow
		// current approach (use primes as magic numbers for formula) looks to be suitable
		size_t pseudorandomNumber = ((coordinates.x * 997) ^ (coordinates.y * 1009)) / 101;
		size_t imageIndex = pseudorandomNumber % fogOfWarFullHide->size();

		if (context.showSpellRange(coordinates))
			target.drawColor(Rect(0,0,32,32), Colors::BLACK);
		else
			target.draw(fogOfWarFullHide->getImage(imageIndex), Point(0, 0));
	}
	else
	{
		target.draw(fogOfWarPartialHide->getImage(retBitmapID), Point(0, 0));
	}
}

uint8_t MapRendererFow::checksum(IMapRendererContext & context, const int3 & coordinates, const NeighborTilesInfo & neighborInfo)
{
	if (context.showSpellRange(coordinates))
		return 0xff - 2;

	int retBitmapID = neighborInfo.getBitmapID();
	if(retBitmapID < 0)
		return 0xff - 1;
	return retBitmapID;
}

/// Heroes and boats are drawn as one image, other objects are split into shadow, body and player color layers
static bool objectIsSplitIntoLayers(const CGObjectInstance * obj)
{
	return !MapObjectDrawOrder::usesFixedDrawSlot(obj);
}

static bool objectIsFlaggable(const CGObjectInstance * obj)
{
	return obj->ID != Obj::BOAT && obj->ID != Obj::HERO && obj->getOwner() != PlayerColor::UNFLAGGABLE;
}

std::shared_ptr<CAnimation> MapRendererObjects::getBodyAnimation(const CGObjectInstance* obj)
{
	const auto & info = obj->appearance;

	//the only(?) invisible object
	if(info->id == Obj::EVENT)
		return std::shared_ptr<CAnimation>();

	if(info->animationFile.empty())
	{
		logGlobal->warn("Def name for obj (%d,%d) is empty!", info->id, info->subid);
		return std::shared_ptr<CAnimation>();
	}

	bool generateMovementGroups = (info->id == Obj::BOAT) || (info->id == Obj::HERO);

	EImageBlitMode mode = EImageBlitMode::WITH_SHADOW;
	if(objectIsSplitIntoLayers(obj))
		mode = objectIsFlaggable(obj) ? EImageBlitMode::ONLY_BODY_HIDE_FLAG_COLOR : EImageBlitMode::ONLY_BODY_IGNORE_OVERLAY;

	// Boat appearance files only contain single, unanimated image
	// proper boat animations are actually in different file
	if (info->id == Obj::BOAT)
		if(auto boat = dynamic_cast<const CGBoat*>(obj); boat && !boat->actualAnimation.empty())
			return getAnimation(boat->actualAnimation, generateMovementGroups, mode);

	return getAnimation(info->animationFile, generateMovementGroups, mode);
}

std::shared_ptr<CAnimation> MapRendererObjects::getShadowAnimation(const CGObjectInstance * obj)
{
	const auto & info = obj->appearance;

	if(!objectIsSplitIntoLayers(obj) || info->animationFile.empty())
		return nullptr;

	return getAnimation(info->animationFile, false, objectIsFlaggable(obj) ? EImageBlitMode::ONLY_SHADOW_HIDE_FLAG_COLOR : EImageBlitMode::ONLY_SHADOW_HIDE_SELECTION);
}

std::shared_ptr<CAnimation> MapRendererObjects::getColorOverlayAnimation(const CGObjectInstance * obj)
{
	const auto & info = obj->appearance;

	if(!objectIsSplitIntoLayers(obj) || !objectIsFlaggable(obj) || info->animationFile.empty())
		return nullptr;

	return getAnimation(info->animationFile, false, EImageBlitMode::ONLY_FLAG_COLOR);
}

std::shared_ptr<CAnimation> MapRendererObjects::getAnimation(const AnimationPath & filename, bool generateMovementGroups, EImageBlitMode mode)
{
	const auto key = std::make_pair(filename, mode);
	auto it = animations.find(key);

	if(it != animations.end())
	{
		it->second.lastUsed = frameTime;
		return it->second.asset;
	}

	auto ret = ENGINE->renderHandler().loadAnimation(filename, mode);

	if(generateMovementGroups)
	{
		ret->createFlippedGroup(1, 13);
		ret->createFlippedGroup(2, 14);
		ret->createFlippedGroup(3, 15);

		ret->createFlippedGroup(6, 10);
		ret->createFlippedGroup(7, 11);
		ret->createFlippedGroup(8, 12);
	}
	animations.emplace(key, CachedAsset<CAnimation>{ret, frameTime});
	return ret;
}

std::shared_ptr<IImage> MapRendererObjects::getImage(const ImagePath & filename) const
{
	auto it = images.find(filename);

	if(it != images.end())
	{
		it->second.lastUsed = frameTime;
		return it->second.asset;
	}

	auto ret = ENGINE->renderHandler().loadImage(filename, EImageBlitMode::SIMPLE);
	images.emplace(filename, CachedAsset<IImage>{ret, frameTime});

	return ret;
}

std::shared_ptr<CAnimation> MapRendererObjects::getFlagAnimation(const CGObjectInstance* obj)
{
	//TODO: relocate to config file?
	static const std::vector<std::string> heroFlags = {
		"AF00", "AF01", "AF02", "AF03", "AF04", "AF05", "AF06", "AF07"
	};

	if(obj->ID == Obj::HERO)
	{
		assert(dynamic_cast<const CGHeroInstance *>(obj) != nullptr);
		assert(obj->tempOwner.isValidPlayer());
		return getAnimation(AnimationPath::builtin(heroFlags[obj->tempOwner.getNum()]), true, EImageBlitMode::WITH_SHADOW);
	}

	if(obj->ID == Obj::BOAT)
	{
		const auto * boat = dynamic_cast<const CGBoat *>(obj);
		if(boat && boat->getBoardedHero() && !boat->flagAnimations[boat->getBoardedHero()->tempOwner.getNum()].empty())
			return getAnimation(boat->flagAnimations[boat->getBoardedHero()->tempOwner.getNum()], true, EImageBlitMode::WITH_SHADOW);
	}

	return nullptr;
}

std::shared_ptr<CAnimation> MapRendererObjects::getOverlayAnimation(const CGObjectInstance * obj)
{
	if(obj->ID == Obj::BOAT)
	{
		// Boats have additional animation with waves around boat
		const auto * boat = dynamic_cast<const CGBoat *>(obj);
		if(boat && boat->getBoardedHero() && !boat->overlayAnimation.empty())
			return getAnimation(boat->overlayAnimation, true, EImageBlitMode::WITH_SHADOW);
	}
	return nullptr;
}

std::shared_ptr<IImage> MapRendererObjects::getImageToRender(const IMapRendererContext & context, const CGObjectInstance * obj, const std::shared_ptr<CAnimation>& animation) const
{
	if(!animation)
		return nullptr;

	size_t groupIndex = context.objectGroupIndex(obj->id);

	if(animation->size(groupIndex) == 0)
		return nullptr;
	
	auto attackerPos = context.attackedMonsterDirection(obj);
	if(attackerPos != -1)
	{
		const auto * creature = dynamic_cast<const CArmedInstance *>(obj);
		auto const & creatureType = (*LIBRARY->creh)[creature->appearance->subid];
		auto dir = std::vector<int>({1, 2, 7, 8});
		ImagePath imgPath = std::count(dir.begin(), dir.end(), attackerPos) ? creatureType->mapAttackFromRight : creatureType->mapAttackFromLeft;
		if(!imgPath.empty())
			return getImage(imgPath);
	}

	size_t frameIndex = context.objectImageIndex(obj->id, animation->size(groupIndex));

	return animation->getImage(frameIndex, groupIndex);
}

void MapRendererObjects::renderImage(IMapRendererContext & context, Canvas & target, const int3 & coordinates, const CGObjectInstance * object, const std::shared_ptr<IImage>& image, double transparencyFactor, bool applyOwnerColor, const Point & imageOffset)
{
	if(!image)
		return;

	auto transparency = static_cast<uint8_t>(std::round(255 * context.objectTransparency(object->id, coordinates) * transparencyFactor));

	if (transparency == 0)
		return;

	image->setAlpha(transparency);
	if (applyOwnerColor && object->ID != Obj::HERO) // heroes use separate image with flag instead of player-colored palette
	{
		if (object->getOwner().isValidPlayer())
			image->setOverlayColor(graphics->playerColors[object->getOwner().getNum()]);

		if (object->getOwner() == PlayerColor::NEUTRAL)
			image->setOverlayColor(graphics->neutralColor);
	}

	Point offsetPixels = context.objectImageOffset(object->id, coordinates) + imageOffset;

	if ( offsetPixels.x < image->dimensions().x && offsetPixels.y < image->dimensions().y)
	{
		Point imagePos = image->dimensions() - offsetPixels - Point(32, 32);
		target.draw(image, Point(0, 0), Rect(imagePos, Point(32,32)));
	}
}

void MapRendererObjects::renderShadow(IMapRendererContext & context, Canvas & target, const int3 & coordinates, const CGObjectInstance * object)
{
	renderImage(context, target, coordinates, object, getObjectImages(context, object)[LAYER_SHADOW], 1.0, false);
}

void MapRendererObjects::renderObject(IMapRendererContext & context, Canvas & target, const int3 & coordinates, const CGObjectInstance * instance, double transparencyFactor)
{
	// only the images are shared across tiles - transparency and offset stay per-tile
	const auto & images = getObjectImages(context, instance);

	// player color is a layer of its own for flaggable objects, otherwise it is part of the body image
	renderImage(context, target, coordinates, instance, images[LAYER_BODY], transparencyFactor, images[LAYER_COLOR_OVERLAY] == nullptr);

	for(auto layer : {LAYER_COLOR_OVERLAY, LAYER_FLAG, LAYER_OVERLAY})
		renderImage(context, target, coordinates, instance, images[layer], transparencyFactor, true, layer == LAYER_FLAG ? context.objectFlagOffset(instance->id) : Point());
}

void MapRendererObjects::renderGround(IMapRendererContext & context, Canvas & target, const int3 & coordinates)
{
	for(const auto & objectID : context.getObjects(coordinates))
	{
		const auto * objectInstance = context.getObject(objectID);

		if(objectInstance && MapObjectDrawOrder::isSpecialGround(objectInstance))
		{
			renderShadow(context, target, coordinates, objectInstance);
			renderObject(context, target, coordinates, objectInstance);
		}
	}
}

void MapRendererObjects::renderTile(IMapRendererContext & context, Canvas & target, const int3 & coordinates)
{
	const CGObjectInstance * topObject = nullptr;
	bool topObjectCovered = false;

	MapObjectDrawOrder::drawTile(context.getObjects(coordinates), coordinates,
		[&](ObjectInstanceID objectID)
		{
			const auto * objectInstance = context.getObject(objectID);

			assert(objectInstance);
			if(!objectInstance)
				logGlobal->error("Stray map object that isn't fading");

			return objectInstance;
		},
		[&](const CGObjectInstance * object)
		{
			return context.objectImageOffset(object->id, coordinates);
		},
		[&](const CGObjectInstance * object)
		{
			renderShadow(context, target, coordinates, object);
		},
		[&](const CGObjectInstance * object)
		{
			if(context.isObjectOnTop(object))
				topObject = object;
			else if(topObject)
				topObjectCovered = true;

			renderObject(context, target, coordinates, object);
		});

	// Preserve H3 rendering by redrawing a covered active hero translucently above obstacles.
	// Objects that fly above obstacles use the same second pass, but remain fully opaque.
	if(topObjectCovered)
		renderObject(context, target, coordinates, topObject, context.isActiveHero(topObject) ? activeHeroTransparency : 1.0);
}

void MapRendererObjects::prepareFrame()
{
	checksumInfoCache.clear();
	renderImageCache.clear();

#ifdef VCMI_IOS
	const auto previousFrame = frameTime;
	frameTime = Clock::now();
	if(frameTime < nextAssetTrim)
		return;
	nextAssetTrim = frameTime + std::chrono::milliseconds(500);

	const auto memory = MemoryBudget::instance().observe();
	if(!memory.calibratedLimitBytes)
		return;
	const bool underPressure = memory.state == MemorySampleState::Valid
		&& memory.sample.headroom.bytes && *memory.sample.headroom.bytes <= memory.reserveBytes;
	const auto keepFor = underPressure ? std::chrono::milliseconds(650) : std::chrono::milliseconds(4000);
	const auto expiresBefore = std::min(previousFrame, frameTime - keepFor);
	const auto expired = [expiresBefore](const auto & entry) { return entry.second.lastUsed < expiresBefore; };
	// The renderer cache can release native frames only after the map drops its idle owners.
	const auto droppedAnimations = std::erase_if(animations, expired);
	const auto droppedImages = std::erase_if(images, expired);
	if(droppedAnimations || droppedImages)
		logGlobal->info("[map-memory] idle_animations=%d idle_images=%d retained_animations=%d pressure=%d",
			static_cast<int>(droppedAnimations), static_cast<int>(droppedImages),
			static_cast<int>(animations.size()), static_cast<int>(underPressure));
#endif
}

size_t MapRendererObjects::cachedAssetHandleCount() const
{
	size_t count = 0;
	for(const auto & entry : animations)
		count += static_cast<size_t>(static_cast<bool>(entry.second.asset));
	for(const auto & entry : images)
		count += static_cast<size_t>(static_cast<bool>(entry.second.asset));
	for(const auto & entry : renderImageCache)
		for(const auto & image : entry.second)
			count += static_cast<size_t>(static_cast<bool>(image));
	return count;
}

const MapRendererObjects::ObjectImages & MapRendererObjects::getObjectImages(IMapRendererContext & context, const CGObjectInstance * object)
{
	auto it = renderImageCache.find(object->id.getNum());
	if(it != renderImageCache.end())
		return it->second;

	// Which image each layer resolves to is fixed for the whole pass: the animation clock
	// does not advance inside one, and no object can change while it runs under the lock.
    ObjectImages objectImages;
	objectImages[LAYER_SHADOW] = getImageToRender(context, object, getShadowAnimation(object));
	objectImages[LAYER_BODY] = getImageToRender(context, object, getBodyAnimation(object));
	objectImages[LAYER_COLOR_OVERLAY] = getImageToRender(context, object, getColorOverlayAnimation(object));
	objectImages[LAYER_FLAG] = getImageToRender(context, object, getFlagAnimation(object));
	objectImages[LAYER_OVERLAY] = getImageToRender(context, object, getOverlayAnimation(object));

	// one image stands in for all of them, e.g. wandering monster in a fight - draw it once
	for(auto layer : {LAYER_SHADOW, LAYER_COLOR_OVERLAY})
        if(objectImages[layer] == objectImages[LAYER_BODY])
            objectImages[layer] = nullptr;

	return renderImageCache.emplace(object->id.getNum(), std::move(objectImages)).first->second;
}

const MapRendererObjects::ObjectChecksumInfo & MapRendererObjects::getChecksumInfo(IMapRendererContext & context, const CGObjectInstance * object, size_t groupIndex)
{
	const uint64_t key = (static_cast<uint64_t>(object->id.getNum()) << 32) | groupIndex;

	auto it = checksumInfoCache.find(key);
	if(it != checksumInfoCache.end())
		return it->second;

	ObjectChecksumInfo info;

	// The image index depends on the animation clock, which does not advance during a
	// single pass, so the image - and therefore its size - is fixed for the whole pass.
	const auto & base = getBodyAnimation(object);
	if(base && base->size(groupIndex) > 1)
	{
		const auto & image = base->getImage(context.objectImageIndex(object->id, base->size(groupIndex)), groupIndex);
		if(image)
		{
			info.baseAnimated = true;
			info.baseDimensions = image->dimensions();
		}
	}

	const auto & flag = getFlagAnimation(object);
	if(flag && flag->size(groupIndex) > 1)
	{
		const auto & image = flag->getImage(context.objectImageIndex(object->id, flag->size(groupIndex)), groupIndex);
		if(image)
		{
			info.flagAnimated = true;
			info.flagDimensions = image->dimensions();
		}
	}

	return checksumInfoCache.emplace(key, info).first->second;
}

uint8_t MapRendererObjects::checksum(IMapRendererContext & context, const int3 & coordinates)
{
	// objects covering one tile no longer advance their animation at the same moment, so
	// every animated one has to feed the checksum instead of just the first
	uint8_t result = 0xff-1;

	for(const auto & objectID : context.getObjects(coordinates))
	{
		const auto * objectInstance = context.getObject(objectID);

		assert(objectInstance);
		if(!objectInstance)
		{
			logGlobal->error("Stray map object that isn't fading");
			continue;
		}

		const size_t groupIndex = context.objectGroupIndex(objectInstance->id);
		const Point offsetPixels = context.objectImageOffset(objectInstance->id, coordinates);
		const auto & info = getChecksumInfo(context, objectInstance, groupIndex);

		const bool baseVisible = info.baseAnimated && offsetPixels.x < info.baseDimensions.x && offsetPixels.y < info.baseDimensions.y;
		const bool flagVisible = info.flagAnimated && offsetPixels.x < info.flagDimensions.x && offsetPixels.y < info.flagDimensions.y;

		// odd multiplier, so a frame advancing by one always changes the result
		if(baseVisible || flagVisible)
			result = result * 31 + context.objectImageIndex(objectID, 250);
	}
	return result;
}

MapRendererOverlay::MapRendererOverlay()
	: imageGrid(ENGINE->renderHandler().loadImage(ImagePath::builtin("debug/grid"), EImageBlitMode::COLORKEY))
	, imageBlocked(ENGINE->renderHandler().loadImage(ImagePath::builtin("debug/blocked"), EImageBlitMode::COLORKEY))
	, imageVisitable(ENGINE->renderHandler().loadImage(ImagePath::builtin("debug/visitable"), EImageBlitMode::COLORKEY))
	, imageSpellRange(ENGINE->renderHandler().loadImage(ImagePath::builtin("debug/spellRange"), EImageBlitMode::COLORKEY))
	, imageEvent(ENGINE->renderHandler().loadAnimation(AnimationPath::builtin("AVZevnt0"), EImageBlitMode::COLORKEY)->getImage(0))
	, imageGrail(ENGINE->renderHandler().loadAnimation(AnimationPath::builtin("AVZgrail"), EImageBlitMode::COLORKEY)->getImage(0))
	, grailPos(GAME->server().client->gameState().getMap().grailPos)
{
}

void MapRendererOverlay::renderTile(IMapRendererContext & context, Canvas & target, const int3 & coordinates)
{
	if(context.showGrid())
		target.draw(imageGrid, Point(0,0));

	if(GAME->interface()->cb->getStartInfo()->extraOptionsInfo.cheatsAllowed && (context.showVisitable() || context.showBlocked() || context.showInvisible()))
	{
		bool blocking = false;
		bool visitable = false;

		for(const auto & objectID : context.getObjects(coordinates))
		{
			const auto * object = context.getObject(objectID);

			if(object->ID == Obj::EVENT && context.showInvisible())
				target.draw(imageEvent, Point(0,0));
			
			if(grailPos == coordinates && context.showInvisible())
				target.draw(imageGrail, Point(0,0));

			if(context.objectTransparency(objectID, coordinates) > 0 && !context.isActiveHero(object))
			{
				visitable |= object->visitableAt(coordinates);
				blocking |= object->blockingAt(coordinates);
			}
		}

		if (context.showBlocked() && blocking)
			target.draw(imageBlocked, Point(0,0));
		if (context.showVisitable() && visitable)
			target.draw(imageVisitable, Point(0,0));
	}

	if (context.showSpellRange(coordinates))
		target.draw(imageSpellRange, Point(0,0));
}

uint8_t MapRendererOverlay::checksum(IMapRendererContext & context, const int3 & coordinates)
{
	uint8_t result = 0;

	if (context.showVisitable())
		result += 1;

	if (context.showBlocked())
		result += 2;

	if (context.showGrid())
		result += 4;

	if (context.showSpellRange(coordinates))
		result += 8;

	if (context.showInvisible())
		result += 16;

	return result;
}

MapRendererPath::MapRendererPath()
	: pathNodes(ENGINE->renderHandler().loadAnimation(AnimationPath::builtin("ADAG"), EImageBlitMode::SIMPLE))
{
}

size_t MapRendererPath::selectImageReachability(bool reachableToday, size_t imageIndex)
{
	const static size_t unreachableTodayOffset = 25;

	if(!reachableToday)
		return unreachableTodayOffset + imageIndex;

	return imageIndex;
}

size_t MapRendererPath::selectImageCross(bool reachableToday, const int3 & curr)
{
	return selectImageReachability(reachableToday, 0);
}

size_t MapRendererPath::selectImageArrow(bool reachableToday, const int3 & curr, const int3 & prev, const int3 & next)
{
	// Vector directions
	//  0   1   2
	//      |
	//  3 - 4 - 5
	//      |
	//  6   7   8
	//For example:
	//  |
	//  +->
	// is (directionToArrowIndex[7][5])
	//
	const static size_t directionToArrowIndex[9][9] = {
		{16, 17, 18, 7,  0, 19, 6,  5,  12},
		{8,  9,  18, 7,  0, 19, 6,  13, 20},
		{8,  1,  10, 7,  0, 19, 14, 21, 20},
		{24, 17, 18, 15, 0, 11, 6,  5,  4 },
		{0,  0,  0,  0,  0, 0,  0,  0,  0 },
		{8,  1,  2,  15, 0, 11, 22, 21, 20},
		{24, 17, 10, 23, 0, 3,  14, 5,  4 },
		{24, 9,  2,  23, 0, 3,  22, 13, 4 },
		{16, 1,  2,  23, 0, 3,  22, 21, 12}
	};

	size_t enterDirection = (curr.x - next.x + 1) + 3 * (curr.y - next.y + 1);
	size_t leaveDirection = (prev.x - curr.x + 1) + 3 * (prev.y - curr.y + 1);
	size_t imageIndex = directionToArrowIndex[enterDirection][leaveDirection];

	return selectImageReachability(reachableToday, imageIndex);
}

void MapRendererPath::renderTile(IMapRendererContext & context, Canvas & target, const int3 & coordinates)
{
	size_t imageID = selectImage(context, coordinates);

	if (imageID < pathNodes->size() && settings["adventure"]["showMovePath"].Bool())
		target.draw(pathNodes->getImage(imageID), Point(0,0));
}

void MapRendererPath::prepareFrame(IMapRendererContext & context)
{
	cachedPath = context.currentPath();
	cachedPathTiles.clear();

	if(!cachedPath)
		return;

	cachedPathTiles.reserve(cachedPath->nodes.size());
	for(const auto & node : cachedPath->nodes)
		cachedPathTiles.push_back(node.coord);

	std::ranges::sort(cachedPathTiles);
}

size_t MapRendererPath::selectImage(IMapRendererContext & context, const int3 & coordinates)
{
	const auto & functor = [&](const CGPathNode & node)
	{
		return node.coord == coordinates;
	};

	const auto * path = cachedPath;
	if(!path)
		return std::numeric_limits<size_t>::max();

	// Nearly every tile of the view is off the path; reject those without touching the
	// node list. Tiles that pass still go through the same search as before.
	if(!std::ranges::binary_search(cachedPathTiles, coordinates))
		return std::numeric_limits<size_t>::max();

	const auto & iter = std::ranges::find_if(path->nodes, functor);

	if(iter == path->nodes.end())
		return std::numeric_limits<size_t>::max();

	bool reachableToday = iter->turns == 0;
	if(iter == path->nodes.begin())
		return selectImageCross(reachableToday, iter->coord);

	auto next = iter + 1;
	auto prev = iter - 1;

	// start of path - current hero location
	if(next == path->nodes.end())
		return std::numeric_limits<size_t>::max();

	bool pathContinuous = iter->coord.areNeighbours(next->coord) && iter->coord.areNeighbours(prev->coord);
	bool embarking = iter->action == EPathNodeAction::EMBARK || iter->action == EPathNodeAction::DISEMBARK;

	if(pathContinuous && !embarking)
		return selectImageArrow(reachableToday, iter->coord, prev->coord, next->coord);

	return selectImageCross(reachableToday, iter->coord);
}

uint8_t MapRendererPath::checksum(IMapRendererContext & context, const int3 & coordinates)
{
	return selectImage(context, coordinates) & 0xff;
}

void MapRenderer::prepareFrame(IMapRendererContext & context)
{
	rendererPath.prepareFrame(context);
	rendererObjects.prepareFrame();
}

MapRenderer::TileChecksum MapRenderer::getTileChecksum(IMapRendererContext & context, const int3 & coordinates)
{
	// computes basic checksum to determine whether tile needs an update
	// if any component gives different value, tile will be updated
	TileChecksum result;
	std::ranges::fill(result, std::numeric_limits<uint8_t>::max());

	if(!context.isInMap(coordinates))
	{
		result[0] = rendererBorder.checksum(context, coordinates);
		return result;
	}

	const bool visible = context.isVisible(coordinates);

	// Neighbour visibility costs eight queries and is only consulted for hidden tiles, so it is
	// skipped for the common case of a visible one - which the old code built and discarded.
	std::optional<NeighborTilesInfo> neighborInfo;
	if(!visible)
		neighborInfo.emplace(context, coordinates);

	if(!visible && neighborInfo->areAllHidden())
	{
		result[7] = rendererFow.checksum(context, coordinates, *neighborInfo);
	}
	else
	{
		result[1] = rendererTerrain.checksum(context, coordinates);
		if (context.showRivers())
			result[2] = rendererRiver.checksum(context, coordinates);
		if (context.showRoads())
			result[3] = rendererRoad.checksum(context, coordinates);
		result[4] = rendererObjects.checksum(context, coordinates);
		result[5] = rendererPath.checksum(context, coordinates);
		result[6] = rendererOverlay.checksum(context, coordinates);

		if(!visible)
			result[7] = rendererFow.checksum(context, coordinates, *neighborInfo);
	}
	return result;
}

void MapRenderer::renderTile(IMapRendererContext & context, Canvas & target, const int3 & coordinates, bool withOverlays)
{
	if(!context.isInMap(coordinates))
	{
		rendererBorder.renderTile(context, target, coordinates);
		return;
	}

	const bool visible = context.isVisible(coordinates);

	std::optional<NeighborTilesInfo> neighborInfo;
	if(!visible)
		neighborInfo.emplace(context, coordinates);

	if(!visible && neighborInfo->areAllHidden())
	{
		rendererFow.renderTile(context, target, coordinates, *neighborInfo);
	}
	else
	{
		rendererTerrain.renderTile(context, target, coordinates);

		const bool roadsAboveGround = LIBRARY->engineSettings()->getBoolean(EGameSettings::MAP_OBJECTS_ROADS_ABOVE_SPECIAL_GROUND);

		if(roadsAboveGround)
			rendererObjects.renderGround(context, target, coordinates);

		if (context.showRivers())
			rendererRiver.renderTile(context, target, coordinates);

		if (context.showRoads())
			rendererRoad.renderTile(context, target, coordinates);

		if(!roadsAboveGround)
			rendererObjects.renderGround(context, target, coordinates);

		rendererObjects.renderTile(context, target, coordinates);
		if(withOverlays)
		{
			rendererPath.renderTile(context, target, coordinates);
			rendererOverlay.renderTile(context, target, coordinates);
		}

		if(!visible)
			rendererFow.renderTile(context, target, coordinates, *neighborInfo);
	}
}

size_t MapRenderer::cachedAssetHandleCount() const
{
	return rendererTerrain.cachedAssetHandleCount() + rendererRiver.cachedAssetHandleCount()
		+ rendererRoad.cachedAssetHandleCount() + rendererBorder.cachedAssetHandleCount()
		+ rendererFow.cachedAssetHandleCount() + rendererObjects.cachedAssetHandleCount()
		+ rendererPath.cachedAssetHandleCount() + rendererOverlay.cachedAssetHandleCount();
}
