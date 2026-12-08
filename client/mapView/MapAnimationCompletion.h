#pragma once

#include "../../lib/ScopeGuard.h"

// Completion can recenter the map and synchronously repaint its parent before
// the current animation context has been cleared. Keep that nested paint from
// completing the same context twice. Owned by one MapViewController.
class MapAnimationCompletion
{
	bool running = false; // accessed under the owning controller's interfaceMutex

public:
	template<typename Callback>
	void run(Callback && callback)
	{
		if (running)
			return;
		running = true;
		auto reset = vstd::makeScopeGuard([this]() { running = false; });
		callback();
	}
};
