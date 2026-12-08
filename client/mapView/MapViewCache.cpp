/*
 * MapViewCache.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "MapViewCache.h"

#include "IMapRendererContext.h"
#include "MapRenderer.h"
#include "MapViewModel.h"

#include "render/CAnimation.h"
#include "render/CanvasImage.h"
#include "render/Canvas.h"
#include "render/IImage.h"
#include "render/IFont.h"
#include "render/IRenderHandler.h"
#include "render/Graphics.h"
#include "../ios/MotionRasterProfile.h"

#include "../GameEngine.h"
#include "render/IScreenHandler.h"
#include "../widgets/TextControls.h"

#include "../../lib/filesystem/PngStripWriter.h"
#include "../../lib/int3.h"

#include <cstdio>

namespace
{
Canvas createMotionRasterCanvas(const Point & size)
{
#ifdef VCMI_SDL3
	if (ENGINE->screenHandler().isGpuRenderingEnabled())
		return ENGINE->screenHandler().createNativeOffscreenCanvas(size);
#endif
	return Canvas(size, CanvasScalingPolicy::IGNORE);
}
}

MapViewCache::~MapViewCache()
{
	// the canvases go with this object, so nothing may be left pointing at them
	ENGINE->screenHandler().clearPresentedCanvas(GpuRenderLayer::MAP);
}

MapViewCache::MapViewCache(const std::shared_ptr<MapViewModel> & model, bool useGpuLayer)
	: model(model)
	, useGpuLayer(useGpuLayer)
	, cachedLevel(0)
	, overlayWasVisible(false)
	, motionRasterEnabled(usesCalibratedMotionRaster())
	, iconsStorage(ENGINE->renderHandler().loadAnimation(AnimationPath::builtin("VwSymbol"), EImageBlitMode::COLORKEY))
{
	Point visibleSize = model->getTilesVisibleDimensions();
	terrainChecksum.resize(boost::extents[visibleSize.x][visibleSize.y]);
	tilesUpToDate.resize(boost::extents[visibleSize.x][visibleSize.y]);
}

std::unique_ptr<Canvas> MapViewCache::createCanvas(const Point & size) const
{
	// a view drawn into the software screen cannot read from a GPU-backed cache
	if(canvasesOnGpu)
		return std::make_unique<Canvas>(ENGINE->screenHandler().createOffscreenCanvas(size));

	return std::make_unique<Canvas>(size, CanvasScalingPolicy::AUTO);
}

void MapViewCache::ensureCanvases()
{
	if(!mapRenderer)
		mapRenderer = std::make_unique<MapRenderer>();

	const bool useGpu = useGpuLayer && ENGINE->screenHandler().isGpuRenderingEnabled();

	// On the GPU the cache normally keeps its tiles unscaled and scales them while blitting,
	// which spares the per-tile render target the scaling used to go through. But that texture
	// follows the number of visible tiles, which on a fully zoomed out Giant map can ask for
	// more pixels than the driver allows - so it falls back to the bounded, ready-scaled size,
	// same as the non-GPU path, rather than risk an oversized render target.
	const Point nativeSizeDimensions = model->getTilesVisibleDimensions() * model->getCacheTileSize();
	const int maxCanvasSize = ENGINE->screenHandler().maxOffscreenCanvasSize();
	const bool nativeSizeFits = nativeSizeDimensions.x <= maxCanvasSize && nativeSizeDimensions.y <= maxCanvasSize;
	const bool cacheAtNativeSize = useGpu && nativeSizeFits;

	model->setCacheAtNativeSize(cacheAtNativeSize);

	const Point cacheDimensions = model->getCacheDimensionsPixels();
	const int scaling = ENGINE->screenHandler().getScalingFactor();

	// The native cache follows the visible tile count; the ready-scaled cache follows the window.
	// Both must be recreated if their configured size changes (including a display resize).
	const bool dimensionsStale = terrain && (cachedCanvasDimensions != cacheDimensions || cachedCanvasScaling != scaling);
	const bool configurationChanged = terrain
		&& (canvasesOnGpu != useGpu || cachedAtNativeSize != cacheAtNativeSize || dimensionsStale);

	if(terrain && intermediate && (!motionRasterEnabled || motionIntermediate)
		&& canvasesOnGpu == useGpu && cachedAtNativeSize == cacheAtNativeSize && !dimensionsStale)
		return;

	// Must run on the rendering thread: this object is constructed while handling a
	// netpack, and creating a texture there would move the GL context off the GUI thread
	// what the screen handler was told to draw refers to the canvas about to be replaced
	ENGINE->screenHandler().clearPresentedCanvas(GpuRenderLayer::MAP);

	canvasesOnGpu = useGpu;
	cachedAtNativeSize = cacheAtNativeSize;
	cachedCanvasDimensions = cacheDimensions;
	cachedCanvasScaling = scaling;
	if(configurationChanged)
	{
		terrain.reset();
		intermediate.reset();
	}

	if(!intermediate)
		intermediate = createCanvas(MapViewModel::getNativeTileSize());
	motionIntermediate.reset();
	motionRasterAvailable = false;
	if (motionRasterEnabled)
	{
		motionIntermediate = std::make_unique<Canvas>(createMotionRasterCanvas(MapViewModel::getNativeTileSize()));
		motionRasterAvailable = !canvasesOnGpu || motionIntermediate->isRenderTarget();
	}
	if(!terrain)
		terrain = createCanvas(cacheDimensions);
	if(terrainTransition && cachedTransitionDimensions != model->getPixelsVisibleDimensions())
		terrainTransition.reset();

	// the new canvases are empty, so nothing cached about the old ones still holds
	std::fill_n(terrainChecksum.data(), terrainChecksum.num_elements(), TileChecksum{});
	std::fill_n(tilesUpToDate.data(), tilesUpToDate.num_elements(), false);
}

void MapViewCache::ensureTransitionCanvas()
{
	const Point dimensions = model->getPixelsVisibleDimensions();
	if(!terrainTransition || cachedTransitionDimensions != dimensions)
	{
		terrainTransition = createCanvas(dimensions);
		cachedTransitionDimensions = dimensions;
	}
}

bool MapViewCache::isBackdropInvalidated() const
{
	const bool useGpu = useGpuLayer && ENGINE->screenHandler().isGpuRenderingEnabled();
	return !terrain || cachedCanvasDimensions != model->getCacheDimensionsPixels()
		|| cachedCanvasScaling != ENGINE->screenHandler().getScalingFactor() || canvasesOnGpu != useGpu
		|| cachedPosition != model->getMapViewCenter() || cachedSize != model->getSingleTileSize()
		|| cachedLevel != model->getLevel();
}

namespace
{
uint64_t estimateCanvasBytes(const std::unique_ptr<Canvas> & canvas)
{
	if(!canvas)
		return 0;

	const auto area = canvas->getRenderArea();
	return static_cast<uint64_t>(std::max(0, area.w)) * static_cast<uint64_t>(std::max(0, area.h)) * 4;
}
}

void MapViewCache::suspendForBattle(bool preserveTransitionSnapshot)
{
	assert(ENGINE->amIGuiThread());
	if(suspendedForBattle)
		return;
	if(!hasPublishedMapFrame || !terrain)
	{
		try
		{
			logGlobal->info("[map-view-memory] stage=suspend skipped=no-published-map-frame");
		}
		catch(const std::bad_alloc &)
		{
			std::fputs("[map-view-memory] suspend skipped before first map frame\n", stderr);
		}
		return;
	}

	const uint64_t terrainBytes = estimateCanvasBytes(terrain);
	const uint64_t transitionBytes = preserveTransitionSnapshot ? 0 : estimateCanvasBytes(terrainTransition);
	const uint64_t intermediateBytes = estimateCanvasBytes(intermediate);
	const uint64_t motionBytes = estimateCanvasBytes(motionIntermediate);
	const uint64_t estimatedBytes = transitionBytes + intermediateBytes + motionBytes;
	const size_t rendererAssetHandles = mapRenderer ? mapRenderer->cachedAssetHandleCount() : 0;
	size_t readyTileSlots = 0;
	for(size_t x = 0; x < tilesUpToDate.shape()[0]; ++x)
		for(size_t y = 0; y < tilesUpToDate.shape()[1]; ++y)
			readyTileSlots += static_cast<size_t>(tilesUpToDate[x][y]);
	const size_t tileSlots = tilesUpToDate.num_elements();

	// The screen may keep a borrowed pointer to terrain, and a battle window can leave map edges
	// visible. Retain the last composed terrain and GPU layer until the map is shown again.
	intermediate.reset();
	motionIntermediate.reset();
	mapRenderer.reset();
	if(!preserveTransitionSnapshot)
		terrainTransition.reset();
	uint64_t processCacheReclaimed = 0;
	if(estimatedBytes)
	{
		try
		{
			processCacheReclaimed = ENGINE->renderHandler().reclaimProcessMemory(estimatedBytes);
		}
		catch(const std::bad_alloc &)
		{
			std::fputs("[map-view-memory] process-cache reclaim diagnostic/allocation failed\n", stderr);
		}
	}

	motionRaster.reset();
	motionRasterAvailable = false;
	invalidateRasterQuality();
	suspendedForBattle = true;

	try
	{
		logGlobal->info("[map-view-memory] stage=suspend canvas_release_estimate_rgba_bytes=%llu terrain_retained_estimate_rgba_bytes=%llu transition_release_estimate_rgba_bytes=%llu intermediate_release_estimate_rgba_bytes=%llu motion_release_estimate_rgba_bytes=%llu process_cache_reclaim_requested_bytes=%llu process_cache_logical_released_bytes=%llu transition_preserved=%d renderer_asset_owner_handles_before_drop=%llu tile_cache_slots=%llu tile_cache_ready_slots=%llu terrain_canvas_gpu_backed=%d published_map_frame_retained=1",
			static_cast<unsigned long long>(estimatedBytes), static_cast<unsigned long long>(terrainBytes),
			static_cast<unsigned long long>(preserveTransitionSnapshot ? 0 : transitionBytes),
			static_cast<unsigned long long>(intermediateBytes), static_cast<unsigned long long>(motionBytes),
			static_cast<unsigned long long>(estimatedBytes), static_cast<unsigned long long>(processCacheReclaimed),
			static_cast<int>(preserveTransitionSnapshot), static_cast<unsigned long long>(rendererAssetHandles),
			static_cast<unsigned long long>(tileSlots), static_cast<unsigned long long>(readyTileSlots), static_cast<int>(canvasesOnGpu));
	}
	catch(const std::bad_alloc &)
	{
		std::fputs("[map-view-memory] stage=suspend diagnostic formatting unavailable\n", stderr);
	}
}

void MapViewCache::resumeFromBattle(bool transitionActive, const char * reason)
{
	assert(ENGINE->amIGuiThread());
	if(!suspendedForBattle)
		return;

	if(!transitionActive || (terrainTransition && cachedTransitionDimensions != model->getPixelsVisibleDimensions()))
		terrainTransition.reset();
	suspendedForBattle = false;
	invalidateRasterQuality();

	try
	{
		logGlobal->info("[map-view-memory] stage=resume reason=%s transition_snapshot_estimate_rgba_bytes=%llu full_redraw_required=1",
			reason, static_cast<unsigned long long>(estimateCanvasBytes(terrainTransition)));
	}
	catch(const std::bad_alloc &)
	{
		std::fputs("[map-view-memory] stage=resume diagnostic formatting unavailable\n", stderr);
	}
}

void MapViewCache::invalidateRasterQuality()
{
	std::fill_n(terrainChecksum.data(), terrainChecksum.num_elements(), TileChecksum{});
	std::fill_n(tilesUpToDate.data(), tilesUpToDate.num_elements(), false);
	updatedThisFrame = false;
}

Canvas MapViewCache::getTile(const int3 & coordinates)
{
	return Canvas(*terrain, model->getCacheTileArea(coordinates));
}

std::shared_ptr<IImage> MapViewCache::getOverlayImageForTile(const std::shared_ptr<IMapRendererContext> & context, const int3 & coordinates)
{
	size_t imageIndex = context->overlayImageIndex(coordinates);

	if(imageIndex < iconsStorage->size())
		return iconsStorage->getImage(imageIndex);
	return nullptr;
}

size_t MapViewCache::invalidateTiles(const int3 * tiles, size_t count)
{
	if(!terrainChecksum.shape()[0] || !terrainChecksum.shape()[1])
		return 0;

	size_t invalidated = 0;
	for(size_t i = 0; i < count; ++i)
	{
		const auto & tile = tiles[i];
		if(tile.z != cachedLevel)
			continue;

		const size_t cacheX = (terrainChecksum.shape()[0] + tile.x) % terrainChecksum.shape()[0];
		const size_t cacheY = (terrainChecksum.shape()[1] + tile.y) % terrainChecksum.shape()[1];
		auto & entry = terrainChecksum[cacheX][cacheY];

		// The cache wraps around when the map window scrolls. A stale coordinate may
		// share the slot with a different tile, so only invalidate the matching tile.
		if(entry.tileX != tile.x || entry.tileY != tile.y)
			continue;

		entry = TileChecksum{};
		tilesUpToDate[cacheX][cacheY] = false;
		++invalidated;
	}

	if(invalidated > 0)
		updatedThisFrame = false;
	return invalidated;
}

/// Terrain animation is unstaggered, so every animated tile goes dirty on the same frame. Drawing
/// them all at once overruns the frame, so the burst is spread over this many frames.
static constexpr int animationCatchUpFrames = 4;

/// Smallest share a frame redraws. The share follows the number of dirty tiles, so it only grows
/// past this when a step dirties more than the old fixed cap could serve before the next one.
static constexpr int animationRedrawShareMinimum = 64;

/// Indices of the terrain and river components of MapRenderer::getTileChecksum()
static constexpr size_t terrainChecksumIndex = 1;
static constexpr size_t riverChecksumIndex = 2;

/// Whether the two checksums differ in nothing but the terrain animation
static bool differsOnlyInTerrainAnimation(const std::array<uint8_t, 8> & before, const std::array<uint8_t, 8> & after)
{
	for(size_t i = 0; i < before.size(); ++i)
		if(before[i] != after[i] && i != terrainChecksumIndex && i != riverChecksumIndex)
			return false;

	return true;
}

void MapViewCache::updateTile(const std::shared_ptr<IMapRendererContext> & context, const int3 & coordinates)
{
	int cacheX = (terrainChecksum.shape()[0] + coordinates.x) % terrainChecksum.shape()[0];
	int cacheY = (terrainChecksum.shape()[1] + coordinates.y) % terrainChecksum.shape()[1];

	auto & oldCacheEntry = terrainChecksum[cacheX][cacheY];
	TileChecksum newCacheEntry;

	newCacheEntry.tileX = coordinates.x;
	newCacheEntry.tileY = coordinates.y;
	newCacheEntry.checksum = mapRenderer->getTileChecksum(*context, coordinates);

	const auto now = std::chrono::steady_clock::now();
	const bool retryPlaceholder = oldCacheEntry.placeholderRetryDue(now);
	if(cachedLevel == coordinates.z && oldCacheEntry == newCacheEntry && !context->tileAnimated(coordinates) && !retryPlaceholder)
		return;

	// only an animation step may wait - a scrolled-in or genuinely changed tile is drawn now
	const bool holdsSameTile = oldCacheEntry.tileX == coordinates.x && oldCacheEntry.tileY == coordinates.y;
	const bool animationOnly = cachedLevel == coordinates.z && holdsSameTile
		&& !retryPlaceholder
		&& !context->tileAnimated(coordinates)
		&& differsOnlyInTerrainAnimation(oldCacheEntry.checksum, newCacheEntry.checksum);

	if(animationOnly)
	{
		++animatedTilesDirty;

		if(animatedTilesRedrawn >= animatedTileRedrawBudget)
			return;

		++animatedTilesRedrawn;
	}

	Canvas target = getTile(coordinates);

	const auto placeholdersBefore = ENGINE->renderHandler().getPlaceholderDrawCount();

	MapMotionRaster::paintTile(target, *intermediate, motionRaster.active() ? motionIntermediate.get() : nullptr,
		model->getCacheTileSize(), [&](Canvas & canvas) { mapRenderer->renderTile(*context, canvas, coordinates, true); });

	if(context->filterGrayscale())
		target.applyGrayscale();

	// A stand-in stays cached between bounded retries, even while admission is denied.
	const auto placeholdersAfter = ENGINE->renderHandler().getPlaceholderDrawCount();
	const bool usedPlaceholder = placeholdersAfter.total != placeholdersBefore.total;
	const bool memoryDeferred = placeholdersAfter.memoryDeferred != placeholdersBefore.memoryDeferred;

	oldCacheEntry = usedPlaceholder && !memoryDeferred ? TileChecksum{} : newCacheEntry;
	if(memoryDeferred)
		oldCacheEntry.placeholderRetryAt = now + std::chrono::milliseconds(250);
	tilesUpToDate[cacheX][cacheY] = false;
}

void MapViewCache::setViewMotion(bool activeFrame, bool animationMoving, bool holdBetweenSteps)
{
	const bool enabled = motionRasterEnabled && motionRasterAvailable && activeFrame
		&& ENGINE->screenHandler().getScalingFactor() > 1;
	if (motionRaster.update(enabled, animationMoving, std::chrono::steady_clock::now(), holdBetweenSteps))
	{
		invalidateRasterQuality();
		logGlobal->debug("[map-raster] reduced=%d animation=%d enemy_turn=%d",
			motionRaster.active(), animationMoving, holdBetweenSteps);
	}
}

void MapViewCache::update(const std::shared_ptr<IMapRendererContext> & context)
{
	if(suspendedForBattle)
		return;

	ensureCanvases();

	Rect dimensions = model->getTilesTotalRect();
	bool mapResized = cachedSize != model->getSingleTileSize();

	if(mapResized || dimensions.w != terrainChecksum.shape()[0] || dimensions.h != terrainChecksum.shape()[1])
	{
		boost::multi_array<TileChecksum, 2> newCache;
		newCache.resize(boost::extents[dimensions.w][dimensions.h]);
		terrainChecksum.resize(boost::extents[dimensions.w][dimensions.h]);
		terrainChecksum = newCache;
	}

	if(mapResized || dimensions.w != tilesUpToDate.shape()[0] || dimensions.h != tilesUpToDate.shape()[1])
	{
		boost::multi_array<bool, 2> newCache;
		newCache.resize(boost::extents[dimensions.w][dimensions.h]);
		tilesUpToDate.resize(boost::extents[dimensions.w][dimensions.h]);
		tilesUpToDate = newCache;
	}

	// Refresh whatever the renderer can resolve once instead of per tile
	mapRenderer->prepareFrame(*context);

	const int share = std::max(animationRedrawShareMinimum, (animatedTilesDirtyBefore + animationCatchUpFrames - 1) / animationCatchUpFrames);

	// within a burst the share may only grow - the dirty count falls as tiles are drawn
	animatedTileRedrawBudget = drainingAnimationBurst ? std::max(animatedTileRedrawBudget, share) : share;
	animatedTilesRedrawn = 0;
	animatedTilesDirty = 0;

	for(int y = dimensions.top(); y < dimensions.bottom(); ++y)
		for(int x = dimensions.left(); x < dimensions.right(); ++x)
			updateTile(context, {x, y, model->getLevel()});

	drainingAnimationBurst = animatedTilesDirty > animatedTilesRedrawn;
	animatedTilesDirtyBefore = animatedTilesDirty;

	cachedSize = model->getSingleTileSize();
	cachedLevel = model->getLevel();
	updatedTilesRect = dimensions;
	updatedThisFrame = true;
}

bool MapViewCache::isUpdatedThisFrame() const
{
	return updatedThisFrame
		&& updatedTilesRect == model->getTilesTotalRect()
		&& cachedSize == model->getSingleTileSize()
		&& cachedLevel == model->getLevel();
}

void MapViewCache::forEachCachedBand(const std::function<void(const Rect &, const Point &, const Point &)> & visit) const
{
	const Rect tilesRect = model->getTilesTotalRect();
	const Point tileSize = model->getSingleTileSize();
	const Point cacheTileSize = model->getCacheTileSize();
	const int width = tilesRect.w;
	const int height = tilesRect.h;

	if(width <= 0 || height <= 0)
		return;

	// Screen position of the tile in the top left corner of the visible window, always within
	// one tile of the origin since the view may be scrolled by a fraction of a tile.
	const Point origin = model->getTargetTileArea(int3(tilesRect.x, tilesRect.y, model->getLevel())).topLeft();

	// Position of that same tile inside the cache, which stores tiles wrapped around
	// on both axes (tile x lives at slot x modulo width).
	const int firstSlotX = ((tilesRect.x % width) + width) % width;
	const int firstSlotY = ((tilesRect.y % height) + height) % height;

	// Because of the wrapping the visible window is split into at most two bands per axis - so
	// at most four rectangles, each contiguous both in the cache and on screen.
	const std::array<std::pair<int, int>, 2> columns = {{ // {first slot, slot count}
		{firstSlotX, width - firstSlotX},
		{0, firstSlotX}
	}};
	const std::array<std::pair<int, int>, 2> rows = {{
		{firstSlotY, height - firstSlotY},
		{0, firstSlotY}
	}};

	int offsetX = 0;
	for(const auto & column : columns)
	{
		int offsetY = 0;
		for(const auto & row : rows)
		{
			if(column.second > 0 && row.second > 0)
			{
				Rect cacheArea(
					column.first * cacheTileSize.x,
					row.first * cacheTileSize.y,
					column.second * cacheTileSize.x,
					row.second * cacheTileSize.y);

				Point targetPosition = origin + Point(offsetX * tileSize.x, offsetY * tileSize.y);
				Point targetSize(column.second * tileSize.x, row.second * tileSize.y);

				visit(cacheArea, targetPosition, targetSize);
			}
			offsetY += row.second;
		}
		offsetX += column.second;
	}
}

void MapViewCache::renderCachedTiles(Canvas & target)
{
	const Point tileSize = model->getSingleTileSize();
	const Point cacheTileSize = model->getCacheTileSize();

	forEachCachedBand([&](const Rect & cacheArea, const Point & targetPosition, const Point & targetSize)
	{
		if(cacheTileSize == tileSize)
			target.draw(Canvas(*terrain, cacheArea), targetPosition);
		else
			target.drawScaled(Canvas(*terrain, cacheArea), targetPosition, targetSize);
	});
}

void MapViewCache::present(const Rect & targetArea)
{
	ensureCanvases();

	// The cache is handed over rather than copied here: reading this render target in the middle
	// of a frame makes a tiling GPU resolve it right then, which on some Android drivers stalls
	// every process on the device. Drawn while the frame is composed, the same read is free.
	const int scaling = ENGINE->screenHandler().getScalingFactor();
	std::vector<PresentedRegion> regions;

	forEachCachedBand([&](const Rect & cacheArea, const Point & targetPosition, const Point & targetSize)
	{
		// The cache canvas holds its pixels at the scaling factor, so the region inside its
		// texture is not the logical rectangle. Letting the canvas work it out keeps this
		// identical to what the blit into a layer would have read.
		const Canvas band(*terrain, cacheArea);

		regions.push_back({band.getRenderArea(), Rect(targetArea.topLeft() + targetPosition * scaling, targetSize * scaling)});
	});

	ENGINE->screenHandler().presentFromCanvas(GpuRenderLayer::MAP, *terrain, regions);
	hasPublishedMapFrame = true;

	// the whole window was handed over, so nothing is waiting to be drawn from the cache
	std::fill_n(tilesUpToDate.data(), tilesUpToDate.num_elements(), true);

	cachedPosition = model->getMapViewCenter();
	overlayWasVisible = false;
	updatedThisFrame = false;
}

bool MapViewCache::needsOwnLayer(const std::shared_ptr<IMapRendererContext> & context) const
{
	return context->showImageOverlay() || context->showTextOverlay() || !vstd::isAlmostZero(context->viewTransitionProgress());
}

void MapViewCache::render(const std::shared_ptr<IMapRendererContext> & context, Canvas & target, bool fullRedraw)
{
	if(suspendedForBattle && isBackdropInvalidated())
	{
		resumeFromBattle(false, "backdrop-invalidated");
		update(context);
	}

	if(!suspendedForBattle)
		ensureCanvases();

	bool mapMoved = (cachedPosition != model->getMapViewCenter());
	bool textOverlayVisible = context->showTextOverlay();
	bool overlayVisible = context->showImageOverlay() || textOverlayVisible;
	bool overlayVisibilityChanged = overlayVisible != overlayWasVisible;
	// redraw text overlay backgrounds; track dirty overlay tiles if this becomes expensive.
	bool lazyUpdate = !suspendedForBattle && !textOverlayVisible && !overlayVisibilityChanged && !mapMoved && !fullRedraw && vstd::isAlmostZero(context->viewTransitionProgress());

	Rect dimensions = model->getTilesTotalRect();

	if(lazyUpdate)
	{
		// Only the handful of tiles that actually changed need repainting
		for(int y = dimensions.top(); y < dimensions.bottom(); ++y)
		{
			for(int x = dimensions.left(); x < dimensions.right(); ++x)
			{
				int cacheX = (terrainChecksum.shape()[0] + x) % terrainChecksum.shape()[0];
				int cacheY = (terrainChecksum.shape()[1] + y) % terrainChecksum.shape()[1];
				int3 tile(x, y, model->getLevel());

				if(tilesUpToDate[cacheX][cacheY])
					continue;

				Canvas source = getTile(tile);
				Rect targetRect = model->getTargetTileArea(tile);

				if(model->getCacheTileSize() == model->getSingleTileSize())
					target.draw(source, targetRect.topLeft());
				else
					target.drawScaled(source, targetRect.topLeft(), targetRect.dimensions());

				if (!fullRedraw)
					tilesUpToDate[cacheX][cacheY] = true;
			}
		}
	}
	else
	{
		// Every tile has to be repainted - copy the whole cached window at once
		// instead of issuing one blit per tile.
		renderCachedTiles(target);

		if (!fullRedraw)
			std::fill_n(tilesUpToDate.data(), tilesUpToDate.num_elements(), true);
	}

	if(context->showImageOverlay())
	{
		for(int y = dimensions.top(); y < dimensions.bottom(); ++y)
		{
			for(int x = dimensions.left(); x < dimensions.right(); ++x)
			{
				int3 tile(x, y, model->getLevel());
				auto overlay = getOverlayImageForTile(context, tile);

				if(overlay)
				{
					Rect targetRect = model->getTargetTileArea(tile);
					Point position = targetRect.center() - overlay->dimensions() / 2;
					target.draw(overlay, position);
				}
			}
		}
	}

	if(textOverlayVisible)
	{
		const auto & font = ENGINE->renderHandler().loadFont(FONT_TINY);

		for(int y = dimensions.top(); y < dimensions.bottom(); ++y)
		{
			for(int x = dimensions.left(); x < dimensions.right(); ++x)
			{
				int3 tile(x, y, model->getLevel());
				auto overlay = context->overlayText(tile);

				if(!overlay.text.empty())
				{
					Rect targetRect = model->getTargetTileArea(tile);
					Point position = targetRect.center();
					if (x % 2 == 0)
						position.y += targetRect.h / 4;
					else
						position.y -= targetRect.h / 4;

					Point dimensions(font->getStringWidth(overlay.text), font->getLineHeight());
					Rect textRect = Rect(position - dimensions / 2, dimensions).resize(2);

					target.drawColor(textRect, overlay.color);
					target.drawBorder(textRect, Colors::BRIGHT_YELLOW);
					target.drawText(position, EFonts::FONT_TINY, Colors::BLACK, ETextAlignment::CENTER, overlay.text);
				}
			}
		}
	}

	if(terrainTransition && !vstd::isAlmostZero(context->viewTransitionProgress()))
		target.drawTransparent(*terrainTransition, Point(0, 0), 1.0 - context->viewTransitionProgress());

	cachedPosition = model->getMapViewCenter();
	overlayWasVisible = overlayVisible;
	updatedThisFrame = false;
	hasPublishedMapFrame = true;
}

void MapViewCache::exportMapLevel(const std::shared_ptr<IMapRendererContext> & context, int level, const boost::filesystem::path & path)
{
	if(suspendedForBattle)
		return;

	const int3 mapSize = context->getMapSize();
	const Point tileSize = MapViewModel::getNativeTileSize();

	// rendered and written a few rows of tiles at a time, the whole map is too big for memory
	constexpr int stripHeight = 8;

	PngStripWriter writer(path, mapSize.x * tileSize.x, mapSize.y * tileSize.y);
	std::vector<uint8_t> pixels;

	mapRenderer->prepareFrame(*context);

	for(int stripY = 0; stripY < mapSize.y; stripY += stripHeight)
	{
		const int rows = std::min(stripHeight, mapSize.y - stripY);

		// ignores the screen scaling, which would multiply the size of an already huge image
		CanvasImage image(Point(mapSize.x, rows) * tileSize, CanvasScalingPolicy::IGNORE);
		Canvas target = image.getCanvas();

		for(int y = 0; y < rows; ++y)
		{
			for(int x = 0; x < mapSize.x; ++x)
			{
				Canvas tile(target, Rect(Point(x, y) * tileSize, tileSize));
				mapRenderer->renderTile(*context, tile, int3(x, stripY + y, level), false);
			}
		}

		if(context->filterGrayscale())
			target.applyGrayscale();

		image.readPixelsRGBA(pixels);
		writer.writeRows(pixels.data(), rows * tileSize.y);
	}
	writer.finish();
}

void MapViewCache::createTransitionSnapshot(const std::shared_ptr<IMapRendererContext> & context)
{
	if(suspendedForBattle)
		return;

	if (motionRaster.reset())
		invalidateRasterQuality();
	update(context);
	ensureTransitionCanvas();
	render(context, *terrainTransition, true);
}
