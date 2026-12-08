#pragma once

#include <cstdint>
#include <optional>

// Keep scenery on one animation frame through a route. Hero/fade clocks and
// game state remain live. A short grace covers packet gaps between steps.
class MapAmbientAnimationClock
{
	std::optional<uint32_t> heldTime;
	uint32_t lastMotionTime = 0;

public:
	void update(uint32_t animationTime, bool enabled, bool moving)
	{
		if (!enabled)
			heldTime.reset();
		else if (moving)
		{
			if (!heldTime)
				heldTime = animationTime;
			lastMotionTime = animationTime;
		}
		else if (heldTime && uint32_t(animationTime - lastMotionTime) >= 250)
			heldTime.reset();
	}

	uint32_t sample(uint32_t liveTime) const { return heldTime.value_or(liveTime); }
	bool held() const { return heldTime.has_value(); }
};
