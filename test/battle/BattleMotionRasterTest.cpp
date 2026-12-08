#include "StdInc.h"
#include "client/render/MotionRasterPolicy.h"

#include <gtest/gtest.h>

TEST(BattleMotionRasterPolicy, RequiresVisibleAnimatedHiDpiFrame)
{
	for (int scale : {1, 2, 4})
	{
		EXPECT_EQ(shouldUseMotionRaster(true, true, true, scale), scale > 1);
		EXPECT_FALSE(shouldUseMotionRaster(false, true, true, scale));
		EXPECT_FALSE(shouldUseMotionRaster(true, false, true, scale));
		EXPECT_FALSE(shouldUseMotionRaster(true, true, false, scale));
	}
}

TEST(BattleMotionRasterPolicy, AcceptsNativeGpuTargetsWithoutFallingBackToCpu)
{
	EXPECT_TRUE(canUseBattleMotionRaster(true, true, true));
	EXPECT_FALSE(canUseBattleMotionRaster(true, true, false));
	EXPECT_TRUE(canUseBattleMotionRaster(true, false, false));
	EXPECT_FALSE(canUseBattleMotionRaster(true, false, true));
	EXPECT_FALSE(canUseBattleMotionRaster(false, true, true));
}
