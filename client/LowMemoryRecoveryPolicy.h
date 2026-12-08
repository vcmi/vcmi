#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>

class LowMemoryRecoveryPolicy
{
public:
	using Clock = std::chrono::steady_clock;

	bool needsRecovery(std::optional<uint64_t> headroom, Clock::time_point now, uint64_t battleReserve = 0)
	{
		constexpr uint64_t mib = 1024 * 1024;
		constexpr uint64_t criticalHeadroom = 12 * mib;
		constexpr uint64_t lowHeadroom = 32 * mib;
		const uint64_t rearmHeadroom = std::max(64 * mib, battleReserve);
		constexpr auto minimumLowDuration = std::chrono::seconds(1);
		constexpr auto minimumBattleDuration = std::chrono::seconds(3);
		const uint64_t battleLow = battleReserve / 2;
		const uint64_t battleRecovered = battleLow + battleReserve / 16;

		if(headroom && *headroom >= rearmHeadroom)
			recoveryRequested = false;
		if(!headroom || !battleReserve || *headroom > battleRecovered)
			battleLowSince.reset();
		else if(!battleLowSince && *headroom <= battleLow)
			battleLowSince = now;
		if(!headroom || *headroom > lowHeadroom)
			lowSince.reset();
		else if(!lowSince)
			lowSince = now;

		if(recoveryRequested || !headroom)
			return false;
		return *headroom <= criticalHeadroom
			|| (lowSince && now - *lowSince >= minimumLowDuration)
			|| (battleLowSince && now - *battleLowSince >= minimumBattleDuration);
	}

	void recoveryStarted() { recoveryRequested = true; }

private:
	std::optional<Clock::time_point> lowSince;
	std::optional<Clock::time_point> battleLowSince;
	bool recoveryRequested = false;
};
