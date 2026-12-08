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

#include "lib/memory/MemoryBudget.h"
#include "lib/ScopeGuard.h"
#include "filters/xBRZ/xbrz.h"
#include "filters/FSR/fsr_rcas.h"

#include <tbb/parallel_for.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_surface.h>
#include <mutex>

SDLImageOptimizer::SDLImageOptimizer(SDL_Surface * surf, const Rect & virtualDimensions)
	: surf(surf)
	, virtualDimensions(virtualDimensions)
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
	if (CSDL_Ext::getPalette(surf))
		locate([&](int x, int y) { return rowAt(y)[x] != 0; }); // opaque or can be opaque (e.g. disabled shadow)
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
	if (!intermediate)
		return; // may happen on scaling of empty images

	if(!targetDimensions.x || !targetDimensions.y)
		throw std::runtime_error("invalid scaling dimensions!");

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
	if (!intermediate)
		return; // may happen on scaling of empty images

	if(factor == 0)
		throw std::runtime_error("invalid scaling factor!");

	int newWidth = intermediate->w * factor;
	int newHight = intermediate->h * factor;

	virtualDimensionsOutput = virtualDimensionsInput * factor;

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

			if(intermediate->h < 32)
			{
				// for tiny images tbb incurs too high overhead
				xbrz::scale(factor, srcPixels, dstPixels, intermediate->w, intermediate->h, format, {});
			}
			else
			{
				// xbrz recommends granulation of 16, but according to tests, for smaller images granulation of 4 is actually the best option
				const int granulation = intermediate->h > 400 ? 16 : 4;
				tbb::parallel_for(tbb::blocked_range<size_t>(0, intermediate->h, granulation), [this, factor, srcPixels, dstPixels, format](const tbb::blocked_range<size_t> & r)
								  {
									  xbrz::scale(factor, srcPixels, dstPixels, intermediate->w, intermediate->h, format, {}, r.begin(), r.end());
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

struct SDLImageScaler::DeferredSurfaces
{
	SDL_Surface * surface = nullptr;
	SDL_Surface * result = nullptr;
	DeferredSurfaces * next = nullptr;
	static std::mutex mutex;
	static DeferredSurfaces * pending;
};

std::mutex SDLImageScaler::DeferredSurfaces::mutex;
SDLImageScaler::DeferredSurfaces * SDLImageScaler::DeferredSurfaces::pending = nullptr;

void SDLImageScaler::disposeSurfaces(std::unique_ptr<DeferredSurfaces> node, SDL_Surface * surface, SDL_Surface * result) noexcept
{
	if(SDL_IsMainThread())
	{
		SDL_DestroySurface(surface);
		SDL_DestroySurface(result);
		return;
	}
	if(!surface && !result)
		return;

	// The node was allocated before scratch construction. Linking it cannot allocate,
	// including when a worker is unwinding an allocation failure.
	assert(node);
	node->surface = surface;
	node->result = result;
	std::lock_guard lock(DeferredSurfaces::mutex);
	node->next = DeferredSurfaces::pending;
	DeferredSurfaces::pending = node.release();
}

void SDLImageScaler::drainDeferredSurfaces() noexcept
{
	assert(SDL_IsMainThread());
	if(!SDL_IsMainThread())
		return;

	DeferredSurfaces * pending;
	{
		std::lock_guard lock(DeferredSurfaces::mutex);
		pending = DeferredSurfaces::pending;
		DeferredSurfaces::pending = nullptr;
	}
	while(pending)
	{
		std::unique_ptr<DeferredSurfaces> node(pending);
		pending = node->next;
		SDL_DestroySurface(node->surface);
		SDL_DestroySurface(node->result);
	}
}

SDLImageScaler::SDLImageScaler(SDL_Surface * surf)
	:SDLImageScaler(surf, Rect(0,0,surf->w, surf->h), false)
{
}

SDLImageScaler::SDLImageScaler(SDL_Surface * surf, const Rect & virtualDimensions, bool optimizeImage)
	: deferredSurfaces(std::make_unique<DeferredSurfaces>())
{
	bool complete = false;
	auto cleanup = vstd::makeScopeGuard([this, &complete]
	{
		if(!complete)
			disposeSurfaces(std::move(deferredSurfaces), intermediate, ret);
	});

	if (optimizeImage)
	{
		SDLImageOptimizer optimizer(surf, virtualDimensions);
		optimizer.optimizeSurface(nullptr);
		intermediate = optimizer.acquireResultSurface();
		virtualDimensionsInput = optimizer.getResultDimensions();
	}
	else
	{
		intermediate = surf;
		intermediate->refcount += 1;
		virtualDimensionsInput = virtualDimensions;
	}

	if (intermediate == surf)
	{
		SDL_DestroySurface(std::exchange(intermediate, nullptr));
		intermediate = SDL_ConvertSurface(surf, SDL_PIXELFORMAT_ARGB8888);
		if(!intermediate)
			throw MemoryAllocationDeferred(static_cast<uint64_t>(surf->w) * surf->h * 4);
	}

	if (intermediate == surf)
		throw std::runtime_error("Scaler uses same surface as input!");
	complete = true;
}

SDLImageScaler::~SDLImageScaler()
{
	disposeSurfaces(std::move(deferredSurfaces), intermediate, ret);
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
