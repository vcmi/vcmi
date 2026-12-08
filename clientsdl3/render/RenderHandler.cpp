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
#include <cstdio>

#ifdef VCMI_APPLE
#include <malloc/malloc.h>
#endif

#include "SDLImage.h"
#include "SDLImageScaler.h"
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
#include "../media/CSoundHandler.h"
#include "media/ISoundPlayer.h"
#include "render/hdEdition/HdImageLoader.h"

#include "lib/AsyncRunner.h"
#include "lib/CConfigHandler.h"
#include "lib/LoadMemoryTrace.h"
#include "lib/ScopeGuard.h"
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

std::atomic<uint32_t> RenderHandler::placeholderDraws{0};
std::atomic<uint32_t> RenderHandler::memoryDeferredDraws{0};


/// Cache budget in bytes: the configured size in MiB, or a sixteenth of system RAM
static size_t assetCacheBudget()
{
	if(int configured = settings["video"]["assetCacheSize"].Integer(); configured > 0)
		return static_cast<size_t>(configured) * 1024 * 1024;

	const size_t systemBytes = static_cast<size_t>(SDL_GetSystemRAM()) * 1024 * 1024;
	return std::clamp<size_t>(systemBytes / 16, 64u * 1024 * 1024, 512u * 1024 * 1024);
}

static uint64_t generatedImageAllocationPeak(const Point & size)
{
	if(size.x <= 0 || size.y <= 0)
		return 0;
	// Cropping may align the height to four rows. Include cut/output/blur/optimizer storage.
	const uint64_t pixels = static_cast<uint64_t>(size.x) * (static_cast<uint64_t>(size.y) + 3);
	return pixels > std::numeric_limits<uint64_t>::max() / 16
		? std::numeric_limits<uint64_t>::max() : pixels * 16;
}

void RenderHandler::notifyPlaceholderDrawn()
{
	++placeholderDraws;
}

void RenderHandler::notifyMemoryDeferredDrawn()
{
	++placeholderDraws;
	++memoryDeferredDraws;
}

PlaceholderDrawCounts RenderHandler::getPlaceholderDrawCount() const
{
	return {placeholderDraws.load(), memoryDeferredDraws.load()};
}

void RenderHandler::reclaimEvictedAssets()
{
	SDLImageScaler::drainDeferredSurfaces();
	if(preloadingPaletteFrames.load())
		return;
	retainedAssets.beginFrame();
	const auto now = std::chrono::steady_clock::now();
	if(now - lastProcessMemoryPoll >= std::chrono::milliseconds(250))
	{
		lastProcessMemoryPoll = now;
		processReclaimer->notifyReclaimableChange();
		prepareImageAllocation(0);
	}
	try
	{
		traceMemoryUsage();
	}
	catch(const std::bad_alloc &)
	{
		std::fputs("[process-memory] image census unavailable: allocation failed\n", stderr);
	}
	retainedAssets.reclaimEvicted([](const auto & asset)
	{
		if(auto image = std::dynamic_pointer_cast<ScalableImageShared>(asset);
			image && (image->preparingImages.load() || image->hasLoadingVariants()))
			return false;
		asset->releaseMemory();
		return true;
	});
}

uint64_t RenderHandler::reclaimProcessMemory(uint64_t requestedBytes)
{
	return reclaimProcessMemory(requestedBytes, true);
}

uint64_t RenderHandler::reclaimProcessMemory(uint64_t requestedBytes, bool includeRecentImages)
{
	assert(std::this_thread::get_id() == ownerThread);
	const auto started = std::chrono::steady_clock::now();
	const auto eligible = [](const std::shared_ptr<ICacheableAsset> & asset)
	{
		auto image = std::dynamic_pointer_cast<ScalableImageShared>(asset);
		return image && !image->permanent && !image->preparingImages.load() && !image->hasLoadingVariants();
	};
	const auto trim = [&eligible](const std::shared_ptr<ICacheableAsset> & asset) -> uint64_t
	{
		if(!eligible(asset))
			return 0;
		auto image = std::static_pointer_cast<ScalableImageShared>(asset);
		const auto before = image->bytesUsed();
		image->releaseMemory();
		const auto after = image->bytesUsed();
		return before > after ? before - after : 0;
	};
	const auto textBytes = GpuResources::get().textCache().reclaimMemory(requestedBytes);
	uint64_t released = textBytes;
	uint64_t ddsBytes = 0;
	if(hdImageLoader && (!requestedBytes || released < requestedBytes))
		ddsBytes = hdImageLoader->reclaimMemory(requestedBytes ? requestedBytes - released : 0);
	released += ddsBytes;
	uint64_t defBytes = 0;
	if(!requestedBytes || released < requestedBytes)
	{
		// Decoded frames own their pixels. Releasing a cache-only DEF does not evict them.
		defBytes = retainedAssets.reclaimForPressure(requestedBytes ? requestedBytes - released : 0,
			[](const auto & asset) { return dynamic_cast<const CDefFile *>(asset.get()) != nullptr; },
			[](const auto &) {});
		released += defBytes;
	}
	const auto beforeImages = released;
	if(!requestedBytes || released < requestedBytes)
		released += retainedAssets.reclaimForPressure(requestedBytes ? requestedBytes - released : 0, eligible, trim, includeRecentImages);
	if(includeRecentImages && (!requestedBytes || released < requestedBytes))
	{
		std::lock_guard lock(imageCacheMutex);
		for(const auto & entry : imageFiles)
		{
			if(auto image = entry.second.lock())
				released += trim(image);
			if(requestedBytes && released >= requestedBytes)
				break;
		}
	}
	const auto imageBytes = released - beforeImages;
	uint64_t audioBytes = 0;
	if(auto * sound = ENGINE ? ENGINE->soundIfInitialized() : nullptr; sound && (!requestedBytes || released < requestedBytes))
		audioBytes = sound->reclaimIdleAudioMemory(requestedBytes ? requestedBytes - released : 0);
	released += audioBytes;
	if(includeRecentImages)
		retainedAssets.reclaimEvicted([](const auto & asset)
		{
			if(auto image = std::dynamic_pointer_cast<ScalableImageShared>(asset);
				image && (image->preparingImages.load() || image->hasLoadingVariants()))
				return false;
			asset->releaseMemory();
			return true;
		});
	const auto textures = GpuResources::get().processPendingTextureDestruction();
	SDLImageScaler::drainDeferredSurfaces();
	size_t allocatorBytes = 0;
#ifdef VCMI_APPLE
	allocatorBytes = malloc_zone_pressure_relief(nullptr, 0);
#endif
	try
	{
		const auto duration = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count();
		logGlobal->info("[process-memory] reclaim requested=%llu logical_released=%llu textures=%llu allocator_released=%llu duration_us=%llu audio_estimated_bytes=%llu text_estimated_bytes=%llu dds_bytes=%llu image_variant_estimated_bytes=%llu def_estimated_bytes=%llu recent_images_eligible=%d",
			static_cast<unsigned long long>(requestedBytes), static_cast<unsigned long long>(released),
			static_cast<unsigned long long>(textures), static_cast<unsigned long long>(allocatorBytes),
			static_cast<unsigned long long>(duration), static_cast<unsigned long long>(audioBytes),
			static_cast<unsigned long long>(textBytes), static_cast<unsigned long long>(ddsBytes),
			static_cast<unsigned long long>(imageBytes), static_cast<unsigned long long>(defBytes), includeRecentImages);
	}
	catch(const std::bad_alloc &)
	{
		std::fputs("[process-memory] reclamation completed; diagnostic formatting unavailable\n", stderr);
	}
	return released;
}

void RenderHandler::prepareImageAllocation(uint64_t bytes, bool requiredAllocation)
{
	if(std::this_thread::get_id() != ownerThread || preloadingPaletteFrames.load())
		return;
	auto & budget = MemoryBudget::instance();
	const auto before = budget.observe();
#ifdef VCMI_IOS
	const auto previous = requiredImageAllocationBytes;
	const auto restore = vstd::makeScopeGuard([&] { requiredImageAllocationBytes = previous; });
	requiredImageAllocationBytes = requiredAllocation ? bytes : 0;
#endif
	const auto released = budget.reclaim(*processReclaimer, bytes, requiredAllocation);
	if(before.pressureWarning && released)
		budget.acknowledgePressureWarning(before.warningEpoch);
	if(released)
	{
		const auto after = budget.observe();
		try
		{
			logGlobal->info("[process-memory] after_reclaim footprint=%llu headroom=%llu limit=%llu reserve=%llu pending=%llu source=%d",
				static_cast<unsigned long long>(after.sample.footprint.bytes.value_or(0)),
				static_cast<unsigned long long>(after.sample.headroom.bytes.value_or(0)),
				static_cast<unsigned long long>(after.calibratedLimitBytes), static_cast<unsigned long long>(after.reserveBytes),
				static_cast<unsigned long long>(after.pendingBytes), static_cast<int>(after.sample.headroom.source));
		}
		catch(const std::bad_alloc &)
		{
			std::fputs("[process-memory] post-reclaim sample formatting unavailable\n", stderr);
		}
	}
}

MemoryBudget::Reservation RenderHandler::reserveImageMemory(uint64_t bytes)
{
	auto & budget = MemoryBudget::instance();
	auto reservation = budget.tryReserve(bytes);
	if(reservation.admission() == MemoryAdmission::Denied)
	{
		if(std::this_thread::get_id() != ownerThread)
			budget.notifyPressureWarning();
		prepareImageAllocation(bytes, false);
		reservation = budget.tryReserve(bytes);
	}
#ifdef VCMI_IOS
	if(reservation.admission() != MemoryAdmission::Granted)
		return {};
#endif
	return reservation;
}

void RenderHandler::traceMemoryUsage()
{
#if defined(VCMI_IOS) || defined(VCMI_MAC)
	const auto now = std::chrono::steady_clock::now();
	static auto lastSample = std::chrono::steady_clock::time_point{};
	if(now - lastSample < std::chrono::seconds(2))
		return;
	lastSample = now;
	loadMemoryTrace::checkpoint(logGlobal, "images.census");
	auto & gpu = GpuResources::get();
	const auto textures = gpu.textureUsage();
	logGlobal->info("[load-memory-textures] registry_live_pixel_bytes=%llu registry_live_count=%llu registry_pending_pixel_bytes=%llu registry_pending_count=%llu upload_scratch_pixel_bytes=%llu",
		static_cast<unsigned long long>(textures.liveBytes), static_cast<unsigned long long>(textures.liveCount),
		static_cast<unsigned long long>(textures.pendingBytes), static_cast<unsigned long long>(textures.pendingCount), static_cast<unsigned long long>(textures.uploadBytes));
	gpu.textCache().traceMemoryUsage();
	if(hdImageLoader)
		hdImageLoader->traceMemoryUsage();
	size_t defCount = 0;
	size_t defBytes = 0;
	{
		std::lock_guard lock(animationCacheMutex);
		for(const auto & entry : animationFiles)
			if(const auto def = entry.second.lock())
			{
				++defCount;
				defBytes += def->bytesUsed();
			}
	}
	logGlobal->info("[load-memory-def] live_files=%zu live_estimated_bytes=%zu", defCount, defBytes);
	if(auto * sound = ENGINE ? dynamic_cast<CSoundHandler *>(ENGINE->soundIfInitialized()) : nullptr)
	{
		const auto audio = sound->memoryStatistics();
		logGlobal->info("[load-memory-audio] cached_pcm_estimated_bytes=%llu cached_chunks=%llu active_pcm_estimated_bytes=%llu active_unique_chunks=%llu active_channels=%llu active_only_pcm_estimated_bytes=%llu retained_only_pcm_estimated_bytes=%llu unique_pcm_estimated_bytes=%llu decode_calls=%llu decoded_pcm_estimated_bytes=%llu decode_us=%llu reclaimed_pcm_estimated_bytes=%llu",
			static_cast<unsigned long long>(audio.cachedPcmBytes), static_cast<unsigned long long>(audio.cachedChunks),
			static_cast<unsigned long long>(audio.activePcmBytes), static_cast<unsigned long long>(audio.activeUniqueChunks),
			static_cast<unsigned long long>(audio.activeChannels), static_cast<unsigned long long>(audio.activeOnlyPcmBytes),
			static_cast<unsigned long long>(audio.retainedOnlyPcmBytes), static_cast<unsigned long long>(audio.uniquePcmBytes),
			static_cast<unsigned long long>(audio.decodeCalls), static_cast<unsigned long long>(audio.decodedPcmBytes),
			static_cast<unsigned long long>(audio.decodeMicros), static_cast<unsigned long long>(audio.reclaimedPcmBytes));
	}
	// Variant storage is stable under the frame's interface lock only when workers do not upscale it.
	if(settings["video"]["asyncUpscaling"].Bool())
	{
		logGlobal->info("[load-memory-images] sample=skipped_async_upscaling");
		return;
	}

	std::vector<std::shared_ptr<ScalableImageShared>> images;
	{
		std::lock_guard lock(imageCacheMutex);
		images.reserve(imageFiles.size());
		for(const auto & entry : imageFiles)
			if(auto image = entry.second.lock())
				images.push_back(std::move(image));
	}
	std::sort(images.begin(), images.end());
	images.erase(std::unique(images.begin(), images.end()), images.end());
	size_t imageBytes = 0;
	size_t imageFloorBytes = 0;
	size_t permanentBytes = 0;
	for(const auto & image : images)
	{
		const size_t bytes = image->bytesUsed();
		imageBytes += bytes;
		if(image->permanent)
		{
			permanentBytes += bytes;
			imageFloorBytes += bytes;
		}
		else
		{
			imageFloorBytes += sizeof(ScalableImageShared);
			const auto & native = image->scaled[1];
			std::array<const ISharedImage *, 4 + std::tuple_size_v<decltype(native.playerColored)>> counted;
			auto next = counted.begin();
			const auto account = [&](const auto & source)
			{
				if(!source || source->isLoading() || std::find(counted.begin(), next, source.get()) != next)
					return;
				*next++ = source.get();
				imageFloorBytes += source->bytesUsed();
			};
			for(const auto * group : {&native.body, &native.shadow, &native.overlay, &native.bodyGrayscale})
				account((*group)[0]);
			for(const auto & source : native.playerColored)
				account(source);
		}
	}

	const auto cache = retainedAssets.memoryUsage();
	logGlobal->info("[load-memory-images] live_images=%llu live_image_bytes=%llu cache_entries=%llu cache_recorded_bytes=%llu cache_measured_bytes=%llu pending_entries=%llu pending_bytes=%llu cache_working_set_bytes=%llu cache_working_set_floor_bytes=%llu live_image_floor_bytes=%llu permanent_image_bytes=%llu",
		static_cast<unsigned long long>(images.size()), static_cast<unsigned long long>(imageBytes),
		static_cast<unsigned long long>(cache.entries), static_cast<unsigned long long>(cache.recordedBytes),
		static_cast<unsigned long long>(cache.measuredBytes), static_cast<unsigned long long>(cache.pendingEntries),
		static_cast<unsigned long long>(cache.pendingBytes), static_cast<unsigned long long>(cache.workingSetBytes),
		static_cast<unsigned long long>(cache.workingSetFloorBytes),
		static_cast<unsigned long long>(imageFloorBytes), static_cast<unsigned long long>(permanentBytes));
#endif
}

RenderHandler::RenderHandler()
	:assetGenerator(std::make_unique<AssetGenerator>())
{
	// On older iPads, optional images may request many scans during a single input event.
#ifdef VCMI_IOS
	constexpr std::chrono::milliseconds reclaimInterval(100);
	constexpr std::chrono::milliseconds lowYieldInterval(500);
#else
	constexpr std::chrono::milliseconds reclaimInterval(0);
	constexpr std::chrono::milliseconds lowYieldInterval(0);
#endif
	processReclaimer = std::make_unique<MemoryReclaimer>([this](uint64_t bytes)
	{
#ifdef VCMI_IOS
		// Sample inside the callback so a system warning delivered during admission can take priority.
		const auto pressure = MemoryBudget::instance().observe();
		const bool systemWarning = pressure.pressureWarning && pressure.systemWarningEpoch > lastScannedSystemWarning;
		bool includeRecentImages = true;
		if(pressure.state == MemorySampleState::Valid && pressure.sample.headroom.bytes)
		{
			const auto headroom = *pressure.sample.headroom.bytes;
			const auto remaining = headroom - std::min(pressure.pendingBytes, headroom);
			const auto available = remaining - std::min(pressure.reserveBytes, remaining);
			includeRecentImages = systemWarning || remaining <= pressure.reserveBytes / 2
				|| requiredImageAllocationBytes > available;
		}
		const auto released = reclaimProcessMemory(bytes, includeRecentImages);
		if(systemWarning)
			lastScannedSystemWarning = pressure.systemWarningEpoch;
		return released;
#else
		return reclaimProcessMemory(bytes);
#endif
	}, reclaimInterval, lowYieldInterval);
	const size_t budget = assetCacheBudget();

	retainedAssets.setBudget(budget);

#ifdef VCMI_IOS
	if(const auto limit = MemoryBudget::instance().observe().calibratedLimitBytes)
	{
		// The labels in an active window use a small fraction of process RAM.
		// Leave room for battle/map art on devices with a measured process limit.
		const auto textBudget = std::min<uint64_t>(limit / 100, 6u * 1024 * 1024);
		GpuResources::get().textCache().setByteLimit(static_cast<size_t>(textBudget));
	}
#endif

	logGlobal->info("Asset cache budget: %d MiB", static_cast<int>(budget / 1024 / 1024));
}

RenderHandler::~RenderHandler()
{
	SDLImageScaler::drainDeferredSurfaces();
}

std::shared_ptr<CDefFile> RenderHandler::getAnimationFile(const AnimationPath & path)
{
	AnimationPath actualPath = boost::starts_with(path.getName(), "SPRITES") ? path : path.addPrefix("SPRITES/");

	{
		std::lock_guard lock(animationCacheMutex);
		auto it = animationFiles.find(actualPath);

		if (it != animationFiles.end())
		{
			auto locked = it->second.lock();
			if (locked)
			{
				retainedAssets.store(actualPath, locked);
				return locked;
			}
		}
	}

	if (!CResourceHandler::get()->existsResource(actualPath))
		return nullptr;

	auto result = std::make_shared<CDefFile>(actualPath);

	auto entries = result->getEntries();
	
	{
		std::lock_guard lock(animationCacheMutex);
		for(const auto& entry : entries)
			for(size_t i = 0; i < entry.second; ++i)
				animationSpriteDefs[actualPath][entry.first][i] = {result->getName(i, entry.first), result->getFrameInfo(i, entry.first)};

		animationFiles[actualPath] = result;
	}

	retainedAssets.store(actualPath, result);
	
	return result;
}

std::pair<std::string, CDefFile::SSpriteDef> RenderHandler::getAnimationSpriteDef(const AnimationPath & path, int frame, int group)
{
	AnimationPath actualPath = boost::starts_with(path.getName(), "SPRITES") ? path : path.addPrefix("SPRITES/");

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

std::shared_ptr<ScalableImageShared> RenderHandler::loadImageImpl(const ImageLocator & locator)
{
	{
		std::lock_guard lock(imageCacheMutex);
		auto it = imageFiles.find(locator);
		if (it != imageFiles.end())
		{
			auto locked = it->second.lock();
			if (locked)
			{
				retainedAssets.store(locator, locked);
				return locked;
			}
		}
	}

	prepareImageAllocation(0);
	auto sdlImage = loadImageFromFileUncached(locator);
	auto scaledImage = std::make_shared<ScalableImageShared>(locator, sdlImage);

	storeCachedImage(locator, scaledImage);
	return scaledImage;
}

std::shared_ptr<ISharedImage> RenderHandler::loadImageFromFileUncached(const ImageLocator & locator)
{
	if(locator.image)
	{
		auto imagePath = *locator.image;
		auto imagePathSprites = imagePath.addPrefix("SPRITES/");
		auto imagePathData = imagePath.addPrefix("DATA/");

		if(CResourceHandler::get()->existsResource(imagePathSprites))
			return std::make_shared<SDLImageShared>(imagePathSprites);

		if(CResourceHandler::get()->existsResource(imagePathData))
			return std::make_shared<SDLImageShared>(imagePathData);

		if(CResourceHandler::get()->existsResource(imagePath))
			return std::make_shared<SDLImageShared>(imagePath);

		auto generated = assetGenerator->generateImage(imagePath);
		if (generated)
		{
			generated->setAsyncUpscale(false); // do not async upscale base image for generated images -> fixes #6201
			return generated;
		}

		logGlobal->error("Failed to load image '%s'", locator.image->getOriginalName().c_str());
		return std::make_shared<SDLImageShared>(ImagePath::builtin("DEFAULT"));
	}

	if(locator.defFile)
	{
		auto defFile = getAnimationFile(*locator.defFile);
		if(defFile && defFile->hasFrame(locator.defFrame, locator.defGroup))
		{
			auto img = std::make_shared<SDLImageShared>(defFile.get(), *locator.defFile, locator.defFrame, locator.defGroup);

			auto pathForDefFrame = getAnimationFrameName(*locator.defFile, locator.defFrame, locator.defGroup);
			if(hdImageLoader->exists(pathForDefFrame))
				img->setAsyncUpscale(false); // avoids flickering graphics when hd textures are enabled

			return img;
		}
		else
		{
			logGlobal->error("Frame %d in group %d not found in file: %s", 
				locator.defFrame, locator.defGroup, locator.defFile->getName().c_str());
			return std::make_shared<SDLImageShared>(ImagePath::builtin("DEFAULT"));
		}
	}

	throw std::runtime_error("Invalid image locator received!");
}

void RenderHandler::preloadPaletteShiftedFrames()
{
	preloadingPaletteFrames = true;
	auto preloadGuard = vstd::makeScopeGuard([this] { preloadingPaletteFrames = false; });
	const auto & tiles = assetGenerator->getPaletteShiftedFrames();
	std::vector<std::vector<std::shared_ptr<ScalableImageShared>>> loaded(tiles.size());

	// One task takes all frames of a tile: those are drawn from the same source image, which can't be used by several threads at once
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

void RenderHandler::imageDrawn(const SharedImageLocator & locator, const std::shared_ptr<ScalableImageShared> & image)
{
	retainedAssets.markDrawn(locator, image);
}

void RenderHandler::storeCachedImage(const SharedImageLocator & locator, std::shared_ptr<ScalableImageShared> image)
{
	{
		std::lock_guard lock(imageCacheMutex);
		imageFiles[locator] = image;
	}
	retainedAssets.store(locator, image);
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
	bool isShadow = locator.layer == EImageBlitMode::ONLY_SHADOW_HIDE_SELECTION || locator.layer == EImageBlitMode::ONLY_SHADOW_HIDE_FLAG_COLOR;
	bool isOverlay = locator.layer == EImageBlitMode::ONLY_FLAG_COLOR || locator.layer == EImageBlitMode::ONLY_SELECTION;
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
	{
		if((!isOverlay || !isShadow) || overlay || shadow)
			img = hdImageLoader->getImage(imagePathOriginal, defFullSize, defMargins, shadow, overlay);
	}
	if(!img && CResourceHandler::get()->existsResource(imagePath))
		img = std::make_shared<SDLImageShared>(imagePath, optimizeImage);
	if(!img && locator.scalingFactor == 1)
		img = std::dynamic_pointer_cast<SDLImageShared>(assetGenerator->generateImage(imagePath));

	if(img)
	{
		MemoryBudget::Reservation generationReservation;
		uint64_t generationBytes = 0;
		if((isShadow && generateShadow) || (isOverlay && generateOverlay))
		{
			generationBytes = generatedImageAllocationPeak(img->contentRect().dimensions());
			if(locator.scalingFactor > 1)
			{
				generationReservation = reserveImageMemory(generationBytes);
				if(generationReservation.admission() == MemoryAdmission::Denied)
					throw MemoryAllocationDeferred(generationBytes);
			}
			else
				prepareImageAllocation(generationBytes);
		}
		try
		{
			if(isShadow && generateShadow)
				img = img->drawShadow((*locator.generateShadow) == SharedImageLocator::ShadowMode::SHADOW_SHEAR);
			if(img && isOverlay && generateOverlay && (*locator.generateOverlay) == SharedImageLocator::OverlayMode::OVERLAY_OUTLINE)
				img = img->drawOutline(Colors::WHITE, 1);
		}
		catch(const std::runtime_error & error)
		{
			logGlobal->error("Image generation allocation deferred: %s", error.what());
			MemoryBudget::instance().notifyPressureWarning();
			throw MemoryAllocationDeferred(generationBytes);
		}

		if(img && locator.scalingFactor == 1)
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

			layout[group][index] = ImageLocator(entry, EImageBlitMode::SIMPLE);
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
	animationFiles.clear();
	animationLayouts.clear();
	animationLayoutModes.clear();
	animationLayoutVariants.clear();
	imageFiles.clear();
	retainedAssets.clear();
	fonts.clear();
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
