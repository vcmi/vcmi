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

#include "GpuResources.h"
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

/// SDL_SetPaletteColors, skipped if the colors are already there - every call marks the palette as changed,
/// which makes textures drawn with it upload their pixels again
static void setPaletteColors(SDL_Palette * palette, const SDL_Color * colors, int firstColor, int count)
{
	if (std::memcmp(palette->colors + firstColor, colors, count * sizeof(SDL_Color)) != 0)
		SDL_SetPaletteColors(palette, colors, firstColor, count);
}

static bool modeHasBody(EImageBlitMode mode)
{
	return mode != EImageBlitMode::ONLY_SHADOW && mode != EImageBlitMode::ONLY_OVERLAY;
}

static bool modeHasShadow(EImageBlitMode mode)
{
	return mode == EImageBlitMode::WITH_SHADOW || mode == EImageBlitMode::WITH_SHADOW_AND_OVERLAY || mode == EImageBlitMode::ONLY_SHADOW;
}

static bool modeHasOverlay(EImageBlitMode mode)
{
	return mode == EImageBlitMode::WITH_SHADOW_AND_OVERLAY || mode == EImageBlitMode::ONLY_OVERLAY;
}

ScalableImageParameters::ScalableImageParameters(const SDL_Palette * originalPalette, EImageBlitMode blitMode)
{
	if (originalPalette)
	{
		palette = SDL_CreatePalette(256);
		SDL_SetPaletteColors(palette, originalPalette->colors, 0, originalPalette->ncolors);

		if (blitMode == EImageBlitMode::GRAYSCALE_BODY)
			adjustPalette(originalPalette, ColorFilter::genMuxerShifter( { 0.299, 0.587, 0.114, 0}, { 0.299, 0.587, 0.114, 0}, { 0.299, 0.587, 0.114, 0}, 1), 0);
	}
}

ScalableImageParameters::~ScalableImageParameters()
{
	if (palette)
		SDL_DestroyPalette(palette);
}

void ScalableImageParameters::shiftPalette(const SDL_Palette * originalPalette, uint32_t firstColorID, uint32_t colorsToMove, uint32_t distanceToMove)
{
	std::vector<SDL_Color> shifterColors(colorsToMove);

	for(uint32_t i=0; i<colorsToMove; ++i)
		shifterColors[(i+distanceToMove)%colorsToMove] = originalPalette->colors[firstColorID + i];

	setPaletteColors(palette, shifterColors.data(), firstColorID, colorsToMove);
}

void ScalableImageParameters::adjustPalette(const SDL_Palette * originalPalette, const ColorFilter & shifter, uint32_t colorsToSkipMask)
{
	for(int i = 0; i < originalPalette->ncolors; i++)
	{
		// transparent color, or shadow in an image that is not split into layers
		if(originalPalette->colors[i].a != SDL_ALPHA_OPAQUE)
			continue;

		if(i < std::numeric_limits<uint32_t>::digits && ((colorsToSkipMask >> i) & 1) == 1)
			continue;

		SDL_Color shiftedColor = CSDL_Ext::toSDL(shifter.shiftColor(CSDL_Ext::fromSDL(originalPalette->colors[i])));
		setPaletteColors(palette, &shiftedColor, i, 1);
	}
}

ScalableImageShared::ScalableImageShared(const SharedImageLocator & locator, const std::shared_ptr<const ImageLayers> & source)
	:source(source)
	,locator(locator)
	,rendererGeneration(GpuResources::get().generation())
	,upscaleShadows(settings["video"]["upscaleShadows"].Bool())
{
	assert(source->body != nullptr);

	dropVariants();
	releasedVariants.reset();
	loadScaledImages(ENGINE->screenHandler().getScalingFactor(), PlayerColor::CANNOT_DETERMINE);
}

Point ScalableImageShared::dimensions() const
{
	return source->body->dimensions();
}

void ScalableImageShared::exportBitmap(const boost::filesystem::path & path, const ScalableImageParameters & parameters) const
{
	source->body->exportBitmap(path, parameters.palette);
}

bool ScalableImageShared::isTransparent(const Point & coords) const
{
	return source->body->isTransparent(coords);
}

Rect ScalableImageShared::contentRect() const
{
	return source->body->contentRect();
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

template<typename DrawScaled, typename DrawNative>
bool ScalableImageShared::forEachLayer(int scalingFactor, const ScalableImageParameters & parameters, const DrawScaled & drawScaled, const DrawNative & drawNative)
{
	const ImageFlip flip{parameters.flipVertical, parameters.flipHorizontal};

	// textures are destroyed with the renderer, and pixels of upscaled variants may be freed already
	const uint32_t currentGeneration = GpuResources::get().generation();
	if(scalingFactor > 1 && !keepPixelsInMemory && rendererGeneration != currentGeneration)
	{
		rendererGeneration = currentGeneration;
		dropVariants();
	}

	// Instances of different players share this image, so each player slot is generated on its own.
	// Upscaling runs on a worker thread, the check below draws the 1x image until it is finished.
	// Images composed at 1x need only the 1x image, variants of the interface scale stay released after such draw
	if(releasedVariants.any() && scalingFactor == ENGINE->screenHandler().getScalingFactor())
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

	const bool drawBody = modeHasBody(locator.layer);
	const uint8_t overlayAlpha = static_cast<int>(parameters.alphaValue) * parameters.ovelayColorMultiplier.a / 255;

	if (anyVariantLoading(scalingFactor, parameters))
	{
		// upscaling is still running - the 1x image is stretched to stand in for it
		RenderHandler::notifyPlaceholderDrawn();

		bool drawn = true;

		if (source->shadow && modeHasShadow(locator.layer))
			drawn = drawScaled(source->shadow, nullptr, Colors::WHITE_TRUE, parameters.alphaValue, flip) && drawn;

		if (drawBody)
			drawn = drawScaled(source->body, parameters.palette, parameters.colorMultiplier, parameters.alphaValue, flip) && drawn;

		if (drawBody && parameters.effectColorMultiplier.a != ColorRGBA::ALPHA_TRANSPARENT)
			drawn = drawScaled(source->body, parameters.palette, parameters.effectColorMultiplier, parameters.alphaValue, flip) && drawn;

		if (source->overlay && modeHasOverlay(locator.layer))
			drawn = drawScaled(source->overlay, nullptr, parameters.ovelayColorMultiplier, overlayAlpha, flip) && drawn;

		return drawn;
	}

	// texture of the 1x image is only needed while an upscale is pending
	if (scalingFactor > 1)
		source->body->releaseTexture(parameters.palette);

	auto & variant = scaled.at(scalingFactor);
	bool drawn = true;

	if (variant.shadow)
		drawn = drawScaled(variant.shadow, nullptr, Colors::WHITE_TRUE, parameters.alphaValue, flip) && drawn;

	if (drawBody && parameters.player != PlayerColor::CANNOT_DETERMINE && variant.playerColored.at(1 + parameters.player.getNum()))
	{
		drawn = drawNative(variant.playerColored.at(1 + parameters.player.getNum()), parameters.palette, Colors::WHITE_TRUE, parameters.alphaValue, flip) && drawn;
	}
	else if (drawBody)
	{
		if (variant.body)
			drawn = drawNative(variant.body, parameters.palette, parameters.colorMultiplier, parameters.alphaValue, flip) && drawn;

		if (variant.bodyGrayscale && parameters.effectColorMultiplier.a != ColorRGBA::ALPHA_TRANSPARENT)
			drawn = drawNative(variant.bodyGrayscale, parameters.palette, parameters.effectColorMultiplier, parameters.alphaValue, flip) && drawn;
	}

	if (variant.overlay)
		drawn = drawNative(variant.overlay, nullptr, parameters.ovelayColorMultiplier, overlayAlpha, flip) && drawn;

	return drawn;
}

void ScalableImageShared::draw(SDL_Surface * where, const Point & dest, const Rect * src, const ScalableImageParameters & parameters, int scalingFactor)
{
	// pixels may be freed already. They are generated in sync, since they are read by this draw
	if(scalingFactor > 1 && !keepPixelsInMemory)
	{
		keepPixelsInMemory = true;
		dropVariants();
	}

	forEachLayer(scalingFactor, parameters,
		[&](const ImageType & image, SDL_Palette * palette, const ColorRGBA & color, uint8_t alpha, const ImageFlip & flip)
		{
			flippedCopy(image, flip)->scaledDraw(where, palette, dimensions() * scalingFactor, dest, src, color, alpha, locator.layer);
			return true;
		},
		[&](const ImageType & image, SDL_Palette * palette, const ColorRGBA & color, uint8_t alpha, const ImageFlip & flip)
		{
			flippedCopy(image, flip)->draw(where, palette, dest, src, color, alpha, locator.layer);
			return true;
		});
}

bool ScalableImageShared::drawTexture(SDL_Renderer * renderer, const Point & dest, const Rect * src, const ScalableImageParameters & parameters, int scalingFactor)
{
	return forEachLayer(scalingFactor, parameters,
		[&](const ImageType & image, SDL_Palette * palette, const ColorRGBA & color, uint8_t alpha, const ImageFlip & flip)
		{
			return image->scaledDrawTexture(renderer, palette, dimensions() * scalingFactor, dest, src, color, alpha, locator.layer, flip);
		},
		[&](const ImageType & image, SDL_Palette * palette, const ColorRGBA & color, uint8_t alpha, const ImageFlip & flip)
		{
			return image->drawTexture(renderer, palette, dest, src, color, alpha, locator.layer, flip);
		});
}

void ScalableImageShared::setPermanent()
{
	permanent = true;
}

void ScalableImageShared::dropVariants()
{
	for(ScaledImage & variant : scaled)
		variant = ScaledImage{};

	scaled[1].body = source->body;
	scaled[1].shadow = modeHasShadow(locator.layer) ? source->shadow : nullptr;
	scaled[1].overlay = modeHasOverlay(locator.layer) ? source->overlay : nullptr;
	releasedVariants.set();
}

void ScalableImageShared::releaseMemory()
{
	if(permanent)
		return;

	dropVariants();
}

void ScalableImageShared::releaseTextures(const SDL_Palette * palette) const
{
	const auto & release = [palette](const ImageType & image)
	{
		if(image)
			image->releaseTexture(palette);
	};

	for(const auto & variant : scaled)
	{
		release(variant.shadow);
		release(variant.body);
		release(variant.overlay);
		release(variant.bodyGrayscale);

		for(const auto & image : variant.playerColored)
			release(image);
	}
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
	return source->body->getPalette();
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

ScalableImageInstance::~ScalableImageInstance()
{
	// textures are looked up by address and version of the palette, and a palette created later can have the same ones
	if (parameters.palette)
		image->releaseTextures(parameters.palette);
}

void ScalableImageInstance::scaleTo(const Point & size, EScalingAlgorithm algorithm)
{
	scaledImage = nullptr;

	// resized at 1x and upscaled afterwards, the same way as the image it is made from
	auto nativeImage = ENGINE->renderHandler().createImage(dimensions(), CanvasScalingPolicy::IGNORE);

	// drawn opaque, alpha is applied when scaledImage is drawn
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

		parameters.adjustPalette(image->getPalette(), effectiveFilter, 0);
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
		parameters.adjustPalette(image->getPalette(), shifter, colorsToSkipMask);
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
	if(result && scalingFactor > 1 && !keepPixelsInMemory && result != source->shadow)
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
	bool optionalImage = !modeHasBody(mode) || mode == EImageBlitMode::GRAYSCALE_BODY || color != PlayerColor::CANNOT_DETERMINE;

	if (scalingFactor == 1)
	{
		// this block should never be called for 'body' layer - that image is loaded unconditionally before construction
		assert(optionalImage);
		return nullptr;
	}

	// not upscaled here, but stretched when drawn
	const bool unscaledShadow = !upscaleShadows && mode == EImageBlitMode::ONLY_SHADOW;

	// alternatively, find largest pre-scaled image, load it and rescale to desired scaling
	// the 1x image is only useful for optional images, other images are scaled from the base image below
	for (int8_t scaling = 4; scaling > (optionalImage ? 0 : 1); --scaling)
	{
		loadingLocator.scalingFactor = scaling;
		auto loadedImage = ENGINE->renderHandler().loadScaledImage(loadingLocator);
		if (loadedImage)
		{
			if (unscaledShadow && scaling < scalingFactor)
				return loadedImage;

			if (scaling == 1)
			{
				ScalableImageParameters parameters(modeHasBody(mode) ? getPalette() : nullptr, mode);
				return loadedImage->scaleInteger(scalingFactor, parameters.palette, mode, !keepPixelsInMemory);
			}
			else
			{
				Point targetSize = source->body->dimensions() * scalingFactor;
				return loadedImage->scaleTo(targetSize, nullptr);
			}
		}
	}

	if (!modeHasBody(mode))
	{
		if (!upscalingSource || unscaledShadow)
			return upscalingSource;
		return upscalingSource->scaleInteger(scalingFactor, nullptr, mode, !keepPixelsInMemory);
	}

	ScalableImageParameters parameters(getPalette(), mode);
	// if all else fails - use base (presumably, indexed) image and convert it to desired form
	if (color != PlayerColor::CANNOT_DETERMINE && parameters.palette)
		parameters.playerColored(color);

	// a draw onto a surface uses the upscaled pixels right away
	return (upscalingSource ? upscalingSource : source->body)->scaleInteger(scalingFactor, parameters.palette, mode, !keepPixelsInMemory);
}

void ScalableImageShared::loadScaledImages(int8_t scalingFactor, PlayerColor color)
{
	ScaledImage & variant = scaled[scalingFactor];

	if (modeHasBody(locator.layer))
	{
		const EImageBlitMode bodyMode = isSpriteMode(locator.layer) ? EImageBlitMode::ONLY_BODY : locator.layer;

		if (variant.body == nullptr)
			variant.body = loadOrGenerateImage(bodyMode, scalingFactor, PlayerColor::CANNOT_DETERMINE, source->body);

		if (color != PlayerColor::CANNOT_DETERMINE)
		{
			const size_t slot = 1 + color.getNum();
			if (variant.playerColored[slot] == nullptr)
				variant.playerColored[slot] = loadOrGenerateImage(bodyMode, scalingFactor, color, scaled[1].playerColored[slot]);
		}
	}

	const auto loadShadow = [&]()
	{
		if (modeHasShadow(locator.layer) && variant.shadow == nullptr)
			variant.shadow = loadOrGenerateImage(EImageBlitMode::ONLY_SHADOW, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].shadow);
	};

	const auto loadOverlay = [&]()
	{
		if (modeHasOverlay(locator.layer) && variant.overlay == nullptr)
			variant.overlay = loadOrGenerateImage(EImageBlitMode::ONLY_OVERLAY, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].overlay);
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

	if (locator.layer == EImageBlitMode::WITH_SHADOW_AND_OVERLAY && scaled[scalingFactor].bodyGrayscale == nullptr)
		scaled[scalingFactor].bodyGrayscale = loadOrGenerateImage(EImageBlitMode::GRAYSCALE_BODY, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].bodyGrayscale);
}
