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

#include <tbb/parallel_invoke.h>

#include <SDL_surface.h>

bool blitModeHasBody(EImageBlitMode mode)
{
	return mode != EImageBlitMode::ONLY_SHADOW && mode != EImageBlitMode::ONLY_OVERLAY;
}

bool blitModeHasShadow(EImageBlitMode mode)
{
	return mode == EImageBlitMode::WITH_SHADOW || mode == EImageBlitMode::WITH_SHADOW_AND_OVERLAY || mode == EImageBlitMode::ONLY_SHADOW;
}

bool blitModeHasOverlay(EImageBlitMode mode)
{
	return mode == EImageBlitMode::WITH_SHADOW_AND_OVERLAY || mode == EImageBlitMode::ONLY_OVERLAY;
}

EImageBlitMode sharedImageMode(EImageBlitMode mode)
{
	if (mode == EImageBlitMode::OPAQUE || mode == EImageBlitMode::COLORKEY)
		return EImageBlitMode::COLORKEY;
	return EImageBlitMode::WITH_SHADOW_AND_OVERLAY;
}

ScalableImageParameters::ScalableImageParameters(const SDL_Palette * originalPalette, EImageBlitMode blitMode)
	: blitMode(blitMode)
{
	if (originalPalette)
	{
		palette = SDL_AllocPalette(256);
		SDL_SetPaletteColors(palette, originalPalette->colors, 0, originalPalette->ncolors);
		preparePalette(originalPalette, blitMode);
	}
}

ScalableImageParameters::~ScalableImageParameters()
{
	if (palette)
		SDL_FreePalette(palette);
}

void ScalableImageParameters::preparePalette(const SDL_Palette * originalPalette, EImageBlitMode blitMode)
{
	if (blitMode == EImageBlitMode::GRAYSCALE_BODY)
		adjustPalette(originalPalette, blitMode, ColorFilter::genMuxerShifter( { 0.299, 0.587, 0.114, 0}, { 0.299, 0.587, 0.114, 0}, { 0.299, 0.587, 0.114, 0}, 1), 0);
}

void ScalableImageParameters::shiftPalette(const SDL_Palette * originalPalette, uint32_t firstColorID, uint32_t colorsToMove, uint32_t distanceToMove)
{
	std::vector<SDL_Color> shifterColors(colorsToMove);

	for(uint32_t i=0; i<colorsToMove; ++i)
		shifterColors[(i+distanceToMove)%colorsToMove] = originalPalette->colors[firstColorID + i];

	SDL_SetPaletteColors(palette, shifterColors.data(), firstColorID, colorsToMove);
}

void ScalableImageParameters::adjustPalette(const SDL_Palette * originalPalette, EImageBlitMode blitMode, const ColorFilter & shifter, uint32_t colorsToSkipMask)
{
	for(int i = 0; i < palette->ncolors; i++)
	{
		if(i < std::numeric_limits<uint32_t>::digits && ((colorsToSkipMask >> i) & 1) == 1)
			continue;

		palette->colors[i] = CSDL_Ext::toSDL(shifter.shiftColor(CSDL_Ext::fromSDL(originalPalette->colors[i])));
	}
}

ScalableImageShared::ScalableImageShared(const SharedImageLocator & locator, const ImageLayers & layers)
	:locator(locator)
{
	scaled[1].body[0] = layers.body;
	scaled[1].shadow[0] = layers.shadow;
	scaled[1].overlay[0] = layers.overlay;
	assert(scaled[1].body[0] != nullptr);
}

void ScalableImageShared::requestLayers(EImageBlitMode mode)
{
	const bool body = blitModeHasBody(mode) && !bodyRequested;
	const bool shadow = blitModeHasShadow(mode) && !shadowRequested;
	const bool overlay = blitModeHasOverlay(mode) && !overlayRequested;

	if (!body && !shadow && !overlay)
		return;

	bodyRequested |= body;
	shadowRequested |= shadow;
	overlayRequested |= overlay;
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

void ScalableImageShared::draw(SDL_Surface * where, const Point & dest, const Rect * src, const ScalableImageParameters & parameters, int scalingFactor)
{
	const auto & getFlippedImage = [&](FlippedImages & images){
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
	};

	const bool drawBody = blitModeHasBody(parameters.blitMode);
	const bool drawShadow = blitModeHasShadow(parameters.blitMode);
	const bool drawOverlay = blitModeHasOverlay(parameters.blitMode);
	const int overlayAlpha = static_cast<int>(parameters.alphaValue) * parameters.ovelayColorMultiplier.a / 255;

	bool shadowLoading = scaled.at(scalingFactor).shadow.at(0) && scaled.at(scalingFactor).shadow.at(0)->isLoading();
	bool bodyLoading = scaled.at(scalingFactor).body.at(0) && scaled.at(scalingFactor).body.at(0)->isLoading();
	bool overlayLoading = scaled.at(scalingFactor).overlay.at(0) && scaled.at(scalingFactor).overlay.at(0)->isLoading();
	bool grayscaleLoading = scaled.at(scalingFactor).bodyGrayscale.at(0) && scaled.at(scalingFactor).bodyGrayscale.at(0)->isLoading();
	bool playerLoading = parameters.player != PlayerColor::CANNOT_DETERMINE && scaled.at(scalingFactor).playerColored.at(1+parameters.player.getNum()) && scaled.at(scalingFactor).playerColored.at(1+parameters.player.getNum())->isLoading();

	if (shadowLoading || bodyLoading || overlayLoading || playerLoading || grayscaleLoading)
	{
		// upscaling is still running - the 1x images are stretched to stand in for it
		RenderHandler::notifyPlaceholderDrawn();
		const Point scaledSize = dimensions() * scalingFactor;

		if (drawShadow && scaled[1].shadow.at(0))
			getFlippedImage(scaled[1].shadow)->scaledDraw(where, nullptr, scaledSize, dest, src, Colors::WHITE_TRUE, parameters.alphaValue, parameters.blitMode);

		if (drawBody)
			getFlippedImage(scaled[1].body)->scaledDraw(where, parameters.palette, scaledSize, dest, src, parameters.colorMultiplier, parameters.alphaValue, parameters.blitMode);

		if (drawBody && parameters.effectColorMultiplier.a != ColorRGBA::ALPHA_TRANSPARENT)
			getFlippedImage(scaled[1].body)->scaledDraw(where, parameters.palette, scaledSize, dest, src, parameters.effectColorMultiplier, parameters.alphaValue, parameters.blitMode);

		if (drawOverlay && scaled[1].overlay.at(0))
			getFlippedImage(scaled[1].overlay)->scaledDraw(where, nullptr, scaledSize, dest, src, parameters.ovelayColorMultiplier, overlayAlpha, parameters.blitMode);
		return;
	}

	if (drawShadow && scaled.at(scalingFactor).shadow.at(0))
		getFlippedImage(scaled.at(scalingFactor).shadow)->draw(where, nullptr, dest, src, Colors::WHITE_TRUE, parameters.alphaValue, parameters.blitMode);

	if (drawBody && parameters.player != PlayerColor::CANNOT_DETERMINE && scaled.at(scalingFactor).playerColored.at(1+parameters.player.getNum()))
	{
		scaled.at(scalingFactor).playerColored.at(1+parameters.player.getNum())->draw(where, parameters.palette, dest, src, Colors::WHITE_TRUE, parameters.alphaValue, parameters.blitMode);
	}
	else if (drawBody)
	{
		if (scaled.at(scalingFactor).body.at(0))
			getFlippedImage(scaled.at(scalingFactor).body)->draw(where, parameters.palette, dest, src, parameters.colorMultiplier, parameters.alphaValue, parameters.blitMode);

		if (scaled.at(scalingFactor).bodyGrayscale.at(0) && parameters.effectColorMultiplier.a != ColorRGBA::ALPHA_TRANSPARENT)
			getFlippedImage(scaled.at(scalingFactor).bodyGrayscale)->draw(where, parameters.palette, dest, src, parameters.effectColorMultiplier, parameters.alphaValue, parameters.blitMode);
	}

	if (drawOverlay && scaled.at(scalingFactor).overlay.at(0))
		getFlippedImage(scaled.at(scalingFactor).overlay)->draw(where, nullptr, dest, src, parameters.ovelayColorMultiplier, overlayAlpha, parameters.blitMode);
}

const SDL_Palette * ScalableImageShared::getPalette() const
{
	return scaled[1].body[0]->getPalette();
}

std::shared_ptr<ScalableImageInstance> ScalableImageShared::createImageReference(EImageBlitMode mode)
{
	requestLayers(mode);
	return std::make_shared<ScalableImageInstance>(shared_from_this(), mode);
}

ScalableImageInstance::ScalableImageInstance(const std::shared_ptr<ScalableImageShared> & image, EImageBlitMode blitMode)
	:image(image)
	,parameters(image->getPalette(), blitMode)
{
	assert(image);
}

void ScalableImageInstance::scaleTo(const Point & size, EScalingAlgorithm algorithm)
{
	scaledImage = nullptr;

	auto newScaledImage = ENGINE->renderHandler().createImage(dimensions(), CanvasScalingPolicy::AUTO);

	newScaledImage->getCanvas().draw(*this, Point(0, 0));
	newScaledImage->scaleTo(size, algorithm);
	scaledImage = newScaledImage;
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
}

void ScalableImageInstance::draw(SDL_Surface * where, const Point & pos, const Rect * src, int scalingFactor) const
{
	if (scaledImage)
		scaledImage->draw(where, pos, src, scalingFactor);
	else
		image->draw(where, pos, src, parameters, scalingFactor);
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

		parameters.adjustPalette(image->getPalette(), parameters.blitMode, effectiveFilter, 0);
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
		parameters.adjustPalette(image->getPalette(), parameters.blitMode, shifter, colorsToSkipMask);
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
	bool optionalImage = !blitModeHasBody(mode) || mode == EImageBlitMode::GRAYSCALE_BODY || color != PlayerColor::CANNOT_DETERMINE;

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
				if (!blitModeHasBody(mode))
					return loadedImage->scaleInteger(scalingFactor, nullptr, mode);

				ScalableImageParameters parameters(getPalette(), mode);
				return loadedImage->scaleInteger(scalingFactor, parameters.palette, mode);
			}
			else
			{
				Point targetSize = scaled[1].body[0]->dimensions() * scalingFactor;
				return loadedImage->scaleTo(targetSize, nullptr);
			}
		}
	}

	// if all else fails - upscale 1x image of this layer
	if (!blitModeHasBody(mode))
		return upscalingSource ? upscalingSource->scaleInteger(scalingFactor, nullptr, mode) : nullptr;

	ScalableImageParameters parameters(getPalette(), mode);
	if (color != PlayerColor::CANNOT_DETERMINE && parameters.palette)
		parameters.playerColored(color);

	if (upscalingSource)
		return upscalingSource->scaleInteger(scalingFactor, parameters.palette, mode);
	else
		return scaled[1].body[0]->scaleInteger(scalingFactor, parameters.palette, mode);
}

void ScalableImageShared::loadScaledImages(int8_t scalingFactor, PlayerColor color)
{
	// interface images may be tiled, and need edges that tile seamlessly
	const EImageBlitMode bodyMode = locator.layer == EImageBlitMode::COLORKEY ? EImageBlitMode::COLORKEY : EImageBlitMode::ONLY_BODY;
	auto & variant = scaled[scalingFactor];

	if (bodyRequested)
	{
		if (variant.body[0] == nullptr && scalingFactor != 1)
			variant.body[0] = loadOrGenerateImage(bodyMode, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].body[0]);

		if (color != PlayerColor::CANNOT_DETERMINE && variant.playerColored[1+color.getNum()] == nullptr)
			variant.playerColored[1+color.getNum()] = loadOrGenerateImage(bodyMode, scalingFactor, color, scaled[1].playerColored[1+color.getNum()]);
	}

	const auto loadShadow = [&]()
	{
		if (shadowRequested && variant.shadow[0] == nullptr)
			variant.shadow[0] = loadOrGenerateImage(EImageBlitMode::ONLY_SHADOW, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].shadow[0]);
	};

	const auto loadOverlay = [&]()
	{
		if (overlayRequested && variant.overlay[0] == nullptr)
			variant.overlay[0] = loadOrGenerateImage(EImageBlitMode::ONLY_OVERLAY, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].overlay[0]);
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

	if (scaled[scalingFactor].bodyGrayscale[0] == nullptr)
	{
		switch(locator.layer)
		{
			case EImageBlitMode::WITH_SHADOW_AND_OVERLAY:
				scaled[scalingFactor].bodyGrayscale[0] = loadOrGenerateImage(EImageBlitMode::GRAYSCALE_BODY, scalingFactor, PlayerColor::CANNOT_DETERMINE, scaled[1].bodyGrayscale[0]);
				break;
			default:
				break;
		}
	}
}
