/*
 * CursorSoftware.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "CursorSoftware.h"
#include "GpuResources.h"

#include "GameEngine.h"
#include "IScreenHandler.h"
#include "render/Colors.h"
#include "IImage.h"
#include "CMT.h"
#include "SDL_Extensions.h"

#include <SDL3/SDL_render.h>
#include <SDL3/SDL_events.h>

void CursorSoftware::update()
{
	//texture must be updated in the main (renderer) thread, but changes to cursor type may come from other threads
	if (needUpdate)
		updateTexture();
}

void CursorSoftware::render()
{
	Point renderPos = pos - pivot * ENGINE->screenHandler().getScalingFactor();

	SDL_FRect destRect;
	destRect.x = renderPos.x;
	destRect.y = renderPos.y;
	destRect.w = cursorSurface->w;
	destRect.h = cursorSurface->h;

	SDL_RenderTexture(GpuResources::get().renderer(), cursorTexture, nullptr, &destRect);
}

void CursorSoftware::createTexture(const Point & dimensions)
{
	if(cursorTexture)
		SDL_DestroyTexture(cursorTexture);

	if (cursorSurface)
		SDL_DestroySurface(cursorSurface);

	cursorSurface = CSDL_Ext::newSurface(dimensions);
	cursorTexture = SDL_CreateTexture(GpuResources::get().renderer(), SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, dimensions.x, dimensions.y);

	SDL_SetSurfaceBlendMode(cursorSurface, SDL_BLENDMODE_NONE);
	SDL_SetTextureBlendMode(cursorTexture, SDL_BLENDMODE_BLEND);
	cursorTextureGeneration = GpuResources::get().generation();
}

void CursorSoftware::updateTexture()
{
	if (!cursorSurface)
		createTexture(cursorImage->dimensions() * ENGINE->screenHandler().getScalingFactor());

	Point currentSize = Point(cursorSurface->w, cursorSurface->h);

	// graphics device reset discards texture contents, including streaming ones
	if (currentSize != cursorImage->dimensions() * ENGINE->screenHandler().getScalingFactor() || cursorTextureGeneration != GpuResources::get().generation())
		createTexture(cursorImage->dimensions() * ENGINE->screenHandler().getScalingFactor());

	CSDL_Ext::fillSurface(cursorSurface, CSDL_Ext::toSDL(Colors::TRANSPARENCY));

	cursorImage->draw(cursorSurface, Point(0,0), nullptr, ENGINE->screenHandler().getScalingFactor());
	SDL_UpdateTexture(cursorTexture, nullptr, cursorSurface->pixels, cursorSurface->pitch);
	needUpdate = false;
}

void CursorSoftware::setImage(std::shared_ptr<IImage> image, const Point & pivotOffset)
{
	assert(image != nullptr);
	cursorImage = image;
	pivot = pivotOffset;
	needUpdate = true;
}

void CursorSoftware::setCursorPosition( const Point & newPos )
{
	pos = newPos;
}

void CursorSoftware::setVisible(bool on)
{
	visible = on;
}

CursorSoftware::CursorSoftware():
	cursorTexture(nullptr),
	cursorSurface(nullptr),
	pivot(0,0),
	needUpdate(false),
	visible(false)
{
	SDL_HideCursor();
}

CursorSoftware::~CursorSoftware()
{
	if(cursorTexture)
		SDL_DestroyTexture(cursorTexture);

	if (cursorSurface)
		SDL_DestroySurface(cursorSurface);
}

