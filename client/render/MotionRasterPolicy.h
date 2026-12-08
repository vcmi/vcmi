/*
 * MotionRasterPolicy.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */
#pragma once

#include <chrono>

/// Shared state and selection policy for transient reduced-resolution rendering.
class MotionRasterDeadline
{
	using Clock = std::chrono::steady_clock;
	Clock::time_point deadline{};
	bool reduced = false;
	bool holding = false;

public:
	bool active() const { return reduced; }

	bool update(bool enabled, bool moving, Clock::time_point now, bool holdBetweenSteps = false)
	{
		const bool previous = reduced;
		if (!enabled || (holding && !holdBetweenSteps))
			deadline = {};
		if (enabled && moving)
			deadline = now + std::chrono::milliseconds(250);
		reduced = enabled && (now < deadline || (previous && holdBetweenSteps));
		holding = enabled && holdBetweenSteps;
		return reduced != previous;
	}

	bool reset() { return update(false, false, Clock::time_point{}); }
};

inline bool shouldUseMotionRaster(bool enabled, bool activeFrame, bool animation, int scale)
{
	return enabled && activeFrame && animation && scale > 1;
}

inline bool canUseBattleMotionRaster(bool enabled, bool gpu, bool nativeRenderTarget)
{
	return enabled && gpu == nativeRenderTarget;
}
