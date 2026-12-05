/*
 * GatePairingTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"

#include "../../lib/CRandomGenerator.h"
#include "../../lib/int3.h"
#include "../../lib/mapObjects/MiscObjects.h"
#include "../../lib/rmg/Functions.h"

#include <numeric>

namespace test
{

namespace
{

/// Reserves the pair the way CMapGenerator::reserveGatePair does, if gatePairConflicts admits it
bool tryReserve(std::vector<ReservedGate> & reserved, const int3 & posA, const int3 & posB)
{
	if(gatePairConflicts(reserved, posA, posB))
		return false;

	const int pairSqr = static_cast<int>(posA.dist2dSQ(posB));
	reserved.push_back({posA, pairSqr});
	reserved.push_back({posB, pairSqr});
	return true;
}

/// Reserves random gate pairs on `levels` levels, then checks that in-game pairing of all reserved
/// positions gives every gate the partner it was reserved with. Returns the number of reserved pairs.
size_t reserveRandomPairsAndCheckPairing(int levels, int seed)
{
	CRandomGenerator rng(seed);
	std::vector<ReservedGate> reserved; // consecutive entries 2k and 2k+1 are a pair

	constexpr int attempts = 3000;
	constexpr int mapSize = 64;
	constexpr int maxOffset = 4;

	for(int attempt = 0; attempt < attempts; ++attempt)
	{
		const int zA = rng.nextInt(0, levels - 1);
		int zB = rng.nextInt(0, levels - 2);
		if(zB >= zA)
			++zB; // distinct from zA

		const int3 posA(rng.nextInt(0, mapSize - 1), rng.nextInt(0, mapSize - 1), zA);
		const int3 posB(posA.x + rng.nextInt(-maxOffset, maxOffset), posA.y + rng.nextInt(-maxOffset, maxOffset), zB);

		// a tile holds one gate at most
		const bool occupied = std::any_of(reserved.begin(), reserved.end(), [&](const ReservedGate & g)
		{
			return g.pos == posA || g.pos == posB;
		});
		if(occupied)
			continue;

		tryReserve(reserved, posA, posB);
	}

	std::vector<size_t> order(reserved.size());
	std::iota(order.begin(), order.end(), 0);
	std::sort(order.begin(), order.end(), [&](size_t a, size_t b){ return reserved[a].pos < reserved[b].pos; });

	std::vector<size_t> sortedIndexOf(reserved.size());
	std::vector<int3> sortedPositions;
	for(size_t i = 0; i < order.size(); ++i)
	{
		sortedIndexOf[order[i]] = i;
		sortedPositions.push_back(reserved[order[i]].pos);
	}

	std::vector<int> expected(reserved.size());
	for(size_t i = 0; i < order.size(); ++i)
	{
		const size_t original = order[i];
		const size_t partnerOriginal = original ^ 1; // the other entry of the same pair
		expected[i] = static_cast<int>(sortedIndexOf[partnerOriginal]);
	}

	EXPECT_EQ(CGSubterraneanGate::pairByPosition(sortedPositions), expected) << "levels " << levels << ", seed " << seed;
	return reserved.size() / 2;
}

}

TEST(GatePairingTest, RejectsInterleavedPairInSameColumn)
{
	std::vector<ReservedGate> reserved;
	ASSERT_TRUE(tryReserve(reserved, int3(10, 10, 0), int3(10, 10, 2)));
	EXPECT_TRUE(gatePairConflicts(reserved, int3(10, 10, 1), int3(10, 10, 3)));
}

TEST(GatePairingTest, RejectsStackedPairInSameColumn)
{
	std::vector<ReservedGate> reserved;
	ASSERT_TRUE(tryReserve(reserved, int3(10, 10, 0), int3(10, 10, 1)));
	EXPECT_TRUE(gatePairConflicts(reserved, int3(10, 10, 2), int3(10, 10, 3)));
}

TEST(GatePairingTest, AdmitsPairFarFromReservedOnes)
{
	std::vector<ReservedGate> reserved;
	ASSERT_TRUE(tryReserve(reserved, int3(10, 10, 0), int3(10, 10, 1)));
	EXPECT_FALSE(gatePairConflicts(reserved, int3(30, 10, 2), int3(30, 10, 3)));
}

TEST(GatePairingTest, LeavesGateWithoutHigherLevelCandidateUnpaired)
{
	const std::vector<int3> sorted{int3(5, 5, 0), int3(40, 40, 0), int3(5, 6, 1)};
	const std::vector<int> expected{2, -1, 0};
	EXPECT_EQ(CGSubterraneanGate::pairByPosition(sorted), expected);
}

TEST(GatePairingTest, ReservedPairsKeepPartnersOnFourLevels)
{
	size_t pairs = 0;
	for(int seed : {1, 2, 3})
		pairs += reserveRandomPairsAndCheckPairing(4, seed);
	EXPECT_GE(pairs, 300);
}

TEST(GatePairingTest, ReservedPairsKeepPartnersOnFiveLevels)
{
	size_t pairs = 0;
	for(int seed : {1, 2, 3})
		pairs += reserveRandomPairsAndCheckPairing(5, seed);
	EXPECT_GE(pairs, 300);
}

}
