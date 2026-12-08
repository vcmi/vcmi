/*
 * BattleTrace.h, part of VCMI engine
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */
#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <new>
#include <optional>

namespace battleTrace
{
#ifdef VCMI_IOS
inline constexpr bool enabled = true;
#else
inline constexpr bool enabled = false;
#endif

using Clock = std::chrono::steady_clock;
using Microseconds = unsigned long long;

inline Clock::time_point now()
{
	if constexpr(enabled)
		return Clock::now();
	return {};
}

inline Microseconds elapsedUs(Clock::time_point from, Clock::time_point to)
{
	return std::chrono::duration_cast<std::chrono::microseconds>(to - from).count();
}

/// One bounded, allocation-free log record. Totals include entries that do not fit.
class ArmyComposition
{
	std::array<char, 2048> roster{};
	std::size_t used = 0;
	unsigned int stacks = 0;
	uint64_t creatures = 0;
	bool incomplete = false;

public:
	void add(uint32_t unit, int side, int creature, int count) noexcept
	{
		++stacks;
		creatures += std::max(0, count);
		if(incomplete)
			return;
		const auto room = roster.size() - used;
		const int written = std::snprintf(roster.data() + used, room, "%s%u/%d/%d=%d",
			used ? ";" : "", unit, side, creature, count);
		if(written < 0 || static_cast<std::size_t>(written) >= room)
		{
			roster[used] = '\0';
			incomplete = true;
			return;
		}
		used += written;
	}

	const char * entries() const { return roster.data(); }
	unsigned int stackCount() const { return stacks; }
	uint64_t creatureCount() const { return creatures; }
	bool truncated() const { return incomplete; }
};

/// Sample a matched action pair without querying process memory during every AI action.
class ActionMemoryCadence
{
	Clock::time_point next{};
	bool sampleEnd = false;

public:
	bool begin(Clock::time_point time)
	{
		sampleEnd = time >= next;
		if(sampleEnd)
			next = time + std::chrono::seconds(1);
		return sampleEnd;
	}

	bool end()
	{
		const bool shouldSample = sampleEnd;
		sampleEnd = false;
		return shouldSample;
	}
};

template<typename Logger, typename... Args>
void write(Logger * logger, const char * format, Args... args) noexcept
{
	if constexpr(enabled)
	{
		try
		{
			logger->info(format, args...);
		}
		catch(const std::bad_alloc &)
		{
			std::fputs("[battle-trace] logging skipped: bad_alloc\n", stderr);
		}
	}
}

struct TouchTiming
{
	uint64_t eventNs = 0;
	uint64_t ageUs = 0;
};

inline thread_local TouchTiming currentTouch;

class TouchDispatch
{
	const TouchTiming previous = currentTouch;

public:
	TouchDispatch(uint64_t eventNs, uint64_t dispatchNs)
	{
		currentTouch = {eventNs, eventNs && dispatchNs > eventNs ? (dispatchNs - eventNs) / 1000 : 0};
	}
	TouchDispatch(const TouchDispatch &) = delete;
	TouchDispatch & operator=(const TouchDispatch &) = delete;
	~TouchDispatch() { currentTouch = previous; }
};

struct DrawTimes
{
	Microseconds background;
	Microseconds objects;
	Microseconds projectiles;
};

struct BattlefieldReport
{
	unsigned draws = 0;
	unsigned animatedDraws = 0;
	unsigned nativeDraws = 0;
	DrawTimes times{};
	Microseconds maxDrawUs = 0;
	Microseconds intervalUs = 0;
};

class BattlefieldStatistics
{
	Clock::time_point intervalStart{};
	BattlefieldReport report;

public:
	std::optional<BattlefieldReport> record(Clock::time_point time, DrawTimes draw, bool animated, bool native = false)
	{
		if(!report.draws)
			intervalStart = time;
		++report.draws;
		report.animatedDraws += animated;
		report.nativeDraws += native;
		report.times.background += draw.background;
		report.times.objects += draw.objects;
		report.times.projectiles += draw.projectiles;
		report.maxDrawUs = std::max(report.maxDrawUs, draw.background + draw.objects + draw.projectiles);
		if(time - intervalStart < std::chrono::seconds(2))
			return std::nullopt;
		report.intervalUs = elapsedUs(intervalStart, time);
		const auto completed = report;
		report = {};
		return completed;
	}
};
}
