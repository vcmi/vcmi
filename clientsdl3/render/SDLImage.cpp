/*
 * SDLImage.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "SDLImage.h"
#include "GpuResources.h"
#include "RenderHandler.h"

#include "SDLImageLoader.h"
#include "SDLImageScaler.h"
#include "SDL_Extensions.h"

#include "render/ColorFilter.h"
#include "render/CBitmapHandler.h"
#include "render/CDefFile.h"
#include "CMT.h"
#include "GameEngine.h"
#include "IScreenHandler.h"

#include "lib/AsyncRunner.h"
#include "lib/CConfigHandler.h"
#include "lib/texts/TextOperations.h"

#include <tbb/parallel_for.h>

#include <SDL3_image/SDL_image.h>
#include <SDL3/SDL_render.h>
#include <SDL3/SDL_surface.h>
#include <SDL3/SDL_version.h>

class SDLImageLoader;

/// Black colors with alpha equal to their index. One palette for textures of all shadows, rendering thread only
static SDL_Palette * shadowMaskPalette()
{
	static SDL_Palette * const palette = []()
	{
		std::array<SDL_Color, 256> colors{};
		for (size_t i = 0; i < colors.size(); ++i)
			colors[i].a = i;

		SDL_Palette * result = SDL_CreatePalette(colors.size());
		SDL_SetPaletteColors(result, colors.data(), 0, colors.size());
		return result;
	}();
	return palette;
}

int IImage::width() const
{
	return dimensions().x;
}

int IImage::height() const
{
	return dimensions().y;
}

SDLImageShared::SDLImageShared(const CDefFile * data, const AnimationPath & filename, size_t frame, size_t group)
	: margins(0, 0),
	fullSize(0, 0),
	sourceName(filename.getOriginalName() + ", group " + std::to_string(group) + ", frame " + std::to_string(frame) + " (" + data->getName(frame, group) + ")")
{
	SDLImageLoader loader(this);
	data->loadFrame(frame, group, loader);
}

SDLImageShared::SDLImageShared(SDL_Surface * from, bool premultipliedAlpha)
	: margins(0, 0),
	fullSize(0, 0),
	premultipliedAlpha(premultipliedAlpha)
{
	surf = from;
	if (surf == nullptr)
		return;

	surf->refcount++;
	fullSize.x = surf->w;
	fullSize.y = surf->h;
}

SDLImageShared::SDLImageShared(const ImagePath & filename, bool optimizeImage)
	: margins(0, 0),
	fullSize(0, 0),
	sourceName(filename.getOriginalName())
{
	surf = BitmapHandler::loadBitmap(filename);

	if(surf == nullptr)
	{
		logGlobal->error("Error: failed to load image %s", filename.getOriginalName());
		return;
	}
	else
	{
		fullSize.x = surf->w;
		fullSize.y = surf->h;

		if(optimizeImage)
			optimizeSurface();
	}
}

void SDLImageShared::scaledDraw(SDL_Surface * where, SDL_Palette * palette, const Point & scaleTo, const Point & dest, const Rect * src, const ColorRGBA & colorMultiplier, uint8_t alpha, EImageBlitMode mode) const
{
	if(upscalingInProgress)
		throw std::runtime_error("Attempt to access images that is still being loaded!");

	if (!surf)
		return;

	Rect sourceRect(0, 0, surf->w, surf->h);
	Point destShift(0, 0);
	Point destScale = Point(surf->w, surf->h) * scaleTo / dimensions();
	Point marginsScaled = margins * scaleTo / dimensions();

	if(src)
	{
		Rect srcUnscaled(Point(src->topLeft() * dimensions() / scaleTo), Point(src->dimensions() * dimensions() / scaleTo));

		if(srcUnscaled.x < margins.x)
			destShift.x += marginsScaled.x - src->x;

		if(srcUnscaled.y < margins.y)
			destShift.y += marginsScaled.y - src->y;

		sourceRect = Rect(srcUnscaled).intersect(Rect(margins.x, margins.y, surf->w, surf->h));

		destScale.x = std::min(destScale.x, sourceRect.w * scaleTo.x / dimensions().x);
		destScale.y = std::min(destScale.y, sourceRect.h * scaleTo.y / dimensions().y);

		sourceRect -= margins;
	}
	else
		destShift = marginsScaled;

	destShift += dest;

	auto view = createView(palette);

	SDL_SetSurfaceColorMod(view.get(), colorMultiplier.r, colorMultiplier.g, colorMultiplier.b);
	SDL_SetSurfaceAlphaMod(view.get(), alpha);

	if (alpha != SDL_ALPHA_OPAQUE || shadowMask || (mode != EImageBlitMode::OPAQUE && CSDL_Ext::getFormat(surf)->Amask != 0))
		SDL_SetSurfaceBlendMode(view.get(), SDL_BLENDMODE_BLEND);
	else
		SDL_SetSurfaceBlendMode(view.get(), SDL_BLENDMODE_NONE);

	SDL_Rect srcRect = CSDL_Ext::toSDL(sourceRect);
	SDL_Rect dstRect = CSDL_Ext::toSDL(Rect(destShift, destScale));

	if (sourceRect.dimensions() * scaleTo / dimensions() != destScale)
		logGlobal->info("???");

	SDL_Surface * tempSurface = SDL_ConvertSurface(view.get(), where->format);
	bool result = SDL_BlitSurfaceScaled(tempSurface, &srcRect, where, &dstRect, SDL_SCALEMODE_NEAREST);

	SDL_DestroySurface(tempSurface);
	if (!result)
		logGlobal->error("SDL_BlitSurfaceScaled failed! %s", SDL_GetError());
}

void SDLImageShared::dropTexture() const
{
	// destroying the renderer already destroyed everything it owned, so a stale
	// generation means the pointer must be dropped rather than freed
	for(const auto & entry : textures)
		destroyTexture(entry);

	textures.clear();
	textureCount = 0;
}

void SDLImageShared::destroyTexture(const PaletteTexture & entry)
{
	if(entry.generation == GpuResources::get().generation())
		GpuResources::get().destroyTextureDeferred(entry.texture);
}

Point SDLImageShared::pixelSize() const
{
	if(surf)
		return Point(surf->w, surf->h);
	return releasedPixelSize;
}

bool SDLImageShared::usesPaletteOfDraw() const
{
	return surf && !shadowMask && CSDL_Ext::getPalette(surf);
}

SDLImageShared::SurfaceView SDLImageShared::createView(SDL_Palette * palette) const
{
	if(!surf)
		return SurfaceView(nullptr, &SDL_DestroySurface);

	SDL_Surface * view = SDL_CreateSurfaceFrom(surf->w, surf->h, surf->format, surf->pixels, surf->pitch);
	if(!view)
		throw std::runtime_error("Failed to create view of image '" + sourceName + "': " + SDL_GetError());

	if(SDL_Palette * own = CSDL_Ext::getPalette(surf))
		SDL_SetSurfacePalette(view, palette && !shadowMask ? palette : own);

	if(SDL_SurfaceHasColorKey(surf))
	{
		uint32_t colorKey;
		SDL_GetSurfaceColorKey(surf, &colorKey);
		SDL_SetSurfaceColorKey(view, true, colorKey);
	}

	return SurfaceView(view, &SDL_DestroySurface);
}

SDL_Texture * SDLImageShared::getTexture(SDL_Palette * palette) const
{
	SDL_Renderer * renderer = GpuResources::get().renderer();

	if(upscalingInProgress || (surf == nullptr && !pixelsReleased) || renderer == nullptr)
		return nullptr;

	// an upscaled image is plain RGBA - the palette never reaches its texture, so keying the
	// cache on it would rebuild the texture for every instance that shares the image
	SDL_Palette * effectivePalette = usesPaletteOfDraw() ? palette : nullptr;

	// effectivePalette is mutated in place by its owner (overlay/effect colors, recoloring, ...),
	// so the pointer alone does not tell a stale build from a current one - its SDL-maintained
	// version does, since every actual color change goes through SDL_SetPaletteColors()
	const uint32_t effectivePaletteVersion = effectivePalette ? effectivePalette->version : 0;

	const uint32_t generation = GpuResources::get().generation();

	// textures of a renderer that is gone were destroyed with it
	std::erase_if(textures, [generation](const PaletteTexture & entry){ return entry.generation != generation; });

	auto existing = std::find_if(textures.begin(), textures.end(), [effectivePalette](const PaletteTexture & entry){ return entry.palette == effectivePalette; });
	if(existing != textures.end())
	{
		PaletteTexture entry = *existing;
		textures.erase(existing);

		if(entry.paletteVersion == effectivePaletteVersion)
		{
			textures.push_back(entry);
			textureCount = textures.size();
			return entry.texture;
		}

		destroyTexture(entry);
	}

	// the texture was the only copy left - the image has to be generated again
	if(surf == nullptr)
	{
		textureCount = textures.size();
		return nullptr;
	}

	if(textures.size() >= MAX_TEXTURES)
	{
		destroyTexture(textures.front());
		textures.erase(textures.begin());
	}

	SDL_Texture * texture = SDL_CreateTextureFromSurface(renderer, createView(effectivePalette).get());

	if(texture == nullptr)
	{
		logGlobal->error("Failed to create texture from image '%s' (%dx%d)! %s", sourceName, surf->w, surf->h, SDL_GetError());
		textureCount = textures.size();
		return nullptr;
	}

#if SDL_VERSION_ATLEAST(3, 4, 0)
	// SDL 3.4 has 8-bit textures and makes a copy of the palette for each, which can take more memory than the shadow itself.
	// Older versions make a 32-bit texture
	if(SDL_ISPIXELFORMAT_INDEXED(texture->format) && shadowMask)
		SDL_SetTexturePalette(texture, shadowMaskPalette());
#endif

	textureBytesPerPixel = SDL_BYTESPERPIXEL(texture->format);
	textures.push_back(PaletteTexture{texture, effectivePalette, effectivePaletteVersion, generation});
	textureCount = textures.size();

	// an image drawn with changing palettes needs its pixels for every change
	if(pixelReleaseAllowed && !usesPaletteOfDraw())
	{
		std::lock_guard lock(pixelMutex);
		releasedPixelSize = Point(surf->w, surf->h);
		SDL_DestroySurface(surf);
		surf = nullptr;
		pixelsReleased = true;
	}

	return texture;
}

bool SDLImageShared::scaledDrawTexture(SDL_Renderer * renderer, SDL_Palette * palette, const Point & scaleTo, const Point & dest, const Rect * src, const ColorRGBA & colorMultiplier, uint8_t alpha, EImageBlitMode mode, const ImageFlip & flip) const
{
	if(upscalingInProgress)
		return false;

	// an image without any visible pixel, e.g. a layer the palette hides entirely
	if(surf == nullptr && !pixelsReleased)
		return true;

	SDL_Texture * source = getTexture(palette);
	if(!source)
		return false;

	// same geometry as scaledDraw(), the GPU just does the stretching for us
	const Point size = pixelSize();
	Rect sourceRect(Point(0, 0), size);
	Point destShift(0, 0);
	Point destScale = size * scaleTo / dimensions();
	Point marginsScaled = margins * scaleTo / dimensions();

	// src selects an area of the mirrored image, which is the mirrored area of this image
	const Rect window = src ? *src : Rect(Point(0, 0), scaleTo);
	Rect unflippedWindow = window;
	if(flip.x)
		unflippedWindow.x = scaleTo.x - window.x - window.w;
	if(flip.y)
		unflippedWindow.y = scaleTo.y - window.y - window.h;

	if(src)
	{
		Rect srcUnscaled(Point(unflippedWindow.topLeft() * dimensions() / scaleTo), Point(unflippedWindow.dimensions() * dimensions() / scaleTo));

		if(srcUnscaled.x < margins.x)
			destShift.x += marginsScaled.x - unflippedWindow.x;

		if(srcUnscaled.y < margins.y)
			destShift.y += marginsScaled.y - unflippedWindow.y;

		sourceRect = Rect(srcUnscaled).intersect(Rect(margins, size));

		destScale.x = std::min(destScale.x, sourceRect.w * scaleTo.x / dimensions().x);
		destScale.y = std::min(destScale.y, sourceRect.h * scaleTo.y / dimensions().y);

		sourceRect -= margins;
	}
	else
		destShift = marginsScaled;

	// mirroring moves the drawn part to the opposite side of the window
	if(flip.x)
		destShift.x = window.w - destScale.x - destShift.x;

	if(flip.y)
		destShift.y = window.h - destScale.y - destShift.y;

	destShift += dest;

	if(sourceRect.w <= 0 || sourceRect.h <= 0 || destScale.x <= 0 || destScale.y <= 0)
		return true;

	SDL_SetTextureColorMod(source, colorMultiplier.r, colorMultiplier.g, colorMultiplier.b);
	SDL_SetTextureAlphaMod(source, alpha);

	// Sprites must not inherit the renderer-wide scale quality: a smoothed stand-in would
	// visibly differ from the nearest-scaled xBRZ image that replaces it.
	SDL_SetTextureScaleMode(source, SDL_SCALEMODE_NEAREST);

	// Unlike the surface path this cannot test the alpha mask: SDL_CreateTextureFromSurface turns
	// a paletted surface's color key into real alpha, so only a truly opaque image may skip blending
	if(alpha != SDL_ALPHA_OPAQUE || mode != EImageBlitMode::OPAQUE)
		SDL_SetTextureBlendMode(source, premultipliedAlpha ? SDL_BLENDMODE_BLEND_PREMULTIPLIED : SDL_BLENDMODE_BLEND);
	else
		SDL_SetTextureBlendMode(source, SDL_BLENDMODE_NONE);

	SDL_FRect sdlSource = CSDL_Ext::toSDLFloat(sourceRect);
	SDL_FRect sdlTarget = CSDL_Ext::toSDLFloat(Rect(destShift, destScale));

	if(flip.any())
	{
		const auto flipMode = static_cast<SDL_FlipMode>((flip.x ? SDL_FLIP_HORIZONTAL : 0) | (flip.y ? SDL_FLIP_VERTICAL : 0));
		SDL_RenderTextureRotated(renderer, source, &sdlSource, &sdlTarget, 0.0, nullptr, flipMode);
	}
	else
		SDL_RenderTexture(renderer, source, &sdlSource, &sdlTarget);

	return true;
}

bool SDLImageShared::drawTexture(SDL_Renderer * renderer, SDL_Palette * palette, const Point & dest, const Rect * src, const ColorRGBA & colorMultiplier, uint8_t alpha, EImageBlitMode mode, const ImageFlip & flip) const
{
	// drawing at native size is the scaled path with a scale of one, and the geometry
	// there reduces exactly to the unscaled case
	return scaledDrawTexture(renderer, palette, dimensions(), dest, src, colorMultiplier, alpha, mode, flip);
}

void SDLImageShared::draw(SDL_Surface * where, SDL_Palette * palette, const Point & dest, const Rect * src, const ColorRGBA & colorMultiplier, uint8_t alpha, EImageBlitMode mode) const
{
	if(upscalingInProgress)
		throw std::runtime_error("Attempt to access images that is still being loaded!");

	if (!surf)
		return;

	Rect sourceRect(0, 0, surf->w, surf->h);

	Point destShift(0, 0);

	if(src)
	{
		if(src->x < margins.x)
			destShift.x += margins.x - src->x;

		if(src->y < margins.y)
			destShift.y += margins.y - src->y;

		sourceRect = Rect(*src).intersect(Rect(margins.x, margins.y, surf->w, surf->h));

		sourceRect -= margins;
	}
	else
		destShift = margins;

	destShift += dest;

	auto view = createView(palette);

	SDL_SetSurfaceColorMod(view.get(), colorMultiplier.r, colorMultiplier.g, colorMultiplier.b);
	SDL_SetSurfaceAlphaMod(view.get(), alpha);

	if (alpha != SDL_ALPHA_OPAQUE || (mode != EImageBlitMode::OPAQUE && CSDL_Ext::getFormat(surf)->Amask != 0))
		SDL_SetSurfaceBlendMode(view.get(), SDL_BLENDMODE_BLEND);
	else
		SDL_SetSurfaceBlendMode(view.get(), SDL_BLENDMODE_NONE);

	if(CSDL_Ext::getPalette(surf) && mode != EImageBlitMode::OPAQUE && mode != EImageBlitMode::COLORKEY)
	{
		CSDL_Ext::blit8bppAlphaTo24bpp(view.get(), sourceRect, where, destShift, alpha);
	}
	else
	{
		CSDL_Ext::blitSurface(view.get(), sourceRect, where, destShift);
	}
}

void SDLImageShared::optimizeSurface()
{
	assert(upscalingInProgress == false);
	if (!surf)
		return;

	SDLImageOptimizer optimizer(surf, Rect(margins, fullSize));

	optimizer.optimizeSurface(surf);
	SDL_DestroySurface(surf);

	surf = optimizer.acquireResultSurface();
	margins = optimizer.getResultDimensions().topLeft();
	fullSize = optimizer.getResultDimensions().dimensions();
}

std::shared_ptr<const ISharedImage> SDLImageShared::scaleInteger(int factor, SDL_Palette * palette, EImageBlitMode mode, bool async) const
{
	if(upscalingInProgress)
		throw std::runtime_error("Attempt to access images that is still being loaded!");

	if (factor <= 0)
		throw std::runtime_error("Unable to scale by integer value of " + std::to_string(factor));

	if (!surf)
		return shared_from_this();

	// simple heuristics to differentiate tileable UI elements from map object / combat assets
	EScalingAlgorithm algorithm;
	if (mode == EImageBlitMode::OPAQUE || mode == EImageBlitMode::COLORKEY || mode == EImageBlitMode::SIMPLE)
		algorithm = EScalingAlgorithm::XBRZ_OPAQUE;
	else
		algorithm = EScalingAlgorithm::XBRZ_ALPHA;

	auto view = createView(palette);
	return SDLImageShared::createScaled(this, view.get(), factor, algorithm, async);
}

std::shared_ptr<SDLImageShared> SDLImageShared::createScaled(const SDLImageShared * from, SDL_Surface * source, int integerScaleFactor, EScalingAlgorithm algorithm, bool async)
{
	auto self = std::make_shared<SDLImageShared>(nullptr);
	self->sourceName = from->sourceName;
	self->upscalingInProgress = true;

	// the result is plain RGBA, so visibility of its pixels comes from the palette of the source.
	// The scaler copies the pixels it uses, the source is not used afterwards
	auto scaler = std::make_shared<SDLImageScaler>(source, Rect(from->margins, from->fullSize), EImageCropping::TRANSPARENT_IN_CURRENT_PALETTE);

	const auto & scalingTask = [self, algorithm, scaler]()
	{
		scaler->scaleSurfaceIntegerFactor(ENGINE->screenHandler().getScalingFactor(), algorithm);

		if (ENGINE->screenHandler().isSharpeningEnabled())
			scaler->sharpenResult(ENGINE->screenHandler().getSharpeningStrength());

		self->surf = scaler->acquireResultSurface();
		self->fullSize = scaler->getResultDimensions().dimensions();
		self->margins = scaler->getResultDimensions().topLeft();
		self->upscalingInProgress = false;
	};

	if(settings["video"]["asyncUpscaling"].Bool() && async && from->getAsyncUpscale())
		ENGINE->async().run(scalingTask);
	else
		scalingTask();

	return self;
}

size_t SDLImageShared::bytesUsed() const
{
	std::lock_guard lock(pixelMutex);

	// an image can be shared between several layers of a sprite, so split the cost of its pixels and textures between the holders
	const size_t imageOwners = std::max<long>(1, weak_from_this().use_count());

	if(surf == nullptr)
	{
		if(pixelsReleased)
			return textureCount * static_cast<size_t>(releasedPixelSize.x) * releasedPixelSize.y * textureBytesPerPixel / imageOwners + sizeof(SDLImageShared);

		return sizeof(SDLImageShared);
	}

	// a surface can be shared between several images as well
	size_t pixelBytes = static_cast<size_t>(surf->h) * surf->pitch / surf->refcount / imageOwners;

	size_t paletteBytes = 0;
	if(SDL_Palette * palette = CSDL_Ext::getPalette(surf))
		paletteBytes = static_cast<size_t>(palette->ncolors) * sizeof(SDL_Color);

	// A texture holds the same pixels a second time. It comes out of the same RAM
	// as everything else on a mobile GPU, so leaving it out would let the budget govern half of what
	// an image really costs - and for a palette image, where the surface is a quarter of the texture,
	// closer to a fifth.
	const size_t textureBytes = textureCount * static_cast<size_t>(surf->w) * surf->h * textureBytesPerPixel / imageOwners;

	return pixelBytes + paletteBytes + textureBytes + sizeof(SDLImageShared);
}

bool SDLImageShared::isLoading() const
{
	return upscalingInProgress;
}

void SDLImageShared::setAsyncUpscale(bool on)
{
	asyncUpscale = on;
}

bool SDLImageShared::getAsyncUpscale() const
{
	return asyncUpscale;
}

void SDLImageShared::allowPixelRelease() const
{
	pixelReleaseAllowed = true;
}

void SDLImageShared::releaseTexture(SDL_Palette * palette) const
{
	// the texture is the only copy of a released image
	if(pixelsReleased || !surf)
		return;

	const SDL_Palette * effectivePalette = usesPaletteOfDraw() ? palette : nullptr;
	auto entry = std::find_if(textures.begin(), textures.end(), [effectivePalette](const PaletteTexture & e){ return e.palette == effectivePalette; });
	if(entry == textures.end())
		return;

	destroyTexture(*entry);
	textures.erase(entry);
	textureCount = textures.size();
}

bool SDLImageShared::isLost() const
{
	const uint32_t generation = GpuResources::get().generation();
	return pixelsReleased && std::none_of(textures.begin(), textures.end(), [generation](const PaletteTexture & entry){ return entry.generation == generation; });
}

std::shared_ptr<const ISharedImage> SDLImageShared::scaleTo(const Point & size, SDL_Palette * palette) const
{
	if(upscalingInProgress)
		throw std::runtime_error("Attempt to access images that is still being loaded!");

	auto view = createView(palette);
	SDLImageScaler scaler(view.get(), Rect(margins, fullSize), EImageCropping::TRANSPARENT);

	scaler.scaleSurface(size, EScalingAlgorithm::XBRZ_ALPHA);

	auto scaled = scaler.acquireResultSurface();

	// scaled is null for an empty image, only its virtual size is scaled
	if (scaled)
	{
		if (scaled->format && CSDL_Ext::getPalette(scaled)) // fix color keying, because SDL loses it at this point
			CSDL_Ext::setColorKey(scaled, CSDL_Ext::getPalette(scaled)->colors[0]);
		else if(scaled->format && CSDL_Ext::getFormat(scaled)->Amask)
			SDL_SetSurfaceBlendMode(scaled, SDL_BLENDMODE_BLEND);//just in case
		else
			CSDL_Ext::setDefaultColorKey(scaled);//just in case
	}

	auto ret = std::make_shared<SDLImageShared>(scaled);
	ret->sourceName = sourceName;
	ret->fullSize = scaler.getResultDimensions().dimensions();
	ret->margins = scaler.getResultDimensions().topLeft();

	// erase our own reference
	SDL_DestroySurface(scaled);

	return ret;
}

std::shared_ptr<const ISharedImage> SDLImageShared::extractShadow(SDL_Palette * palette) const
{
	if(upscalingInProgress)
		throw std::runtime_error("Attempt to access images that is still being loaded!");

	if (!surf)
		return shared_from_this();

	assert(CSDL_Ext::getBytesPerPixel(surf) == 1);

	SDL_Surface * mask = SDL_CreateSurface(surf->w, surf->h, SDL_PIXELFORMAT_INDEX8);
	if (!mask)
		throw std::runtime_error("Failed to create shadow of image '" + sourceName + "': " + SDL_GetError());

	// only colors are copied - the shared palette itself may be used by rendering thread only
	SDL_SetPaletteColors(SDL_CreateSurfacePalette(mask), shadowMaskPalette()->colors, 0, shadowMaskPalette()->ncolors);

	for (int y = 0; y < surf->h; ++y)
	{
		const auto * source = static_cast<const uint8_t *>(surf->pixels) + y * surf->pitch;
		auto * target = static_cast<uint8_t *>(mask->pixels) + y * mask->pitch;
		std::transform(source, source + surf->w, target, [palette](uint8_t index){ return palette->colors[index].a; });
	}

	SDLImageOptimizer optimizer(mask, Rect(margins, fullSize));
	optimizer.optimizeSurface(mask);
	SDL_Surface * result = optimizer.acquireResultSurface();
	SDL_DestroySurface(mask);

	auto ret = std::make_shared<SDLImageShared>(result);
	ret->sourceName = sourceName;
	ret->fullSize = fullSize;
	ret->margins = optimizer.getResultDimensions().topLeft();
	ret->shadowMask = true;

	// the image keeps its own reference to the surface
	SDL_DestroySurface(result);

	return ret;
}

void SDLImageShared::exportBitmap(const boost::filesystem::path& path, SDL_Palette * palette) const
{
	auto directory = path;
	directory.remove_filename();
	boost::filesystem::create_directories(directory);

	if(upscalingInProgress)
		throw std::runtime_error("Attempt to access images that is still being loaded!");

	if (!surf)
		return;

	IMG_SavePNG(createView(palette).get(), TextOperations::filesystemPathToUtf8(path).c_str());
}

bool SDLImageShared::isTransparent(const Point & coords) const
{
	if(upscalingInProgress)
		throw std::runtime_error("Attempt to access images that is still being loaded!");

	if (!surf)
		return true;

	Point test = coords - margins;

	if (test.x < 0 || test.y < 0 || test.x >= surf->w || test.y >= surf->h)
		return true;

	SDL_Color color = CSDL_Ext::getColor(surf, CSDL_Ext::getPixel(surf, test.x, test.y));

	bool pixelTransparent = color.a < 128;
	bool pixelCyan = (color.r == 0 && color.g == 255 && color.b == 255);

	return pixelTransparent || pixelCyan;
}

Rect SDLImageShared::contentRect() const
{
	if(upscalingInProgress)
		throw std::runtime_error("Attempt to access images that is still being loaded!");

	if (!surf)
		return Rect();

	return Rect(margins, Point(surf->w, surf->h));
}

const SDL_Palette * SDLImageShared::getPalette() const
{
	if(upscalingInProgress)
		throw std::runtime_error("Attempt to access images that is still being loaded!");

	if (!surf)
		return nullptr;

	// draws with other palettes go through views, so the surface keeps its own for as long as the image lives
	return CSDL_Ext::getPalette(surf);
}

Point SDLImageShared::dimensions() const
{
	if(upscalingInProgress)
		throw std::runtime_error("Attempt to access images that is still being loaded!");

	return fullSize;
}

std::shared_ptr<const ISharedImage> SDLImageShared::horizontalFlip() const
{
	if(upscalingInProgress)
		throw std::runtime_error("Attempt to access images that is still being loaded!");

	if (!surf)
		return shared_from_this();

	SDL_Surface * flipped = CSDL_Ext::horizontalFlip(surf);
	auto ret = std::make_shared<SDLImageShared>(flipped);
	ret->sourceName = sourceName;
	ret->fullSize = fullSize;
	ret->margins.x = margins.x;
	ret->margins.y = fullSize.y - surf->h - margins.y;
	ret->fullSize = fullSize;
	ret->shadowMask = shadowMask;

	// erase our own reference
	SDL_DestroySurface(flipped);

	return ret;
}

std::shared_ptr<const ISharedImage> SDLImageShared::verticalFlip() const
{
	if(upscalingInProgress)
		throw std::runtime_error("Attempt to access images that is still being loaded!");

	if (!surf)
		return shared_from_this();

	SDL_Surface * flipped = CSDL_Ext::verticalFlip(surf);
	auto ret = std::make_shared<SDLImageShared>(flipped);
	ret->sourceName = sourceName;
	ret->fullSize = fullSize;
	ret->margins.x = fullSize.x - surf->w - margins.x;
	ret->margins.y = margins.y;
	ret->fullSize = fullSize;
	ret->shadowMask = shadowMask;

	// erase our own reference
	SDL_DestroySurface(flipped);

	return ret;
}

std::shared_ptr<SDLImageShared> SDLImageShared::generateCropped(const std::function<SDL_Surface *(SDL_Surface *)> & generate, int border, double shearX) const
{
	// Shadows are downscaled vertically by 4 with a nearest-neighbour sampling grid, which starts at the top of the processed surface.
	// A cut at another position or height moves the grid and the shadow of the frame jumps, so top edge and height stay multiples of 4.
	// The sheared shadow moves to the left by up to shearX * its height.
	const SDLImageMargins keep{border + static_cast<int>(std::ceil(shearX * (surf->h - 1))), border, border, border};

	SDLImageOptimizer optimizer(surf, Rect(margins, fullSize));
	optimizer.optimizeSurface(surf, keep, 4);
	SDL_Surface * cut = optimizer.acquireResultSurface();
	SDL_Surface * generated = cut ? generate(cut) : nullptr;
	SDL_DestroySurface(cut);

	auto ret = std::make_shared<SDLImageShared>(generated);
	ret->sourceName = sourceName;
	ret->fullSize = fullSize;
	ret->margins = optimizer.getResultDimensions().topLeft();
	ret->optimizeSurface();

	// erase our own reference
	SDL_DestroySurface(generated);

	return ret;
}

std::shared_ptr<SDLImageShared> SDLImageShared::drawShadow(bool doSheer) const
{
	if(upscalingInProgress)
		throw std::runtime_error("Attempt to access images that is still being loaded!");

	if (!surf)
		return nullptr;

	// border: the blur reaches 1 pixel
	return generateCropped([doSheer](SDL_Surface * source) { return CSDL_Ext::drawShadow(source, doSheer); }, 4, doSheer ? CSDL_Ext::shadowShearX : 0.0);
}

std::shared_ptr<SDLImageShared> SDLImageShared::drawOutline(const ColorRGBA & color, int thickness) const
{
	if(upscalingInProgress)
		throw std::runtime_error("Attempt to access images that is still being loaded!");

	if (!surf)
		return nullptr;

	SDL_Color sdlColor = { color.r, color.g, color.b, color.a };
	return generateCropped([sdlColor, thickness](SDL_Surface * source) { return CSDL_Ext::drawOutline(source, sdlColor, thickness); }, thickness + 3, 0.0);
}

void SDLImageShared::setMargins(const Point & newMargins)
{
	margins = newMargins;
}

void SDLImageShared::setFullSize(const Point & newSize)
{
	fullSize = newSize;
}

SDLImageShared::~SDLImageShared()
{
	dropTexture();
	SDL_DestroySurface(surf);
}
