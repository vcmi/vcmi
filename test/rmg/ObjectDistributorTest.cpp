/*
 * ObjectDistributorTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../../lib/rmg/modificators/ObjectDistributor.h"

namespace test
{
using namespace ::testing;

using Reservation = SeerHutTreasures::Reservation;

TEST(ObjectDistributorTest, QuestArtifactBudgetsRequiredThenPoolThenEvenSplit)
{
	/*
	 * Asserts: questArtifactBudgets fills required reservations first, then pool, then splits the
	 * remainder with today's ceil(available / remaining) from the back; 0 zones is empty.
	 * Pass: the four plan examples and a no-reservation split match; empty input is empty.
	 * Fail: pool is taken before required, or the even split differs from ceil rounding.
	 */

	{
		const auto budgets = ObjectDistributor::questArtifactBudgets({{2, 0}, {0, 3}}, 4);
		EXPECT_THAT(budgets, ElementsAre(2u, 2u));
	}
	{
		const auto budgets = ObjectDistributor::questArtifactBudgets({{5, 0}, {5, 0}}, 6);
		EXPECT_THAT(budgets, ElementsAre(5u, 1u));
	}
	{
		const auto budgets = ObjectDistributor::questArtifactBudgets({{1, 0}, {0, 1}}, 10);
		ASSERT_EQ(budgets.size(), 2u);
		EXPECT_EQ(budgets[0], 1u + 0u + 4u); // required 1, pool 0, then half of 8
		EXPECT_EQ(budgets[1], 0u + 1u + 4u);
		EXPECT_EQ(budgets[0] + budgets[1], 10u);
	}
	{
		EXPECT_THAT(ObjectDistributor::questArtifactBudgets({}, 5), IsEmpty());
	}

	// No reservations: same order as today's walk from the back
	auto legacySplit = [](size_t zones, size_t available) {
		std::vector<size_t> budgets(zones, 0);
		for(int i = static_cast<int>(zones) - 1; i >= 0; --i)
		{
			const size_t local = static_cast<size_t>(std::ceil(static_cast<float>(available) / (i + 1)));
			available -= local;
			budgets[i] = local;
		}
		return budgets;
	};

	for(size_t available : {0u, 1u, 3u, 7u, 11u})
	{
		for(size_t zones : {1u, 2u, 3u, 5u})
		{
			std::vector<Reservation> reservations(zones);
			EXPECT_EQ(ObjectDistributor::questArtifactBudgets(reservations, available), legacySplit(zones, available))
				<< "zones=" << zones << " available=" << available;
		}
	}
}

}
