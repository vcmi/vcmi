/*
 * AIPathNodePoolTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */
#include "StdInc.h"

#include "AI/Nullkiller2/Pathfinding/AINodeStorage.h"
#include "lib/memory/MemoryBudget.h"

#include <array>
#include <set>
#include <thread>

namespace
{

using NK2AI::AIPathNodePool;

TEST(Nullkiller2_Pathfinding_AIPathNodePool, allocatesOnlyOccupiedTiles)
{
	AIPathNodePool pool(int3(4, 4, 1), 2);
	EXPECT_FALSE(pool.beginGeneration());

	const int3 occupied(2, 1, 0);
	auto * first = pool.allocate(occupied);

	ASSERT_NE(first, nullptr);
	EXPECT_EQ(first->coord, occupied);
	EXPECT_EQ(pool.get(occupied), std::vector<NK2AI::AIPathNode *>({ first }));
	EXPECT_TRUE(pool.get(int3(0, 0, 0)).empty());
}

TEST(Nullkiller2_Pathfinding_AIPathNodePool, preservesLogicalSlotOrder)
{
	AIPathNodePool pool(int3(4, 4, 1), 2);
	pool.beginGeneration();

	const int3 tile(2, 1, 0);
	const auto firstOrder = pool.nextStorageOrder(tile);
	auto * first = pool.allocate(tile);
	const auto secondOrder = pool.nextStorageOrder(tile);
	auto * second = pool.allocate(tile);

	ASSERT_NE(first, nullptr);
	ASSERT_NE(second, nullptr);
	EXPECT_EQ(first->storageOrder, firstOrder);
	EXPECT_EQ(second->storageOrder, secondOrder);
	EXPECT_EQ(first->storageOrder + 1, second->storageOrder);
	EXPECT_EQ(pool.get(tile), std::vector<NK2AI::AIPathNode *>({ first, second }));
	EXPECT_EQ(pool.allocate(tile), nullptr);
}

TEST(Nullkiller2_Pathfinding_AIPathNodePool, ordersPendingSlotsAfterAllocatedNodes)
{
	AIPathNodePool pool(int3(4, 4, 1), 4);
	pool.beginGeneration();

	const int3 tile(2, 1, 0);
	auto * allocated = pool.allocate(tile);

	ASSERT_NE(allocated, nullptr);
	EXPECT_EQ(pool.nextStorageOrder(tile), allocated->storageOrder + 1);
	EXPECT_EQ(pool.nextStorageOrder(tile, 1), allocated->storageOrder + 2);
}

TEST(Nullkiller2_Pathfinding_AIPathNodePool, keepsPointersStable)
{
	AIPathNodePool pool(int3(64, 1, 1), 1);
	pool.beginGeneration();

	auto * first = pool.allocate(int3(0, 0, 0));
	ASSERT_NE(first, nullptr);

	for(int x = 1; x < 64; ++x)
		ASSERT_NE(pool.allocate(int3(x, 0, 0)), nullptr);

	EXPECT_EQ(first->coord, int3(0, 0, 0));
	EXPECT_EQ(pool.get(int3(0, 0, 0)).front(), first);
}

TEST(Nullkiller2_Pathfinding_AIPathNodePool, resetsTilesByGeneration)
{
	AIPathNodePool pool(int3(2, 2, 1), 2);
	pool.beginGeneration();
	ASSERT_NE(pool.allocate(int3(1, 1, 0)), nullptr);

	EXPECT_FALSE(pool.beginGeneration());
	EXPECT_TRUE(pool.get(int3(1, 1, 0)).empty());

	auto * current = pool.allocate(int3(1, 1, 0));
	ASSERT_NE(current, nullptr);
	EXPECT_EQ(pool.get(int3(1, 1, 0)).front(), current);
}

TEST(Nullkiller2_Pathfinding_AIPathNodePool, releasesRetainedNodesAndCanAllocateTheNextTurn)
{
	AIPathNodePool pool(int3(64, 1, 1), 2);
	pool.beginGeneration();
	for(int x = 0; x < 64; ++x)
		ASSERT_NE(pool.allocate(int3(x, 0, 0)), nullptr);
	const auto generation = pool.getGeneration();
	EXPECT_GE(pool.retainedNodeBytes(), 64 * sizeof(NK2AI::AIPathNode));

	EXPECT_FALSE(pool.releaseTurnNodes());
	EXPECT_EQ(pool.retainedNodeBytes(), 0);
	EXPECT_NE(pool.getGeneration(), generation);
	const int3 tile(10, 0, 0);
	EXPECT_TRUE(pool.get(tile).empty());
	const auto firstOrder = pool.nextStorageOrder(tile);
	pool.beginGeneration();
	const auto * next = pool.allocate(tile);
	ASSERT_NE(next, nullptr);
	EXPECT_EQ(next->storageOrder, firstOrder);
}

TEST(Nullkiller2_Pathfinding_AIPathNodePool, deniesGrowthWhenBudgetCannotAdmitAnotherBatch)
{
	auto now = std::chrono::steady_clock::now();
	const size_t batchBytes = 64 * sizeof(NK2AI::AIPathNode);
	uint64_t headroom = batchBytes;
	MemoryBudget budget([&] { return ProcessMemorySample{{}, {headroom, MemorySource::Injected}, now}; },
		[&] { return now; }, std::chrono::seconds(1));
	AIPathNodePool pool(int3(128, 1, 1), 2, &budget);
	pool.beginGeneration();

	for(int x = 0; x < 64; ++x)
		ASSERT_NE(pool.allocate(int3(x, 0, 0)), nullptr);
	const auto retainedBytes = pool.retainedNodeBytes();

	EXPECT_EQ(pool.allocate(int3(64, 0, 0)), nullptr);
	EXPECT_EQ(pool.retainedNodeBytes(), retainedBytes);
	EXPECT_EQ(pool.get(int3(63, 0, 0)).size(), 1u);
	EXPECT_EQ(budget.observe().pendingBytes, batchBytes);

	pool.beginGeneration();
	EXPECT_EQ(budget.observe().pendingBytes, 0u);
	EXPECT_NE(pool.allocate(int3(64, 0, 0)), nullptr);
}

TEST(Nullkiller2_Pathfinding_AIPathNodePool, publishesConcurrentBatchesOnlyAfterConstruction)
{
	auto now = std::chrono::steady_clock::now();
	uint64_t headroom = 1024 * 1024;
	MemoryBudget budget([&] { return ProcessMemorySample{{}, {headroom, MemorySource::Injected}, now}; },
		[&] { return now; }, std::chrono::seconds(1));
	constexpr int workerCount = 8;
	constexpr int nodesPerWorker = 32;
	AIPathNodePool pool(int3(workerCount * nodesPerWorker, 1, 1), 1, &budget);
	pool.beginGeneration();
	std::array<std::vector<NK2AI::AIPathNode *>, workerCount> allocated;
	std::array<std::thread, workerCount> workers;

	for(int worker = 0; worker < workerCount; ++worker)
	{
		workers[worker] = std::thread([&, worker]
		{
			for(int index = 0; index < nodesPerWorker; ++index)
				allocated[worker].push_back(pool.allocate(int3(worker * nodesPerWorker + index, 0, 0)));
		});
	}
	for(auto & worker : workers)
		worker.join();

	std::set<NK2AI::AIPathNode *> unique;
	for(int worker = 0; worker < workerCount; ++worker)
	{
		ASSERT_EQ(allocated[worker].size(), nodesPerWorker);
		for(int index = 0; index < nodesPerWorker; ++index)
		{
			const int x = worker * nodesPerWorker + index;
			auto * node = allocated[worker][index];
			ASSERT_NE(node, nullptr);
			EXPECT_EQ(node->coord, int3(x, 0, 0));
			EXPECT_EQ(pool.get(int3(x, 0, 0)).front(), node);
			unique.insert(node);
		}
	}
	EXPECT_EQ(unique.size(), workerCount * nodesPerWorker);
}

}
