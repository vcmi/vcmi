/*
 * TextTextureCache.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "TextTextureCache.h"

#include "SDLImage.h"
#include "SDL_Extensions.h"

#include "GameEngine.h"
#include "render/Colors.h"
#include "render/IFont.h"
#include "render/IRenderHandler.h"

#include <SDL3/SDL_surface.h>

/// Comfortably more than a screenful of distinct strings, so nothing in use is evicted
static constexpr size_t cacheSizeLimit = 4096;

void TextTextureCache::erase(std::list<Entry>::iterator entry)
{
	retainedBytes -= entry->retainedBytes;
	entries.erase(entry->key);
	order.erase(entry);
}

void TextTextureCache::setByteLimit(size_t bytes)
{
	byteLimit = bytes;
	while(retainedBytes > byteLimit)
		erase(std::prev(order.end()));
}

uint64_t TextTextureCache::reclaimMemory(uint64_t requestedBytes)
{
	uint64_t released = 0;
	auto entry = order.end();
	while(entry != order.begin() && (!requestedBytes || released < requestedBytes))
	{
		--entry;
		// During a texture upload this cache can be asked to reclaim space. The
		// caller still owns that image, so dropping our reference frees nothing.
		if(entry->image.use_count() > 1)
			continue;
		released += entry->image->bytesUsed();
		erase(entry++);
	}
	return released;
}

void TextTextureCache::traceMemoryUsage() const
{
#if defined(VCMI_IOS) || defined(VCMI_MAC)
	size_t bytes = 0;
	for(const auto & entry : order)
		bytes += entry.image->bytesUsed();
	logGlobal->info("[load-memory-text] entries=%llu image_bytes=%llu retained_bytes=%llu byte_limit=%llu",
		static_cast<unsigned long long>(order.size()), static_cast<unsigned long long>(bytes),
		static_cast<unsigned long long>(retainedBytes), static_cast<unsigned long long>(byteLimit));
#endif
}

Point TextTextureCache::getAlignmentOffset(const Point & size, ETextAlignment alignment)
{
	switch(alignment)
	{
		case ETextAlignment::TOPCENTER:
		case ETextAlignment::CENTER:      return -size / 2;
		case ETextAlignment::BOTTOMRIGHT: return -size;
		default:                          return Point(0, 0);
	}
}

std::shared_ptr<SDLImageShared> TextTextureCache::getImage(EFonts font, const std::string & text)
{
	Key key{ static_cast<int>(font), text };

	auto it = entries.find(key);
	if(it != entries.end())
	{
		order.splice(order.begin(), order, it->second);
		return it->second->image;
	}

	const auto & fontPtr = ENGINE->renderHandler().loadFont(font);
	Point size(fontPtr->getStringWidthScaled(text), fontPtr->getLineHeightScaled());

	if(size.x <= 0 || size.y <= 0)
		return nullptr;

	std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface(CSDL_Ext::newSurface(size), SDL_DestroySurface);
	if(!surface)
		return nullptr;

	// rendered white so the same texture can be tinted to any color with SDL_SetTextureColorMod
	fontPtr->renderText(surface.get(), text, Colors::WHITE_TRUE, Point(0, 0));

	// Blending onto a transparent surface leaves the color multiplied by its alpha, so the image
	// is marked as premultiplied - drawing it as straight alpha would apply the glyph coverage a
	// second time and wash out every antialiased edge.
	// the image takes its own reference, so the surface created here is released again
	auto result = std::make_shared<SDLImageShared>(surface.get(), true);
	const auto surfaceBytes = result->bytesUsed();
	// Reserve the possible GPU copy up front, before an SDL texture exists.
	const auto textureBytes = static_cast<uint64_t>(size.x) * size.y * 4;
	if(surfaceBytes > byteLimit || textureBytes > byteLimit - surfaceBytes)
		return result;
	const auto bytes = surfaceBytes + static_cast<size_t>(textureBytes);

	while(!order.empty() && (retainedBytes > byteLimit - bytes || order.size() >= cacheSizeLimit))
		erase(std::prev(order.end()));

	order.push_front(Entry{key, result, bytes});
	try
	{
		entries.emplace(key, order.begin());
	}
	catch(const std::bad_alloc &)
	{
		order.pop_front();
		return result;
	}
	retainedBytes += bytes;

	return result;
}

