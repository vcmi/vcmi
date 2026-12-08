#include "Global.h"
#include "clientsdl3/render/GpuResources.h"

#include "lib/ScopeGuard.h"
#include "lib/memory/MemoryBudget.h"

#include <iostream>

namespace
{
thread_local bool failAllocations = false;
const auto renderOwner = std::this_thread::get_id();
}

void * operator new(size_t size)
{
	if(failAllocations)
		throw std::bad_alloc();
	if(auto * pointer = std::malloc(size ? size : 1))
		return pointer;
	throw std::bad_alloc();
}
void operator delete(void * pointer) noexcept { std::free(pointer); }
void * operator new[](size_t size) { return ::operator new(size); }
void operator delete[](void * pointer) noexcept { ::operator delete(pointer); }

struct SDL_Texture
{
	int destroyCount = 0;
	int w = 8, h = 8, format = 4;
};
int SDL_BYTESPERPIXEL(int format) { return format; }
struct SDL_Renderer { int destroyCount = 0; };
bool SDL_IsMainThread() { return std::this_thread::get_id() == renderOwner; }
void SDL_OutOfMemory() {}
void SDL_DestroyTexture(SDL_Texture * texture)
{
	if(!SDL_IsMainThread())
		std::abort();
	++texture->destroyCount;
}
void SDL_DestroyRenderer(SDL_Renderer * renderer)
{
	if(!SDL_IsMainThread())
		std::abort();
	++renderer->destroyCount;
}

#include "GpuTextureLifecycle.inc"
#include "GpuRendererReset.inc"

struct SDL_Palette { uint32_t version; };
struct SDL_Surface
{
	int w = 8, h = 8;
	SDL_Palette * palette;
};

enum EFonts : int8_t { TestFont };
namespace Colors { constexpr int WHITE_TRUE = 0; }

namespace CSDL_Ext
{
SDL_Palette * getPalette(SDL_Surface * surface) { return surface->palette; }
SDL_Surface * newSurface(Point size) { return new SDL_Surface{size.x, size.y, nullptr}; }
}
void SDL_DestroySurface(SDL_Surface * surface) { delete surface; }
void SDL_SetSurfacePalette(SDL_Surface * surface, SDL_Palette * palette) { surface->palette = palette; }
const char * SDL_GetError() { return "allocation failure"; }

namespace
{
SDL_Texture uploadedTexture;
SDL_Palette * uploadedPalette = nullptr;
unsigned int uploads = 0;
unsigned int traces = 0;
bool failPreparation = false;
bool failTextureCreation = false;
}
SDL_Texture * SDL_CreateTextureFromSurface(SDL_Renderer *, SDL_Surface * surface)
{
	uploadedPalette = surface->palette;
	++uploads;
	return failTextureCreation ? nullptr : &uploadedTexture;
}
void traceLargeSurface(const void *, SDL_Surface *, const char *)
{
	++traces;
	throw std::bad_alloc();
}
struct RenderHandler
{
	struct Font
	{
		int getStringWidthScaled(const std::string & text) const { return static_cast<int>(text.size()) * 8; }
		int getLineHeightScaled() const { return 12; }
		void renderText(SDL_Surface *, const std::string &, int, Point) const {}
	};
	std::shared_ptr<Font> loadFont(EFonts) { return std::make_shared<Font>(); }

	void prepareImageAllocation(uint64_t)
	{
		if(failPreparation)
			throw std::bad_alloc();
	}
};
struct Engine
{
	RenderHandler handler;
	RenderHandler & renderHandler() { return handler; }
};
Engine fixtureEngine;
auto * ENGINE = &fixtureEngine;
struct FixtureLogger
{
	void error(const char *, const std::string &, int, int, const char *) { throw std::bad_alloc(); }
} fixtureLogger;

class SDLImageShared
{
	std::unique_ptr<SDL_Surface> ownedSurface;
	std::string sourceName;

public:
	SDL_Surface * surf;
	SDL_Palette * originalPalette;
	bool upscalingInProgress = false;
	mutable SDL_Texture * texture = nullptr;
	mutable SDL_Palette * texturePalette = nullptr;
	mutable uint32_t texturePaletteVersion = 0;
	mutable uint32_t textureGeneration = 0;
	SDLImageShared(SDL_Surface * surface, SDL_Palette * palette)
		: surf(surface), originalPalette(palette) {}
	SDLImageShared(SDL_Surface * surface, bool)
		: ownedSurface(std::make_unique<SDL_Surface>(*surface)), surf(ownedSurface.get()), originalPalette(nullptr) {}
	size_t bytesUsed() const { return static_cast<size_t>(surf->w) * surf->h * 4; }
	void dropTexture() const;
	SDL_Texture * getTexture(SDL_Palette *) const;
	~SDLImageShared() { dropTexture(); }
};

#define logGlobal (&fixtureLogger)
#include "ImageDropTexture.inc"
#include "ImageTextureUpload.inc"
#undef logGlobal
#include "TextTextureCacheBudget.inc"
#include "TextTextureCacheGetImage.inc"

namespace
{
struct OwnedTexture
{
	GpuResources & resources;
	SDL_Texture * texture;
	uint32_t generation;

	~OwnedTexture() noexcept { resources.destroyTextureDeferred(texture, generation); }
};

void require(bool condition, const char * message)
{
	if(!condition)
		throw std::runtime_error(message);
}

void testImageTextureUpload(SDL_Renderer & renderer)
{
	auto & gpu = GpuResources::get();
	gpu.setRenderer(&renderer);
	SDL_Palette original{1}, alternate{2};
	SDL_Surface surface{8, 8, &original};
	bool escaped = false;
	bool published = false;
	bool reused = false;
	{
		SDLImageShared image{&surface, &original};
		try
		{
			auto * texture = image.getTexture(&alternate);
			published = texture == &uploadedTexture && image.textureGeneration == gpu.generation();
			reused = image.getTexture(&alternate) == texture && uploads == 1;
		}
		catch(const std::bad_alloc &)
		{
			escaped = true;
		}
	}
	const auto drained = gpu.processPendingTextureDestruction();
	require(drained == 1 && uploadedTexture.destroyCount == 1, "diagnostic allocation failure leaked the registered image texture");
	require(!escaped && published && reused && traces == 1, "diagnostic allocation failure interrupted texture publication or cache reuse");
	require(surface.palette == &original && uploadedPalette == &alternate, "texture upload did not isolate the temporary palette");

	{
		SDLImageShared image{&surface, &original};
		failAllocations = true;
		uint64_t requested = 0;
		try { image.getTexture(&alternate); }
		catch(const MemoryAllocationDeferred & error) { requested = error.requestedBytes(); }
		failAllocations = false;
		require(requested == 8 * 8 * 4 && !image.texture && uploadedTexture.destroyCount == 2, "registration failure published or leaked an image texture");
		require(surface.palette == &original, "registration failure retained the temporary palette");
	}
	require(gpu.processPendingTextureDestruction() == 0, "registration rollback queued a destroyed texture");

	{
		SDLImageShared image{&surface, &original};
		failPreparation = true;
		try { image.getTexture(&alternate); }
		catch(const std::bad_alloc &) {}
		failPreparation = false;
		require(surface.palette == &original && uploads == 2, "preparation failure changed the surface or uploaded a texture");
	}
	{
		SDLImageShared image{&surface, &original};
		failTextureCreation = true;
		auto * missing = image.getTexture(&alternate);
		failTextureCreation = false;
		require(!missing && surface.palette == &original, "SDL texture creation failure lost the ordinary fallback");
		require(gpu.processPendingTextureDestruction() == 0 && uploadedTexture.destroyCount == 2, "SDL creation failure queued a texture");
	}
	gpu.destroyRenderer();
}

void testTextTextureBudget()
{
	TextTextureCache cache;
	cache.setByteLimit(2 * 768);
	std::weak_ptr<SDLImageShared> oldest = cache.getImage(TestFont, "A");
	std::weak_ptr<SDLImageShared> second = cache.getImage(TestFont, "B");
	const auto active = cache.getImage(TestFont, "A");
	require(oldest.lock() == active, "the used text texture was built twice");
	std::weak_ptr<SDLImageShared> latest = cache.getImage(TestFont, "C");
	require(second.expired() && !latest.expired(), "the byte limit did not evict the least recently used string");

	const auto uncached = cache.getImage(TestFont, "wide");
	require(uncached && uncached != cache.getImage(TestFont, "wide"), "oversized text was refused or cached");
	require(cache.reclaimMemory(0) == 384 && latest.expired() && !oldest.expired(),
		"pressure trim did not account for freed strings or preserve the active draw");
	require(cache.getImage(TestFont, "A") == active, "pressure trim discarded an in-use image");
}

void testNativeTextTextureSize()
{
	require(TextTextureCache::getRasterSize(Point(48, 24), 2, 1) == Point(24, 12),
		"native labels must keep their logical size on a reduced canvas");
	require(TextTextureCache::getRasterSize(Point(48, 24), 2, 2) == Point(48, 24),
		"regular canvas must keep the original glyph dimensions");
	require(TextTextureCache::getRasterSize(Point(1, 1), 3, 1) == Point(1, 1),
		"a non-empty glyph must still own a pixel");
}
}

int main()
{
	try
	{
		GpuResources gpu;
		SDL_Renderer renderer;
		testTextTextureBudget();
		testNativeTextTextureSize();
		testImageTextureUpload(renderer);
		renderer.destroyCount = 0;
		gpu.setRenderer(&renderer);
		const auto generation = gpu.generation();
		SDL_Texture refused;
		failAllocations = true;
		auto * failed = gpu.registerTexture(&refused);
		failAllocations = false;
		require(!failed && refused.destroyCount == 1, "registration failure published a texture or leaked it");

		SDL_Texture first, second;
		second.w = 12;
		require(gpu.registerTexture(&first) == &first && gpu.registerTexture(&second) == &second, "registration failed");
		auto initialUsage = gpu.textureUsage();
		require(initialUsage.liveBytes == (8 + 12) * 8 * 4 && initialUsage.liveCount == 2,
			"texture census omitted live storage");
		std::thread worker([&] {
			failAllocations = true;
			{
				OwnedTexture owned{gpu, &first, generation};
			}
			if(gpu.processPendingTextureDestruction() != 0)
				std::abort();
		});
		worker.join();
		const auto queuedUsage = gpu.textureUsage();
		require(queuedUsage.liveBytes == 12 * 8 * 4 && queuedUsage.liveCount == 1
			&& queuedUsage.pendingBytes == 8 * 8 * 4 && queuedUsage.pendingCount == 1,
			"deferred destruction was double counted");
		failAllocations = true;
		gpu.destroyTextureDeferred(&second, generation);
		bool batched = first.destroyCount == 0 && second.destroyCount == 0;
		auto drained = gpu.processPendingTextureDestruction();
		failAllocations = false;
		require(batched && drained == 2 && first.destroyCount == 1 && second.destroyCount == 1, "owner drain lost or eagerly destroyed a texture");
		require(gpu.processPendingTextureDestruction() == 0, "repeated drain destroyed a texture twice");
		require(gpu.textureUsage().pendingBytes == 0, "already destroyed textures remained in the census");

		SDL_Texture recycled, queued;
		require(gpu.registerTexture(&recycled) && gpu.registerTexture(&queued), "registration before reset failed");
		gpu.destroyTextureDeferred(&queued, generation);
		gpu.destroyRenderer();
		require(renderer.destroyCount == 1 && gpu.generation() != generation, "renderer generation did not advance");
		require(gpu.processPendingTextureDestruction() == 0 && queued.destroyCount == 0, "old pending texture survived renderer reset");

		gpu.setRenderer(&renderer);
		require(gpu.registerTexture(&recycled) == &recycled, "registration after reset failed");
		gpu.destroyTextureDeferred(&recycled, generation);
		require(gpu.processPendingTextureDestruction() == 0, "stale owner destroyed a recycled texture address");
		gpu.destroyTextureDeferred(&recycled, gpu.generation());
		require(gpu.processPendingTextureDestruction() == 1 && recycled.destroyCount == 1, "failed to release replacement texture");
		std::cout << "GPU bookkeeping: registration rollback, off-thread destructor, batching and renderer reset passed\n";
	}
	catch(const std::exception & error)
	{
		failAllocations = false;
		std::cerr << "FAIL: " << error.what() << '\n';
		return 1;
	}
}
