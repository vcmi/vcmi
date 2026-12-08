/*
 * SDLImageLoader.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "SDLImageLoader.h"

#include "SDLImage.h"

#include "lib/Point.h"
#include "lib/memory/MemoryBudget.h"

#include <SDL3/SDL_surface.h>

SDLImageLoader::SDLImageLoader(SDLImageShared * Img):
	image(Img),
	lineStart(nullptr),
	position(nullptr)
{
}

void SDLImageLoader::init(Point SpriteSize, Point Margins, Point FullSize, SDL_Color *pal)
{
	const uint64_t bytes = static_cast<uint64_t>(std::max(0, SpriteSize.x)) * std::max(0, SpriteSize.y);
	std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface(
		SDL_CreateSurface(SpriteSize.x, SpriteSize.y, SDL_PIXELFORMAT_INDEX8), SDL_DestroySurface);
	if(!surface)
		throw MemoryAllocationDeferred(bytes);
	std::unique_ptr<SDL_Palette, decltype(&SDL_DestroyPalette)> palette(
		SDL_CreatePalette(DEFAULT_PALETTE_COLORS), SDL_DestroyPalette);
	if(!palette)
		throw MemoryAllocationDeferred(DEFAULT_PALETTE_COLORS * sizeof(SDL_Color));
	SDL_SetPaletteColors(palette.get(), pal, 0, DEFAULT_PALETTE_COLORS);
	if(!SDL_SetSurfacePalette(surface.get(), palette.get()) || !SDL_LockSurface(surface.get()))
		throw MemoryAllocationDeferred(bytes);
	// Publish only after allocation, palette attachment and locking have succeeded.
	image->surf = surface.release();
	image->margins = Margins;
	image->fullSize = FullSize;
	lineStart = position = static_cast<ui8 *>(image->surf->pixels);
}

inline void SDLImageLoader::load(size_t size, const ui8 * data)
{
	if (size)
	{
		memcpy((void *)position, data, size);
		position += size;
	}
}

inline void SDLImageLoader::load(size_t size, ui8 color)
{
	if (size)
	{
		memset((void *)position, color, size);
		position += size;
	}
}

inline void SDLImageLoader::endLine()
{
	lineStart += image->surf->pitch;
	position = lineStart;
}

SDLImageLoader::~SDLImageLoader()
{
	if(image->surf)
	{
		SDL_UnlockSurface(image->surf);
		SDL_SetSurfaceColorKey(image->surf, true, 0);
	}
	//TODO: RLE if compressed and bpp>1
}

