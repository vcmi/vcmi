/*
 * ScalableImage.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "ScalableImage.h"

#include "SDLImage.h"
#include "SDL_Extensions.h"

#include "GameEngine.h"

#include "render/ColorFilter.h"
#include "render/Colors.h"
#include "render/Graphics.h"
#include "render/IRenderHandler.h"
#include "RenderHandler.h"
#include "IScreenHandler.h"
#include "CanvasImage.h"

#include "lib/constants/EntityIdentifiers.h"
#include "lib/memory/MemoryBudget.h"
#include "lib/ScopeGuard.h"

#include <tbb/parallel_invoke.h>

#include <SDL3/SDL_surface.h>

//First 8 colors in def palette used for transparency
static constexpr std::array<SDL_Color, 8> sourcePalette = {{
	{0,   255, 255, SDL_ALPHA_OPAQUE},
	{255, 150, 255, SDL_ALPHA_OPAQUE},
	{255, 100, 255, SDL_ALPHA_OPAQUE},
	{255, 50,  255, SDL_ALPHA_OPAQUE},
	{255, 0,   255, SDL_ALPHA_OPAQUE},
	{255, 255, 0,   SDL_ALPHA_OPAQUE},
	{180, 0,   255, SDL_ALPHA_OPAQUE},
	{0,   255, 0,   SDL_ALPHA_OPAQUE}
}};

static constexpr std::array<ColorRGBA, 8> targetPalette = {{
	{0, 0, 0, 0  }, // 0 - transparency                  ( used in most images )
	{0, 0, 0, 64 }, // 1 - shadow border                 ( used in battle, adventure map def's )
	{0, 0, 0, 64 }, // 2 - shadow border                 ( used in fog-of-war def's )
	{0, 0, 0, 128}, // 3 - shadow body                   ( used in fog-of-war def's )
	{0, 0, 0, 128}, // 4 - shadow body                   ( used in battle, adventure map def's )
	{0, 0, 0, 0  }, // 5 - selection / owner flag        ( used in battle, adventure map def's )
	{0, 0, 0, 128}, // 6 - shadow body   below selection ( used in battle def's )
	{0, 0, 0, 64 }  // 7 - shadow border below selection ( used in battle def's )
}};

static ui8 mixChannels(ui8 c1, ui8 c2, ui8 a1, ui8 a2)
{
	return c1*a1 / 256 + c2*a2*(255 - a1) / 256 / 256;
}

static ColorRGBA addColors(const ColorRGBA & base, const ColorRGBA & over)
{
	return ColorRGBA(
		mixChannels(over.r, base.r, over.a, base.a),
		mixChannels(over.g, base.g, over.a, base.a),
		mixChannels(over.b, base.b, over.a, base.a),
		static_cast<ui8>(over.a + base.a * (255 - over.a) / 256)
		);
}
static bool colorsSimilar (const SDL_Color & lhs, const SDL_Color & rhs)
{
	// it seems that H3 does not requires exact match to replace colors -> (255, 103, 255) gets interpreted as shadow
	// exact logic is not clear and requires extensive testing with image editing
	// potential reason is that H3 uses 16-bit color format (565 RGB bits), meaning that 3 least significant bits are lost in red and blue component
	static const int threshold = 8;

	int diffR = static_cast<int>(lhs.r) - rhs.r;
	int diffG = static_cast<int>(lhs.g) - rhs.g;
	int diffB = static_cast<int>(lhs.b) - rhs.b;
	int diffA = static_cast<int>(lhs.a) - rhs.a;

	return std::abs(diffR) < threshold && std::abs(diffG) < threshold && std::abs(diffB) < threshold && std::abs(diffA) < threshold;
}

/// Shadow and overlay layers of images without palette (e.g. 32-bit mod sprites) have nothing to hide the body with,
/// so the body is drawn only by the body layer. Indexed images hide it through the palette and need the draw
static bool drawsOnlyExtraLayers(EImageBlitMode layer, const SDL_Palette * palette)
{
	if(palette)
		return false;

	return layer == EImageBlitMode::ONLY_SHADOW_HIDE_FLAG_COLOR
		|| layer == EImageBlitMode::ONLY_SHADOW_HIDE_SELECTION
		|| layer == EImageBlitMode::ONLY_FLAG_COLOR
		|| layer == EImageBlitMode::ONLY_SELECTION;
}

ScalableImageParameters::ScalableImageParameters(const SDL_Palette * originalPalette, EImageBlitMode blitMode)
{
	if (originalPalette)
	{
		std::unique_ptr<SDL_Palette, decltype(&SDL_DestroyPalette)> temporary(SDL_CreatePalette(256), SDL_DestroyPalette);
		if(!temporary)
			throw MemoryAllocationDeferred(256 * sizeof(SDL_Color));
		if(!SDL_SetPaletteColors(temporary.get(), originalPalette->colors, 0, originalPalette->ncolors))
			throw std::runtime_error(SDL_GetError());
		palette = temporary.get();
		preparePalette(originalPalette, blitMode);
		palette = temporary.release();
	}
}

ScalableImageParameters::~ScalableImageParameters()
{
	if (palette)
		SDL_DestroyPalette(palette);
}

void ScalableImageParameters::preparePalette(const SDL_Palette * originalPalette, EImageBlitMode blitMode)
{
	switch(blitMode)
	{
		case EImageBlitMode::ONLY_SHADOW_HIDE_FLAG_COLOR:
		case EImageBlitMode::ONLY_SHADOW_HIDE_SELECTION:
		case EImageBlitMode::ONLY_FLAG_COLOR:
		case EImageBlitMode::ONLY_SELECTION:
			adjustPalette(originalPalette, blitMode, ColorFilter::genAlphaShifter(0), 0);
			break;
		case EImageBlitMode::GRAYSCALE_BODY_HIDE_SELECTION:
			adjustPalette(originalPalette, blitMode, ColorFilter::genMuxerShifter( { 0.299, 0.587, 0.114, 0}, { 0.299, 0.587, 0.114, 0}, { 0.299, 0.587, 0.114, 0}, 1), 0);
			break;

	}

	switch(blitMode)
	{
		case EImageBlitMode::SIMPLE:
		case EImageBlitMode::WITH_SHADOW:
		case EImageBlitMode::ONLY_SHADOW_HIDE_FLAG_COLOR:
		case EImageBlitMode::ONLY_SHADOW_HIDE_SELECTION:
		case EImageBlitMode::WITH_SHADOW_AND_FLAG_COLOR:
		case EImageBlitMode::WITH_SHADOW_AND_SELECTION:
			setShadowTransparency(originalPalette, 1.0);
			break;
		case EImageBlitMode::ONLY_BODY_HIDE_SELECTION:
		case EImageBlitMode::ONLY_BODY_HIDE_FLAG_COLOR:
		case EImageBlitMode::ONLY_BODY_IGNORE_OVERLAY:
		case EImageBlitMode::ONLY_FLAG_COLOR:
		case EImageBlitMode::ONLY_SELECTION:
		case EImageBlitMode::GRAYSCALE_BODY_HIDE_SELECTION:
			setShadowTransparency(originalPalette, 0.0);
			break;
	}

	switch(blitMode)
	{
		case EImageBlitMode::ONLY_FLAG_COLOR:
		case EImageBlitMode::WITH_SHADOW_AND_FLAG_COLOR:
			setOverlayColor(originalPalette, Colors::WHITE_TRUE, false);
			break;
		case EImageBlitMode::ONLY_SELECTION:
		case EImageBlitMode::WITH_SHADOW_AND_SELECTION:
			setOverlayColor(originalPalette, Colors::WHITE_TRUE, true);
			break;
		case EImageBlitMode::ONLY_SHADOW_HIDE_FLAG_COLOR:
		case EImageBlitMode::ONLY_BODY_HIDE_FLAG_COLOR:
			setOverlayColor(originalPalette, Colors::TRANSPARENCY, false);
			break;
		case EImageBlitMode::ONLY_SHADOW_HIDE_SELECTION:
		case EImageBlitMode::ONLY_BODY_HIDE_SELECTION:
		case EImageBlitMode::GRAYSCALE_BODY_HIDE_SELECTION:
			setOverlayColor(originalPalette, Colors::TRANSPARENCY, true);
			break;
	}
}

void ScalableImageParameters::setOverlayColor(const SDL_Palette * originalPalette, const ColorRGBA & color, bool includeShadow)
{
	// SDL_SetPaletteColors, not a direct write to colors[] - it bumps SDL_Palette::version,
	// which is how a cached GPU texture notices this palette changed under it
	SDL_Color overlayColor = CSDL_Ext::toSDL(addColors(targetPalette[5], color));
	SDL_SetPaletteColors(palette, &overlayColor, 5, 1);

	if (includeShadow)
	{
		for (int i : {6,7})
		{
			SDL_Color shadowColor = CSDL_Ext::toSDL(addColors(targetPalette[i], color));
			SDL_SetPaletteColors(palette, &shadowColor, i, 1);
		}
	}
}

void ScalableImageParameters::shiftPalette(const SDL_Palette * originalPalette, uint32_t firstColorID, uint32_t colorsToMove, uint32_t distanceToMove)
{
	std::vector<SDL_Color> shifterColors(colorsToMove);

	for(uint32_t i=0; i<colorsToMove; ++i)
		shifterColors[(i+distanceToMove)%colorsToMove] = originalPalette->colors[firstColorID + i];

	SDL_SetPaletteColors(palette, shifterColors.data(), firstColorID, colorsToMove);
}

void ScalableImageParameters::setShadowTransparency(const SDL_Palette * originalPalette, float factor)
{
	ColorRGBA shadow50(0, 0, 0, 128 * factor);
	ColorRGBA shadow25(0, 0, 0,  64 * factor);

	std::array<SDL_Color, 5> colorsSDL = {
		originalPalette->colors[0],
		originalPalette->colors[1],
		originalPalette->colors[2],
		originalPalette->colors[3],
		originalPalette->colors[4]
	};

	// seems to be used unconditionally
	colorsSDL[0] = CSDL_Ext::toSDL(Colors::TRANSPARENCY);
	colorsSDL[1] = CSDL_Ext::toSDL(shadow25);
	colorsSDL[4] = CSDL_Ext::toSDL(shadow50);

	// seems to be used only if color matches
	if (colorsSimilar(originalPalette->colors[2], sourcePalette[2]))
		colorsSDL[2] = CSDL_Ext::toSDL(shadow25);

	if (colorsSimilar(originalPalette->colors[3], sourcePalette[3]))
		colorsSDL[3] = CSDL_Ext::toSDL(shadow50);

	SDL_SetPaletteColors(palette, colorsSDL.data(), 0, colorsSDL.size());
}

void ScalableImageParameters::adjustPalette(const SDL_Palette * originalPalette, EImageBlitMode blitMode, const ColorFilter & shifter, uint32_t colorsToSkipMask)
{
	// If shadow is enabled, following colors must be skipped unconditionally
	if (blitMode == EImageBlitMode::WITH_SHADOW || blitMode == EImageBlitMode::WITH_SHADOW_AND_SELECTION || blitMode == EImageBlitMode::WITH_SHADOW_AND_FLAG_COLOR)
		colorsToSkipMask |= (1 << 0) + (1 << 1) + (1 << 4);

	// Note: here we skip first colors in the palette that are predefined in H3 images
	for(int i = 0; i < palette->ncolors; i++)
	{
		if (i < std::size(sourcePalette) && colorsSimilar(sourcePalette[i], originalPalette->colors[i]))
			continue;

		if(i < std::numeric_limits<uint32_t>::digits && ((colorsToSkipMask >> i) & 1) == 1)
			continue;

		// SDL_SetPaletteColors, not a direct write to colors[] - it bumps SDL_Palette::version,
		// which is how a cached GPU texture notices this palette changed under it
		SDL_Color shiftedColor = CSDL_Ext::toSDL(shifter.shiftColor(CSDL_Ext::fromSDL(originalPalette->colors[i])));
		SDL_SetPaletteColors(palette, &shiftedColor, i, 1);
	}
}

ScalableImageShared::ScalableImageShared(const SharedImageLocator & locator, const std::shared_ptr<const ISharedImage> & baseImage)
	:locator(locator)
{
	scaled[1].body[0] = baseImage;
	assert(scaled[1].body[0] != nullptr);

	loadScaledImages(1, PlayerColor::CANNOT_DETERMINE);
	loadScaledImages(ENGINE->screenHandler().getScalingFactor(), PlayerColor::CANNOT_DETERMINE);
}

Point ScalableImageShared::dimensions() const
{
	return scaled[1].body[0]->dimensions();
}

void ScalableImageShared::exportBitmap(const boost::filesystem::path & path, const ScalableImageParameters & parameters) const
{
	scaled[1].body[0]->exportBitmap(path, parameters.palette);
}

bool ScalableImageShared::isTransparent(const Point & coords) const
{
	return scaled[1].body[0]->isTransparent(coords);
}

Rect ScalableImageShared::contentRect() const
{
	return scaled[1].body[0]->contentRect();
}

const ScalableImageShared::ImageType & ScalableImageShared::selectFlipped(FlippedImages & images, const ScalableImageParameters & parameters)
{
	int index = 0;

	if (parameters.flipVertical)
	{
		if (!images[index|1])
			images[index|1] = images[index]->verticalFlip();

		index |= 1;
	}

	if (parameters.flipHorizontal)
	{
		if (!images[index|2])
			images[index|2] = images[index]->horizontalFlip();

		index |= 2;
	}

	return images[index];
}

ScalableImageShared::VariantReadiness ScalableImageShared::variantReadiness(int scalingFactor, const ScalableImageParameters & parameters) const
{
	const auto & variant = scaled.at(scalingFactor);
	VariantReadiness result = VariantReadiness::Ready;
	const auto inspect = [&](const ImageType & image)
	{
		if(!image)
			return;
		if(image->isLoading())
		{
			if(result != VariantReadiness::Failed)
				result = VariantReadiness::Loading;
			return;
		}
		// isLoading() acquires the worker's publication. A completed outcome cannot change later.
		if(auto sdl = std::dynamic_pointer_cast<const SDLImageShared>(image); sdl && sdl->scalingFailed)
			result = VariantReadiness::Failed;
	};
	inspect(variant.shadow[0]);
	inspect(variant.overlay[0]);
	const auto & colored = parameters.player != PlayerColor::CANNOT_DETERMINE
		? variant.playerColored.at(1 + parameters.player.getNum()) : ImageType{};
	if(colored)
		inspect(colored);
	else
	{
		if(!drawsOnlyExtraLayers(locator.layer, parameters.palette))
			inspect(variant.body[0]);
		if(parameters.effectColorMultiplier.a != ColorRGBA::ALPHA_TRANSPARENT)
			inspect(variant.bodyGrayscale[0]);
	}
	return result;
}

template<typename DrawScaled, typename DrawNative>
bool ScalableImageShared::forEachLayer(int scalingFactor, const ScalableImageParameters & parameters, bool mirrorWhileDrawing, bool gpuDraw, const DrawScaled & drawScaled, const DrawNative & drawNative)
{
	// either the caller mirrors as it draws and gets the plain image, or it gets a mirrored copy
	const ImageFlip flip = mirrorWhileDrawing ? ImageFlip{parameters.flipVertical, parameters.flipHorizontal} : ImageFlip{};

	// something is being drawn from us again after the memory cache gave us up - build back what
	// it takes. The upscale runs on a worker, so the check below stands in until it lands.
	const auto now = std::chrono::steady_clock::now();
	const auto & nativeBody = scaled[1].body[0];
	assert(nativeBody);
	if(nativeBody->isLoading())
	{
		RenderHandler::notifyPlaceholderDrawn();
		return false;
	}
	if(auto native = std::dynamic_pointer_cast<const SDLImageShared>(nativeBody); native && native->scalingFailed)
	{
		memoryLoadDeferred = true;
		memoryDrawDeferred = true;
		nextMemoryRetry = now + std::chrono::milliseconds(250);
		RenderHandler::notifyMemoryDeferredDrawn();
		return false;
	}
	const auto discardFailed = [this, now](ImageType & image)
	{
		if(image && !image->isLoading())
			if(auto sdl = std::dynamic_pointer_cast<const SDLImageShared>(image); sdl && sdl->scalingFailed)
			{
				if(&image != &scaled[1].body[0])
					image.reset();
				for(auto & prepared : layersPrepared)
					prepared.fill(false);
				effectsPrepared.fill(false);
				memoryDrawDeferred = true;
				nextMemoryRetry = now + std::chrono::milliseconds(250);
			}
	};
	const bool missingPreparation = !layersPrepared.at(scalingFactor).at(preparationIndex(parameters.player))
		|| (parameters.effectColorMultiplier.a != ColorRGBA::ALPHA_TRANSPARENT && !effectsPrepared.at(scalingFactor));
	if(variantsReleased || ((memoryDrawDeferred || missingPreparation) && now >= nextMemoryRetry))
	{
		variantsReleased = false;
		memoryDrawDeferred = false;
		memoryLoadDeferred = false;
		loadScaledImages(1, parameters.player);
		if(parameters.effectColorMultiplier.a != ColorRGBA::ALPHA_TRANSPARENT)
			prepareEffectImage(1);
		loadScaledImages(scalingFactor, parameters.player, true);
		if(scalingFactor != 1 && parameters.effectColorMultiplier.a != ColorRGBA::ALPHA_TRANSPARENT)
			prepareEffectImage(scalingFactor);
		if(memoryDrawDeferred)
			nextMemoryRetry = now + std::chrono::milliseconds(250);
	}

	const VariantReadiness readiness = variantReadiness(scalingFactor, parameters);
	if(readiness == VariantReadiness::Failed)
	{
		auto & requested = scaled.at(scalingFactor);
		for(auto * group : {&requested.body, &requested.shadow, &requested.overlay, &requested.bodyGrayscale})
			discardFailed((*group)[0]);
		if(parameters.player != PlayerColor::CANNOT_DETERMINE)
			discardFailed(requested.playerColored.at(1 + parameters.player.getNum()));
	}

	const bool extraLayersOnly = drawsOnlyExtraLayers(locator.layer, parameters.palette);

	const auto & pick = [&](FlippedImages & images) -> const ImageType &
	{
		return mirrorWhileDrawing ? images[0] : selectFlipped(images, parameters);
	};

	const auto compose = [&](ScaledImage & variant, const auto & paint)
	{
		bool drawn = true;

		if (variant.shadow.at(0))
			drawn = paint(pick(variant.shadow), Colors::WHITE_TRUE, parameters.alphaValue, flip) && drawn;

		if (parameters.player != PlayerColor::CANNOT_DETERMINE && variant.playerColored.at(1 + parameters.player.getNum()))
		{
			// the player-coloured variant has never been mirrored - keep it that way here
			drawn = paint(variant.playerColored.at(1 + parameters.player.getNum()), Colors::WHITE_TRUE, parameters.alphaValue, ImageFlip{}) && drawn;
		}
		else
		{
			if (variant.body.at(0) && !extraLayersOnly)
				drawn = paint(pick(variant.body), parameters.colorMultiplier, parameters.alphaValue, flip) && drawn;

			if (variant.bodyGrayscale.at(0) && parameters.effectColorMultiplier.a != ColorRGBA::ALPHA_TRANSPARENT)
				drawn = paint(pick(variant.bodyGrayscale), parameters.effectColorMultiplier, parameters.alphaValue, flip) && drawn;
		}

		if (variant.overlay.at(0))
			drawn = paint(pick(variant.overlay), parameters.ovelayColorMultiplier, static_cast<int>(parameters.alphaValue) * parameters.ovelayColorMultiplier.a / 255, flip) && drawn;

		return drawn;
	};

	MemoryBudget::Reservation drawReservation;
	if(scalingFactor > 1 && (gpuDraw || (!mirrorWhileDrawing && (parameters.flipHorizontal || parameters.flipVertical)))
		&& !memoryDrawDeferred && readiness == VariantReadiness::Ready)
	{
		uint64_t required = 0;
		std::array<const ISharedImage *, 5> accounted{};
		size_t accountCount = 0;
		const auto account = [&](const ImageType & image, bool needsFlip)
		{
			if(!image || std::find(accounted.begin(), accounted.begin() + accountCount, image.get()) != accounted.begin() + accountCount)
				return;
			accounted[accountCount++] = image.get();
			auto sdl = std::dynamic_pointer_cast<const SDLImageShared>(image);
			if(!sdl)
				return;
			uint64_t bytes = gpuDraw ? sdl->textureBytesRequired(parameters.palette) : 0;
			if(needsFlip && sdl->surf)
			{
				const uint64_t pixels = static_cast<uint64_t>(sdl->surf->w) * sdl->surf->h;
				const uint64_t flips = pixels > std::numeric_limits<uint64_t>::max() / 16
					? std::numeric_limits<uint64_t>::max() : pixels * 16;
				bytes = flips > std::numeric_limits<uint64_t>::max() - bytes
					? std::numeric_limits<uint64_t>::max() : bytes + flips;
			}
			required = bytes > std::numeric_limits<uint64_t>::max() - required
				? std::numeric_limits<uint64_t>::max() : required + bytes;
		};
		const auto accountGroup = [&](const FlippedImages & group)
		{
			const int flipIndex = mirrorWhileDrawing ? 0 : (parameters.flipVertical ? 1 : 0) | (parameters.flipHorizontal ? 2 : 0);
			account(group[flipIndex] ? group[flipIndex] : group[0], flipIndex != 0 && !group[flipIndex]);
		};
		auto & selected = scaled.at(scalingFactor);
		accountGroup(selected.shadow);
		const auto & colored = parameters.player != PlayerColor::CANNOT_DETERMINE
			? selected.playerColored.at(1 + parameters.player.getNum()) : ImageType{};
		if(colored)
			account(colored, false);
		else
		{
			if(!extraLayersOnly)
				accountGroup(selected.body);
			if(parameters.effectColorMultiplier.a != ColorRGBA::ALPHA_TRANSPARENT)
				accountGroup(selected.bodyGrayscale);
		}
		accountGroup(selected.overlay);
		if(required)
		{
			drawReservation = static_cast<RenderHandler &>(ENGINE->renderHandler()).reserveImageMemory(required);
			if(drawReservation.admission() == MemoryAdmission::Denied)
			{
				memoryDrawDeferred = true;
				nextMemoryRetry = now + std::chrono::milliseconds(250);
			}
		}
	}

	const auto deferDraw = [&](uint64_t bytes)
	{
		drawReservation = {};
		memoryLoadDeferred = true;
		memoryDrawDeferred = true;
		nextMemoryRetry = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
		MemoryBudget::instance().notifyPressureWarning();
		static_cast<RenderHandler &>(ENGINE->renderHandler()).prepareImageAllocation(bytes);
		RenderHandler::notifyMemoryDeferredDrawn();
		return false;
	};
	try
	{
		if (memoryDrawDeferred || readiness != VariantReadiness::Ready)
		{
			// upscaling is still running - the 1x image is stretched to stand in for it
			if(memoryDrawDeferred)
				RenderHandler::notifyMemoryDeferredDrawn();
			else
				RenderHandler::notifyPlaceholderDrawn();

			if(!getPalette())
				return compose(scaled[1], drawScaled);
			// Indexed sources already combine body, shadow, overlay and effect through their palette.
			return drawScaled(pick(scaled[1].body), parameters.colorMultiplier, parameters.alphaValue, flip);
		}

		return compose(scaled.at(scalingFactor), drawNative);
	}
	catch(const MemoryAllocationDeferred & error)
	{
		return deferDraw(error.requestedBytes());
	}
	catch(const std::bad_alloc &)
	{
		return deferDraw(0);
	}
}

void ScalableImageShared::draw(SDL_Surface * where, const Point & dest, const Rect * src, const ScalableImageParameters & parameters, int scalingFactor)
{
	preparingImages.fetch_add(1);
	vstd::ScopeGuard preparingGuard([this] { preparingImages.fetch_sub(1); });
	forEachLayer(scalingFactor, parameters, false, false,
		[&](const ImageType & image, const ColorRGBA & color, uint8_t alpha, const ImageFlip &)
		{
			image->scaledDraw(where, parameters.palette, dimensions() * scalingFactor, dest, src, color, alpha, locator.layer);
			return true;
		},
		[&](const ImageType & image, const ColorRGBA & color, uint8_t alpha, const ImageFlip &)
		{
			image->draw(where, parameters.palette, dest, src, color, alpha, locator.layer);
			return true;
		});
	static_cast<RenderHandler &>(ENGINE->renderHandler()).imageDrawn(locator, shared_from_this());
}

bool ScalableImageShared::drawTexture(SDL_Renderer * renderer, const Point & dest, const Rect * src, const ScalableImageParameters & parameters, int scalingFactor)
{
	preparingImages.fetch_add(1);
	vstd::ScopeGuard preparingGuard([this] { preparingImages.fetch_sub(1); });
	// mirroring during the draw needs the whole image: a source rectangle would have to be
	// mirrored along with it, so those keep taking the mirrored copy
	const bool mirrorWhileDrawing = src == nullptr;

	const bool drawn = forEachLayer(scalingFactor, parameters, mirrorWhileDrawing, true,
		[&](const ImageType & image, const ColorRGBA & color, uint8_t alpha, const ImageFlip & flip)
		{
			return image->scaledDrawTexture(renderer, parameters.palette, dimensions() * scalingFactor, dest, src, color, alpha, locator.layer, flip);
		},
		[&](const ImageType & image, const ColorRGBA & color, uint8_t alpha, const ImageFlip & flip)
		{
			return image->drawTexture(renderer, parameters.palette, dest, src, color, alpha, locator.layer, flip);
		});
	static_cast<RenderHandler &>(ENGINE->renderHandler()).imageDrawn(locator, shared_from_this());
	return drawn;
}

void ScalableImageShared::setPermanent()
{
	permanent = true;
}

void ScalableImageShared::releaseMemory()
{
	if(permanent)
		return;

	// Native layers are the complete fallback under pressure. Keep their unflipped sources;
	// higher-resolution variants and mirrored copies can be regenerated.
	ScaledImage native;
	native.body[0] = scaled[1].body[0];
	native.shadow[0] = scaled[1].shadow[0];
	native.overlay[0] = scaled[1].overlay[0];
	native.bodyGrayscale[0] = scaled[1].bodyGrayscale[0];
	native.playerColored = scaled[1].playerColored;
	for(ScaledImage & variant : scaled)
		variant = ScaledImage{};
	scaled[1] = std::move(native);
	for(size_t scale = 0; scale < layersPrepared.size(); ++scale)
		if(scale != 1)
		{
			layersPrepared[scale].fill(false);
			effectsPrepared[scale] = false;
		}
	variantsReleased = true;
}

size_t ScalableImageShared::bytesUsed() const
{
	// Preparation may publish sibling slots through TBB. Do not enumerate them during that mutation.
	if(preparingImages.load() != 0)
		return measuredBytes.load();
	// Workers publish surface storage before clearing isLoading(). Keep the last stable size meanwhile.
	if(hasLoadingVariants())
		return measuredBytes.load();
	// an image that cannot be flipped hands out itself for every flip, so the same instance
	// can sit in several slots - count it once
	std::array<const ISharedImage *, scalingSize * (4 * maxFlips + PlayerColor::PLAYER_LIMIT_I + 1)> counted{};
	size_t count = 0;
	size_t result = sizeof(ScalableImageShared);

	const auto & account = [&counted, &count, &result](const ImageType & image)
	{
		if(image && std::find(counted.begin(), counted.begin() + count, image.get()) == counted.begin() + count)
		{
			counted[count++] = image.get();
			result += image->bytesUsed();
		}
	};

	for(const auto & variant : scaled)
	{
		for(const auto * group : {&variant.shadow, &variant.body, &variant.overlay, &variant.bodyGrayscale})
			for(const auto & image : *group)
				account(image);

		for(const auto & image : variant.playerColored)
			account(image);
	}

	measuredBytes.store(result);
	return result;
}

bool ScalableImageShared::hasLoadingVariants() const
{
	for(const auto & variant : scaled)
	{
		for(const auto * group : {&variant.shadow, &variant.body, &variant.overlay, &variant.bodyGrayscale})
			for(const auto & image : *group)
				if(image && image->isLoading())
					return true;
		for(const auto & image : variant.playerColored)
			if(image && image->isLoading())
				return true;
	}
	return false;
}

const SDL_Palette * ScalableImageShared::getPalette() const
{
	return scaled[1].body[0]->getPalette();
}

std::shared_ptr<ScalableImageInstance> ScalableImageShared::createImageReference()
{
	return std::make_shared<ScalableImageInstance>(shared_from_this(), locator.layer);
}

ScalableImageInstance::ScalableImageInstance(const std::shared_ptr<ScalableImageShared> & image, EImageBlitMode blitMode)
	:image(image)
	,parameters(image->getPalette(), blitMode)
	,blitMode(blitMode)
{
	assert(image);
}

void ScalableImageInstance::scaleTo(const Point & size, EScalingAlgorithm algorithm)
{
	rebuildScaledImage(size, algorithm);
}

void ScalableImageInstance::rebuildScaledImage(const Point & size, EScalingAlgorithm algorithm) const
{
	if(size.x <= 0 || size.y <= 0)
		throw std::runtime_error("invalid scaling dimensions!");
	if(rebuildingScaledImage)
		return;
	pendingRescale = PendingRescale{size, algorithm, std::chrono::steady_clock::now() + std::chrono::milliseconds(250)};
	rebuildingScaledImage = true;
	vstd::ScopeGuard rebuildingGuard([this]
	{
		rebuildingScaledImage = false;
		if(pendingRescale)
			pendingRescale->retryAt = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
	});
	auto & renderer = ENGINE->renderHandler();
	Point sourceSize = image->dimensions();
	if(sourceSize.x <= 0 || sourceSize.y <= 0)
		sourceSize = size;
	auto replacement = renderer.createImage(sourceSize, CanvasScalingPolicy::AUTO);
	const auto before = renderer.getPlaceholderDrawCount().total;
	replacement->getCanvas().draw(*this, Point(0, 0));
	const bool complete = renderer.getPlaceholderDrawCount().total == before;
	replacement->scaleTo(size, algorithm);
	if(complete || !scaledImage || scaledImage->dimensions() != size)
		scaledImage = std::move(replacement);
	if(complete)
		pendingRescale.reset();
}

void ScalableImageInstance::retryScaledImage() const
{
	const auto now = std::chrono::steady_clock::now();
	if(rebuildingScaledImage || !pendingRescale || now < pendingRescale->retryAt)
		return;
	const auto request = *pendingRescale;
	pendingRescale->retryAt = now + std::chrono::milliseconds(250);
	const auto pixels = [](const Point & size)
	{
		return static_cast<uint64_t>(std::max(0, size.x)) * std::max(0, size.y);
	};
	const uint64_t maximum = std::numeric_limits<uint64_t>::max();
	const uint64_t sourcePixels = pixels(image->dimensions());
	const uint64_t targetPixels = pixels(request.size);
	const uint64_t total = targetPixels > maximum - sourcePixels ? maximum : sourcePixels + targetPixels;
	const uint64_t factor = std::max(1, ENGINE->screenHandler().getScalingFactor());
	const uint64_t scaleSquared = factor * factor;
	const uint64_t perPixel = scaleSquared > maximum / 16 ? maximum : scaleSquared * 16;
	const uint64_t peak = total > maximum / perPixel ? maximum : total * perPixel;
	auto reservation = MemoryBudget::instance().tryReserve(peak);
#if defined(VCMI_IOS)
	const bool denied = reservation.admission() != MemoryAdmission::Granted;
#else
	const bool denied = reservation.admission() == MemoryAdmission::Denied;
#endif
	if(denied)
	{
		MemoryBudget::instance().notifyPressureWarning();
		return;
	}
	try
	{
		rebuildScaledImage(request.size, request.algorithm);
	}
	catch(const MemoryAllocationDeferred &)
	{
		MemoryBudget::instance().notifyPressureWarning();
	}
	catch(const std::bad_alloc &)
	{
		MemoryBudget::instance().notifyPressureWarning();
	}
}

void ScalableImageInstance::exportBitmap(const boost::filesystem::path & path) const
{
	image->exportBitmap(path, parameters);
}

bool ScalableImageInstance::isTransparent(const Point & coords) const
{
	return image->isTransparent(coords);
}

Rect ScalableImageInstance::contentRect() const
{
	return image->contentRect();
}

Point ScalableImageInstance::dimensions() const
{
	if (!rebuildingScaledImage && scaledImage)
		return scaledImage->dimensions();
	return image->dimensions();
}

void ScalableImageInstance::setAlpha(uint8_t value)
{
	parameters.alphaValue = value;
}

void ScalableImageInstance::draw(SDL_Surface * where, const Point & pos, const Rect * src, int scalingFactor) const
{
	if(!rebuildingScaledImage)
		retryScaledImage();
	if (!rebuildingScaledImage && scaledImage)
		scaledImage->draw(where, pos, src, scalingFactor);
	else
		image->draw(where, pos, src, parameters, scalingFactor);
	if(!rebuildingScaledImage && pendingRescale)
		RenderHandler::notifyMemoryDeferredDrawn();
}

bool ScalableImageInstance::drawTexture(SDL_Renderer * renderer, const Point & pos, const Rect * src, int scalingFactor) const
{
	// a rescaled instance only exists as a surface, so it has no GPU path
	if (scaledImage)
		return false;

	return image->drawTexture(renderer, pos, src, parameters, scalingFactor);
}

void ScalableImageInstance::setOverlayColor(const ColorRGBA & color)
{
	parameters.ovelayColorMultiplier = color;

	if (parameters.palette)
		parameters.setOverlayColor(image->getPalette(), color, blitMode == EImageBlitMode::WITH_SHADOW_AND_SELECTION);
}

void ScalableImageInstance::setEffectColor(const ColorRGBA & color)
{
	parameters.effectColorMultiplier = color;

	if (parameters.palette)
	{
		const auto grayscaleFilter = ColorFilter::genMuxerShifter( { 0.299, 0.587, 0.114, 0}, { 0.299, 0.587, 0.114, 0}, { 0.299, 0.587, 0.114, 0}, 1);
		const auto effectStrengthFilter = ColorFilter::genRangeShifter( 0, 0, 0, color.r / 255.f, color.g / 255.f, color.b / 255.f);
		const auto effectFilter = ColorFilter::genCombined(grayscaleFilter, effectStrengthFilter);
		const auto effectiveFilter = ColorFilter::genInterpolated(ColorFilter::genEmptyShifter(), effectFilter, color.a / 255.f);

		parameters.adjustPalette(image->getPalette(), blitMode, effectiveFilter, 0);
	}

	if (color.a != ColorRGBA::ALPHA_TRANSPARENT)
	{
		image->prepareEffectImage(1);
		if(ENGINE->screenHandler().getScalingFactor() != 1)
			image->prepareEffectImage(ENGINE->screenHandler().getScalingFactor());
	}
}

void ScalableImageInstance::playerColored(const PlayerColor & player)
{
	parameters.player = player;

	if (parameters.palette)
		parameters.playerColored(player);

	image->preparePlayerColoredImage(player);
}

void ScalableImageParameters::playerColored(PlayerColor playerColor)
{
	graphics->setPlayerPalette(palette, playerColor);
}

void ScalableImageInstance::shiftPalette(uint32_t firstColorID, uint32_t colorsToMove, uint32_t distanceToMove)
{
	if (parameters.palette)
		parameters.shiftPalette(image->getPalette(),firstColorID, colorsToMove, distanceToMove);
}

void ScalableImageInstance::adjustPalette(const ColorFilter & shifter, uint32_t colorsToSkipMask)
{
	if (parameters.palette)
		parameters.adjustPalette(image->getPalette(), blitMode, shifter, colorsToSkipMask);
}

void ScalableImageInstance::horizontalFlip()
{
	parameters.flipHorizontal = !parameters.flipHorizontal;
}

void ScalableImageInstance::verticalFlip()
{
	parameters.flipVertical = !parameters.flipVertical;
}

std::shared_ptr<const ISharedImage> ScalableImageShared::loadOrGenerateImage(EImageBlitMode mode, int8_t scalingFactor, PlayerColor color, ImageType upscalingSource) const
{
	const auto size = dimensions();
	const uint64_t pixels = static_cast<uint64_t>(std::max(0, size.x)) * std::max(0, size.y);
	const uint64_t perPixel = scalingFactor > 1 ? 160 : 16;
	const uint64_t peak = pixels > std::numeric_limits<uint64_t>::max() / perPixel
		? std::numeric_limits<uint64_t>::max() : pixels * perPixel;
	auto & renderer = static_cast<RenderHandler &>(ENGINE->renderHandler());
	const auto deferAllocation = [&](uint64_t bytes) -> ImageType
	{
		memoryLoadDeferred = true;
		memoryDrawDeferred = true;
		MemoryBudget::instance().notifyPressureWarning();
		renderer.prepareImageAllocation(bytes, scalingFactor == 1);
		return nullptr;
	};
	try
	{
		MemoryBudget::Reservation reservation;
		if(scalingFactor > 1)
		{
			if(memoryDrawDeferred)
				return nullptr;
			reservation = renderer.reserveImageMemory(peak);
			const bool denied = reservation.admission() == MemoryAdmission::Denied;
			if(denied)
			{
				memoryLoadDeferred = true;
				memoryDrawDeferred = true;
				return nullptr;
			}
		}
		else
			renderer.prepareImageAllocation(peak); // Required native representation remains drawable.

		const auto transformed = [this](ImageType image)
		{
			if(!image)
			{
				memoryLoadDeferred = true;
				memoryDrawDeferred = true;
			}
			return image;
		};
		const auto load = [&](const ImageLocator & requested) -> std::shared_ptr<SDLImageShared>
		{
			auto loaded = ENGINE->renderHandler().loadScaledImage(requested);
			if(loaded && !loaded->isLoading() && loaded->scalingFailed)
				throw MemoryAllocationDeferred(peak);
			return loaded;
		};
		ImageLocator loadingLocator;

		loadingLocator.image = locator.image;
		loadingLocator.defFile = locator.defFile;
		loadingLocator.generateShadow = locator.generateShadow;
		loadingLocator.generateOverlay = locator.generateOverlay;
		loadingLocator.defFrame = locator.defFrame;
		loadingLocator.defGroup = locator.defGroup;
		loadingLocator.layer = mode;
		loadingLocator.scalingFactor = scalingFactor;
		loadingLocator.playerColored = color;

		// best case - requested image is already available in filesystem
		auto loadedFullMatchImage = load(loadingLocator);
		if (loadedFullMatchImage)
			return loadedFullMatchImage;

		// optional images for 1x resolution - only try load them, don't attempt to generate
		bool optionalImage =
			mode == EImageBlitMode::ONLY_SHADOW_HIDE_FLAG_COLOR ||
			mode == EImageBlitMode::ONLY_SHADOW_HIDE_SELECTION ||
			mode == EImageBlitMode::ONLY_FLAG_COLOR ||
			mode == EImageBlitMode::ONLY_SELECTION ||
			mode == EImageBlitMode::GRAYSCALE_BODY_HIDE_SELECTION ||
			color != PlayerColor::CANNOT_DETERMINE;

		if (scalingFactor == 1)
		{
			// this block should never be called for 'body' layer - that image is loaded unconditionally before construction
			assert(optionalImage);
			return nullptr;
		}

		// alternatively, find largest pre-scaled image, load it and rescale to desired scaling
		// the 1x image is only useful for optional images, other images are scaled from the base image below
		for (int8_t scaling = 4; scaling > (optionalImage ? 0 : 1); --scaling)
		{
			loadingLocator.scalingFactor = scaling;
			auto loadedImage = load(loadingLocator);
			if (loadedImage)
			{
				if (scaling == 1)
				{
					ScalableImageParameters parameters(getPalette(), mode);
					reservation = {};
					return transformed(loadedImage->scaleInteger(scalingFactor, parameters.palette, mode));
				}
				else
				{
					Point targetSize = scaled[1].body[0]->dimensions() * scalingFactor;
					reservation = {};
					return transformed(loadedImage->scaleTo(targetSize, nullptr));
				}
			}
		}

		ScalableImageParameters parameters(getPalette(), mode);
		// if all else fails - use base (presumably, indexed) image and convert it to desired form
		if (color != PlayerColor::CANNOT_DETERMINE && parameters.palette)
			parameters.playerColored(color);

		if (drawsOnlyExtraLayers(mode, parameters.palette))
			return nullptr;

		reservation = {};
		if (upscalingSource)
			return transformed(upscalingSource->scaleInteger(scalingFactor, parameters.palette, mode));
		else
			return transformed(scaled[1].body[0]->scaleInteger(scalingFactor, parameters.palette, mode));
	}
	catch(const MemoryAllocationDeferred & error)
	{
		return deferAllocation(error.requestedBytes());
	}
	catch(const std::bad_alloc &)
	{
		return deferAllocation(peak);
	}
}

void ScalableImageShared::loadScaledImages(int8_t scalingFactor, PlayerColor color, bool prepareBodyAfterPlayerColor)
{
	auto & prepared = layersPrepared.at(scalingFactor).at(preparationIndex(color));
	if(prepared)
		return;
	const bool previousNativeDeferral = scalingFactor == 1 && memoryLoadDeferred.exchange(false);
	vstd::ScopeGuard markPrepared([this, &prepared, scalingFactor, previousNativeDeferral]
	{
		prepared = scalingFactor == 1 ? !memoryLoadDeferred.load() : !memoryDrawDeferred.load();
		if(previousNativeDeferral)
			memoryLoadDeferred = true;
	});
	preparingImages.fetch_add(1);
	vstd::ScopeGuard preparingGuard([this] { preparingImages.fetch_sub(1); });
	const auto prepareBody = [this, scalingFactor]
	{
		if (scaled[scalingFactor].body[0] == nullptr && scalingFactor != 1)
		{
			switch(locator.layer)
			{
				case EImageBlitMode::OPAQUE:
				case EImageBlitMode::COLORKEY:
				case EImageBlitMode::SIMPLE:
					scaled[scalingFactor].body[0] = loadOrGenerateImage(locator.layer, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].body[0]);
					break;

				case EImageBlitMode::WITH_SHADOW_AND_SELECTION:
				case EImageBlitMode::ONLY_BODY_HIDE_SELECTION:
					scaled[scalingFactor].body[0] = loadOrGenerateImage(EImageBlitMode::ONLY_BODY_HIDE_SELECTION, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].body[0]);
					break;
				case EImageBlitMode::WITH_SHADOW_AND_FLAG_COLOR:
				case EImageBlitMode::ONLY_BODY_HIDE_FLAG_COLOR:
					scaled[scalingFactor].body[0] = loadOrGenerateImage(EImageBlitMode::ONLY_BODY_HIDE_FLAG_COLOR, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].body[0]);
					break;

				case EImageBlitMode::WITH_SHADOW:
				case EImageBlitMode::ONLY_BODY_IGNORE_OVERLAY:
					scaled[scalingFactor].body[0] = loadOrGenerateImage(EImageBlitMode::ONLY_BODY_IGNORE_OVERLAY, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].body[0]);
					break;
			}
		}
	};
	if (!prepareBodyAfterPlayerColor)
		prepareBody();

	if (color != PlayerColor::CANNOT_DETERMINE && scaled[scalingFactor].playerColored[1+color.getNum()] == nullptr)
	{
		switch(locator.layer)
		{
			case EImageBlitMode::OPAQUE:
			case EImageBlitMode::COLORKEY:
			case EImageBlitMode::SIMPLE:
				scaled[scalingFactor].playerColored[1+color.getNum()] = loadOrGenerateImage(locator.layer, scalingFactor, color, scaled[1].playerColored[1+color.getNum()]);
				break;

			case EImageBlitMode::WITH_SHADOW_AND_SELECTION:
			case EImageBlitMode::ONLY_BODY_HIDE_SELECTION:
				scaled[scalingFactor].playerColored[1+color.getNum()] = loadOrGenerateImage(EImageBlitMode::ONLY_BODY_HIDE_SELECTION, scalingFactor, color, scaled[1].playerColored[1+color.getNum()]);
				break;
			case EImageBlitMode::WITH_SHADOW_AND_FLAG_COLOR:
			case EImageBlitMode::ONLY_BODY_HIDE_FLAG_COLOR:
				scaled[scalingFactor].playerColored[1+color.getNum()] = loadOrGenerateImage(EImageBlitMode::ONLY_BODY_HIDE_FLAG_COLOR, scalingFactor, color, scaled[1].playerColored[1+color.getNum()]);
				break;

			case EImageBlitMode::WITH_SHADOW:
			case EImageBlitMode::ONLY_BODY_IGNORE_OVERLAY:
				scaled[scalingFactor].playerColored[1+color.getNum()] = loadOrGenerateImage(EImageBlitMode::ONLY_BODY_IGNORE_OVERLAY, scalingFactor, color, scaled[1].playerColored[1+color.getNum()]);
				break;
		}
	}

	if (prepareBodyAfterPlayerColor)
	{
		const auto & playerColored = color != PlayerColor::CANNOT_DETERMINE
			? scaled[scalingFactor].playerColored.at(1 + color.getNum()) : ImageType{};
		const bool playerColorReady = playerColored && !playerColored->isLoading();
		const bool playerColorLoading = playerColored && playerColored->isLoading();
		if (color == PlayerColor::CANNOT_DETERMINE
			|| (!playerColorReady && !playerColorLoading && !memoryDrawDeferred))
			prepareBody();
	}

	const auto loadShadow = [&]()
	{
		if (scaled[scalingFactor].shadow[0] == nullptr)
		{
			switch(locator.layer)
			{
				case EImageBlitMode::WITH_SHADOW:
				case EImageBlitMode::ONLY_SHADOW_HIDE_SELECTION:
				case EImageBlitMode::WITH_SHADOW_AND_SELECTION:
					scaled[scalingFactor].shadow[0] = loadOrGenerateImage(EImageBlitMode::ONLY_SHADOW_HIDE_SELECTION, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].shadow[0]);
					break;
				case EImageBlitMode::ONLY_SHADOW_HIDE_FLAG_COLOR:
				case EImageBlitMode::WITH_SHADOW_AND_FLAG_COLOR:
					scaled[scalingFactor].shadow[0] = loadOrGenerateImage(EImageBlitMode::ONLY_SHADOW_HIDE_FLAG_COLOR, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].shadow[0]);
					break;
				default:
					break;
			}
		}
	};

	const auto loadOverlay = [&]()
	{
		if (scaled[scalingFactor].overlay[0] == nullptr)
		{
			switch(locator.layer)
			{
				case EImageBlitMode::ONLY_FLAG_COLOR:
				case EImageBlitMode::WITH_SHADOW_AND_FLAG_COLOR:
					scaled[scalingFactor].overlay[0] = loadOrGenerateImage(EImageBlitMode::ONLY_FLAG_COLOR, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].overlay[0]);
					break;
				case EImageBlitMode::ONLY_SELECTION:
				case EImageBlitMode::WITH_SHADOW_AND_SELECTION:
					scaled[scalingFactor].overlay[0] = loadOrGenerateImage(EImageBlitMode::ONLY_SELECTION, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].overlay[0]);
					break;
				default:
					break;
			}
		}
	};

	// generated shadow and outline are expensive and independent from each other
	if (locator.generateShadow && locator.generateOverlay)
		tbb::parallel_invoke(loadShadow, loadOverlay);
	else
	{
		loadShadow();
		loadOverlay();
	}
}

void ScalableImageShared::preparePlayerColoredImage(PlayerColor color)
{
	preparingImages.fetch_add(1);
	vstd::ScopeGuard preparingGuard([this] { preparingImages.fetch_sub(1); });
	loadScaledImages(1, color);
	loadScaledImages(ENGINE->screenHandler().getScalingFactor(), color, true);
}

void ScalableImageShared::prepareEffectImage(int scalingFactor)
{
	preparingImages.fetch_add(1);
	vstd::ScopeGuard preparingGuard([this] { preparingImages.fetch_sub(1); });
	if(effectsPrepared.at(scalingFactor))
		return;
	const bool previousNativeDeferral = scalingFactor == 1 && memoryLoadDeferred.exchange(false);
	vstd::ScopeGuard markPrepared([this, scalingFactor, previousNativeDeferral]
	{
		effectsPrepared[scalingFactor] = scalingFactor == 1 ? !memoryLoadDeferred.load() : !memoryDrawDeferred.load();
		if(previousNativeDeferral)
			memoryLoadDeferred = true;
	});

	if (scaled[scalingFactor].bodyGrayscale[0] == nullptr)
	{
		switch(locator.layer)
		{
			case EImageBlitMode::WITH_SHADOW_AND_SELECTION:
				scaled[scalingFactor].bodyGrayscale[0] = loadOrGenerateImage(EImageBlitMode::GRAYSCALE_BODY_HIDE_SELECTION, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].bodyGrayscale[0]);
				break;
			default:
				break;
		}
	}
}
