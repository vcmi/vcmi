/*
 * RenderHandler.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "RenderHandler.h"

#include <SDL3/SDL_cpuinfo.h>

#include "SDLImage.h"
#include "ScalableImage.h"
#include "FontChain.h"
#include "GpuResources.h"

#include "GameEngine.h"

#include "render/AssetGenerator.h"
#include "render/CAnimation.h"
#include "CanvasImage.h"
#include "render/CDefFile.h"
#include "render/Colors.h"
#include "render/ColorFilter.h"
#include "IScreenHandler.h"
#include "render/hdEdition/HdImageLoader.h"

#include "lib/AsyncRunner.h"
#include "lib/CConfigHandler.h"
#include "lib/CThreadHelper.h"
#include "lib/ExceptionsCommon.h"
#include "lib/VCMIDirs.h"
#include "lib/constants/StringConstants.h"
#include "lib/entities/building/CBuilding.h"
#include "lib/entities/faction/CTown.h"
#include "lib/entities/faction/CTownHandler.h"
#include "lib/filesystem/Filesystem.h"
#include "lib/json/JsonUtils.h"

#include <vcmi/ArtifactService.h>
#include <vcmi/CreatureService.h>
#include <vcmi/Entity.h>
#include <vcmi/FactionService.h>
#include <vcmi/HeroTypeService.h>
#include <vcmi/Services.h>
#include <vcmi/SkillService.h>
#include <vcmi/spells/Service.h>
#include <vcmi/ResourceTypeService.h>

#include <tbb/parallel_for.h>

#include <SDL3/SDL_pixels.h>

std::atomic<uint32_t> RenderHandler::placeholderDraws{0};


/// Cache budget in bytes: the configured size in MiB, or a sixteenth of system RAM
static size_t assetCacheBudget()
{
	if(int configured = settings["video"]["assetCacheSize"].Integer(); configured > 0)
		return static_cast<size_t>(configured) * 1024 * 1024;

	const size_t systemBytes = static_cast<size_t>(SDL_GetSystemRAM()) * 1024 * 1024;
	return std::clamp<size_t>(systemBytes / 16, 64u * 1024 * 1024, 512u * 1024 * 1024);
}

void RenderHandler::notifyPlaceholderDrawn()
{
	++placeholderDraws;
}

uint32_t RenderHandler::getPlaceholderDrawCount() const
{
	return placeholderDraws;
}

void RenderHandler::reclaimEvictedAssets()
{
	for(const auto & asset : retainedAssets.takeEvicted())
		asset->releaseMemory();
}

RenderHandler::RenderHandler()
	:assetGenerator(std::make_unique<AssetGenerator>())
{
	const size_t budget = assetCacheBudget();

	retainedAssets.setBudget(budget);

	logGlobal->info("Asset cache budget: %d MiB", static_cast<int>(budget / 1024 / 1024));
}

RenderHandler::~RenderHandler() = default;

AnimationPath RenderHandler::withSpritesPrefix(const AnimationPath & path)
{
	return boost::starts_with(path.getName(), "SPRITES") ? path : path.addPrefix("SPRITES/");
}

std::shared_ptr<CDefFile> RenderHandler::getAnimationFile(const AnimationPath & path)
{
	AnimationPath actualPath = withSpritesPrefix(path);

	if (!CResourceHandler::get()->existsResource(actualPath))
		return nullptr;

	auto result = animationFiles.getOrCreate(actualPath, [this, &actualPath]()
	{
		auto created = std::make_shared<CDefFile>(actualPath);

		std::lock_guard lock(animationCacheMutex);
		for(const auto & entry : created->getEntries())
			for(size_t i = 0; i < entry.second; ++i)
				animationSpriteDefs[actualPath][entry.first][i] = {created->getName(i, entry.first), created->getFrameInfo(i, entry.first)};
		repeatedFrames[actualPath] = created->getRepeatedFrames();

		return created;
	});

	retainedAssets.store(actualPath, result);
	return result;
}

std::pair<std::string, CDefFile::SSpriteDef> RenderHandler::getAnimationSpriteDef(const AnimationPath & path, int frame, int group)
{
	AnimationPath actualPath = withSpritesPrefix(path);

	std::lock_guard lock(animationCacheMutex);
	return animationSpriteDefs[actualPath][group][frame];
}

ImagePath RenderHandler::getAnimationFrameName(const AnimationPath & path, int frame, int group)
{
	auto info = getAnimationSpriteDef(path, frame, group);

	auto frameName = info.first;
	boost::iterator_range<std::string::iterator> sub = boost::find_first(frameName, ".");
	if(!sub.empty())
		frameName = std::string(frameName.begin(), sub.begin());
	boost::to_upper(frameName);

	return ImagePath::builtin(frameName);
}

void RenderHandler::initFromJson(AnimationLayoutMap & source, const JsonNode & config, EImageBlitMode mode) const
{
	std::string basepath;
	basepath = config["basepath"].String();

	JsonNode base;
	base["margins"] = config["margins"];
	base["width"] = config["width"];
	base["height"] = config["height"];

	for(const JsonNode & group : config["sequences"].Vector())
	{
		size_t groupID = group["group"].Integer();//TODO: string-to-value conversion("moving" -> MOVING)
		source[groupID].clear();

		for(const JsonNode & frame : group["frames"].Vector())
		{
			JsonNode toAdd = frame;
			JsonUtils::inherit(toAdd, base);
			toAdd["file"].String() = basepath + frame.String();
			if(group["generateShadow"].isNumber())
				toAdd["generateShadow"].Integer() = group["generateShadow"].Integer();
			if(group["generateOverlay"].isNumber())
				toAdd["generateOverlay"].Integer() = group["generateOverlay"].Integer();
			source[groupID].emplace_back(toAdd, mode);
		}
	}

	for(const JsonNode & node : config["images"].Vector())
	{
		size_t group = node["group"].Integer();
		size_t frame = node["frame"].Integer();

		if (source[group].size() <= frame)
			source[group].resize(frame+1);

		JsonNode toAdd = node;
		JsonUtils::inherit(toAdd, base);

		if (toAdd.Struct().count("file"))
			toAdd["file"].String() = basepath + node["file"].String();

		if (toAdd.Struct().count("defFile"))
			toAdd["defFile"].String() = basepath + node["defFile"].String();

		source[group][frame] = ImageLocator(toAdd, mode);
	}
}

RenderHandler::AnimationLayoutMap & RenderHandler::getAnimationLayout(const AnimationPath & path, int scalingFactor, EImageBlitMode mode)
{
	static constexpr std::array scaledSpritesPath = {
		"", // 0x
		"SPRITES/",
		"SPRITES2X/",
		"SPRITES3X/",
		"SPRITES4X/",
	};

	std::string pathString = path.getName();

	if (boost::starts_with(pathString, "SPRITES/"))
		pathString = pathString.substr(std::string("SPRITES/").length());

	AnimationPath actualPath = AnimationPath::builtin(scaledSpritesPath.at(scalingFactor) + pathString);

	std::lock_guard lock(animationLayoutMutex);
	auto it = animationLayouts.find(actualPath);

	if (it != animationLayouts.end() && (settings["video"]["useHdTextures"].Bool() || scalingFactor == 1))
	{
		const auto modeIt = animationLayoutModes.find(actualPath);
		if (modeIt == animationLayoutModes.end() || modeIt->second == mode)
			return it->second;

		// locators of json animations carry the mode they were created with. The same file can be
		// requested in several modes (e.g. shadow, body and player color layers of a map object)
		auto & variants = animationLayoutVariants[actualPath];
		auto variantIt = variants.find(mode);
		if (variantIt == variants.end())
		{
			AnimationLayoutMap variant = it->second;
			for (auto & group : variant)
				for (auto & locator : group.second)
					if (locator.layer == modeIt->second)
						locator.layer = mode;

			variantIt = variants.emplace(mode, std::move(variant)).first;
		}
		return variantIt->second;
	}

	AnimationLayoutMap result;

	auto defFile = getAnimationFile(actualPath);
	if(defFile)
	{
		const std::map<size_t, size_t> defEntries = defFile->getEntries();

		for (const auto & defEntry : defEntries)
			result[defEntry.first].resize(defEntry.second);
	}

	auto jsonResource = actualPath.toType<EResType::JSON>();
	auto configList = CResourceHandler::get()->getResourcesWithName(jsonResource);

	for(auto & loader : configList)
	{
		auto stream = loader->load(jsonResource);
		auto textData = std::make_unique<ui8[]>(stream->getSize());
		stream->read(textData.get(), stream->getSize());

		const JsonNode config(reinterpret_cast<const std::byte*>(textData.get()), stream->getSize(), path.getOriginalName());

		initFromJson(result, config, mode);
	}

	animationLayouts[actualPath] = result;
	animationLayoutModes[actualPath] = mode;
	animationLayoutVariants.erase(actualPath);
	return animationLayouts[actualPath];
}

int RenderHandler::getScalingFactor() const
{
	return ENGINE->screenHandler().getScalingFactor();
}

ImageLocator RenderHandler::getLocatorForAnimationFrame(const AnimationPath & path, int frame, int group, int scaling, EImageBlitMode mode)
{
	std::lock_guard lock(animationLayoutMutex);
	const auto & layout = getAnimationLayout(path, scaling, mode);
	if (!layout.count(group))
		return ImageLocator();

	if (frame >= layout.at(group).size())
		return ImageLocator();

	const auto & locator = layout.at(group).at(frame);
	if (locator.image || locator.defFile)
		return locator;

	return ImageLocator(path, frame, group, mode);
}

ImageLocator RenderHandler::withoutRepeatedFrame(const ImageLocator & locator)
{
	if(!locator.defFile)
		return locator;

	ImageLocator result = locator;

	{
		std::lock_guard lock(animationCacheMutex);

		const auto frames = repeatedFrames.find(withSpritesPrefix(*locator.defFile));
		if(frames == repeatedFrames.end())
			return locator;

		const auto first = frames->second.find(CDefFile::FrameID(locator.defGroup, locator.defFrame));
		if(first == frames->second.end())
			return locator;

		result.defGroup = first->second.first;
		result.defFrame = first->second.second;
	}

	// upscaled replacements are given for each frame, so they can differ even if the frames themselves do not
	if(settings["video"]["useHdTextures"].Bool())
	{
		for(int scaling = 2; scaling <= 4; ++scaling)
		{
			const auto ownImage = getLocatorForAnimationFrame(*locator.defFile, locator.defFrame, locator.defGroup, scaling, locator.layer).image;
			const auto firstImage = getLocatorForAnimationFrame(*result.defFile, result.defFrame, result.defGroup, scaling, result.layer).image;
			if(ownImage != firstImage)
				return locator;
		}
	}

	return result;
}

std::shared_ptr<ScalableImageShared> RenderHandler::loadImageImpl(const ImageLocator & requestedLocator)
{
	const ImageLocator locator = withoutRepeatedFrame(requestedLocator);

	auto result = imageFiles.getOrCreate(locator, [this, &locator]()
	{
		return std::make_shared<ScalableImageShared>(locator, loadDecodedImage(locator));
	});

	retainedAssets.store(locator, result);
	return result;
}

std::shared_ptr<ImageLayers> RenderHandler::loadDecodedImage(const ImageLocator & locator)
{
	// fields unused by loadImageFromFileUncached() are reset, so that all modes with the same layers get the same key
	SharedImageLocator key = locator;
	key.layer = isSpriteMode(locator.layer) ? EImageBlitMode::WITH_SHADOW_AND_OVERLAY : EImageBlitMode::COLORKEY;
	key.generateShadow.reset();
	key.generateOverlay.reset();

	return decodedImages.getOrCreate(key, [this, &locator](){ return std::make_shared<ImageLayers>(loadImageFromFileUncached(locator)); });
}

static ImageLayers createLayers(const DefFrame & frame, const SDL_Color * palette, const std::string & name)
{
	ImageLayers result;
	result.body = std::make_shared<SDLImageShared>(frame, frame.body, palette, name);

	if(!frame.shadow.empty())
		result.shadow = std::make_shared<SDLImageShared>(frame, frame.shadow, CDefFile::getShadowPalette(), name + " (shadow)");
	if(!frame.overlay.empty())
		result.overlay = std::make_shared<SDLImageShared>(frame, frame.overlay, CDefFile::getOverlayPalette(), name + " (overlay)");

	return result;
}

static ImageLayers loadBitmapLayers(const ImagePath & path, bool splitLayers)
{
	auto image = std::make_shared<SDLImageShared>(path);

	if(splitLayers)
	{
		DefFrame frame = image->getIndexedPixels();
		if(frame.body.empty())
			return ImageLayers{image};

		// images can have less than 256 colors
		std::array<SDL_Color, 256> palette = {};
		std::copy_n(image->getPalette()->colors, image->getPalette()->ncolors, palette.begin());
		CDefFile::splitLayersByColor(frame, palette.data());

		if(!frame.shadow.empty() || !frame.overlay.empty())
			return createLayers(frame, palette.data(), path.getOriginalName());
	}

	return ImageLayers{image};
}

ImageLayers RenderHandler::loadImageFromFileUncached(const ImageLocator & locator)
{
	const bool splitLayers = isSpriteMode(locator.layer);

	if(locator.image)
	{
		auto imagePath = *locator.image;
		auto imagePathSprites = imagePath.addPrefix("SPRITES/");
		auto imagePathData = imagePath.addPrefix("DATA/");

		if(CResourceHandler::get()->existsResource(imagePathSprites))
			return loadBitmapLayers(imagePathSprites, splitLayers);

		if(CResourceHandler::get()->existsResource(imagePathData))
			return loadBitmapLayers(imagePathData, splitLayers);

		auto generated = assetGenerator->generateImage(imagePath);
		if (generated)
		{
			generated->setAsyncUpscale(false); // do not async upscale base image for generated images -> fixes #6201
			return ImageLayers{generated};
		}

		logGlobal->error("Failed to load image '%s'", locator.image->getOriginalName().c_str());
		return ImageLayers{std::make_shared<SDLImageShared>(ImagePath::builtin("DEFAULT"))};
	}

	if(locator.defFile)
	{
		auto defFile = getAnimationFile(*locator.defFile);
		if(defFile && defFile->hasFrame(locator.defFrame, locator.defGroup))
		{
			const std::string name = locator.defFile->getOriginalName() + ", group " + std::to_string(locator.defGroup) + ", frame " + std::to_string(locator.defFrame) + " (" + defFile->getName(locator.defFrame, locator.defGroup) + ")";
			const ImageLayers result = createLayers(defFile->loadFrame(locator.defFrame, locator.defGroup, splitLayers), defFile->getPalette(), name);

			auto pathForDefFrame = getAnimationFrameName(*locator.defFile, locator.defFrame, locator.defGroup);
			if(hdImageLoader->exists(pathForDefFrame))
				for(const auto & layer : {result.body, result.shadow, result.overlay})
					if(layer)
						layer->setAsyncUpscale(false); // avoids flickering graphics when hd textures are enabled

			return result;
		}
		else
		{
			logGlobal->error("Frame %d in group %d not found in file: %s", 
				locator.defFrame, locator.defGroup, locator.defFile->getName().c_str());
			return ImageLayers{std::make_shared<SDLImageShared>(ImagePath::builtin("DEFAULT"))};
		}
	}

	throw std::runtime_error("Invalid image locator received!");
}

void RenderHandler::preloadPaletteShiftedFrames()
{
	const auto & tiles = assetGenerator->getPaletteShiftedFrames();
	std::vector<std::vector<std::shared_ptr<ScalableImageShared>>> loaded(tiles.size());

	// One task takes all frames of a tile: those are drawn from the same source image, which would be decoded by several threads otherwise
	tbb::parallel_for(size_t(0), tiles.size(), [&](size_t tile)
	{
		for(ImageLocator locator : tiles[tile])
		{
			locator.scalingFactor = getScalingFactor();
			loaded[tile].push_back(loadImageImpl(locator));

			// cache must not drop upscaled frames - they would be made again by the frame that draws them
			loaded[tile].back()->setPermanent();
		}
	});

	paletteShiftedFrames.clear();
	for(const auto & tile : loaded)
		paletteShiftedFrames.insert(paletteShiftedFrames.end(), tile.begin(), tile.end());
}

std::shared_ptr<SDLImageShared> RenderHandler::loadScaledImage(const ImageLocator & locator)
{
	static constexpr std::array scaledDataPath = {
		"", // 0x
		"DATA/",
		"DATA2X/",
		"DATA3X/",
		"DATA4X/",
	};

	static constexpr std::array scaledSpritesPath = {
		"", // 0x
		"SPRITES/",
		"SPRITES2X/",
		"SPRITES3X/",
		"SPRITES4X/",
	};

	ImagePath pathToLoad;
	Point defMargins(0, 0);
	Point defFullSize(0, 0);

	if(locator.defFile)
	{
		auto remappedLocator = getLocatorForAnimationFrame(*locator.defFile, locator.defFrame, locator.defGroup, locator.scalingFactor, locator.layer);
		// we expect that .def's are only used for 1x data, upscaled assets should use standalone images
		if (!remappedLocator.image)
		{
			if(!settings["video"]["useHdTextures"].Bool() || locator.scalingFactor == 1)
				return nullptr;

			if(!CResourceHandler::get("core")->existsResource(*locator.defFile)) // HD mod supports only core
				return nullptr;

			auto info = getAnimationSpriteDef(*locator.defFile, locator.defFrame, locator.defGroup);
			defMargins = Point(info.second.leftMargin, info.second.topMargin);
			defFullSize = Point(info.second.fullWidth, info.second.fullHeight);

			auto pathForDefFrame = getAnimationFrameName(*locator.defFile, locator.defFrame, locator.defGroup);
			if(hdImageLoader->exists(pathForDefFrame))
				pathToLoad = pathForDefFrame;
		}
		else
			pathToLoad = *remappedLocator.image;
	}

	if(locator.image)
		pathToLoad = *locator.image;

	if (pathToLoad.empty())
		return nullptr;

	std::string imagePathString = pathToLoad.getName();
	auto imagePathOriginal = ImagePath::builtin(imagePathString);

	bool generateShadow = locator.generateShadow && (*locator.generateShadow) != SharedImageLocator::ShadowMode::SHADOW_NONE;
	bool generateOverlay = locator.generateOverlay && (*locator.generateOverlay) != SharedImageLocator::OverlayMode::OVERLAY_NONE;
	bool isShadow = locator.layer == EImageBlitMode::ONLY_SHADOW;
	bool isOverlay = locator.layer == EImageBlitMode::ONLY_OVERLAY;
	bool optimizeImage = !(isShadow && generateShadow) && !(isOverlay && generateOverlay); // images needs to expanded
	bool overlay = isOverlay && !generateOverlay;
	bool shadow = isShadow && !generateShadow;

	if(overlay)
		imagePathString += "-OVERLAY";
	if(shadow)
		imagePathString += "-SHADOW";
	if(locator.playerColored.isValidPlayer())
		imagePathString += "-" + boost::to_upper_copy(std::string(GameConstants::PLAYER_COLOR_NAMES[locator.playerColored.getNum()]));
	if(locator.playerColored == PlayerColor::NEUTRAL)
		imagePathString += "-NEUTRAL";

	auto imagePath = ImagePath::builtin(imagePathString);
	auto imagePathSprites = ImagePath::builtin(imagePathString).addPrefix(scaledSpritesPath.at(locator.scalingFactor));
	auto imagePathData = ImagePath::builtin(imagePathString).addPrefix(scaledDataPath.at(locator.scalingFactor));

	std::shared_ptr<SDLImageShared> img = nullptr;

	if(!img && CResourceHandler::get()->existsResource(imagePathSprites) && (settings["video"]["useHdTextures"].Bool() || locator.scalingFactor == 1))
		img = std::make_shared<SDLImageShared>(imagePathSprites, optimizeImage);
	if(!img && CResourceHandler::get()->existsResource(imagePathData) && (settings["video"]["useHdTextures"].Bool() || locator.scalingFactor == 1))
		img = std::make_shared<SDLImageShared>(imagePathData, optimizeImage);
	if(!img && hdImageLoader->exists(imagePathOriginal) && settings["video"]["useHdTextures"].Bool() && locator.scalingFactor > 1)
		img = hdImageLoader->getImage(imagePathOriginal, defFullSize, defMargins, shadow, overlay);
	if(!img && locator.scalingFactor == 1)
		img = std::dynamic_pointer_cast<SDLImageShared>(assetGenerator->generateImage(imagePath));

	if(img)
	{
		if(isShadow && generateShadow)
			img = img->drawShadow((*locator.generateShadow) == SharedImageLocator::ShadowMode::SHADOW_SHEAR);
		if(isOverlay && generateOverlay && (*locator.generateOverlay) == SharedImageLocator::OverlayMode::OVERLAY_OUTLINE)
			img = img->drawOutline(Colors::WHITE, 1);

		if(locator.scalingFactor == 1)
			img->setAsyncUpscale(false); // no base image, needs to be done in sync
	}

	return img;
}

std::shared_ptr<IImage> RenderHandler::loadImage(const ImageLocator & locator)
{
	ImageLocator adjustedLocator = locator;

	if(locator.image)
	{
		std::vector<std::string> splitted;
		boost::split(splitted, (*locator.image).getOriginalName(), boost::is_any_of(":"));
		if(splitted.size() == 3)
		{
			// allows image from def file with following filename (first group, then frame): "deffile.def:0:5"
			adjustedLocator.defFile = AnimationPath::builtin(splitted[0]);
			adjustedLocator.defGroup = std::stoi(splitted[1]);
			adjustedLocator.defFrame = std::stoi(splitted[2]);
			adjustedLocator.image = std::nullopt;
		}
	}

	std::shared_ptr<ScalableImageInstance> result;

	if (adjustedLocator.scalingFactor == 0)
	{
		auto scaledLocator = adjustedLocator;
		scaledLocator.scalingFactor = getScalingFactor();

		result = loadImageImpl(scaledLocator)->createImageReference();
	}
	else
		result = loadImageImpl(adjustedLocator)->createImageReference();

	if (locator.horizontalFlip)
		result->horizontalFlip();
	if (locator.verticalFlip)
		result->verticalFlip();

	return result;
}

std::shared_ptr<IImage> RenderHandler::loadImage(const AnimationPath & path, int frame, int group, EImageBlitMode mode)
{
	ImageLocator locator = getLocatorForAnimationFrame(path, frame, group, 1, mode);
	if (!locator.empty())
		return loadImage(locator);
	else
	{
		logGlobal->error("Failed to load non-existing image");
		return loadImage(ImageLocator(ImagePath::builtin("DEFAULT"), mode));
	}
}

std::shared_ptr<IImage> RenderHandler::loadImage(const ImagePath & path, EImageBlitMode mode)
{
	auto name = path.getOriginalName();
	
	std::vector<std::string> splitted;
	boost::split(splitted, name, boost::is_any_of(":"));
	if(splitted.size() == 3)
	{
		// allows image from def file with following filename (first group, then frame): "deffile.def:0:5"
		ImageLocator locator = getLocatorForAnimationFrame(AnimationPath::builtin(splitted[0]), std::stoi(splitted[2]), std::stoi(splitted[1]), 1, mode);
		return loadImage(locator);
	}

	ImageLocator locator(path, mode);
	return loadImage(locator);
}

std::shared_ptr<CanvasImage> RenderHandler::createImage(const Point & size, CanvasScalingPolicy scalingPolicy)
{
	return std::make_shared<CanvasImage>(size, scalingPolicy);
}

std::shared_ptr<IImage> RenderHandler::createUpscalableImage(const std::shared_ptr<CanvasImage> & source, EImageBlitMode mode)
{
	auto baseImage = source->toSharedImage();
	baseImage->setAsyncUpscale(false); // composed images are usually shown right away, a 1x placeholder would be visible as flicker

	SharedImageLocator locator;
	locator.layer = mode;

	return std::make_shared<ScalableImageShared>(locator, std::make_shared<ImageLayers>(ImageLayers{baseImage}))->createImageReference();
}

std::shared_ptr<CAnimation> RenderHandler::loadAnimation(const AnimationPath & path, EImageBlitMode mode)
{
	std::lock_guard lock(animationLayoutMutex);
	return std::make_shared<CAnimation>(path, getAnimationLayout(path, 1, mode), mode);
}

void RenderHandler::addImageListEntries(const EntityService * service)
{
	service->forEachBase([this](const Entity * entity, bool & stop)
	{
		entity->registerIcons([this](size_t index, size_t group, const std::string & listName, const std::string & imageName)
		{
			if (imageName.empty())
				return;

			auto & layout = getAnimationLayout(AnimationPath::builtin("SPRITES/" + listName), 1, EImageBlitMode::COLORKEY);

			JsonNode entry;
			entry["file"].String() = imageName;

			if (index >= layout[group].size())
				layout[group].resize(index + 1);

			layout[group][index] = ImageLocator(entry, EImageBlitMode::COLORKEY);
		});
	});
}

static void detectOverlappingBuildings(RenderHandler * renderHandler, const Faction * factionBase)
{
	if (!factionBase->hasTown())
		return;

	auto faction = dynamic_cast<const CFaction*>(factionBase);

	for (const auto & left : faction->getTown()->clientInfo.structures)
	{
		for (const auto & right : faction->getTown()->clientInfo.structures)
		{
			if (left->identifier <= right->identifier)
				continue; // only a<->b comparison is needed, not a<->a or b<->a

			if (left->getBuilding() && right->getBuilding() && left->getBuilding()->getBase() == right->getBuilding()->getBase())
			{
				if (left->pos.z != right->pos.z)
					logMod->warn("Town %s: Upgrades of same building have different z-index: '%s' and '%s'", faction->getJsonKey(), left->identifier, right->identifier);

				continue; // upgrades of the same buildings are expected to overlap
			}

			if (left->pos.z != right->pos.z)
				continue; // buildings already have different z-index and have well-defined overlap logic

			auto leftImage = renderHandler->loadImage(left->defName, 0, 0, EImageBlitMode::COLORKEY);
			auto rightImage = renderHandler->loadImage(right->defName, 0, 0, EImageBlitMode::COLORKEY);

			Rect leftRect( left->pos.x, left->pos.y, leftImage->width(), leftImage->height());
			Rect rightRect( right->pos.x, right->pos.y, rightImage->width(), rightImage->height());

			Rect intersection = leftRect.intersect(rightRect);

			Point intersectionPosition;
			bool intersectionFound = false;

			for (int y = 0; y < intersection.h && !intersectionFound; ++y)
			{
				for (int x = 0; x < intersection.w && !intersectionFound; ++x)
				{
					Point leftPoint = Point(x,y) - leftRect.topLeft() + intersection.topLeft();
					Point rightPoint = Point(x,y) - rightRect.topLeft() + intersection.topLeft();

					if (!leftImage->isTransparent(leftPoint) && !rightImage->isTransparent(rightPoint))
					{
						intersectionFound = true;
						intersectionPosition = intersection.topLeft() + Point(x,y);
					}
				}
			}

			if (intersectionFound)
				logMod->warn("Town %s: Detected overlapping buildings '%s' and '%s' at (%d, %d) with same z-index!", faction->getJsonKey(), left->identifier, right->identifier, intersectionPosition.x, intersectionPosition.y);
		}
	}
};

void RenderHandler::onLibraryLoadingFinished(const Services * services)
{
	hdImageLoader = std::make_unique<HdImageLoader>(); // needs to initialize after class construction because we need loaded screenHandler for getScalingFactor()

	assert(animationLayouts.empty());
	assetGenerator->initialize();
	updateGeneratedAssets();
	preloadPaletteShiftedFrames();

	addImageListEntries(services->creatures());
	addImageListEntries(services->heroTypes());
	addImageListEntries(services->artifacts());
	addImageListEntries(services->factions());
	addImageListEntries(services->spells());
	addImageListEntries(services->skills());
	addImageListEntries(services->resources());

	if (settings["mods"]["validation"].String() == "full")
	{
		services->factions()->forEach([this](const Faction * factionBase, bool & stop)
		{
			detectOverlappingBuildings(this, factionBase);
		});
	}
}

void RenderHandler::onLibraryUnloading()
{
	animationSpriteDefs.clear();
	repeatedFrames.clear();
	animationFiles.clear();
	animationLayouts.clear();
	animationLayoutModes.clear();
	animationLayoutVariants.clear();
	imageFiles.clear();
	decodedImages.clear();
	retainedAssets.clear();
	fonts.clear();
	GpuResources::get().textCache().clear();
	paletteShiftedFrames.clear();
	hdImageLoader.reset();
	assetGenerator = std::make_shared<AssetGenerator>();
}

std::shared_ptr<const IFont> RenderHandler::loadFont(EFonts font)
{
	if (fonts.count(font))
		return fonts.at(font);

	const int8_t index = static_cast<int8_t>(font);
	logGlobal->debug("Loading font %d", static_cast<int>(index));

	auto configList = CResourceHandler::get()->getResourcesWithName(JsonPath::builtin("config/fonts.json"));
	std::shared_ptr<FontChain> loadedFont = std::make_shared<FontChain>();
	std::string bitmapPath;

	for(auto & loader : configList)
	{
		auto stream = loader->load(JsonPath::builtin("config/fonts.json"));
		auto textData = std::make_unique<ui8[]>(stream->getSize());
		stream->read(textData.get(), stream->getSize());
		const JsonNode config(reinterpret_cast<const std::byte*>(textData.get()), stream->getSize(), "config/fonts.json");
		const JsonVector & bmpConf = config["bitmap"].Vector();
		const JsonNode   & ttfConf = config["trueType"];

		bitmapPath = bmpConf[index].String();
		if (!ttfConf[bitmapPath].isNull())
			loadedFont->addTrueTypeFont(ttfConf[bitmapPath], !config["lowPriority"].Bool());
	}
	// bitmap font may be corrupt or unreadable; fall back to already-added TrueType fonts rather than aborting
	try
	{
		loadedFont->addBitmapFont(bitmapPath);
	}
	catch (const std::exception & e)
	{
		logGlobal->error("Failed to load bitmap font '%s': %s", bitmapPath, e.what());
	}

	fonts[font] = loadedFont;
	return loadedFont;
}

void RenderHandler::exportGeneratedAssets()
{
	for (const auto & entry : assetGenerator->generateAllImages())
		entry.second->exportBitmap(VCMIDirs::get().userDataPath() / "Generated" / (entry.first.getOriginalName() + ".png"), nullptr);
}

std::shared_ptr<AssetGenerator> RenderHandler::getAssetGenerator()
{
	return assetGenerator;
}

void RenderHandler::updateGeneratedAssets()
{
	for(const auto & [key, value] : assetGenerator->generateAllAnimations())
	{
		animationLayouts[key] = value;
		animationLayoutModes.erase(key);
		animationLayoutVariants.erase(key);
	}
}
