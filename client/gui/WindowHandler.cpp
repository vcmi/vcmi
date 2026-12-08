/*
 * WindowHandler.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "WindowHandler.h"

#include "GameEngine.h"
#include "CIntObject.h"
#include "CursorHandler.h"
#include "EventDispatcher.h"

#include "render/Canvas.h"
#include "render/IScreenHandler.h"
#include "render/Colors.h"
#include "../../lib/ScopeGuard.h"
#include "../../lib/battle/BattleTrace.h"

void WindowHandler::popWindow(std::shared_ptr<IShowActivatable> top)
{
	if (windowsStack.back() != top)
		throw std::runtime_error("Attempt to pop non-top window from stack!");

	ENGINE->events().cancelControllerInput(false);
	top->deactivate();
	disposed.push_back(top);
	windowsStack.pop_back();
	if(!windowsStack.empty())
		windowsStack.back()->activate();

	totalRedraw();
}

void WindowHandler::pushWindow(std::shared_ptr<IShowActivatable> newInt)
{
	if (newInt == nullptr)
		throw std::runtime_error("Attempt to push null window onto windows stack!");

	if (vstd::contains(windowsStack, newInt))
		throw std::runtime_error("Attempt to add already existing window to stack!");

	ENGINE->events().cancelControllerInput(true);
	if(!windowsStack.empty())
		windowsStack.back()->deactivate();
	windowsStack.push_back(newInt);
	ENGINE->cursor().set(Cursor::Map::POINTER);
	newInt->activate();
	totalRedraw();
}

bool WindowHandler::isTopWindowPopup() const
{
	if (windowsStack.empty())
		return false;

	return windowsStack.back()->isPopupWindow();
}

void WindowHandler::popWindows(int howMany)
{
	if(!howMany)
		return; //senseless but who knows...

	assert(windowsStack.size() >= howMany);
	ENGINE->events().cancelControllerInput(false);
	windowsStack.back()->deactivate();
	for(int i = 0; i < howMany; i++)
	{
		disposed.push_back(windowsStack.back());
		windowsStack.pop_back();
	}

	if(!windowsStack.empty())
	{
		windowsStack.back()->activate();
		totalRedraw();
	}
	ENGINE->fakeMouseMove();
}

std::shared_ptr<IShowActivatable> WindowHandler::topWindowImpl() const
{
	if(windowsStack.empty())
		return nullptr;

	return windowsStack.back();
}

bool WindowHandler::isTopWindow(std::shared_ptr<IShowActivatable> window) const
{
	assert(window != nullptr);
	return !windowsStack.empty() && windowsStack.back() == window;
}

bool WindowHandler::isTopWindow(IShowActivatable * window) const
{
	assert(window != nullptr);
	return !windowsStack.empty() && windowsStack.back().get() == window;
}

void WindowHandler::totalRedraw()
{
	totalRedrawRequested = true;
}

void WindowHandler::requestRedraw(CIntObject * object)
{
	if(!vstd::contains(pendingRedraws, object))
		pendingRedraws.push_back(object);

	hasPendingRedraws = true;
}

void WindowHandler::cancelRedraw(CIntObject * object)
{
	// every destroyed widget passes here, so the common case must stay cheap
	if(!hasPendingRedraws)
		return;

	vstd::erase(pendingRedraws, object);
	hasPendingRedraws = !pendingRedraws.empty();
}

void WindowHandler::processPendingRedraws()
{
	std::vector<CIntObject *> pending;
	pending.swap(pendingRedraws);
	hasPendingRedraws = false;

	if(pending.empty())
		return;

	Canvas target = ENGINE->screenHandler().getScreenCanvas();

	for(CIntObject * object : pending)
		object->showAll(target);
}

void WindowHandler::totalRedrawImpl()
{
	logGlobal->debug("totalRedraw requested!");

	drawingFullFrame = true;
	auto resetDrawing = vstd::makeScopeGuard([this]() { drawingFullFrame = false; });
	Canvas target = ENGINE->screenHandler().getScreenCanvas();

	for(auto & elem : windowsStack)
		elem->showAll(target);

	if(overlay)
		overlay->showAll(target);
}

void WindowHandler::simpleRedraw()
{
	const auto redrawStarted = battleTrace::now();
	processPendingRedraws();

	const bool fullRedraw = totalRedrawRequested;
	if (fullRedraw)
		totalRedrawImpl();
	else
		simpleRedrawImpl();

	totalRedrawRequested = false;
	const auto redrawFinished = battleTrace::now();
	static thread_local auto nextSlowWindowRedrawReport = battleTrace::Clock::time_point{};
	if(redrawFinished >= nextSlowWindowRedrawReport && battleTrace::elapsedUs(redrawStarted, redrawFinished) >= 20000)
	{
		nextSlowWindowRedrawReport = redrawFinished + std::chrono::seconds(1);
		battleTrace::write(logGlobal, "[ui-trace] stage=window.redraw mode=%s windows=%llu duration_us=%llu",
			fullRedraw ? "full" : "simple", static_cast<unsigned long long>(windowsStack.size()),
			battleTrace::elapsedUs(redrawStarted, redrawFinished));
	}
}

void WindowHandler::simpleRedrawImpl()
{
	Canvas target = ENGINE->screenHandler().getScreenCanvas();

	if(!windowsStack.empty())
		windowsStack.back()->show(target); //blit active interface/window

	if(overlay)
		overlay->showAll(target);
}

void WindowHandler::onScreenResize()
{
	for(const auto & entry : windowsStack)
		entry->onScreenResize();

	totalRedraw();
}

void WindowHandler::onFrameRendered()
{
	disposed.clear();
}

size_t WindowHandler::count() const
{
	return windowsStack.size();
}

void WindowHandler::clear()
{
	if(!windowsStack.empty())
		windowsStack.back()->deactivate();

	windowsStack.clear();
	disposed.clear();

	// covered windows reclaim their layers on redraw, and only the top one was deactivated
	for(size_t i = 0; i < static_cast<size_t>(GpuRenderLayer::COUNT); ++i)
		ENGINE->screenHandler().releaseLayer(static_cast<GpuRenderLayer>(i));
}

void WindowHandler::setOverlay(std::shared_ptr<IShowActivatable> newOverlay)
{
	if(overlay)
		overlay->deactivate();

	overlay = std::move(newOverlay);

	if(overlay)
		overlay->activate();

	totalRedraw();
}

std::vector<std::shared_ptr<IShowActivatable>> WindowHandler::detachAll()
{
	if(!windowsStack.empty())
		windowsStack.back()->deactivate();

	auto result = std::move(windowsStack);
	windowsStack.clear();
	disposed.clear();
	return result;
}

void WindowHandler::attachAll(std::vector<std::shared_ptr<IShowActivatable>> windows)
{
	clear();

	windowsStack = std::move(windows);

	if(!windowsStack.empty())
		windowsStack.back()->activate();

	totalRedraw();
}
