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

#include "lib/CConfigHandler.h"
#include "lib/constants/EntityIdentifiers.h"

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

/// SDL_SetPaletteColors, skipped if the colors are already there - every call marks the palette as changed,
/// which makes textures drawn with it upload their pixels again
static void setPaletteColors(SDL_Palette * palette, const SDL_Color * colors, int firstColor, int count)
{
	if (std::memcmp(palette->colors + firstColor, colors, count * sizeof(SDL_Color)) != 0)
		SDL_SetPaletteColors(palette, colors, firstColor, count);
}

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
		palette = SDL_CreatePalette(256);
		SDL_SetPaletteColors(palette, originalPalette->colors, 0, originalPalette->ncolors);
		preparePalette(originalPalette, blitMode);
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
			setOverlayColor(originalPalette, Colors::TRANSPARENCY, true);
			break;
		case EImageBlitMode::ONLY_BODY_HIDE_SELECTION:
		case EImageBlitMode::GRAYSCALE_BODY_HIDE_SELECTION:
		{
			// shadow below selection belongs to the shadow layer - keeping it here would draw it twice
			setOverlayColor(originalPalette, Colors::TRANSPARENCY, false);
			const SDL_Color transparent = CSDL_Ext::toSDL(Colors::TRANSPARENCY);
			for (int i : {6,7})
				if (colorsSimilar(originalPalette->colors[i], sourcePalette[i]))
					setPaletteColors(palette, &transparent, i, 1);
			break;
		}
	}
}

void ScalableImageParameters::setOverlayColor(const SDL_Palette * originalPalette, const ColorRGBA & color, bool includeShadow)
{
	// SDL_SetPaletteColors, not a direct write to colors[] - it bumps SDL_Palette::version,
	// which is how a cached GPU texture notices this palette changed under it
	SDL_Color overlayColor = CSDL_Ext::toSDL(addColors(targetPalette[5], color));
	setPaletteColors(palette, &overlayColor, 5, 1);

	if (includeShadow)
	{
		for (int i : {6,7})
		{
			// many sprites use these for the body, unlike color 5
			if (!colorsSimilar(originalPalette->colors[i], sourcePalette[i]))
				continue;

			SDL_Color shadowColor = CSDL_Ext::toSDL(addColors(targetPalette[i], color));
			setPaletteColors(palette, &shadowColor, i, 1);
		}
	}
}

void ScalableImageParameters::shiftPalette(const SDL_Palette * originalPalette, uint32_t firstColorID, uint32_t colorsToMove, uint32_t distanceToMove)
{
	std::vector<SDL_Color> shifterColors(colorsToMove);

	for(uint32_t i=0; i<colorsToMove; ++i)
		shifterColors[(i+distanceToMove)%colorsToMove] = originalPalette->colors[firstColorID + i];

	setPaletteColors(palette, shifterColors.data(), firstColorID, colorsToMove);
}

void ScalableImageParameters::setShadowTransparency(const SDL_Palette * originalPalette, float factor)
{
	ColorRGBA shadow50(0, 0, 0, 128 * factor);
	ColorRGBA shadow25(0, 0, 0,  64 * factor);

	// not the original colors - some of them can already be hidden by preparePalette()
	std::array<SDL_Color, 5> colorsSDL = {
		palette->colors[0],
		palette->colors[1],
		palette->colors[2],
		palette->colors[3],
		palette->colors[4]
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

	setPaletteColors(palette, colorsSDL.data(), 0, colorsSDL.size());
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
		setPaletteColors(palette, &shiftedColor, i, 1);
	}
}

ScalableImageShared::ScalableImageShared(const SharedImageLocator & locator, const std::shared_ptr<const ISharedImage> & baseImage)
	:locator(locator)
	,unscaledShadows(settings["video"]["lowMemoryMode"].Bool())
{
	scaled[1].body = baseImage;
	assert(scaled[1].body != nullptr);

	loadScaledImages(ENGINE->screenHandler().getScalingFactor(), PlayerColor::CANNOT_DETERMINE);
}

Point ScalableImageShared::dimensions() const
{
	return scaled[1].body->dimensions();
}

void ScalableImageShared::exportBitmap(const boost::filesystem::path & path, const ScalableImageParameters & parameters) const
{
	scaled[1].body->exportBitmap(path, parameters.palette);
}

bool ScalableImageShared::isTransparent(const Point & coords) const
{
	return scaled[1].body->isTransparent(coords);
}

Rect ScalableImageShared::contentRect() const
{
	return scaled[1].body->contentRect();
}

ScalableImageShared::ImageType ScalableImageShared::flippedCopy(const ImageType & image, const ImageFlip & flip)
{
	ImageType result = image;

	if (flip.x)
		result = result->verticalFlip();

	if (flip.y)
		result = result->horizontalFlip();

	return result;
}

bool ScalableImageShared::anyVariantLoading(int scalingFactor, const ScalableImageParameters & parameters) const
{
	const auto & variant = scaled.at(scalingFactor);

	const auto isLoading = [](const ImageType & image){ return image && image->isLoading(); };

	if (parameters.player != PlayerColor::CANNOT_DETERMINE && isLoading(variant.playerColored.at(1 + parameters.player.getNum())))
		return true;

	return isLoading(variant.shadow) || isLoading(variant.body) || isLoading(variant.overlay) || isLoading(variant.bodyGrayscale);
}

bool ScalableImageShared::anyVariantLost(int scalingFactor) const
{
	const auto & variant = scaled.at(scalingFactor);

	const auto isLost = [](const ImageType & image){ return image && image->isLost(); };

	for(const auto & image : variant.playerColored)
		if(isLost(image))
			return true;

	return isLost(variant.shadow) || isLost(variant.body) || isLost(variant.overlay) || isLost(variant.bodyGrayscale);
}

template<typename DrawScaled, typename DrawNative>
bool ScalableImageShared::forEachLayer(int scalingFactor, const ScalableImageParameters & parameters, const DrawScaled & drawScaled, const DrawNative & drawNative)
{
	const ImageFlip flip{parameters.flipVertical, parameters.flipHorizontal};

	// a variant can lose its texture with its pixels already freed, e.g. when the renderer is recreated
	if(anyVariantLost(scalingFactor))
	{
		dropVariants();
		releasedVariants.set();
	}

	// something is being drawn from us again after the memory cache gave us up - build back what
	// it takes. Instances of different players share this image, so each player slot is rebuilt
	// on its own. The upscale runs on a worker, so the check below stands in until it lands.
	if(releasedVariants.any())
	{
		const size_t playerSlot = parameters.player == PlayerColor::NEUTRAL
			? PlayerColor::PLAYER_LIMIT_I + 1
			: (parameters.player.isValidPlayer() ? 1 + parameters.player.getNum() : 0);

		if(releasedVariants.test(playerSlot))
		{
			releasedVariants.reset(playerSlot);
			loadScaledImages(scalingFactor, parameters.player);
		}

		if(releasedVariants.test(effectSlot) && parameters.effectColorMultiplier.a != ColorRGBA::ALPHA_TRANSPARENT)
		{
			releasedVariants.reset(effectSlot);
			prepareEffectImage();
		}
	}

	const bool extraLayersOnly = drawsOnlyExtraLayers(locator.layer, parameters.palette);

	if (anyVariantLoading(scalingFactor, parameters))
	{
		// upscaling is still running - the 1x image is stretched to stand in for it
		RenderHandler::notifyPlaceholderDrawn();

		if (extraLayersOnly)
			return true;

		bool drawn = drawScaled(scaled[1].body, parameters.colorMultiplier, parameters.alphaValue, flip);

		if (parameters.effectColorMultiplier.a != ColorRGBA::ALPHA_TRANSPARENT)
			drawn = drawScaled(scaled[1].body, parameters.effectColorMultiplier, parameters.alphaValue, flip) && drawn;

		return drawn;
	}

	// the 1x image is on the GPU only to replace upscales while they are pending, and none is pending any more
	if (scalingFactor > 1)
		scaled[1].body->releaseTexture(parameters.palette);

	auto & variant = scaled.at(scalingFactor);
	bool drawn = true;

	if (variant.shadow)
	{
		if (unscaledShadows)
			drawn = drawScaled(variant.shadow, Colors::WHITE_TRUE, parameters.alphaValue, flip) && drawn;
		else
			drawn = drawNative(variant.shadow, Colors::WHITE_TRUE, parameters.alphaValue, flip) && drawn;
	}

	if (parameters.player != PlayerColor::CANNOT_DETERMINE && variant.playerColored.at(1 + parameters.player.getNum()))
	{
		// the player-coloured variant has never been mirrored - keep it that way here
		drawn = drawNative(variant.playerColored.at(1 + parameters.player.getNum()), Colors::WHITE_TRUE, parameters.alphaValue, ImageFlip{}) && drawn;
	}
	else
	{
		if (variant.body && !extraLayersOnly)
			drawn = drawNative(variant.body, parameters.colorMultiplier, parameters.alphaValue, flip) && drawn;

		if (variant.bodyGrayscale && parameters.effectColorMultiplier.a != ColorRGBA::ALPHA_TRANSPARENT)
			drawn = drawNative(variant.bodyGrayscale, parameters.effectColorMultiplier, parameters.alphaValue, flip) && drawn;
	}

	if (variant.overlay)
		drawn = drawNative(variant.overlay, parameters.ovelayColorMultiplier, static_cast<int>(parameters.alphaValue) * parameters.ovelayColorMultiplier.a / 255, flip) && drawn;

	return drawn;
}

void ScalableImageShared::draw(SDL_Surface * where, const Point & dest, const Rect * src, const ScalableImageParameters & parameters, int scalingFactor)
{
	// variants made so far may have freed their pixels - make them again, in sync so that this draw already gets them
	if(scalingFactor > 1 && !keepPixelsInMemory)
	{
		keepPixelsInMemory = true;
		dropVariants();
		releasedVariants.set();
	}

	forEachLayer(scalingFactor, parameters,
		[&](const ImageType & image, const ColorRGBA & color, uint8_t alpha, const ImageFlip & flip)
		{
			flippedCopy(image, flip)->scaledDraw(where, parameters.palette, dimensions() * scalingFactor, dest, src, color, alpha, locator.layer);
			return true;
		},
		[&](const ImageType & image, const ColorRGBA & color, uint8_t alpha, const ImageFlip & flip)
		{
			flippedCopy(image, flip)->draw(where, parameters.palette, dest, src, color, alpha, locator.layer);
			return true;
		});
}

bool ScalableImageShared::drawTexture(SDL_Renderer * renderer, const Point & dest, const Rect * src, const ScalableImageParameters & parameters, int scalingFactor)
{
	return forEachLayer(scalingFactor, parameters,
		[&](const ImageType & image, const ColorRGBA & color, uint8_t alpha, const ImageFlip & flip)
		{
			return image->scaledDrawTexture(renderer, parameters.palette, dimensions() * scalingFactor, dest, src, color, alpha, locator.layer, flip);
		},
		[&](const ImageType & image, const ColorRGBA & color, uint8_t alpha, const ImageFlip & flip)
		{
			return image->drawTexture(renderer, parameters.palette, dest, src, color, alpha, locator.layer, flip);
		});
}

void ScalableImageShared::setPermanent()
{
	permanent = true;
}

void ScalableImageShared::dropVariants()
{
	// The source at scale 1 stays: everything else is generated from it, and dropping it would
	// turn a rebuild into a file decode. The rest - upscales, player colours, grayscale - is
	// what actually weighs, and it can all be made again.
	std::shared_ptr<const ISharedImage> source = scaled[1].body;

	for(ScaledImage & variant : scaled)
		variant = ScaledImage{};

	scaled[1].body = source;
}

void ScalableImageShared::releaseMemory()
{
	if(permanent)
		return;

	dropVariants();
	releasedVariants.set();
}

size_t ScalableImageShared::bytesUsed() const
{
	size_t result = sizeof(ScalableImageShared);

	const auto & account = [&result](const ImageType & image)
	{
		if(image)
			result += image->bytesUsed();
	};

	for(const auto & variant : scaled)
	{
		// pointers, since copies would count as owners that share the cost of the image
		for(const auto * image : {&variant.shadow, &variant.body, &variant.overlay, &variant.bodyGrayscale})
			account(*image);

		for(const auto & image : variant.playerColored)
			account(image);
	}

	return result;
}

const SDL_Palette * ScalableImageShared::getPalette() const
{
	return scaled[1].body->getPalette();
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
	scaledImage = nullptr;

	// resized at 1x and upscaled afterwards, the same way as the image it is made from
	auto nativeImage = ENGINE->renderHandler().createImage(dimensions(), CanvasScalingPolicy::IGNORE);

	// drawn opaque, alpha is applied by the replacement
	const uint8_t alpha = parameters.alphaValue;
	parameters.alphaValue = SDL_ALPHA_OPAQUE;
	nativeImage->getCanvas().draw(*this, Point(0, 0));
	parameters.alphaValue = alpha;

	nativeImage->resizePixels(size, algorithm);

	scaledImage = ENGINE->renderHandler().createUpscalableImage(nativeImage, blitMode);
	scaledImage->setAlpha(parameters.alphaValue);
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
	if (scaledImage)
		return scaledImage->dimensions();
	return image->dimensions();
}

void ScalableImageInstance::setAlpha(uint8_t value)
{
	parameters.alphaValue = value;

	if (scaledImage)
		scaledImage->setAlpha(value);
}

void ScalableImageInstance::draw(SDL_Surface * where, const Point & pos, const Rect * src, int scalingFactor) const
{
	if (scaledImage)
		scaledImage->draw(where, pos, src, scalingFactor);
	else
		image->draw(where, pos, src, parameters, scalingFactor);
}

bool ScalableImageInstance::drawTexture(SDL_Renderer * renderer, const Point & pos, const Rect * src, int scalingFactor) const
{
	if (scaledImage)
		return scaledImage->drawTexture(renderer, pos, src, scalingFactor);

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
		image->prepareEffectImage();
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
	ImageType result = generateImage(mode, scalingFactor, color, upscalingSource);

	// upscaled variants can be made again from the 1x images, which always stay in memory
	if(result && scalingFactor > 1 && !keepPixelsInMemory)
		result->allowPixelRelease();

	return result;
}

std::shared_ptr<const ISharedImage> ScalableImageShared::generateImage(EImageBlitMode mode, int8_t scalingFactor, PlayerColor color, ImageType upscalingSource) const
{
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
	auto loadedFullMatchImage = ENGINE->renderHandler().loadScaledImage(loadingLocator);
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
		auto loadedImage = ENGINE->renderHandler().loadScaledImage(loadingLocator);
		if (loadedImage)
		{
			if (scaling == 1)
			{
				ScalableImageParameters parameters(getPalette(), mode);
				return loadedImage->scaleInteger(scalingFactor, parameters.palette, mode, !keepPixelsInMemory);
			}
			else
			{
				Point targetSize = scaled[1].body->dimensions() * scalingFactor;
				return loadedImage->scaleTo(targetSize, nullptr);
			}
		}
	}

	ScalableImageParameters parameters(getPalette(), mode);
	// if all else fails - use base (presumably, indexed) image and convert it to desired form
	if (color != PlayerColor::CANNOT_DETERMINE && parameters.palette)
		parameters.playerColored(color);

	if (drawsOnlyExtraLayers(mode, parameters.palette))
		return nullptr;

	const ImageType & source = upscalingSource ? upscalingSource : scaled[1].body;

	// a draw onto a surface uses the upscaled pixels right away
	return source->scaleInteger(scalingFactor, parameters.palette, mode, !keepPixelsInMemory);
}

ScalableImageShared::ImageType ScalableImageShared::loadUnscaledShadow(EImageBlitMode mode) const
{
	// a shadow provided as separate image, e.g. by a mod with 32-bit images
	if (auto loaded = loadOrGenerateImage(mode, 1, PlayerColor::CANNOT_DETERMINE, nullptr))
		return loaded;

	ScalableImageParameters parameters(getPalette(), mode);
	if (!parameters.palette)
		return nullptr;

	ImageType result = scaled[1].body->extractShadow(parameters.palette);
	if (!keepPixelsInMemory)
		result->allowPixelRelease();
	return result;
}

void ScalableImageShared::loadScaledImages(int8_t scalingFactor, PlayerColor color)
{
	if (scaled[scalingFactor].body == nullptr && scalingFactor != 1)
	{
		switch(locator.layer)
		{
			case EImageBlitMode::OPAQUE:
			case EImageBlitMode::COLORKEY:
			case EImageBlitMode::SIMPLE:
				scaled[scalingFactor].body = loadOrGenerateImage(locator.layer, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].body);
				break;

			case EImageBlitMode::WITH_SHADOW_AND_SELECTION:
			case EImageBlitMode::ONLY_BODY_HIDE_SELECTION:
				scaled[scalingFactor].body = loadOrGenerateImage(EImageBlitMode::ONLY_BODY_HIDE_SELECTION, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].body);
				break;
			case EImageBlitMode::WITH_SHADOW_AND_FLAG_COLOR:
			case EImageBlitMode::ONLY_BODY_HIDE_FLAG_COLOR:
				scaled[scalingFactor].body = loadOrGenerateImage(EImageBlitMode::ONLY_BODY_HIDE_FLAG_COLOR, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].body);
				break;

			case EImageBlitMode::WITH_SHADOW:
			case EImageBlitMode::ONLY_BODY_IGNORE_OVERLAY:
				scaled[scalingFactor].body = loadOrGenerateImage(EImageBlitMode::ONLY_BODY_IGNORE_OVERLAY, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].body);
				break;
		}
	}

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

	const auto loadShadow = [&]()
	{
		if (scaled[scalingFactor].shadow == nullptr)
		{
			std::optional<EImageBlitMode> shadowMode;
			switch(locator.layer)
			{
				case EImageBlitMode::WITH_SHADOW:
				case EImageBlitMode::ONLY_SHADOW_HIDE_SELECTION:
				case EImageBlitMode::WITH_SHADOW_AND_SELECTION:
					shadowMode = EImageBlitMode::ONLY_SHADOW_HIDE_SELECTION;
					break;
				case EImageBlitMode::ONLY_SHADOW_HIDE_FLAG_COLOR:
				case EImageBlitMode::WITH_SHADOW_AND_FLAG_COLOR:
					shadowMode = EImageBlitMode::ONLY_SHADOW_HIDE_FLAG_COLOR;
					break;
				default:
					break;
			}

			// at 1x the body is drawn with a palette that already shows the shadow
			if (shadowMode && unscaledShadows && scalingFactor > 1)
				scaled[scalingFactor].shadow = loadUnscaledShadow(*shadowMode);
			else if (shadowMode)
				scaled[scalingFactor].shadow = loadOrGenerateImage(*shadowMode, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].shadow);
		}
	};

	const auto loadOverlay = [&]()
	{
		if (scaled[scalingFactor].overlay == nullptr)
		{
			switch(locator.layer)
			{
				case EImageBlitMode::ONLY_FLAG_COLOR:
				case EImageBlitMode::WITH_SHADOW_AND_FLAG_COLOR:
					scaled[scalingFactor].overlay = loadOrGenerateImage(EImageBlitMode::ONLY_FLAG_COLOR, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].overlay);
					break;
				case EImageBlitMode::ONLY_SELECTION:
				case EImageBlitMode::WITH_SHADOW_AND_SELECTION:
					scaled[scalingFactor].overlay = loadOrGenerateImage(EImageBlitMode::ONLY_SELECTION, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].overlay);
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
	loadScaledImages(ENGINE->screenHandler().getScalingFactor(), color);
}

void ScalableImageShared::prepareEffectImage()
{
	int scalingFactor = ENGINE->screenHandler().getScalingFactor();

	if (scaled[scalingFactor].bodyGrayscale == nullptr)
	{
		switch(locator.layer)
		{
			case EImageBlitMode::WITH_SHADOW_AND_SELECTION:
				scaled[scalingFactor].bodyGrayscale = loadOrGenerateImage(EImageBlitMode::GRAYSCALE_BODY_HIDE_SELECTION, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].bodyGrayscale);
				break;
			default:
				break;
		}
	}
}
