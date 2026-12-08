#include <gtest/gtest.h>

#include "../../client/battle/StackQueue.h"

TEST(StackQueueVisualStateTest, UnchangedSlotDoesNotRequestRedraw)
{
	battle::QueueVisualState state;
	state.unitID = 17;
	state.owner = PlayerColor(2);
	state.creatureIcon = 43;
	state.amount = "125";
	state.currentTurn = 3;
	state.waited = true;

	EXPECT_TRUE(state.requiresRedraw(std::nullopt));
	EXPECT_FALSE(state.requiresRedraw(state));
}

TEST(StackQueueVisualStateTest, ChangedPortraitForSameUnitRequestsRedraw)
{
	battle::QueueVisualState previous;
	previous.unitID = 17;
	previous.creatureIcon = 43;

	auto transformed = previous;
	transformed.creatureIcon = 58;

	EXPECT_TRUE(transformed.requiresRedraw(previous));
}

TEST(StackQueueVisualStateTest, ChangedWaitMarkerRequestsRedraw)
{
	battle::QueueVisualState previous;
	previous.unitID = 17;

	auto waited = previous;
	waited.waited = true;

	EXPECT_TRUE(waited.requiresRedraw(previous));
}

TEST(StackQueueVisualStateTest, ChangedVisibleStackCountRequestsRedraw)
{
	battle::QueueVisualState previous;
	previous.unitID = 17;
	previous.amount = "125";

	auto changed = previous;
	changed.amount = "124";

	EXPECT_TRUE(changed.requiresRedraw(previous));
}
