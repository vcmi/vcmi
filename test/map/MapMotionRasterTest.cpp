#include "StdInc.h"
#include "client/render/MotionRasterPolicy.h"

#include <gtest/gtest.h>

TEST(MapMotionRasterPolicy, RestoresFullQualityAfterMovementSettles)
{
	using Clock = std::chrono::steady_clock;
	const auto at = [](int ms) { return Clock::time_point(std::chrono::milliseconds(ms)); };
	MotionRasterDeadline state;

	EXPECT_FALSE(state.update(true, false, at(0)));
	EXPECT_TRUE(state.update(true, true, at(10)));
	EXPECT_TRUE(state.active());
	EXPECT_FALSE(state.update(true, false, at(259)));
	EXPECT_TRUE(state.active());
	EXPECT_TRUE(state.update(true, false, at(260)));
	EXPECT_FALSE(state.active());
}

TEST(MapMotionRasterPolicy, RefreshesDuringMovementAndClearsWhenMapIsNotActive)
{
	using Clock = std::chrono::steady_clock;
	const auto at = [](int ms) { return Clock::time_point(std::chrono::milliseconds(ms)); };
	MotionRasterDeadline state;

	EXPECT_TRUE(state.update(true, true, at(10)));
	EXPECT_FALSE(state.update(true, true, at(200)));
	EXPECT_FALSE(state.update(true, false, at(400)));
	EXPECT_TRUE(state.active());
	EXPECT_TRUE(state.update(false, false, at(401)));
	EXPECT_FALSE(state.active());
	EXPECT_FALSE(state.update(true, false, at(402)));
}

TEST(MapMotionRasterPolicy, KeepsReducedRasterBetweenEnemyStepsOnlyAfterMovement)
{
	using Clock = std::chrono::steady_clock;
	const auto at = [](int ms) { return Clock::time_point(std::chrono::milliseconds(ms)); };
	MotionRasterDeadline state;

	EXPECT_FALSE(state.update(true, false, at(1), true));
	EXPECT_TRUE(state.update(true, true, at(10), true));
	EXPECT_FALSE(state.update(true, false, at(400), true));
	EXPECT_TRUE(state.active());
	EXPECT_TRUE(state.update(true, false, at(410), false));
	EXPECT_FALSE(state.active());

	EXPECT_TRUE(state.update(true, true, at(420), true));
	EXPECT_TRUE(state.update(true, false, at(430), false));
	EXPECT_FALSE(state.active());
}

TEST(MapMotionRasterPolicy, ManualCameraOrOverlayClearsHeldRaster)
{
	using Clock = std::chrono::steady_clock;
	const auto at = [](int ms) { return Clock::time_point(std::chrono::milliseconds(ms)); };
	MotionRasterDeadline state;

	EXPECT_TRUE(state.update(true, true, at(10), true));
	EXPECT_FALSE(state.update(true, false, at(400), true));
	EXPECT_TRUE(state.update(false, false, at(410), true));
	EXPECT_FALSE(state.update(true, false, at(420), true));
	EXPECT_FALSE(state.active());
}
