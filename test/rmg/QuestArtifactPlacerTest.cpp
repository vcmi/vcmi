/*
 * QuestArtifactPlacerTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../../lib/rmg/modificators/QuestArtifactPlacer.h"

#include <set>

namespace test
{
using namespace ::testing;

TEST(QuestArtifactPlacerTest, TargetZoneTiersJebusRows)
{
	/*
	 * Asserts: targetZoneTiers puts distance-2 accepting zones in preferred and distance-1 in
	 * fallback; distance 0 and 3 never appear; an accepts predicate can drop a zone from both.
	 * Pass: from zone 1 preferred={2,3,4} fallback={5}; from zone 5 preferred empty fallback={1,2,3,4};
	 * rejecting zone 4 removes it; nothing else appears.
	 * Fail: a wrong distance lands in a tier, or a rejected zone remains.
	 */

	// Jebus: zones 1–4 around center 5; each player zone is 1 from center and 2 from the others
	const std::map<int, size_t> fromPlayer1 = {
		{1, 0},
		{5, 1},
		{2, 2},
		{3, 2},
		{4, 2},
	};
	const std::map<int, size_t> fromCenter = {
		{5, 0},
		{1, 1},
		{2, 1},
		{3, 1},
		{4, 1},
		{99, 3},
	};

	auto allAccept = [](TRmgTemplateZoneId) { return true; };
	auto reject4 = [](TRmgTemplateZoneId id) { return id != 4; };

	{
		const auto tiers = QuestArtifactPlacer::targetZoneTiers(fromPlayer1, allAccept);
		EXPECT_THAT(tiers.preferred, UnorderedElementsAre(2, 3, 4));
		EXPECT_THAT(tiers.fallback, UnorderedElementsAre(5));
		EXPECT_THAT(tiers.preferred, Not(Contains(1)));
		EXPECT_THAT(tiers.fallback, Not(Contains(1)));
	}
	{
		const auto tiers = QuestArtifactPlacer::targetZoneTiers(fromCenter, allAccept);
		EXPECT_THAT(tiers.preferred, IsEmpty());
		EXPECT_THAT(tiers.fallback, UnorderedElementsAre(1, 2, 3, 4));
		EXPECT_THAT(tiers.fallback, Not(Contains(99)));
		EXPECT_THAT(tiers.preferred, Not(Contains(99)));
	}
	{
		const auto tiers = QuestArtifactPlacer::targetZoneTiers(fromPlayer1, reject4);
		EXPECT_THAT(tiers.preferred, UnorderedElementsAre(2, 3));
		EXPECT_THAT(tiers.fallback, UnorderedElementsAre(5));
	}
	{
		const auto tiers = QuestArtifactPlacer::targetZoneTiers(fromCenter, reject4);
		EXPECT_THAT(tiers.preferred, IsEmpty());
		EXPECT_THAT(tiers.fallback, UnorderedElementsAre(1, 2, 3));
	}
}

}
