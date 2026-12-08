/*
 * MemoryBudgetedCacheTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "Global.h"
#include "clientsdl3/render/MemoryBudgetedCache.h"
#include <iostream>

namespace allocationFault { thread_local bool next = false; }
void * operator new(size_t size)
{
	if(std::exchange(allocationFault::next, false))
		throw std::bad_alloc();
	if(auto * pointer = std::malloc(size ? size : 1))
		return pointer;
	throw std::bad_alloc();
}
void operator delete(void * pointer) noexcept { std::free(pointer); }
void * operator new[](size_t size) { return ::operator new(size); }
void operator delete[](void * pointer) noexcept { ::operator delete(pointer); }

namespace
{
struct Asset final : ICacheableAsset
{
	size_t bytes = 10;
	bool loading = false;
	bool preparing = false;
	int releases = 0;
	size_t bytesUsed() const override
	{
		if(preparing)
			throw std::runtime_error("preparing image was sized");
		return bytes;
	}
	void releaseMemory() override { ++releases; bytes = 1; }
};

void require(bool condition, const char * message)
{
	if(!condition)
		throw std::runtime_error(message);
}

SharedImageLocator key(int frame)
{
	SharedImageLocator result;
	result.defFrame = frame;
	return result;
}

void reclaim(MemoryBudgetedCache & cache)
{
	cache.reclaimEvicted([](const auto & asset)
	{
		auto image = std::static_pointer_cast<Asset>(asset);
		if(image->loading)
			return false;
		image->releaseMemory();
		return true;
	});
}

void retainedIdentityIsNotReclaimed()
{
	MemoryBudgetedCache cache;
	cache.setBudget(20);
	auto a = std::make_shared<Asset>();
	auto b = std::make_shared<Asset>();
	auto c = std::make_shared<Asset>();
	cache.store(key(1), a);
	cache.store(key(2), b);
	cache.store(key(3), c);
	cache.store(key(1), a);
	reclaim(cache);
	require(a->releases == 0, "retained identity reclaimed");
	require(b->releases == 1, "cold identity not reclaimed");
}

void aliasesCountAndReclaimOnce()
{
	MemoryBudgetedCache cache;
	cache.setBudget(20);
	auto a = std::make_shared<Asset>();
	cache.store(key(1), a);
	cache.store(key(2), a);
	require(cache.memoryUsage().entries == 1, "alias counted twice");
	require(cache.memoryUsage().recordedBytes == 10, "alias bytes counted twice");
	auto b = std::make_shared<Asset>();
	cache.store(key(1), b); // replacing one alias must preserve the other
	require(cache.memoryUsage().entries == 2, "replacing alias removed another key");
	cache.setBudget(0);
	reclaim(cache);
	require(a->releases == 1 && b->releases == 1, "aliases not reclaimed once each");
}

void drawnWorkingSetDoesNotChurnAndColdImagesAreReleased()
{
	MemoryBudgetedCache cache;
	cache.setBudget(10);
	auto a = std::make_shared<Asset>();
	auto b = std::make_shared<Asset>();
	for(int frame = 0; frame < 100; ++frame)
	{
		cache.markDrawn(key(1), a);
		cache.markDrawn(key(2), b);
		cache.markDrawn(key(1), a); // repeated tiles do not reorder this identity again
		cache.beginFrame();
		reclaim(cache);
		require(a->releases == 0 && b->releases == 0, "warm viewport churned");
		require(cache.memoryUsage().recordedBytes == 20, "working-set floor missing");
	}
	cache.beginFrame(); // no source draws; capacity must still cover the composed viewport
	auto c = std::make_shared<Asset>();
	cache.store(key(3), c);
	reclaim(cache);
	require(a->releases == 1 && b->releases == 0, "actual draw LRU order lost");
	auto d = std::make_shared<Asset>();
	cache.store(key(4), d);
	reclaim(cache);
	require(b->releases == 1, "cold image retained above capacity");
}

void composedViewportKeepsItsCapacityWithoutSourceDraws()
{
	MemoryBudgetedCache cache;
	cache.setBudget(10);
	auto a = std::make_shared<Asset>();
	auto b = std::make_shared<Asset>();
	auto gui = std::make_shared<Asset>();
	gui->bytes = 1;
	cache.markDrawn(key(1), a);
	cache.markDrawn(key(2), b);
	cache.markDrawn(key(0), gui);
	cache.beginFrame();
	for(int frame = 0; frame < 10; ++frame)
	{
		cache.markDrawn(key(0), gui); // GUI redraws while unchanged map uses the composed cache
		cache.beginFrame();
		reclaim(cache);
	}
	require(a->releases == 0 && b->releases == 0, "composed viewport lost its warm source set");
	require(cache.memoryUsage().workingSetFloorBytes == 21, "GUI-only frame shrank viewport capacity");
	auto edge = std::make_shared<Asset>();
	cache.markDrawn(key(3), edge); // a narrow pan introduces one new source
	cache.markDrawn(key(0), gui);
	cache.beginFrame();
	reclaim(cache);
	require(a->releases == 1 && b->releases == 0, "pan did not preserve the more recent cached source");
	a->bytes = 10; // return redraws a source that was cold-evicted
	cache.markDrawn(key(1), a);
	cache.markDrawn(key(2), b);
	cache.markDrawn(key(0), gui);
	cache.beginFrame();
	reclaim(cache);
	require(b->releases == 0, "return draw reclaimed its warm source");
	for(int view = 0; view < 50; ++view)
	{
		auto x = std::make_shared<Asset>();
		auto y = std::make_shared<Asset>();
		cache.markDrawn(key(10 + view * 2), x);
		cache.markDrawn(key(11 + view * 2), y);
		cache.markDrawn(key(0), gui);
		cache.beginFrame();
		reclaim(cache);
		const auto usage = cache.memoryUsage();
		require(usage.workingSetFloorBytes == 21, "capacity compounded across disjoint viewports");
		require(usage.recordedBytes == 21 && usage.pendingEntries == 0, "cold disjoint viewport accumulated");
	}
}

void completedFrameIncludesLazyTextureGrowth()
{
	MemoryBudgetedCache cache;
	cache.setBudget(20);
	auto a = std::make_shared<Asset>();
	cache.markDrawn(key(1), a);
	a->bytes = 30;
	cache.beginFrame();
	require(cache.memoryUsage().recordedBytes == 30, "lazy texture growth not measured");
	reclaim(cache);
	require(a->releases == 0, "last completed frame reclaimed");
	cache.beginFrame();
	auto b = std::make_shared<Asset>();
	b->bytes = 30;
	cache.store(key(2), b);
	reclaim(cache);
	require(a->releases == 1, "grown cold variants not reclaimed");
}

void asynchronousReclamationIsRetriedAndReadmissionCancelsIt()
{
	MemoryBudgetedCache cache;
	cache.setBudget(0);
	auto a = std::make_shared<Asset>();
	a->loading = true;
	cache.store(key(1), a);
	reclaim(cache);
	require(cache.memoryUsage().pendingEntries == 1 && a->releases == 0, "unfinished work lost");
	a->loading = false;
	reclaim(cache);
	require(cache.memoryUsage().pendingEntries == 0 && a->releases == 1, "finished work not reclaimed");
	auto coldReplacement = std::make_shared<Asset>();
	for(int cycle = 0; cycle < 50; ++cycle)
	{
		a->bytes = 30; // animation-owned source rebuilds its variants
		cache.markDrawn(key(1), a);
		cache.beginFrame();
		reclaim(cache);
		require(a->releases == cycle + 1, "rebuilt active asset reclaimed");
		cache.beginFrame();
		coldReplacement->bytes = 30;
		cache.store(key(2), coldReplacement);
		reclaim(cache);
		require(a->releases == cycle + 2, "rebuilt cold asset escaped accounting");
	}
	MemoryBudgetedCache deferred;
	deferred.setBudget(0);
	a->loading = true;
	deferred.store(key(1), a);
	reclaim(deferred);
	deferred.markDrawn(key(2), a);
	a->loading = false;
	reclaim(deferred);
	require(a->releases == 51, "stale deferred alias reclaimed readmitted asset");
}
}


bool pressureEligible(const std::shared_ptr<ICacheableAsset> & asset)
{
	auto image = std::static_pointer_cast<Asset>(asset);
	return !image->loading && !image->preparing;
}

uint64_t pressureTrim(const std::shared_ptr<ICacheableAsset> & asset)
{
	auto image = std::static_pointer_cast<Asset>(asset);
	const auto before = image->bytes;
	image->releaseMemory();
	return before - image->bytes;
}

void pressureReclaimsDerivedDataBelowHistoricalCapacity()
{
	MemoryBudgetedCache cache;
	cache.setBudget(10);
	auto a = std::make_shared<Asset>();
	auto b = std::make_shared<Asset>();
	a->bytes = 20;
	b->bytes = 20;
	cache.markDrawn(key(1), a);
	cache.markDrawn(key(2), b);
	cache.beginFrame();
	require(cache.memoryUsage().workingSetFloorBytes == 40, "missing measured historical floor");
	cache.beginFrame();
	const auto released = cache.reclaimForPressure(19, pressureEligible, pressureTrim);
	require(released >= 19, "pressure failed to release derived bytes below warm capacity");
	require(a->bytes == 1 && b->bytes == 20, "pressure failed LRU ordering or removed every source");
	require(cache.memoryUsage().recordedBytes == 21, "pressure accounting remained stale");
	require(cache.memoryUsage().workingSetFloorBytes == 0, "pressure kept historical capacity floor");
}

void pressureRetriesPreviouslyUnavailableOwners()
{
	MemoryBudgetedCache cache;
	cache.setBudget(10);
	auto a = std::make_shared<Asset>();
	a->bytes = 30;
	a->loading = true;
	cache.markDrawn(key(1), a);
	cache.beginFrame();
	require(cache.reclaimForPressure(20, pressureEligible, pressureTrim) == 0, "unfinished source reclaimed");
	require(a->bytes == 30, "unfinished source modified");
	a->loading = false;
	require(cache.reclaimForPressure(20, pressureEligible, pressureTrim) == 29, "published source not reclaimable on next attempt");
	require(a->bytes == 1, "original source not retained");
}

void pressureSkipsPinnedAndCacheOnlyLoadingOwners()
{
	MemoryBudgetedCache cache;
	cache.setBudget(100);
	auto pinned = std::make_shared<Asset>();
	auto loading = std::make_shared<Asset>();
	auto ready = std::make_shared<Asset>();
	pinned->bytes = loading->bytes = ready->bytes = 30;
	cache.store(key(1), pinned);
	cache.store(key(2), loading);
	cache.store(key(3), ready);
	pinned->preparing = true;
	loading->loading = true;
	auto loadingWeak = std::weak_ptr<Asset>(loading);
	loading.reset();
	require(cache.reclaimForPressure(29, pressureEligible, pressureTrim) == 29, "skipped owner falsely satisfied pressure deficit");
	require(pinned->bytes == 30 && ready->bytes == 1, "pinned owner changed or ready owner not trimmed");
	require(!loadingWeak.expired() && loadingWeak.lock()->releases == 0, "cache-only unfinished owner retired");
	pinned->preparing = false;
	require(cache.memoryUsage().pendingEntries == 0, "unfinished owner queued as reclaimed");
}

void exclusivePressureReclamationNeedsNoQueueAllocation()
{
	MemoryBudgetedCache cache;
	cache.setBudget(100);
	auto value = std::make_shared<Asset>();
	value->bytes = 30;
	cache.store(key(1), value);
	std::weak_ptr<Asset> weak = value;
	value.reset();
	allocationFault::next = true;
	uint64_t released = 0;
	try { released = cache.reclaimForPressure(1, pressureEligible, pressureTrim); }
	catch(const std::bad_alloc &) {}
	allocationFault::next = false;
	require(released == 30 && weak.expired(), "exclusive pressure eviction allocated a queue node");
	require(cache.memoryUsage().recordedBytes == 0 && cache.memoryUsage().pendingEntries == 0, "exclusive eviction kept pending storage");
}

void routinePressureKeepsRecentlyDrawnVariantsUntilEmergency()
{
	MemoryBudgetedCache cache;
	cache.setBudget(100);
	const auto visible = std::make_shared<Asset>();
	const auto cold = std::make_shared<Asset>();
	visible->bytes = 30;
	cold->bytes = 10;
	cache.markDrawn(key(1), visible);
	cache.store(key(2), cold);
	cache.beginFrame();

	require(cache.reclaimForPressure(40, pressureEligible, pressureTrim, false) == 9, "routine pressure should release only cold variants");
	require(visible->bytes == 30 && cold->bytes == 1, "visible variants were discarded on routine pressure");
	require(cache.reclaimForPressure(40, pressureEligible, pressureTrim) == 29, "emergency pressure did not release visible variants");
	require(visible->bytes == 1, "emergency pressure did not retain the native fallback");
}

void pressureCanDropSourceDataWithoutTrimmingDecodedFrames()
{
	struct SourceData final : ICacheableAsset
	{
		size_t bytesUsed() const override { return 64; }
	};
	MemoryBudgetedCache cache;
	cache.setBudget(128);
	const auto frame = std::make_shared<Asset>();
	auto source = std::make_shared<SourceData>();
	const std::weak_ptr<SourceData> weakSource = source;
	cache.store(key(1), frame);
	cache.store(key(2), source);
	const auto eligible = [](const auto & asset) { return dynamic_cast<const SourceData *>(asset.get()) != nullptr; };
	const auto keepShared = [](const auto &) {};
	require(cache.reclaimForPressure(1, eligible, keepShared) == 0, "source still in use was reclaimed");
	source.reset();
	require(cache.reclaimForPressure(1, eligible, keepShared) == 64, "cache-only source was not reclaimed");
	require(weakSource.expired(), "released source still has an owner");
	require(cache.memoryUsage().entries == 1 && frame->releases == 0, "decoded frame was reclaimed with source data");
}

void failedPendingQueueAllocationKeepsCacheConsistent()
{
	MemoryBudgetedCache cache;
	cache.setBudget(100);
	auto value = std::make_shared<Asset>();
	value->bytes = 30;
	cache.store(key(1), value);
	allocationFault::next = true;
	bool propagated = false;
	try { cache.setBudget(0); }
	catch(const std::bad_alloc &) { propagated = true; }
	allocationFault::next = false;
	const auto failed = cache.memoryUsage();
	require(!propagated && failed.recordedBytes == 30 && failed.entries == 1 && failed.pendingEntries == 0,
		"failed queue allocation damaged accounting or interrupted frame reclamation");
	cache.setBudget(0);
	reclaim(cache);
	require(cache.memoryUsage().recordedBytes == 0 && value->bytes == 1, "queue failure did not recover on retry");
}

void libraryReloadDiscardsOldFrameAndPendingAssets()
{
	MemoryBudgetedCache cache;
	cache.setBudget(10);
	const auto drawn = std::make_shared<Asset>();
	cache.markDrawn(key(1), drawn);
	cache.beginFrame();
	auto pending = std::make_shared<Asset>();
	const std::weak_ptr<Asset> oldAsset = pending;
	cache.store(key(2), pending);
	pending.reset();
	const auto before = cache.memoryUsage();
	require(before.pendingEntries == 1 && before.workingSetFloorBytes == 10, "reload fixture lacks retained or pending images");

	cache.clear();
	const auto after = cache.memoryUsage();
	require(oldAsset.expired() && after.entries == 0 && after.pendingEntries == 0, "reload retained a resource from the old library");
	require(after.recordedBytes == 0 && after.workingSetBytes == 0 && after.workingSetFloorBytes == 0, "reload retained old frame accounting");
	cache.markDrawn(key(1), drawn);
	require(cache.memoryUsage().recordedBytes == 10, "a surviving asset could not be registered after reload");
}

int main()
{
	try
	{
		retainedIdentityIsNotReclaimed();
		pressureReclaimsDerivedDataBelowHistoricalCapacity();
		pressureRetriesPreviouslyUnavailableOwners();
		pressureSkipsPinnedAndCacheOnlyLoadingOwners();
		exclusivePressureReclamationNeedsNoQueueAllocation();
		routinePressureKeepsRecentlyDrawnVariantsUntilEmergency();
		pressureCanDropSourceDataWithoutTrimmingDecodedFrames();
		failedPendingQueueAllocationKeepsCacheConsistent();
		aliasesCountAndReclaimOnce();
		drawnWorkingSetDoesNotChurnAndColdImagesAreReleased();
		composedViewportKeepsItsCapacityWithoutSourceDraws();
		completedFrameIncludesLazyTextureGrowth();
		asynchronousReclamationIsRetriedAndReadmissionCancelsIt();
		libraryReloadDiscardsOldFrameAndPendingAssets();
		std::cout << "MemoryBudgetedCache: 14 scenarios passed\n";
	}
	catch(const std::exception & error)
	{
		std::cerr << "FAIL: " << error.what() << '\n';
		return 1;
	}
}
