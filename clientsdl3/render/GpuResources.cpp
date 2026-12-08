/*
 * GpuResources.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "GpuResources.h"

#include <SDL3/SDL.h>

GpuResources & GpuResources::get()
{
	static GpuResources instance;
	return instance;
}

void GpuResources::setRenderer(SDL_Renderer * renderer)
{
	mainRenderer = renderer;
}

void GpuResources::destroyRenderer()
{
	if(!mainRenderer)
		return;

	{
		std::lock_guard lock(pendingTextureMutex);
		liveTextures.clear();
		pendingTextureDestruction.clear();
		++rendererGeneration;
	}

	SDL_DestroyRenderer(mainRenderer);
	mainRenderer = nullptr;
	uploadTexture = nullptr;
}

SDL_Texture * GpuResources::acquireUploadTexture(const Point & size)
{
	const bool sameRenderer = uploadTexture && uploadTextureGeneration == rendererGeneration;

	if(sameRenderer && uploadTextureSize.x >= size.x && uploadTextureSize.y >= size.y)
		return uploadTexture;

	// never shrink - a smaller region can always be uploaded into a corner of a larger texture
	const Point wanted = sameRenderer ? Point(std::max(size.x, uploadTextureSize.x), std::max(size.y, uploadTextureSize.y)) : size;

	SDL_Texture * created = SDL_CreateTexture(mainRenderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, wanted.x, wanted.y);

	if(!created)
		return nullptr;

	// textures of a destroyed renderer are gone with it and must not be touched
	if(sameRenderer)
		SDL_DestroyTexture(uploadTexture);

	uploadTexture = created;
	uploadTextureSize = wanted;
	uploadTextureGeneration = rendererGeneration;

	return uploadTexture;
}

SDL_Texture * GpuResources::registerTexture(SDL_Texture * texture)
{
	if(!texture)
		return nullptr;

	assert(SDL_IsMainThread());
	try
	{
		std::lock_guard lock(pendingTextureMutex);
		liveTextures.insert(texture);
	}
	catch(const std::bad_alloc &)
	{
		SDL_DestroyTexture(texture);
		SDL_OutOfMemory();
		return nullptr;
	}
	return texture;
}

GpuResources::TextureUsage GpuResources::textureUsage()
{
	assert(SDL_IsMainThread());
	const auto pixelBytes = [](const SDL_Texture * texture) -> uint64_t
	{
		if(!texture)
			return 0;
		return static_cast<uint64_t>(texture->w) * texture->h * SDL_BYTESPERPIXEL(texture->format);
	};
	std::lock_guard lock(pendingTextureMutex);
	TextureUsage result;
	result.liveCount = liveTextures.size();
	result.pendingCount = pendingTextureDestruction.size();
	result.uploadBytes = pixelBytes(uploadTexture);
	for(const auto * texture : liveTextures)
		result.liveBytes += pixelBytes(texture);
	for(const auto * texture : pendingTextureDestruction)
		result.pendingBytes += pixelBytes(texture);
	return result;
}

void GpuResources::destroyTextureDeferred(SDL_Texture * texture, uint32_t textureGeneration) noexcept
{
	if(!texture)
		return;

	std::lock_guard lock(pendingTextureMutex);
	if(textureGeneration != rendererGeneration)
		return;

	// Both sets use the same allocator. Moving the node preserves its storage under memory pressure.
	auto node = liveTextures.extract(texture);
	if(node)
		pendingTextureDestruction.insert(std::move(node));
}

size_t GpuResources::processPendingTextureDestruction()
{
	if(!SDL_IsMainThread())
		return 0;

	std::lock_guard lock(pendingTextureMutex);
	const size_t destroyed = pendingTextureDestruction.size();
	for(SDL_Texture * texture : pendingTextureDestruction)
		SDL_DestroyTexture(texture);
	pendingTextureDestruction.clear();
	return destroyed;
}
