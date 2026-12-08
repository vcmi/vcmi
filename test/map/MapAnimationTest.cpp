#include "StdInc.h"

#include "../../client/mapView/MapAmbientAnimationClock.h"
#include "../../client/mapView/MapAnimationCompletion.h"

TEST(MapAnimationTest, FullPaintDoesNotCompleteAnAnimationDuringANestedPaint)
{
	MapAnimationCompletion completion;
	int completions = 0;
	completion.run([&]()
	{
		++completions;
		completion.run([&]() { ++completions; });
	});
	EXPECT_EQ(completions, 1);
	completion.run([&]() { ++completions; });
	EXPECT_EQ(completions, 2);
}

TEST(MapAnimationTest, RouteKeepsSceneryFrameAcrossStepsAndRestoresItAfterStopping)
{
	MapAmbientAnimationClock clock;
	clock.update(1100, true, true);
	clock.update(1400, true, true);
	clock.update(1500, true, false);
	EXPECT_EQ(clock.sample(1500), 1100);
	clock.update(1649, true, false);
	EXPECT_TRUE(clock.held());
	clock.update(1650, true, false);
	EXPECT_EQ(clock.sample(1650), 1650);
}
