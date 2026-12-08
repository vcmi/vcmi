/*
 * MapViewActions.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "MapViewActions.h"

#include "IMapRendererContext.h"
#include "MapView.h"
#include "MapViewModel.h"

#include "../adventureMap/AdventureMapInterface.h"
#include "../GameEngine.h"
#include "../gui/CursorHandler.h"
#include "../gui/MouseButton.h"
#include "render/IScreenHandler.h"

#include "../CPlayerInterface.h"
#include "../adventureMap/CInGameConsole.h"

#include "../../lib/CConfigHandler.h"
#include <chrono>
#include <cstdio>
#ifdef VCMI_IOS
template<typename... Args>
static void logMapTouchTrace(const char * format, Args... args) noexcept
{
	try
	{
		logGlobal->info(format, args...);
	}
	catch(const std::bad_alloc &)
	{
		std::fputs("[touch-trace] logging skipped: bad_alloc\n", stderr);
	}
}
#endif

MapViewActions::MapViewActions(MapView & owner, const std::shared_ptr<MapViewModel> & model)
	: model(model)
	, owner(owner)
	, pinchZoomFactor(1.0)
	, dragActive(false)
{
	pos.w = model->getPixelsVisibleDimensions().x;
	pos.h = model->getPixelsVisibleDimensions().y;

	addUsedEvents(LCLICK | SHOW_POPUP | DRAG | DRAG_POPUP | GESTURE | HOVER | MOVE | WHEEL);
}

void MapViewActions::setContext(const std::shared_ptr<IMapRendererContext> & context)
{
	this->context = context;
}

void MapViewActions::clickPressed(const Point & cursorPosition)
{
	if (!settings["adventure"]["leftButtonDrag"].Bool())
	{
		int3 tile = model->getTileAtPoint(cursorPosition - pos.topLeft());

		if(context->isInMap(tile))
			adventureInt->onTileLeftClicked(tile);
	}
}

void MapViewActions::clickReleased(const Point & cursorPosition)
{
	if (!dragActive && settings["adventure"]["leftButtonDrag"].Bool())
	{
		int3 tile = model->getTileAtPoint(cursorPosition - pos.topLeft());

		if(context->isInMap(tile))
			adventureInt->onTileLeftClicked(tile);
	}
	dragActive = false;
	dragDistance = Point(0,0);
}

void MapViewActions::clickCancel(const Point & cursorPosition)
{
	dragActive = false;
	dragDistance = Point(0,0);
}

void MapViewActions::showPopupWindow(const Point & cursorPosition)
{
	int3 tile = model->getTileAtPoint(cursorPosition - pos.topLeft());

	if(context->isInMap(tile))
		adventureInt->onTileRightClicked(tile);
}

void MapViewActions::closePopupWindow(bool alreadyClosed)
{
	if(alreadyClosed)
		dragActive = false;
}

void MapViewActions::mouseMoved(const Point & cursorPosition, const Point & lastUpdateDistance)
{
	handleHover(cursorPosition);
}

void MapViewActions::wheelScrolled(int distance)
{
	adventureInt->hotkeyZoom(distance * 4, true);
}

void MapViewActions::mouseDragged(const Point & cursorPosition, const Point & lastUpdateDistance)
{
	dragDistance += lastUpdateDistance;

	if ((dragDistance.length() * ENGINE->screenHandler().getInterfaceScalingPercentage() / 100) > 12)
		dragActive = true;

	if (dragActive && settings["adventure"]["leftButtonDrag"].Bool())
		owner.onMapSwiped(lastUpdateDistance);
}

void MapViewActions::mouseDraggedPopup(const Point & cursorPosition, const Point & lastUpdateDistance)
{
	if(!settings["adventure"]["rightButtonDrag"].Bool())
		return;

	dragActive = true;
	owner.onMapSwiped(lastUpdateDistance);
}

void MapViewActions::gesturePanning(const Point & initialPosition, const Point & currentPosition, const Point & lastUpdateDistance)
{
	owner.onMapSwiped(lastUpdateDistance);
#ifdef VCMI_IOS
	++touchTracePanCount;
	touchTracePanDeltaX += lastUpdateDistance.x;
	touchTracePanDeltaY += lastUpdateDistance.y;
	const auto traceNow = static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
	if(traceNow - touchTraceLastPanLogTicks >= 1000)
	{
		logMapTouchTrace("[touch-trace] map-pan count=%u dx-sum=%lld dy-sum=%lld", touchTracePanCount,
			static_cast<long long>(touchTracePanDeltaX), static_cast<long long>(touchTracePanDeltaY));
		touchTracePanCount = 0;
		touchTracePanDeltaX = 0;
		touchTracePanDeltaY = 0;
		touchTraceLastPanLogTicks = traceNow;
	}
#endif
}

void MapViewActions::gesturePinch(const Point & centerPosition, double lastUpdateFactor)
{
	double newZoom = pinchZoomFactor * lastUpdateFactor;

	int newZoomSteps = std::round(std::log(newZoom) / std::log(1.01));
	int oldZoomSteps = std::round(std::log(pinchZoomFactor) / std::log(1.01));

	if (newZoomSteps != oldZoomSteps)
		adventureInt->hotkeyZoom(newZoomSteps - oldZoomSteps, true);

	pinchZoomFactor = newZoom;
}

void MapViewActions::gestureCanceled()
{
	dragActive = false;
	pinchZoomFactor = 1.0;
#ifdef VCMI_IOS
	logMapTouchTrace("[touch-trace] map-gesture-cancel");
#endif
}

void MapViewActions::gesture(bool on, const Point & initialPosition, const Point & finalPosition)
{
	dragActive = on;

	pinchZoomFactor = 1.0;
#ifdef VCMI_IOS
	logMapTouchTrace(on ? "[touch-trace] map-gesture-start" : "[touch-trace] map-gesture-end");
#endif
}

void MapViewActions::handleHover(const Point & cursorPosition)
{
	int3 tile = model->getTileAtPoint(cursorPosition - pos.topLeft());

	if(!context->isInMap(tile))
	{
		ENGINE->cursor().set(Cursor::Map::POINTER);
		return;
	}

	adventureInt->onTileHovered(tile);
}

void MapViewActions::hover(bool on)
{
	if(!on)
	{
		ENGINE->statusbar()->clear();
		ENGINE->cursor().set(Cursor::Map::POINTER);
	}
}
