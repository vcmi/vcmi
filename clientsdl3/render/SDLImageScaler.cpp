/*
 * SDLImageScaler.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "SDLImageScaler.h"

#include "SDL_Extensions.h"

#include "GameEngine.h"
#include "filters/xBRZ/xbrz.h"
#include "filters/FSR/fsr_rcas.h"

#include "lib/CConfigHandler.h"

#include <tbb/parallel_for.h>
#include <SDL3/SDL_surface.h>

SDLImageOptimizer::SDLImageOptimizer(SDL_Surface * surf, const Rect & virtualDimensions, EImageCropping cropping)
	: surf(surf)
	, virtualDimensions(virtualDimensions)
	, cropping(cropping)
{
}

void SDLImageOptimizer::optimizeSurface(SDL_Surface * formatSourceSurface, const SDLImageMargins & keep, int heightMultiple)
{
	if (!surf)
		return;

	int left = surf->w;
	int top = surf->h;
	int right = 0;
	int bottom = 0;

	const auto rowAt = [&](int y) { return static_cast<const uint8_t *>(surf->pixels) + y * surf->pitch; };

	// extends the area to every pixel for which hasContent(x, y) is true
	const auto locate = [&](const auto & hasContent)
	{
		for (int y = 0; y < surf->h; ++y)
		{
			for (int x = 0; x < surf->w; ++x)
			{
				if (hasContent(x, y))
				{
					top = std::min(top, y);
					left = std::min(left, x);
					right = std::max(right, x);
					bottom = std::max(bottom, y);
				}
			}
		}
	};

	// hoisted out of the loops, resolving the format for every pixel is not free
	const SDL_PixelFormatDetails * format = CSDL_Ext::getFormat(surf);

	// locate fully-transparent area around image
	// H3 hadles this on format level, but mods or images scaled in runtime do not
	if (const SDL_Palette * palette = CSDL_Ext::getPalette(surf); palette && cropping == EImageCropping::TRANSPARENT_IN_CURRENT_PALETTE)
		locate([&rowAt, palette](int x, int y) { const uint8_t index = rowAt(y)[x]; return index != 0 && palette->colors[index].a != SDL_ALPHA_TRANSPARENT; });
	else if (palette)
		locate([&rowAt](int x, int y) { return rowAt(y)[x] != 0; }); // opaque or can be opaque (e.g. disabled shadow)
	else if (format->bytes_per_pixel == 4 && format->Amask != 0)
		locate([&](int x, int y) { return (reinterpret_cast<const uint32_t *>(rowAt(y))[x] & format->Amask) != 0; }); // any alpha bit set
	else
		locate([&](int x, int y)
		{
			// getPixel resolves the format for every pixel, which is a locked lookup in SDL
			const uint32_t pixel = format->bytes_per_pixel == 4
				? *reinterpret_cast<const uint32_t *>(rowAt(y) + x * 4)
				: CSDL_Ext::getPixel(surf, x, y);

			uint8_t alpha;
			SDL_GetRGBA(pixel, format, nullptr, nullptr, nullptr, nullptr, &alpha);
			return alpha != SDL_ALPHA_TRANSPARENT;
		});

	// empty image
	if (left == surf->w)
		return;

	left = std::max(0, left - keep.left);
	top = std::max(0, top - keep.top) / heightMultiple * heightMultiple;
	right = std::min(surf->w - 1, right + keep.right);
	bottom = std::min(surf->h - 1, bottom + keep.bottom);
	const int cutHeight = (bottom - top + heightMultiple) / heightMultiple * heightMultiple;

	if (left != 0 || top != 0 || right != surf->w - 1 || cutHeight != surf->h)
	{
		// non-zero border found
		Rect newDimensions(left, top, right - left + 1, bottom - top + 1);
		SDL_Rect rectSDL = CSDL_Ext::toSDL(newDimensions);
		auto newSurface = CSDL_Ext::newSurface(Point(newDimensions.w, cutHeight), formatSourceSurface);
		SDL_SetSurfaceBlendMode(surf, SDL_BLENDMODE_NONE);
		SDL_BlitSurface(surf, &rectSDL, newSurface, nullptr);

		if (SDL_SurfaceHasColorKey(surf))
		{
			uint32_t colorKey;
			SDL_GetSurfaceColorKey(surf, &colorKey);
			SDL_SetSurfaceColorKey(newSurface, true, colorKey);
		}
		output = newSurface;

		virtualDimensions.x += left;
		virtualDimensions.y += top;
	}
	else
	{
		output = surf;
		output->refcount += 1;
	}
}

SDL_Surface * SDLImageOptimizer::acquireResultSurface()
{
	SDL_Surface * result = output;
	output = nullptr;
	return result;
}

const Rect & SDLImageOptimizer::getResultDimensions() const
{
	return virtualDimensions;
}

void SDLImageScaler::scaleSurface(Point targetDimensions, EScalingAlgorithm algorithm)
{
	if(!targetDimensions.x || !targetDimensions.y)
		throw std::runtime_error("invalid scaling dimensions!");

	if (!intermediate)
	{
		// may happen on scaling of empty images, the virtual size is still scaled
		if (virtualDimensionsInput.w > 0 && virtualDimensionsInput.h > 0)
			virtualDimensionsOutput = Rect(targetDimensions * virtualDimensionsInput.topLeft() / virtualDimensionsInput.dimensions(), targetDimensions);
		return;
	}

	Point inputSurfaceSize(intermediate->w, intermediate->h);
	Point outputSurfaceSize = targetDimensions * inputSurfaceSize / virtualDimensionsInput.dimensions();
	Point outputMargins = targetDimensions * virtualDimensionsInput.topLeft() / virtualDimensionsInput.dimensions();

	// TODO: use xBRZ if possible? E.g. when scaling to 150% do 100% -> 200% via xBRZ and then linear downscale 200% -> 150%?
	// Need to investigate which is optimal	for performance and for visuals
	ret = CSDL_Ext::newSurface(Point(outputSurfaceSize.x, outputSurfaceSize.y), intermediate);

	virtualDimensionsOutput = Rect(outputMargins, targetDimensions); // TODO: account for input virtual size

	const uint32_t * srcPixels = static_cast<const uint32_t*>(intermediate->pixels);
	uint32_t * dstPixels = static_cast<uint32_t*>(ret->pixels);

	if (algorithm == EScalingAlgorithm::NEAREST)
		xbrz::nearestNeighborScale(srcPixels, intermediate->w, intermediate->h, dstPixels, ret->w, ret->h);
	else
		xbrz::bilinearScale(srcPixels, intermediate->w, intermediate->h, dstPixels, ret->w, ret->h);
}

void SDLImageScaler::scaleSurfaceIntegerFactor(int factor, EScalingAlgorithm algorithm)
{
	if(factor == 0)
		throw std::runtime_error("invalid scaling factor!");

	virtualDimensionsOutput = virtualDimensionsInput * factor;

	if (!intermediate)
		return; // may happen on scaling of empty images

	int newWidth = intermediate->w * factor;
	int newHight = intermediate->h * factor;

	ret = CSDL_Ext::newSurface(Point(newWidth, newHight), intermediate);

	assert(intermediate->pitch == intermediate->w * 4);
	assert(ret->pitch == ret->w * 4);

	const uint32_t * srcPixels = static_cast<const uint32_t*>(intermediate->pixels);
	uint32_t * dstPixels = static_cast<uint32_t*>(ret->pixels);

	switch (algorithm)
	{
		case EScalingAlgorithm::NEAREST:
			xbrz::nearestNeighborScale(srcPixels, intermediate->w, intermediate->h, dstPixels, ret->w, ret->h);
			break;
		case EScalingAlgorithm::BILINEAR:
			xbrz::bilinearScale(srcPixels, intermediate->w, intermediate->h, dstPixels, ret->w, ret->h);
			break;
		case EScalingAlgorithm::XBRZ_ALPHA:
		case EScalingAlgorithm::XBRZ_OPAQUE:
		{
			auto format = algorithm == EScalingAlgorithm::XBRZ_OPAQUE ? xbrz::ColorFormat::ARGB_CLAMPED : xbrz::ColorFormat::ARGB;

			// read only once, since scaling runs on worker threads
			static const bool colorDistanceTable = settings["video"]["xbrzColorDistanceTable"].Bool();
			xbrz::ScalerCfg config;
			config.colorDistanceTable = colorDistanceTable;

			if(intermediate->h < 32)
			{
				// for tiny images tbb incurs too high overhead
				xbrz::scale(factor, srcPixels, dstPixels, intermediate->w, intermediate->h, format, config);
			}
			else
			{
				// xbrz recommends granulation of 16, but according to tests, for smaller images granulation of 4 is actually the best option
				const int granulation = intermediate->h > 400 ? 16 : 4;
				tbb::parallel_for(tbb::blocked_range<size_t>(0, intermediate->h, granulation), [this, factor, srcPixels, dstPixels, format, &config](const tbb::blocked_range<size_t> & r)
								  {
									  xbrz::scale(factor, srcPixels, dstPixels, intermediate->w, intermediate->h, format, config, r.begin(), r.end());
								  });
			}

			break;
		}
		default:
			throw std::runtime_error("invalid scaling algorithm!");
	}
}

void SDLImageScaler::sharpenResult(float sharpness)
{
	if (!ret)
		return; // may happen on scaling of empty images

	assert(ret->pitch == ret->w * 4);

	// RCAS reads each pixel's neighbors, so the source data must stay intact while writing the result
	std::vector<uint32_t> original(static_cast<size_t>(ret->w) * ret->h);
	std::memcpy(original.data(), ret->pixels, original.size() * sizeof(uint32_t));

	const uint32_t * srcPixels = original.data();
	uint32_t * dstPixels = static_cast<uint32_t *>(ret->pixels);
	const int width = ret->w;
	const int height = ret->h;

	if (height < 32)
	{
		// for tiny images tbb incurs too high overhead
		fsr::sharpenRCAS(srcPixels, dstPixels, width, height, sharpness);
	}
	else
	{
		const int granulation = height > 400 ? 16 : 4;
		tbb::parallel_for(tbb::blocked_range<size_t>(0, height, granulation), [srcPixels, dstPixels, width, height, sharpness](const tbb::blocked_range<size_t> & r)
						  {
							  fsr::sharpenRCAS(srcPixels, dstPixels, width, height, sharpness, static_cast<int>(r.begin()), static_cast<int>(r.end()));
						  });
	}
}

SDLImageScaler::SDLImageScaler(SDL_Surface * surf)
	:SDLImageScaler(surf, Rect(0,0,surf->w, surf->h), EImageCropping::NONE)
{
}

SDLImageScaler::SDLImageScaler(SDL_Surface * surf, const Rect & virtualDimensions, EImageCropping cropping)
{
	if (cropping != EImageCropping::NONE)
	{
		SDLImageOptimizer optimizer(surf, virtualDimensions, cropping);
		// xbrz reads 2 pixels around each pixel, so a cut closer than that to visible pixels would change the result
		const int border = cropping == EImageCropping::TRANSPARENT_IN_CURRENT_PALETTE ? 2 : 0;
		optimizer.optimizeSurface(nullptr, SDLImageMargins{border, border, border, border});
		intermediate = optimizer.acquireResultSurface();
		virtualDimensionsInput = optimizer.getResultDimensions();
	}
	else
	{
		intermediate = surf;
		intermediate->refcount += 1;
		virtualDimensionsInput = virtualDimensions;
	}

	// intermediate is null if the input is empty
	if (intermediate && intermediate == surf)
	{
		SDL_DestroySurface(intermediate);
		intermediate = SDL_ConvertSurface(surf, SDL_PIXELFORMAT_ARGB8888);

		if (!intermediate)
			logGlobal->error("Failed to convert surface for scaling: %s", SDL_GetError());
	}
}

SDLImageScaler::~SDLImageScaler()
{
	ENGINE->dispatchMainThread([surface = intermediate]()
	{
		// SDL_DestroySurface must be executed in main thread to avoid thread races to its internal state
		SDL_DestroySurface(surface);
	});
}

SDL_Surface * SDLImageScaler::acquireResultSurface()
{
	SDL_Surface * result = ret;
	ret = nullptr;
	return result;
}

const Rect & SDLImageScaler::getResultDimensions() const
{
	return virtualDimensionsOutput;
}
