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

#include <SDL3/SDL_surface.h>

bool blitModeHasBody(EImageBlitMode mode)
{
	switch(mode)
	{
		case EImageBlitMode::ONLY_SHADOW_HIDE_SELECTION:
		case EImageBlitMode::ONLY_SHADOW_HIDE_FLAG_COLOR:
		case EImageBlitMode::ONLY_SELECTION:
		case EImageBlitMode::ONLY_FLAG_COLOR:
			return false;
		default:
			return true;
	}
}

bool blitModeHasShadow(EImageBlitMode mode)
{
	switch(mode)
	{
		case EImageBlitMode::SIMPLE:
		case EImageBlitMode::WITH_SHADOW:
		case EImageBlitMode::WITH_SHADOW_AND_SELECTION:
		case EImageBlitMode::WITH_SHADOW_AND_FLAG_COLOR:
		case EImageBlitMode::ONLY_SHADOW_HIDE_SELECTION:
		case EImageBlitMode::ONLY_SHADOW_HIDE_FLAG_COLOR:
			return true;
		default:
			return false;
	}
}

bool blitModeHasOverlay(EImageBlitMode mode)
{
	switch(mode)
	{
		case EImageBlitMode::WITH_SHADOW_AND_SELECTION:
		case EImageBlitMode::WITH_SHADOW_AND_FLAG_COLOR:
		case EImageBlitMode::ONLY_SELECTION:
		case EImageBlitMode::ONLY_FLAG_COLOR:
			return true;
		default:
			return false;
	}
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
	if (blitMode == EImageBlitMode::GRAYSCALE_BODY_HIDE_SELECTION)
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

		// SDL_SetPaletteColors, not a direct write to colors[] - it bumps SDL_Palette::version,
		// which is how a cached GPU texture notices this palette changed under it
		SDL_Color shiftedColor = CSDL_Ext::toSDL(shifter.shiftColor(CSDL_Ext::fromSDL(originalPalette->colors[i])));
		SDL_SetPaletteColors(palette, &shiftedColor, i, 1);
	}
}

ScalableImageShared::ScalableImageShared(const SharedImageLocator & locator, const ImageLayers & layers)
	:locator(locator)
{
	scaled[1].body[0] = layers.body;
	scaled[1].shadow[0] = layers.shadow;
	scaled[1].overlay[0] = layers.overlay;
	assert(scaled[1].body[0] != nullptr);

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

bool ScalableImageShared::anyVariantLoading(int scalingFactor, const ScalableImageParameters & parameters) const
{
	const auto & variant = scaled.at(scalingFactor);

	const auto isLoading = [](const ImageType & image){ return image && image->isLoading(); };

	if (parameters.player != PlayerColor::CANNOT_DETERMINE && isLoading(variant.playerColored.at(1 + parameters.player.getNum())))
		return true;

	return isLoading(variant.shadow.at(0)) || isLoading(variant.body.at(0)) || isLoading(variant.overlay.at(0)) || isLoading(variant.bodyGrayscale.at(0));
}

template<typename DrawScaled, typename DrawNative>
bool ScalableImageShared::forEachLayer(int scalingFactor, const ScalableImageParameters & parameters, bool mirrorWhileDrawing, const DrawScaled & drawScaled, const DrawNative & drawNative)
{
	// either the caller mirrors as it draws and gets the plain image, or it gets a mirrored copy
	const ImageFlip flip = mirrorWhileDrawing ? ImageFlip{parameters.flipVertical, parameters.flipHorizontal} : ImageFlip{};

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

	const bool drawBody = blitModeHasBody(locator.layer);

	const auto & pick = [&](FlippedImages & images) -> const ImageType &
	{
		return mirrorWhileDrawing ? images[0] : selectFlipped(images, parameters);
	};

	const int overlayAlpha = static_cast<int>(parameters.alphaValue) * parameters.ovelayColorMultiplier.a / 255;

	if (anyVariantLoading(scalingFactor, parameters))
	{
		// upscaling is still running - the 1x images are stretched to stand in for it
		RenderHandler::notifyPlaceholderDrawn();

		auto & variant = scaled[1];
		bool drawn = true;

		if (variant.shadow.at(0))
			drawn = drawScaled(pick(variant.shadow), nullptr, Colors::WHITE_TRUE, parameters.alphaValue, flip) && drawn;

		if (drawBody)
			drawn = drawScaled(pick(variant.body), parameters.palette, parameters.colorMultiplier, parameters.alphaValue, flip) && drawn;

		if (drawBody && parameters.effectColorMultiplier.a != ColorRGBA::ALPHA_TRANSPARENT)
			drawn = drawScaled(pick(variant.body), parameters.palette, parameters.effectColorMultiplier, parameters.alphaValue, flip) && drawn;

		if (variant.overlay.at(0))
			drawn = drawScaled(pick(variant.overlay), nullptr, parameters.ovelayColorMultiplier, overlayAlpha, flip) && drawn;

		return drawn;
	}

	auto & variant = scaled.at(scalingFactor);
	bool drawn = true;

	if (variant.shadow.at(0))
		drawn = drawNative(pick(variant.shadow), nullptr, Colors::WHITE_TRUE, parameters.alphaValue, flip) && drawn;

	if (drawBody && parameters.player != PlayerColor::CANNOT_DETERMINE && variant.playerColored.at(1 + parameters.player.getNum()))
	{
		// the player-coloured variant has never been mirrored - keep it that way here
		drawn = drawNative(variant.playerColored.at(1 + parameters.player.getNum()), parameters.palette, Colors::WHITE_TRUE, parameters.alphaValue, ImageFlip{}) && drawn;
	}
	else if (drawBody)
	{
		if (variant.body.at(0))
			drawn = drawNative(pick(variant.body), parameters.palette, parameters.colorMultiplier, parameters.alphaValue, flip) && drawn;

		if (variant.bodyGrayscale.at(0) && parameters.effectColorMultiplier.a != ColorRGBA::ALPHA_TRANSPARENT)
			drawn = drawNative(pick(variant.bodyGrayscale), parameters.palette, parameters.effectColorMultiplier, parameters.alphaValue, flip) && drawn;
	}

	if (variant.overlay.at(0))
		drawn = drawNative(pick(variant.overlay), nullptr, parameters.ovelayColorMultiplier, overlayAlpha, flip) && drawn;

	return drawn;
}

void ScalableImageShared::draw(SDL_Surface * where, const Point & dest, const Rect * src, const ScalableImageParameters & parameters, int scalingFactor)
{
	forEachLayer(scalingFactor, parameters, false,
		[&](const ImageType & image, SDL_Palette * palette, const ColorRGBA & color, uint8_t alpha, const ImageFlip &)
		{
			image->scaledDraw(where, palette, dimensions() * scalingFactor, dest, src, color, alpha, locator.layer);
			return true;
		},
		[&](const ImageType & image, SDL_Palette * palette, const ColorRGBA & color, uint8_t alpha, const ImageFlip &)
		{
			image->draw(where, palette, dest, src, color, alpha, locator.layer);
			return true;
		});
}

bool ScalableImageShared::drawTexture(SDL_Renderer * renderer, const Point & dest, const Rect * src, const ScalableImageParameters & parameters, int scalingFactor)
{
	// mirroring during the draw needs the whole image: a source rectangle would have to be
	// mirrored along with it, so those keep taking the mirrored copy
	const bool mirrorWhileDrawing = src == nullptr;

	return forEachLayer(scalingFactor, parameters, mirrorWhileDrawing,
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

void ScalableImageShared::releaseMemory()
{
	if(permanent)
		return;

	// The sources at scale 1 stay: everything else is generated from them, and dropping them would
	// turn a rebuild into a file decode. The rest - upscales, mirrored copies, player colours,
	// grayscale - is what actually weighs, and it can all be made again.
	const ScaledImage source = scaled[1];

	for(ScaledImage & variant : scaled)
		variant = ScaledImage{};

	scaled[1].body[0] = source.body[0];
	scaled[1].shadow[0] = source.shadow[0];
	scaled[1].overlay[0] = source.overlay[0];
	releasedVariants.set();
}

size_t ScalableImageShared::bytesUsed() const
{
	// an image that cannot be flipped hands out itself for every flip, so the same instance
	// can sit in several slots - count it once
	std::set<const ISharedImage *> counted;
	size_t result = sizeof(ScalableImageShared);

	const auto & account = [&counted, &result](const ImageType & image)
	{
		if(image && counted.insert(image.get()).second)
			result += image->bytesUsed();
	};

	for(const auto & variant : scaled)
	{
		for(const auto & group : {variant.shadow, variant.body, variant.overlay, variant.bodyGrayscale})
			for(const auto & image : group)
				account(image);

		for(const auto & image : variant.playerColored)
			account(image);
	}

	return result;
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
	loadScaledImages(ENGINE->screenHandler().getScalingFactor(), color);
}

void ScalableImageShared::prepareEffectImage()
{
	int scalingFactor = ENGINE->screenHandler().getScalingFactor();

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
