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
#include "lib/LoadMemoryTrace.h"
#include "lib/memory/MemoryBudget.h"
#include "lib/ScopeGuard.h"
#include "lib/texts/TextOperations.h"

#include <tbb/parallel_for.h>
#include <cstdio>

#include <SDL3_image/SDL_image.h>
#include <SDL3/SDL_render.h>
#include <SDL3/SDL_surface.h>
#include <SDL3/SDL_version.h>

class SDLImageLoader;

static void traceLargeSurface(const void * owner, SDL_Surface * surface, const char * stage)
{
#if defined(VCMI_IOS) || defined(VCMI_MAC)
	if(surface && static_cast<size_t>(surface->h) * surface->pitch >= 1024 * 1024)
	{
		logGlobal->info("[load-memory-image] stage=%s owner=%p width=%d height=%d surface_bytes=%llu",
			stage, owner, surface->w, surface->h,
			static_cast<unsigned long long>(surface->h) * surface->pitch);
		loadMemoryTrace::checkpoint(logGlobal, stage);
	}
#else
	(void)owner;
	(void)surface;
	(void)stage;
#endif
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
	const int exceptions = std::uncaught_exceptions();
	vstd::ScopeGuard constructionGuard([this, exceptions]
	{
		if(std::uncaught_exceptions() > exceptions)
			releaseOwnedSurfaces();
	});
	SDLImageLoader loader(this);
	data->loadFrame(frame, group, loader);

	savePalette();
}

SDLImageShared::SDLImageShared(SDL_Surface * from, bool premultipliedAlpha)
	: margins(0, 0),
	fullSize(0, 0),
	premultipliedAlpha(premultipliedAlpha)
{
	const int exceptions = std::uncaught_exceptions();
	vstd::ScopeGuard constructionGuard([this, exceptions]
	{
		if(std::uncaught_exceptions() > exceptions)
			releaseOwnedSurfaces();
	});
	surf = from;
	if (surf == nullptr)
		return;

	surf->refcount++;
	savePalette();
	fullSize.x = surf->w;
	fullSize.y = surf->h;
}

SDLImageShared::SDLImageShared(const ImagePath & filename, bool optimizeImage)
	: margins(0, 0),
	fullSize(0, 0),
	sourceName(filename.getOriginalName())
{
	const int exceptions = std::uncaught_exceptions();
	vstd::ScopeGuard constructionGuard([this, exceptions]
	{
		if(std::uncaught_exceptions() > exceptions)
			releaseOwnedSurfaces();
	});
	surf = BitmapHandler::loadBitmap(filename);

	if(surf == nullptr)
	{
		scalingFailed = true;
		logGlobal->error("Error: failed to load image %s", filename.getOriginalName());
		return;
	}
	else
	{
		savePalette();
		fullSize.x = surf->w;
		fullSize.y = surf->h;

		if(optimizeImage)
			optimizeSurface();
		traceLargeSurface(this, surf, ("image.file." + filename.getOriginalName()).c_str());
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

	SDL_SetSurfaceColorMod(surf, colorMultiplier.r, colorMultiplier.g, colorMultiplier.b);
	SDL_SetSurfaceAlphaMod(surf, alpha);

	if (alpha != SDL_ALPHA_OPAQUE || (mode != EImageBlitMode::OPAQUE && CSDL_Ext::getFormat(surf)->Amask != 0))
		SDL_SetSurfaceBlendMode(surf, SDL_BLENDMODE_BLEND);
	else
		SDL_SetSurfaceBlendMode(surf, SDL_BLENDMODE_NONE);

	if (palette && CSDL_Ext::getPalette(surf))
		SDL_SetSurfacePalette(surf, palette);

	SDL_Rect srcRect = CSDL_Ext::toSDL(sourceRect);
	SDL_Rect dstRect = CSDL_Ext::toSDL(Rect(destShift, destScale));

	if (sourceRect.dimensions() * scaleTo / dimensions() != destScale)
		logGlobal->info("???");

	SDL_Surface * tempSurface = SDL_ConvertSurface(surf, where->format);
	bool result = SDL_BlitSurfaceScaled(tempSurface, &srcRect, where, &dstRect, SDL_SCALEMODE_NEAREST);

	SDL_DestroySurface(tempSurface);
	if (!result)
		logGlobal->error("SDL_BlitSurfaceScaled failed! %s", SDL_GetError());

	if (CSDL_Ext::getPalette(surf))
		SDL_SetSurfacePalette(surf, originalPalette);
}

void SDLImageShared::dropTexture() const
{
	GpuResources::get().destroyTextureDeferred(texture, textureGeneration);

	texture = nullptr;
}

uint64_t SDLImageShared::textureBytesRequired(SDL_Palette * palette) const
{
	if(!surf || upscalingInProgress)
		return 0;
	SDL_Palette * effective = CSDL_Ext::getPalette(surf) ? palette : nullptr;
	if(texture && textureGeneration == GpuResources::get().generation() && texturePalette == effective
		&& texturePaletteVersion == (effective ? effective->version : 0))
		return 0;
	const uint64_t pixels = static_cast<uint64_t>(surf->w) * surf->h;
	return pixels > std::numeric_limits<uint64_t>::max() / 8
		? std::numeric_limits<uint64_t>::max() : pixels * 8;
}

SDL_Texture * SDLImageShared::getTexture(SDL_Palette * palette) const
{
	SDL_Renderer * renderer = GpuResources::get().renderer();

	if(upscalingInProgress || surf == nullptr || renderer == nullptr)
		return nullptr;

	// an upscaled image is plain RGBA - the palette never reaches its texture, so keying the
	// cache on it would rebuild the texture for every instance that shares the image
	SDL_Palette * effectivePalette = CSDL_Ext::getPalette(surf) ? palette : nullptr;

	// effectivePalette is mutated in place by its owner (overlay/effect colors, recoloring, ...),
	// so the pointer alone does not tell a stale build from a current one - its SDL-maintained
	// version does, since every actual color change goes through SDL_SetPaletteColors()
	const uint32_t effectivePaletteVersion = effectivePalette ? effectivePalette->version : 0;

	if(texture && textureGeneration == GpuResources::get().generation() && texturePalette == effectivePalette && texturePaletteVersion == effectivePaletteVersion)
		return texture;

	dropTexture();

	{
		vstd::ScopeGuard restorePalette([this]
		{
			if(CSDL_Ext::getPalette(surf))
				SDL_SetSurfacePalette(surf, originalPalette);
		});
		if(effectivePalette)
			SDL_SetSurfacePalette(surf, palette);

		const uint64_t bytes = static_cast<uint64_t>(surf->w) * surf->h * 4;
		static_cast<RenderHandler &>(ENGINE->renderHandler()).prepareImageAllocation(bytes);
		auto * created = SDL_CreateTextureFromSurface(renderer, surf);
		texture = GpuResources::get().registerTexture(created);
		if(created && !texture)
			throw MemoryAllocationDeferred(bytes);

		texturePalette = effectivePalette;
		texturePaletteVersion = effectivePaletteVersion;
		textureGeneration = GpuResources::get().generation();
	}

	try
	{
		if(texture)
			traceLargeSurface(this, surf, "image.texture-created");
		else
			logGlobal->error("Failed to create texture from image '%s' (%dx%d)! %s", sourceName, surf->w, surf->h, SDL_GetError());
	}
	catch(const std::bad_alloc &)
	{
		std::fputs("Image texture diagnostic allocation unavailable\n", stderr);
	}

	return texture;
}

bool SDLImageShared::scaledDrawTexture(SDL_Renderer * renderer, SDL_Palette * palette, const Point & scaleTo, const Point & dest, const Rect * src, const ColorRGBA & colorMultiplier, uint8_t alpha, EImageBlitMode mode, const ImageFlip & flip) const
{
	if(upscalingInProgress || !surf)
		return false;

	SDL_Texture * source = getTexture(palette);
	if(!source)
		return false;

	// same geometry as scaledDraw(), the GPU just does the stretching for us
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

	// mirroring moves the cropped-away margin to the opposite side. Only reached without a source
	// rectangle, which is what ScalableImageShared asks to mirror.
	if(flip.x)
		destShift.x = scaleTo.x - destScale.x - destShift.x;

	if(flip.y)
		destShift.y = scaleTo.y - destScale.y - destShift.y;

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

	SDL_SetSurfaceColorMod(surf, colorMultiplier.r, colorMultiplier.g, colorMultiplier.b);
	SDL_SetSurfaceAlphaMod(surf, alpha);

	if (alpha != SDL_ALPHA_OPAQUE || (mode != EImageBlitMode::OPAQUE && CSDL_Ext::getFormat(surf)->Amask != 0))
		SDL_SetSurfaceBlendMode(surf, SDL_BLENDMODE_BLEND);
	else
		SDL_SetSurfaceBlendMode(surf, SDL_BLENDMODE_NONE);

	if (palette && CSDL_Ext::getPalette(surf))
		SDL_SetSurfacePalette(surf, palette);

	if(CSDL_Ext::getPalette(surf) && mode != EImageBlitMode::OPAQUE && mode != EImageBlitMode::COLORKEY)
	{
		CSDL_Ext::blit8bppAlphaTo24bpp(surf, sourceRect, where, destShift, alpha);
	}
	else
	{
		CSDL_Ext::blitSurface(surf, sourceRect, where, destShift);
	}

	if (CSDL_Ext::getPalette(surf))
		SDL_SetSurfacePalette(surf, originalPalette);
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

std::shared_ptr<const ISharedImage> SDLImageShared::scaleInteger(int factor, SDL_Palette * palette, EImageBlitMode mode) const
{
	if(upscalingInProgress)
		throw std::runtime_error("Attempt to access images that is still being loaded!");

	if (factor <= 0)
		throw std::runtime_error("Unable to scale by integer value of " + std::to_string(factor));

	if (!surf)
		return shared_from_this();

	if (palette && CSDL_Ext::getPalette(surf))
		SDL_SetSurfacePalette(surf, palette);
	vstd::ScopeGuard restorePalette([this]
	{
		if(CSDL_Ext::getPalette(surf))
			SDL_SetSurfacePalette(surf, originalPalette);
	});

	// simple heuristics to differentiate tileable UI elements from map object / combat assets
	EScalingAlgorithm algorithm;
	if (mode == EImageBlitMode::OPAQUE || mode == EImageBlitMode::COLORKEY || mode == EImageBlitMode::SIMPLE)
		algorithm = EScalingAlgorithm::XBRZ_OPAQUE;
	else
		algorithm = EScalingAlgorithm::XBRZ_ALPHA;

	auto result = SDLImageShared::createScaled(this, factor, algorithm);


	return result;
}

std::shared_ptr<SDLImageShared> SDLImageShared::createScaled(const SDLImageShared * from, int integerScaleFactor, EScalingAlgorithm algorithm)
{
	if(integerScaleFactor <= 0 || integerScaleFactor > 4)
		throw std::runtime_error("Invalid image scaling factor");
	const uint64_t pixels = static_cast<uint64_t>(std::max(0, from->fullSize.x)) * std::max(0, from->fullSize.y);
	const uint64_t peak = pixels > std::numeric_limits<uint64_t>::max() / 160
		? std::numeric_limits<uint64_t>::max() : pixels * 160;
	auto admission = static_cast<RenderHandler &>(ENGINE->renderHandler()).reserveImageMemory(peak);
	if(admission.admission() == MemoryAdmission::Denied)
		return nullptr;

	try
	{
		traceLargeSurface(from, from->surf, "image.scale-source");
		auto self = std::make_shared<SDLImageShared>(nullptr);
		self->sourceName = from->sourceName;
		struct Work
		{
			MemoryBudget::Reservation reservation;
			std::unique_ptr<SDLImageScaler> scaler;
		};
		auto work = std::make_shared<Work>();
		work->reservation = std::move(admission);
		try
		{
			work->scaler = std::make_unique<SDLImageScaler>(from->surf, Rect(from->margins, from->fullSize), true);
		}
		catch(const std::exception & error)
		{
			try
			{
				logGlobal->error("Image scaling preparation failed: %s", error.what());
			}
			catch(const std::bad_alloc &)
			{
				std::fputs("Image scaling preparation failed; diagnostic allocation unavailable\n", stderr);
			}
			return nullptr;
		}
		const bool sharpen = ENGINE->screenHandler().isSharpeningEnabled();
		const float sharpness = ENGINE->screenHandler().getSharpeningStrength();
		self->upscalingInProgress = true;

		const auto scalingTask = [self, algorithm, integerScaleFactor, sharpen, sharpness, work]()
		{
			vstd::ScopeGuard completed([&]
			{
				work->scaler.reset();
				self->upscalingInProgress = false;
				work->reservation = {}; // The scheduler may retain the completed callable.
			});
			try
			{
				work->scaler->scaleSurfaceIntegerFactor(integerScaleFactor, algorithm);
				if(sharpen)
					work->scaler->sharpenResult(sharpness);
				self->surf = work->scaler->acquireResultSurface();
				self->fullSize = work->scaler->getResultDimensions().dimensions();
				self->margins = work->scaler->getResultDimensions().topLeft();
				traceLargeSurface(self.get(), self->surf, "image.scale-result");
			}
			catch(const std::exception & error)
			{
				self->scalingFailed = true;
				try
				{
					logGlobal->error("Image scaling failed: %s", error.what());
				}
				catch(const std::bad_alloc &)
				{
					std::fputs("Image scaling failed; diagnostic allocation unavailable\n", stderr);
				}
			}
		};

		if(settings["video"]["asyncUpscaling"].Bool() && from->getAsyncUpscale())
			ENGINE->async().run(scalingTask);
		else
			scalingTask();
		return self;
	}
	catch(const std::exception & error)
	{
		try
		{
			logGlobal->error("Image scaling allocation failed: %s", error.what());
		}
		catch(const std::bad_alloc &)
		{
			std::fputs("Image scaling allocation failed; diagnostic allocation unavailable\n", stderr);
		}
		return nullptr;
	}
}

size_t SDLImageShared::bytesUsed() const
{
	if(surf == nullptr)
		return sizeof(SDLImageShared);

	// a surface can be shared between several images, so split its cost between the holders
	size_t pixelBytes = static_cast<size_t>(surf->h) * surf->pitch / surf->refcount;

	size_t paletteBytes = 0;
	if(SDL_Palette * palette = CSDL_Ext::getPalette(surf))
		paletteBytes = static_cast<size_t>(palette->ncolors) * sizeof(SDL_Color);

	// The texture holds the same pixels a second time, always 32 bit and belonging to this image
	// alone. It comes out of the same RAM as everything else on a mobile GPU, so leaving it out
	// would let the budget govern half of what an image really costs - and for a palette image,
	// where the surface is a quarter of the texture, closer to a fifth.
	size_t textureBytes = 0;
	if(texture != nullptr)
		textureBytes = static_cast<size_t>(surf->w) * surf->h * 4;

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

std::shared_ptr<const ISharedImage> SDLImageShared::scaleTo(const Point & size, SDL_Palette * palette) const
{
	const uint64_t inputPixels = static_cast<uint64_t>(std::max(0, fullSize.x)) * std::max(0, fullSize.y);
	const uint64_t outputPixels = static_cast<uint64_t>(std::max(0, size.x)) * std::max(0, size.y);
	const uint64_t maxPixels = std::numeric_limits<uint64_t>::max() / 16;
	const uint64_t peak = inputPixels > maxPixels || outputPixels > maxPixels - inputPixels
		? std::numeric_limits<uint64_t>::max() : (inputPixels + outputPixels) * 16;
	auto reservation = static_cast<RenderHandler &>(ENGINE->renderHandler()).reserveImageMemory(peak);
	if(reservation.admission() == MemoryAdmission::Denied)
		return nullptr;
	if(upscalingInProgress)
		throw std::runtime_error("Attempt to access images that is still being loaded!");

	if(!surf)
		return shared_from_this();
	if (palette && CSDL_Ext::getPalette(surf))
		SDL_SetSurfacePalette(surf, palette);
	vstd::ScopeGuard restorePalette([this]
	{
		if(CSDL_Ext::getPalette(surf))
			SDL_SetSurfacePalette(surf, originalPalette);
	});
	try
	{
		SDLImageScaler scaler(surf, Rect(margins, fullSize), true);

		scaler.scaleSurface(size, EScalingAlgorithm::XBRZ_ALPHA);

		auto scaled = scaler.acquireResultSurface();
		if(!scaled)
			return std::make_shared<SDLImageShared>(nullptr); // A genuinely transparent frame.
		vstd::ScopeGuard freeScaled([scaled] { SDL_DestroySurface(scaled); });

		if (scaled->format && CSDL_Ext::getPalette(scaled)) // fix color keying, because SDL loses it at this point
			CSDL_Ext::setColorKey(scaled, CSDL_Ext::getPalette(scaled)->colors[0]);
		else if(scaled->format && CSDL_Ext::getFormat(scaled)->Amask)
			SDL_SetSurfaceBlendMode(scaled, SDL_BLENDMODE_BLEND);//just in case
		else
			CSDL_Ext::setDefaultColorKey(scaled);//just in case

		auto ret = std::make_shared<SDLImageShared>(scaled);
		ret->sourceName = sourceName;
		ret->fullSize = scaler.getResultDimensions().dimensions();
		ret->margins = scaler.getResultDimensions().topLeft();
		return ret;
	}
	catch(const std::exception & error)
	{
		logGlobal->error("Image resize failed: %s", error.what());
		return nullptr;
	}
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

	if (palette && CSDL_Ext::getPalette(surf))
		SDL_SetSurfacePalette(surf, palette);
	IMG_SavePNG(surf, TextOperations::filesystemPathToUtf8(path).c_str());
	if (palette && CSDL_Ext::getPalette(surf))
		SDL_SetSurfacePalette(surf, originalPalette);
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

	static_cast<RenderHandler &>(ENGINE->renderHandler()).prepareImageAllocation(
		static_cast<uint64_t>(surf->w) * surf->h * 8);
	std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> flipped(CSDL_Ext::horizontalFlip(surf), SDL_DestroySurface);
	auto ret = std::make_shared<SDLImageShared>(flipped.get());
	ret->sourceName = sourceName;
	ret->fullSize = fullSize;
	ret->margins.x = margins.x;
	ret->margins.y = fullSize.y - surf->h - margins.y;
	return ret;
}

std::shared_ptr<const ISharedImage> SDLImageShared::verticalFlip() const
{
	if(upscalingInProgress)
		throw std::runtime_error("Attempt to access images that is still being loaded!");

	if (!surf)
		return shared_from_this();

	static_cast<RenderHandler &>(ENGINE->renderHandler()).prepareImageAllocation(
		static_cast<uint64_t>(surf->w) * surf->h * 8);
	std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> flipped(CSDL_Ext::verticalFlip(surf), SDL_DestroySurface);
	auto ret = std::make_shared<SDLImageShared>(flipped.get());
	ret->sourceName = sourceName;
	ret->fullSize = fullSize;
	ret->margins.x = fullSize.x - surf->w - margins.x;
	ret->margins.y = margins.y;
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
	std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> cut(optimizer.acquireResultSurface(), SDL_DestroySurface);
	std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> generated(cut ? generate(cut.get()) : nullptr, SDL_DestroySurface);
	cut.reset();
	auto ret = std::make_shared<SDLImageShared>(generated.get());
	ret->sourceName = sourceName;
	ret->fullSize = fullSize;
	ret->margins = optimizer.getResultDimensions().topLeft();
	ret->optimizeSurface();

	return ret;
}

std::shared_ptr<SDLImageShared> SDLImageShared::drawShadow(bool doSheer) const
{
	if(upscalingInProgress)
		throw std::runtime_error("Attempt to access images that is still being loaded!");

	if (!surf)
	{
		if(scalingFailed)
			throw MemoryAllocationDeferred();
		return nullptr;
	}

	// border: the blur reaches 1 pixel
	return generateCropped([doSheer](SDL_Surface * source) { return CSDL_Ext::drawShadow(source, doSheer); }, 4, doSheer ? CSDL_Ext::shadowShearX : 0.0);
}

std::shared_ptr<SDLImageShared> SDLImageShared::drawOutline(const ColorRGBA & color, int thickness) const
{
	if(upscalingInProgress)
		throw std::runtime_error("Attempt to access images that is still being loaded!");

	if (!surf)
	{
		if(scalingFailed)
			throw MemoryAllocationDeferred();
		return nullptr;
	}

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

// Keep the original palette, in order to do color switching operation
void SDLImageShared::savePalette()
{
	if(upscalingInProgress)
		throw std::runtime_error("Attempt to access images that is still being loaded!");

	// For some images that don't have palette, skip this
	if(CSDL_Ext::getPalette(surf) == nullptr)
		return;

	if(originalPalette == nullptr)
	{
		originalPalette = SDL_CreatePalette(CSDL_Ext::getPalette(surf)->ncolors);
		if(!originalPalette)
			throw MemoryAllocationDeferred(static_cast<uint64_t>(CSDL_Ext::getPalette(surf)->ncolors) * sizeof(SDL_Color));
	}

	SDL_SetPaletteColors(originalPalette, CSDL_Ext::getPalette(surf)->colors, 0, CSDL_Ext::getPalette(surf)->ncolors);
}

void SDLImageShared::releaseOwnedSurfaces() noexcept
{
	SDL_DestroySurface(std::exchange(surf, nullptr));
	if(originalPalette)
		SDL_DestroyPalette(std::exchange(originalPalette, nullptr));
}

SDLImageShared::~SDLImageShared()
{
	dropTexture();
	releaseOwnedSurfaces();
}
