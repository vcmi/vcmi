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

#include <tbb/parallel_for_each.h>

#include <SDL3/SDL_surface.h>

static ColorFilter grayscaleFilter()
{
	return ColorFilter::genMuxerShifter( { 0.299, 0.587, 0.114, 0}, { 0.299, 0.587, 0.114, 0}, { 0.299, 0.587, 0.114, 0}, 1);
}

/// SDL_SetPaletteColors, skipped if the colors are already there - every call marks the palette as changed,
/// which makes textures drawn with it upload their pixels again
static void setPaletteColors(SDL_Palette * palette, const SDL_Color * colors, int firstColor, int count)
{
	if (std::memcmp(palette->colors + firstColor, colors, count * sizeof(SDL_Color)) != 0)
		SDL_SetPaletteColors(palette, colors, firstColor, count);
}

ScalableImageParameters::ScalableImageParameters(const SDL_Palette * originalPalette, EImageBlitMode blitMode)
	:blitMode(blitMode)
	,originalPalette(originalPalette)
{
}

ScalableImageParameters::~ScalableImageParameters()
{
	if (palette)
		SDL_DestroyPalette(palette);
}

bool ScalableImageParameters::createPalette()
{
	if (!palette && originalPalette)
	{
		palette = SDL_CreatePalette(256);
		SDL_SetPaletteColors(palette, originalPalette->colors, 0, originalPalette->ncolors);
	}
	return palette != nullptr;
}

void ScalableImageParameters::shiftPalette(uint32_t firstColorID, uint32_t colorsToMove, uint32_t distanceToMove)
{
	if (!createPalette())
		return;

	std::vector<SDL_Color> shifterColors(colorsToMove);

	for(uint32_t i=0; i<colorsToMove; ++i)
		shifterColors[(i+distanceToMove)%colorsToMove] = originalPalette->colors[firstColorID + i];

	setPaletteColors(palette, shifterColors.data(), firstColorID, colorsToMove);
}

void ScalableImageParameters::recolorForPlayer(PlayerColor playerColor)
{
	if (createPalette())
		graphics->setPlayerPalette(palette, playerColor);
}

void ScalableImageParameters::adjustPalette(const ColorFilter & shifter, uint32_t colorsToSkipMask)
{
	if (!createPalette())
		return;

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

ScalableImageShared::ScalableImageShared(const SharedImageLocator & locator, const ImageLayers & source)
	:source(source)
	,locator(locator)
	,rendererGeneration(GpuResources::get().generation())
	,upscaleShadows(settings["video"]["upscaleShadows"].Bool())
{
	assert(source.body != nullptr);
	dropVariants();
}

Point ScalableImageShared::dimensions() const
{
	return source.body->dimensions();
}

void ScalableImageShared::exportBitmap(const boost::filesystem::path & path, const ScalableImageParameters & parameters) const
{
	source.body->exportBitmap(path, parameters.palette);
}

bool ScalableImageShared::isTransparent(const Point & coords) const
{
	return source.body->isTransparent(coords);
}

Rect ScalableImageShared::contentRect() const
{
	return source.body->contentRect();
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

PlayerColor ScalableImageShared::getPlayer(Layer layer)
{
	const PlayerColor player(layer - PLAYER_COLORED);
	return player.isValidPlayer() ? player : PlayerColor::NEUTRAL;
}

ScalableImageShared::DrawnLayers ScalableImageShared::getDrawnLayers(const ScalableImageParameters & parameters)
{
	const EImageBlitMode mode = parameters.blitMode;
	DrawnLayers result;

	if (mode == EImageBlitMode::WITH_SHADOW || mode == EImageBlitMode::WITH_SHADOW_AND_OVERLAY || mode == EImageBlitMode::ONLY_SHADOW)
		result.push_back({SHADOW, Colors::WHITE_TRUE, parameters.alphaValue});

	if (mode != EImageBlitMode::ONLY_SHADOW && mode != EImageBlitMode::ONLY_OVERLAY)
	{
		int body = BODY;
		if (parameters.player != PlayerColor::CANNOT_DETERMINE)
			body = PLAYER_COLORED + (parameters.player.isValidPlayer() ? parameters.player.getNum() : PlayerColor::PLAYER_LIMIT_I);

		result.push_back({static_cast<Layer>(body), Colors::WHITE_TRUE, parameters.alphaValue});

		if (parameters.effectColorMultiplier.a != ColorRGBA::ALPHA_TRANSPARENT)
			result.push_back({GRAYSCALE, parameters.effectColorMultiplier, parameters.alphaValue});
	}

	if (mode == EImageBlitMode::WITH_SHADOW_AND_OVERLAY || mode == EImageBlitMode::ONLY_OVERLAY)
		result.push_back({OVERLAY, parameters.overlayColorMultiplier, static_cast<uint8_t>(parameters.alphaValue * parameters.overlayColorMultiplier.a / 255)});

	return result;
}

template<typename DrawImage>
bool ScalableImageShared::drawLayers(int scalingFactor, const ScalableImageParameters & parameters, const DrawImage & drawImage)
{
	// textures are destroyed with the renderer, and pixels of upscaled variants may be freed already
	const uint32_t currentGeneration = GpuResources::get().generation();
	if(scalingFactor > 1 && !keepPixelsInMemory && rendererGeneration != currentGeneration)
	{
		rendererGeneration = currentGeneration;
		dropVariants();
	}

	const DrawnLayers drawnLayers = getDrawnLayers(parameters);
	loadLayers(drawnLayers, scalingFactor);

	const bool isUpscaling = std::ranges::any_of(drawnLayers, [&](const DrawnLayer & drawn)
	{
		const ImageType & image = scaled.at(scalingFactor).layers[drawn.layer];
		return image && image->isLoading();
	});

	if (isUpscaling)
	{
		// upscaling is still running on a worker thread - 1x images are stretched to stand in for its result
		RenderHandler::notifyPlaceholderDrawn();
		loadLayers(drawnLayers, 1);
	}

	bool result = true;
	for (const DrawnLayer & drawn : drawnLayers)
	{
		const ImageType & original = scaled[1].layers[drawn.layer];
		const ImageType & image = isUpscaling ? original : scaled[scalingFactor].layers[drawn.layer];
		if (!image)
			continue;

		const bool isBody = drawn.layer != SHADOW && drawn.layer != OVERLAY;
		const bool isStretched = isUpscaling || drawn.layer == SHADOW;
		SDL_Palette * palette = isBody ? parameters.palette : nullptr;

		result = drawImage(image, palette, isStretched ? dimensions() * scalingFactor : image->dimensions(), drawn) && result;

		// texture of the 1x image is only needed while an upscale is pending
		if (original && original != image)
			original->releaseTexture(palette);
	}
	return result;
}

void ScalableImageShared::draw(SDL_Surface * where, const Point & dest, const Rect * src, const ScalableImageParameters & parameters, int scalingFactor)
{
	// pixels may be freed already. They are generated in sync, since they are read by this draw
	if(scalingFactor > 1 && !keepPixelsInMemory)
	{
		keepPixelsInMemory = true;
		dropVariants();
	}

	const ImageFlip flip{parameters.flipVertical, parameters.flipHorizontal};

	drawLayers(scalingFactor, parameters, [&](const ImageType & image, SDL_Palette * palette, const Point & size, const DrawnLayer & drawn)
	{
		flippedCopy(image, flip)->scaledDraw(where, palette, size, dest, src, drawn.color, drawn.alpha, parameters.blitMode);
		return true;
	});
}

bool ScalableImageShared::drawTexture(SDL_Renderer * renderer, const Point & dest, const Rect * src, const ScalableImageParameters & parameters, int scalingFactor)
{
	const ImageFlip flip{parameters.flipVertical, parameters.flipHorizontal};

	return drawLayers(scalingFactor, parameters, [&](const ImageType & image, SDL_Palette * palette, const Point & size, const DrawnLayer & drawn)
	{
		return image->scaledDrawTexture(renderer, palette, size, dest, src, drawn.color, drawn.alpha, parameters.blitMode, flip);
	});
}

void ScalableImageShared::setPermanent()
{
	permanent = true;
}

void ScalableImageShared::dropVariants()
{
	scaled = {};

	// The source is kept, since recreating it requires decoding the file
	for(const auto & [layer, image] : {std::pair(BODY, source.body), std::pair(SHADOW, source.shadow), std::pair(OVERLAY, source.overlay)})
	{
		scaled[1].layers[layer] = image;
		scaled[1].isLoaded[layer] = image != nullptr;
	}
}

void ScalableImageShared::releaseMemory()
{
	if(permanent)
		return;

	dropVariants();
}

void ScalableImageShared::releaseTextures(const SDL_Palette * palette) const
{
	for(const auto & variant : scaled)
		for(const auto & image : variant.layers)
			if(image)
				image->releaseTexture(palette);
}

size_t ScalableImageShared::bytesUsed() const
{
	size_t result = sizeof(ScalableImageShared);

	// every owner of an image pays for its part
	for(const auto * image : {&source.body, &source.shadow, &source.overlay})
		if(*image)
			result += (*image)->bytesUsed();

	for(const auto & variant : scaled)
		for(const auto & image : variant.layers)
			if(image)
				result += image->bytesUsed();

	return result;
}

const SDL_Palette * ScalableImageShared::getPalette() const
{
	return source.body->getPalette();
}

std::shared_ptr<ScalableImageInstance> ScalableImageShared::createImageReference(EImageBlitMode mode)
{
	return std::make_shared<ScalableImageInstance>(shared_from_this(), mode);
}

ScalableImageInstance::ScalableImageInstance(const std::shared_ptr<ScalableImageShared> & image, EImageBlitMode blitMode)
	:image(image)
	,parameters(image->getPalette(), blitMode)
{
	assert(image);
	image->prepareLayers(parameters);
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

	scaledImage = ENGINE->renderHandler().createUpscalableImage(nativeImage, parameters.blitMode);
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
	parameters.overlayColorMultiplier = color;
}

void ScalableImageInstance::setEffectColor(const ColorRGBA & color)
{
	const bool hadEffect = parameters.effectColorMultiplier.a != ColorRGBA::ALPHA_TRANSPARENT;
	const bool hasEffect = color.a != ColorRGBA::ALPHA_TRANSPARENT;
	parameters.effectColorMultiplier = color;

	if (hadEffect || hasEffect)
	{
		const auto effectStrengthFilter = ColorFilter::genRangeShifter( 0, 0, 0, color.r / 255.f, color.g / 255.f, color.b / 255.f);
		const auto effectFilter = ColorFilter::genCombined(grayscaleFilter(), effectStrengthFilter);
		const auto effectiveFilter = ColorFilter::genInterpolated(ColorFilter::genEmptyShifter(), effectFilter, color.a / 255.f);

		parameters.adjustPalette(effectiveFilter, 0);
	}

	image->prepareLayers(parameters);
}

void ScalableImageInstance::playerColored(const PlayerColor & player)
{
	parameters.player = player;
	parameters.recolorForPlayer(player);
	image->prepareLayers(parameters);
}

void ScalableImageInstance::shiftPalette(uint32_t firstColorID, uint32_t colorsToMove, uint32_t distanceToMove)
{
	parameters.shiftPalette(firstColorID, colorsToMove, distanceToMove);
}

void ScalableImageInstance::adjustPalette(const ColorFilter & shifter, uint32_t colorsToSkipMask)
{
	parameters.adjustPalette(shifter, colorsToSkipMask);
}

void ScalableImageInstance::horizontalFlip()
{
	parameters.flipHorizontal = !parameters.flipHorizontal;
}

void ScalableImageInstance::verticalFlip()
{
	parameters.flipVertical = !parameters.flipVertical;
}

void ScalableImageShared::prepareLayers(const ScalableImageParameters & parameters)
{
	loadLayers(getDrawnLayers(parameters), ENGINE->screenHandler().getScalingFactor());
}

void ScalableImageShared::loadLayers(const DrawnLayers & drawnLayers, int scalingFactor)
{
	if (std::ranges::all_of(drawnLayers, [&](const DrawnLayer & drawn) { return scaled.at(scalingFactor).isLoaded[drawn.layer]; }))
		return;

	const auto & load = [&](const DrawnLayer & drawn) { getLayer(drawn.layer, scalingFactor); };

	// generated shadow and outline are expensive and independent from each other
	if (locator.generateShadow && locator.generateOverlay)
		tbb::parallel_for_each(drawnLayers.begin(), drawnLayers.end(), load);
	else
		std::ranges::for_each(drawnLayers, load);
}

ScalableImageShared::ImageType ScalableImageShared::getLayer(Layer layer, int scalingFactor)
{
	ImageType & image = scaled.at(scalingFactor).layers[layer];
	bool & isLoaded = scaled.at(scalingFactor).isLoaded[layer];

	if (!isLoaded)
	{
		image = generateLayer(layer, scalingFactor);
		isLoaded = true;

		// upscaled images can be made again from the 1x ones, which always stay in memory
		if (image && scalingFactor > 1 && !keepPixelsInMemory && image != scaled[1].layers[layer])
			image->allowPixelRelease();
	}
	return image;
}

ScalableImageShared::ImageType ScalableImageShared::generateLayer(Layer layer, int scalingFactor)
{
	const bool isPlayerColored = layer >= PLAYER_COLORED;
	const bool isStretched = layer == SHADOW && !upscaleShadows; // when drawn

	if (scalingFactor == 1)
	{
		// effects on an indexed image are applied to its palette
		if (layer == GRAYSCALE)
			return getPalette() ? nullptr : source.body;

		const ImageType image = loadLayerFile(layer, 1);
		return !image && isPlayerColored ? source.body : image;
	}

	// best case - requested image is already available in filesystem. Otherwise, use the largest image that is already upscaled
	for (int scale : {scalingFactor, 4, 3, 2})
	{
		if (const ImageType image = loadLayerFile(layer, scale))
		{
			if (scale == scalingFactor || (isStretched && scale < scalingFactor))
				return image;
			return image->scaleTo(dimensions() * scalingFactor, nullptr);
		}
	}

	const ImageType original = layer == GRAYSCALE ? source.body : getLayer(layer, 1);
	if (!original || isStretched)
		return original;

	ScalableImageParameters parameters(original == source.body ? getPalette() : nullptr, locator.layer);
	if (isPlayerColored)
		parameters.recolorForPlayer(getPlayer(layer));
	if (layer == GRAYSCALE)
		parameters.adjustPalette(grayscaleFilter(), 0);

	// a draw onto a surface uses the upscaled pixels right away
	return original->scaleInteger(scalingFactor, parameters.palette, locator.layer, !keepPixelsInMemory);
}

ScalableImageShared::ImageType ScalableImageShared::loadLayerFile(Layer layer, int scalingFactor) const
{
	ImageLocator file;
	static_cast<SharedImageLocator &>(file) = locator;

	file.scalingFactor = scalingFactor;
	file.layer = EImageBlitMode::ONLY_BODY;
	if (layer == SHADOW)
		file.layer = EImageBlitMode::ONLY_SHADOW;
	if (layer == OVERLAY)
		file.layer = EImageBlitMode::ONLY_OVERLAY;
	if (layer >= PLAYER_COLORED)
		file.playerColored = getPlayer(layer);

	return ENGINE->renderHandler().loadScaledImage(file);
}
