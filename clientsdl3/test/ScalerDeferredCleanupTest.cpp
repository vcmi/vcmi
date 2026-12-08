/* CPU-only ownership checks: production scaler construction, scaling and disposal bodies. */
#include "Global.h"
#include "clientsdl3/render/SDLImageScaler.h"
#include "clientsdl3/render/SDL_Extensions.h"
#include "lib/memory/MemoryBudget.h"
#include "lib/ScopeGuard.h"
#include "client/filters/xBRZ/xbrz.h"
#include <SDL3/SDL.h>
#include <tbb/parallel_for.h>
#include <atomic>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <new>
#include <thread>

namespace
{
thread_local bool denyNew = false;
std::atomic_size_t deniedAllocations{0};
std::atomic_int liveSurfaces{0};
std::atomic_int offOwnerDestructions{0};
bool failConversion = false;
void require(bool condition, const char * message)
{
	if(!condition)
		throw std::runtime_error(message);
}
void SDLCALL released(void *, void *) { --liveSurfaces; }
SDL_Surface * track(SDL_Surface * surface)
{
	if(!surface)
		throw std::runtime_error("CPU SDL surface allocation failed");
	++liveSurfaces;
	require(SDL_SetPointerPropertyWithCleanup(SDL_GetSurfaceProperties(surface), "vcmi.test.scaler", surface, released, nullptr), "surface tracking failed");
	return surface;
}
SDL_Surface * convertSurface(SDL_Surface * surface, SDL_PixelFormat format)
{
	return failConversion ? nullptr : track(SDL_ConvertSurface(surface, format));
}
void destroySurface(SDL_Surface * surface)
{
	if(surface && !SDL_IsMainThread())
		++offOwnerDestructions;
	SDL_DestroySurface(surface);
}
SDL_Surface * sourceSurface()
{
	auto * surface = track(SDL_CreateSurface(8, 8, SDL_PIXELFORMAT_ARGB8888));
	SDL_FillSurfaceRect(surface, nullptr, 0xff3080c0);
	return surface;
}
}

void * operator new(size_t size)
{
	if(denyNew)
	{
		++deniedAllocations;
		throw std::bad_alloc();
	}
	if(auto * pointer = std::malloc(size ? size : 1))
		return pointer;
	throw std::bad_alloc();
}
void operator delete(void * pointer) noexcept { std::free(pointer); }
void * operator new[](size_t size) { return ::operator new(size); }
void operator delete[](void * pointer) noexcept { ::operator delete(pointer); }

namespace CSDL_Ext
{
const SDL_PixelFormatDetails * getFormat(const SDL_Surface * surface) { return SDL_GetPixelFormatDetails(surface->format); }
SDL_Palette * getPalette(const SDL_Surface * surface) { return SDL_GetSurfacePalette(const_cast<SDL_Surface *>(surface)); }
uint32_t getPixel(SDL_Surface * surface, const int & x, const int & y, bool)
{
	uint32_t pixel = 0;
	const auto bytes = getFormat(surface)->bytes_per_pixel;
	std::memcpy(&pixel, static_cast<uint8_t *>(surface->pixels) + y * surface->pitch + x * bytes, bytes);
	return pixel;
}
SDL_Rect toSDL(const Rect & rect) { return SDL_Rect{rect.x, rect.y, rect.w, rect.h}; }
SDL_Surface * newSurface(const Point & size, SDL_Surface * format)
{
	return track(SDL_CreateSurface(size.x, size.y, format ? format->format : SDL_PIXELFORMAT_ARGB8888));
}
}

#define SDL_DestroySurface destroySurface
#define SDL_ConvertSurface convertSurface
#include "ShadowOptimizer.inc"
#include "ScalerProductionScale.inc"
#include "ScalerProductionCleanup.inc"
#undef SDL_ConvertSurface
#undef SDL_DestroySurface

int main()
{
	try
	{
		require(SDL_Init(0), "SDL CPU initialization failed");
		require(SDL_IsMainThread(), "fixture must run on SDL main thread");
		auto * source = sourceSurface();

		// Node admission fails before the input reference or scratch is acquired.
		const int inputReferences = source->refcount;
		denyNew = true;
		bool refused = false;
		try { SDLImageScaler scaler(source); }
		catch(const std::bad_alloc &) { refused = true; }
		denyNew = false;
		require(refused && source->refcount == inputReferences && liveSurfaces == 1, "node failure changed input ownership");
		const auto allocationFailures = deniedAllocations.load();

		// A failed conversion unwinds the node and preserves the caller's input.
		failConversion = true;
		refused = false;
		try { SDLImageScaler scaler(source); }
		catch(const MemoryAllocationDeferred &) { refused = true; }
		failConversion = false;
		require(refused && source->refcount == inputReferences && liveSurfaces == 1, "conversion failure leaked or consumed input");

		// The main owner releases both scratch and an unacquired result inline, without new.
		auto * owner = new SDLImageScaler(source);
		owner->scaleSurfaceIntegerFactor(2, EScalingAlgorithm::NEAREST);
		require(liveSurfaces == 3, "owner scratch/result missing");
		denyNew = true;
		delete owner;
		SDLImageScaler::drainDeferredSurfaces();
		denyNew = false;
		require(liveSurfaces == 1, "owner cleanup was deferred or leaked");

		// Acquiring the output excludes it from scaler cleanup.
		auto * acquired = new SDLImageScaler(source);
		acquired->scaleSurface(Point(16, 16), EScalingAlgorithm::NEAREST);
		auto * result = acquired->acquireResultSurface();
		delete acquired;
		require(liveSurfaces == 2 && result->w == 16 && *static_cast<uint32_t *>(result->pixels) == 0xff3080c0, "acquired output was destroyed or changed");
		destroySurface(result);

		// Real failed scaling leaves ret owned by the worker's scaler until the owner drains it.
		auto * failed = new SDLImageScaler(source);
		std::thread worker([failed]
		{
			try { failed->scaleSurfaceIntegerFactor(2, static_cast<EScalingAlgorithm>(-1)); }
			catch(const std::runtime_error &) {}
			denyNew = true;
			delete failed;
			denyNew = false;
		});
		worker.join();
		require(liveSurfaces == 3 && offOwnerDestructions == 0, "worker destroyed scratch or lost failed-scale result");
		denyNew = true;
		SDLImageScaler::drainDeferredSurfaces();
		SDLImageScaler::drainDeferredSurfaces();
		denyNew = false;
		require(liveSurfaces == 1, "worker queue did not drain exactly once");

		// Exercise concurrent enqueue and detach with preallocated scratch and no C++ allocations.
		std::array<SDLImageScaler *, 64> scalers{};
		for(auto & scaler : scalers)
			scaler = new SDLImageScaler(source);
		std::atomic_int completed{0};
		std::array<std::thread, 4> workers;
		for(size_t index = 0; index < workers.size(); ++index)
			workers[index] = std::thread([&, index]
			{
				denyNew = true;
				for(size_t i = index; i < scalers.size(); i += workers.size())
					delete scalers[i];
				denyNew = false;
				++completed;
			});
		denyNew = true;
		while(completed.load() != 4)
		{
			SDLImageScaler::drainDeferredSurfaces();
			std::this_thread::yield();
		}
		SDLImageScaler::drainDeferredSurfaces();
		denyNew = false;
		for(auto & thread : workers)
			thread.join();
		require(liveSurfaces == 1 && offOwnerDestructions == 0, "concurrent disposal leaked or escaped the owner");

		// A transparent optimized input legitimately produces no scratch/result.
		SDL_FillSurfaceRect(source, nullptr, 0);
		auto * empty = new SDLImageScaler(source, Rect(0, 0, 8, 8), true);
		std::thread emptyWorker([empty] { denyNew = true; delete empty; denyNew = false; });
		emptyWorker.join();
		SDLImageScaler::drainDeferredSurfaces();
		require(liveSurfaces == 1 && source->refcount == inputReferences, "empty optimized input ownership changed");
		require(deniedAllocations == allocationFailures, "cleanup attempted a C++ allocation");
		destroySurface(source);
		require(liveSurfaces == 0, "surface leak at shutdown");
		SDL_Quit();
		std::cout << "Scaler deferred cleanup: 7 CPU ownership/allocation scenarios passed\n";
	}
	catch(const std::exception & error)
	{
		denyNew = false;
		std::cerr << "FAIL: " << error.what() << '\n';
		return 1;
	}
}
