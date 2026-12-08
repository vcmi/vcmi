#include <gtest/gtest.h>

#include "../../lib/battle/BattleTrace.h"

using namespace std::chrono_literals;

TEST(BattleTraceTest, SamplesPairedActionBoundariesAtMostOncePerSecond)
{
	battleTrace::ActionMemoryCadence cadence;
	const battleTrace::Clock::time_point start{};
	EXPECT_FALSE(cadence.end());
	EXPECT_TRUE(cadence.begin(start));
	EXPECT_TRUE(cadence.end());
	EXPECT_FALSE(cadence.end());
	EXPECT_FALSE(cadence.begin(start + 999ms));
	EXPECT_FALSE(cadence.end());
	EXPECT_TRUE(cadence.begin(start + 1s));
	EXPECT_TRUE(cadence.end());
}

TEST(BattleTraceTest, KeepsCompleteTotalsWhenTheRosterIsTruncated)
{
	battleTrace::ArmyComposition army;
	army.add(7, 0, 42, 3000);
	army.add(19, 1, 84, 0);
	EXPECT_EQ(std::string(army.entries()), "7/0/42=3000;19/1/84=0");
	for (unsigned unit = 20; unit < 520; ++unit)
		army.add(unit, 1, 84, 1);
	EXPECT_EQ(army.stackCount(), 502);
	EXPECT_EQ(army.creatureCount(), 3500);
	EXPECT_TRUE(army.truncated());
	EXPECT_NE(std::string(army.entries()).back(), ';');
}

TEST(BattleTraceTest, ReportsDrawCostsAndResetsInterval)
{
	battleTrace::BattlefieldStatistics stats;
	const battleTrace::Clock::time_point start{1s};
	EXPECT_FALSE(stats.record(start, {100, 200, 10}, false));
	EXPECT_FALSE(stats.record(start + 900ms, {200, 300, 30}, true, true));
	const auto report = stats.record(start + 2s, {50, 20, 10}, true);
	ASSERT_TRUE(report);
	EXPECT_EQ(report->draws, 3);
	EXPECT_EQ(report->animatedDraws, 2);
	EXPECT_EQ(report->nativeDraws, 1);
	EXPECT_EQ(report->times.background, 350);
	EXPECT_EQ(report->times.objects, 520);
	EXPECT_EQ(report->times.projectiles, 50);
	EXPECT_EQ(report->maxDrawUs, 530);
	EXPECT_EQ(report->intervalUs, 2'000'000);
	EXPECT_FALSE(stats.record(start + 3s, {1, 2, 3}, false));
	const auto next = stats.record(start + 5s, {4, 5, 6}, false);
	ASSERT_TRUE(next);
	EXPECT_EQ(next->draws, 2);
	EXPECT_EQ(next->animatedDraws, 0);
	EXPECT_EQ(next->nativeDraws, 0);
	EXPECT_EQ(next->maxDrawUs, 15);
}

TEST(BattleTraceTest, KeepsTouchTimingOnlyWithinItsDispatch)
{
	EXPECT_EQ(battleTrace::currentTouch.eventNs, 0);
	{
		const battleTrace::TouchDispatch first(10'000, 14'000);
		EXPECT_EQ(battleTrace::currentTouch.eventNs, 10'000);
		EXPECT_EQ(battleTrace::currentTouch.ageUs, 4);
		{
			const battleTrace::TouchDispatch second(100'000, 90'000);
			EXPECT_EQ(battleTrace::currentTouch.eventNs, 100'000);
			EXPECT_EQ(battleTrace::currentTouch.ageUs, 0);
		}
		EXPECT_EQ(battleTrace::currentTouch.eventNs, 10'000);
	}
	EXPECT_EQ(battleTrace::currentTouch.eventNs, 0);
}
