/*
 * MemoryBudgetTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */
#include "StdInc.h"

#include "lib/memory/MemoryBudget.h"
#include "client/LowMemoryRecoveryPolicy.h"

#include <barrier>
#include <condition_variable>
#include <thread>

namespace
{
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

TEST(LowMemoryRecoveryPolicyTest, RequiresSustainedLowHeadroomAfterReclamation)
{
	constexpr uint64_t mib = 1024 * 1024;
	LowMemoryRecoveryPolicy policy;
	const Clock::time_point start{1s};
	EXPECT_FALSE(policy.needsRecovery(31 * mib, start));
	EXPECT_FALSE(policy.needsRecovery(31 * mib, start + 250ms));
	EXPECT_FALSE(policy.needsRecovery(31 * mib, start + 500ms));
	EXPECT_FALSE(policy.needsRecovery(31 * mib, start + 750ms));
	EXPECT_TRUE(policy.needsRecovery(31 * mib, start + 1s));
}

TEST(LowMemoryRecoveryPolicyTest, HeadroomRecoveredDuringEmergencyReclaimKeepsGameActive)
{
	constexpr uint64_t mib = 1024 * 1024;
	LowMemoryRecoveryPolicy policy;
	const Clock::time_point start{1s};
	EXPECT_TRUE(policy.needsRecovery(11 * mib, start));
	EXPECT_FALSE(policy.needsRecovery(45 * mib, start));
	EXPECT_FALSE(policy.needsRecovery(30 * mib, start + 250ms));
	EXPECT_FALSE(policy.needsRecovery(30 * mib, start + 500ms));
	EXPECT_FALSE(policy.needsRecovery(50 * mib, start + 750ms));
}

TEST(LowMemoryRecoveryPolicyTest, NeedsFreshConsecutiveReadings)
{
	constexpr uint64_t mib = 1024 * 1024;
	LowMemoryRecoveryPolicy policy;
	const Clock::time_point start{1s};
	EXPECT_FALSE(policy.needsRecovery(30 * mib, start));
	EXPECT_FALSE(policy.needsRecovery(std::nullopt, start + 250ms));
	EXPECT_FALSE(policy.needsRecovery(30 * mib, start + 500ms));
	EXPECT_FALSE(policy.needsRecovery(42 * mib, start + 750ms));
	EXPECT_FALSE(policy.needsRecovery(30 * mib, start + 1s));
}

TEST(LowMemoryRecoveryPolicyTest, ImmediateCriticalRecoveryIsLatchedUntilMemoryReturns)
{
	constexpr uint64_t mib = 1024 * 1024;
	LowMemoryRecoveryPolicy policy;
	const Clock::time_point start{1s};
	EXPECT_TRUE(policy.needsRecovery(10 * mib, start));
	policy.recoveryStarted();
	EXPECT_FALSE(policy.needsRecovery(10 * mib, start + 250ms));
	EXPECT_FALSE(policy.needsRecovery(45 * mib, start + 500ms));
	EXPECT_FALSE(policy.needsRecovery(10 * mib, start + 750ms));
	EXPECT_FALSE(policy.needsRecovery(64 * mib, start + 1s));
	EXPECT_TRUE(policy.needsRecovery(10 * mib, start + 1250ms));
}

TEST(LowMemoryRecoveryPolicyTest, AllowsMoreTimeForCalibratedBattleHeadroomToRecover)
{
	constexpr uint64_t mib = 1024 * 1024;
	constexpr uint64_t reserve = 87 * mib;
	const Clock::time_point start{1s};
	LowMemoryRecoveryPolicy policy;
	EXPECT_FALSE(policy.needsRecovery(42 * mib, start, reserve));
	EXPECT_FALSE(policy.needsRecovery(42 * mib, start + 2999ms, reserve));
	EXPECT_TRUE(policy.needsRecovery(44 * mib, start + 3s, reserve));
	EXPECT_FALSE(policy.needsRecovery(50 * mib, start + 3s, reserve));
	EXPECT_FALSE(policy.needsRecovery(42 * mib, start + 3100ms, reserve));
	EXPECT_FALSE(policy.needsRecovery(42 * mib, start + 7s));
	EXPECT_TRUE(policy.needsRecovery(10 * mib, start + 8s, reserve));
}

class MemoryBudgetTest : public ::testing::Test
{
protected:
	Clock::time_point now{1s};
	ProcessMemorySample sample{{400, MemorySource::Injected}, {100, MemorySource::Injected}, now};
	MemoryBudget budget{[this] { return sample; }, [this] { return now; }, 1s, 10};
};

TEST_F(MemoryBudgetTest, recordsSourceTimeAndPendingBytes)
{
	auto ticket = budget.tryReserve(40);
	EXPECT_EQ(ticket.admission(), MemoryAdmission::Granted);
	const auto observation = budget.observe();
	EXPECT_EQ(observation.state, MemorySampleState::Valid);
	EXPECT_EQ(observation.sample.headroom.source, MemorySource::Injected);
	EXPECT_EQ(observation.sample.sampledAt, now);
	EXPECT_EQ(observation.pendingBytes, 40);
}

TEST_F(MemoryBudgetTest, rendererCoalescesRoutinePressureWithoutAdmittingOverBudgetImages)
{
	int scans = 0;
	MemoryReclaimer renderer([&](uint64_t) { ++scans; return 1; }, 100ms);
	EXPECT_EQ(budget.reclaim(renderer, 95, false), 1);
	for(int image = 0; image < 30; ++image)
	{
		budget.notifyPressureWarning();
		EXPECT_EQ(budget.reclaim(renderer, 95, false), 0);
		EXPECT_EQ(budget.tryReserve(95).admission(), MemoryAdmission::Denied);
	}
	EXPECT_EQ(scans, 1);
	now += 100ms;
	EXPECT_EQ(budget.reclaim(renderer, 95, false), 1);
	EXPECT_EQ(scans, 2);
}

TEST_F(MemoryBudgetTest, urgentAllocationAndNewSystemWarningBypassRoutineReclaimDelay)
{
	int scans = 0;
	MemoryReclaimer renderer([&](uint64_t) { ++scans; return 1; }, 100ms);
	EXPECT_EQ(budget.reclaim(renderer, 95, false), 1);
	EXPECT_EQ(budget.reclaim(renderer, 101, false), 0);
	EXPECT_EQ(budget.reclaim(renderer, 101), 1);
	budget.notifyPressureWarning(true);
	EXPECT_EQ(budget.reclaim(renderer), 1);
	budget.notifyPressureWarning();
	EXPECT_EQ(budget.reclaim(renderer, 95, false), 0);
	budget.notifyPressureWarning(true);
	EXPECT_EQ(budget.reclaim(renderer), 1);
	EXPECT_EQ(scans, 4);
}

TEST_F(MemoryBudgetTest, tinyPartialReleaseBacksOffRoutinePressureScans)
{
	constexpr uint64_t MiB = 1024 * 1024;
	sample.footprint.bytes = 650 * MiB;
	sample.headroom.bytes = 50 * MiB;
	MemoryBudget deviceBudget([&] { return sample; }, [&] { return now; }, 1s, 87 * MiB);
	uint64_t released = MiB / 4;
	MemoryReclaimer renderer([&](uint64_t requested)
	{
		EXPECT_GT(requested, 40 * MiB);
		return released;
	}, 100ms, 500ms);
	EXPECT_EQ(deviceBudget.reclaim(renderer, 10 * MiB, false), MiB / 4);
	now += 100ms;
	EXPECT_EQ(deviceBudget.reclaim(renderer, 10 * MiB, false), 0);
	EXPECT_EQ(deviceBudget.tryReserve(10 * MiB).admission(), MemoryAdmission::Denied);
	now += 400ms;
	released = 5 * MiB;
	EXPECT_EQ(deviceBudget.reclaim(renderer, 10 * MiB, false), 5 * MiB);
	now += 100ms;
	EXPECT_EQ(deviceBudget.reclaim(renderer, 10 * MiB, false), 5 * MiB);
}

TEST_F(MemoryBudgetTest, urgentReclamationBypassesLowYieldCooldown)
{
	constexpr uint64_t MiB = 1024 * 1024;
	sample.footprint.bytes = 650 * MiB;
	sample.headroom.bytes = 50 * MiB;
	MemoryBudget deviceBudget([&] { return sample; }, [&] { return now; }, 1s, 87 * MiB);
	MemoryReclaimer renderer([](uint64_t) { return MiB / 4; }, 100ms, 500ms);
	EXPECT_EQ(deviceBudget.reclaim(renderer, 10 * MiB, false), MiB / 4);
	now += 100ms;
	EXPECT_EQ(deviceBudget.reclaim(renderer, 50 * MiB, false), 0);
	EXPECT_EQ(deviceBudget.reclaim(renderer, 50 * MiB), MiB / 4);
	deviceBudget.notifyPressureWarning(true);
	EXPECT_EQ(deviceBudget.reclaim(renderer), MiB / 4);
}

TEST_F(MemoryBudgetTest, reservationsReleaseAndMoveTheirCharge)
{
	{
		auto first = budget.tryReserve(50);
		auto second = budget.tryReserve(40);
		EXPECT_EQ(budget.tryReserve(1).admission(), MemoryAdmission::Denied);
		first = std::move(second);
		EXPECT_EQ(budget.observe().pendingBytes, 40);
		EXPECT_EQ(second.admission(), MemoryAdmission::Denied);
		auto moved = std::move(first);
		EXPECT_EQ(budget.observe().pendingBytes, 40);
	}
	EXPECT_EQ(budget.observe().pendingBytes, 0);
	EXPECT_EQ(budget.tryReserve(90).admission(), MemoryAdmission::Granted);
}

TEST_F(MemoryBudgetTest, simultaneousRequestsCannotSpendTheSameHeadroom)
{
	std::barrier start(3);
	std::barrier finish(3);
	std::array<MemoryAdmission, 2> results{};
	auto request = [&](size_t index)
	{
		start.arrive_and_wait();
		auto ticket = budget.tryReserve(60);
		results[index] = ticket.admission();
		finish.arrive_and_wait();
	};
	std::thread first(request, 0), second(request, 1);
	start.arrive_and_wait();
	finish.arrive_and_wait();
	first.join();
	second.join();
	EXPECT_EQ(std::count(results.begin(), results.end(), MemoryAdmission::Granted), 1);
	EXPECT_EQ(std::count(results.begin(), results.end(), MemoryAdmission::Denied), 1);
	EXPECT_EQ(budget.observe().pendingBytes, 0);
}

TEST_F(MemoryBudgetTest, staleUnknownAndFutureSamplesDoNotAssertSafety)
{
	now += 2s;
	EXPECT_EQ(budget.observe().state, MemorySampleState::Stale);
	{
		auto ticket = budget.tryReserve(200);
		EXPECT_EQ(ticket.admission(), MemoryAdmission::Unknown);
		EXPECT_EQ(budget.observe().pendingBytes, 200);
	}
	sample.sampledAt = now + 1s;
	EXPECT_EQ(budget.observe().state, MemorySampleState::Unknown);
	sample = {};
	EXPECT_EQ(budget.tryReserve(200).admission(), MemoryAdmission::Unknown);
	EXPECT_FALSE(budget.observe().pressureWarning);
}

TEST_F(MemoryBudgetTest, resamplesWhenAnotherReservationCommitsDuringProbe)
{
	std::mutex mutex;
	std::condition_variable condition;
	bool blocked = false, released = false;
	std::atomic_int probes = 0;
	std::atomic_uint64_t available = 100;
	MemoryBudget racing([&]
	{
		auto result = sample;
		result.headroom.bytes = available.load();
		if(++probes == 1)
		{
			std::unique_lock lock(mutex);
			blocked = true;
			condition.notify_all();
			condition.wait(lock, [&] { return released; });
		}
		return result;
	}, [this] { return now; }, 1s);
	MemoryAdmission delayed = MemoryAdmission::Unknown;
	std::thread first([&] { delayed = racing.tryReserve(80).admission(); });
	{
		std::unique_lock lock(mutex);
		condition.wait(lock, [&] { return blocked; });
	}
	{
		auto ticket = racing.tryReserve(80);
		EXPECT_EQ(ticket.admission(), MemoryAdmission::Granted);
		available = 0;
	}
	{
		std::lock_guard lock(mutex);
		released = true;
	}
	condition.notify_all();
	first.join();
	EXPECT_EQ(delayed, MemoryAdmission::Denied);
}

TEST_F(MemoryBudgetTest, unknownHeadroomDoesNotInventDenialFromConcurrentEpochChanges)
{
	std::mutex mutex;
	std::condition_variable condition;
	const auto mainThread = std::this_thread::get_id();
	int probes = 0, released = 0;
	bool done = false;
	MemoryBudget concurrent([&]
	{
		if(std::this_thread::get_id() != mainThread)
		{
			std::unique_lock lock(mutex);
			const int probe = ++probes;
			condition.notify_all();
			condition.wait(lock, [&] { return released >= probe; });
		}
		return ProcessMemorySample{{}, {}, now};
	}, [this] { return now; }, 1s);
	MemoryAdmission admission = MemoryAdmission::Denied;
	std::thread delayed([&]
	{
		admission = concurrent.tryReserve(100).admission();
		std::lock_guard lock(mutex);
		done = true;
		condition.notify_all();
	});
	for(int attempt = 0; attempt != 3; ++attempt)
	{
		{
			std::unique_lock lock(mutex);
			condition.wait(lock, [&] { return probes > attempt || done; });
			if(done)
				break;
		}
		{
			auto ticket = concurrent.tryReserve(1);
			EXPECT_EQ(ticket.admission(), MemoryAdmission::Unknown);
		}
		{
			std::lock_guard lock(mutex);
			released = attempt + 1;
		}
		condition.notify_all();
	}
	delayed.join();
	EXPECT_EQ(admission, MemoryAdmission::Unknown);
	EXPECT_EQ(concurrent.observe().pendingBytes, 0);
}

TEST_F(MemoryBudgetTest, unknownHeadroomDoesNotUseFootprintOrTotalRAMAsLimit)
{
	sample.headroom = {};
	EXPECT_EQ(budget.observe().state, MemorySampleState::Valid);
	EXPECT_EQ(budget.tryReserve(1000000).admission(), MemoryAdmission::Unknown);
}

TEST_F(MemoryBudgetTest, zeroHeadroomDeniesNonzeroRequestWithoutOverflow)
{
	sample.headroom.bytes = 0;
	EXPECT_EQ(budget.tryReserve(1).admission(), MemoryAdmission::Denied);
	EXPECT_EQ(budget.tryReserve(std::numeric_limits<uint64_t>::max()).admission(), MemoryAdmission::Denied);
	EXPECT_EQ(budget.tryReserve(0).admission(), MemoryAdmission::Granted);
}

TEST_F(MemoryBudgetTest, reclaimRunsOnlyForPressureAndUsesFreshProviderForAdmission)
{
	uint64_t requested = 0;
	MemoryReclaimer owner([&](uint64_t bytes) { requested = bytes; return 500; });
	EXPECT_EQ(budget.reclaim(owner, 20), 0);
	EXPECT_EQ(requested, 0);
	EXPECT_EQ(budget.reclaim(owner, 110), 500);
	EXPECT_EQ(requested, 20);
	EXPECT_EQ(budget.tryReserve(110).admission(), MemoryAdmission::Denied);
	sample.headroom.bytes = 200;
	EXPECT_EQ(budget.tryReserve(110).admission(), MemoryAdmission::Granted);
}

TEST_F(MemoryBudgetTest, emptyReclaimWaitsForOwnerChangeOrNewWarning)
{
	sample.headroom = {};
	int calls = 0;
	MemoryReclaimer owner([&](uint64_t) { ++calls; return 0; });
	EXPECT_EQ(budget.reclaim(owner, 100), 0);
	EXPECT_EQ(calls, 0);
	budget.notifyPressureWarning();
	budget.reclaim(owner);
	EXPECT_EQ(calls, 1);
	for(int frame = 0; frame != 4; ++frame)
	{
		now += 1ms;
		sample.sampledAt = now;
		budget.reclaim(owner);
	}
	EXPECT_EQ(calls, 1);
	owner.notifyReclaimableChange();
	budget.reclaim(owner);
	EXPECT_EQ(calls, 2);
	budget.notifyPressureWarning();
	budget.reclaim(owner);
	EXPECT_EQ(calls, 3);
}

TEST_F(MemoryBudgetTest, ownerCallbacksAreReentrantAndOtherOwnersRemainIndependent)
{
	budget.notifyPressureWarning();
	int calls = 0;
	std::unique_ptr<MemoryReclaimer> owner;
	owner = std::make_unique<MemoryReclaimer>([&](uint64_t)
	{
		++calls;
		auto ticket = budget.tryReserve(1);
		EXPECT_EQ(ticket.admission(), MemoryAdmission::Granted);
		EXPECT_TRUE(budget.observe().pressureWarning);
		EXPECT_EQ(budget.reclaim(*owner), 0);
		return 0;
	});
	budget.reclaim(*owner);
	EXPECT_EQ(calls, 1);
	int otherCalls = 0;
	MemoryReclaimer other([&](uint64_t) { ++otherCalls; return 0; });
	budget.reclaim(other);
	EXPECT_EQ(otherCalls, 1);
}

TEST_F(MemoryBudgetTest, publicationDuringEmptyCallbackPermitsAnotherAttempt)
{
	budget.notifyPressureWarning();
	int calls = 0;
	std::unique_ptr<MemoryReclaimer> owner;
	owner = std::make_unique<MemoryReclaimer>([&](uint64_t) { ++calls; owner->notifyReclaimableChange(); return 0; });
	budget.reclaim(*owner);
	budget.reclaim(*owner);
	EXPECT_EQ(calls, 2);
}

TEST_F(MemoryBudgetTest, acknowledgingOldWarningPreservesTheNewWarning)
{
	budget.notifyPressureWarning();
	const auto first = budget.observe().warningEpoch;
	budget.notifyPressureWarning();
	budget.acknowledgePressureWarning(first);
	EXPECT_TRUE(budget.observe().pressureWarning);
	budget.acknowledgePressureWarning(budget.observe().warningEpoch);
	EXPECT_FALSE(budget.observe().pressureWarning);
}

TEST_F(MemoryBudgetTest, callbackFailureDoesNotLeaveOwnerPermanentlyActive)
{
	budget.notifyPressureWarning();
	int calls = 0;
	MemoryReclaimer owner([&](uint64_t)
	{
		if(++calls == 1)
			throw std::runtime_error("owner failed");
		return 0;
	});
	EXPECT_THROW(budget.reclaim(owner), std::runtime_error);
	EXPECT_EQ(budget.reclaim(owner), 0);
	EXPECT_EQ(calls, 2);
}

TEST(MemoryBudgetLifetime, reservationCanOutliveBudget)
{
	MemoryBudget::Reservation ticket;
	{
		MemoryBudget budget;
		ticket = budget.tryReserve(1);
	}
	EXPECT_NE(ticket.admission(), MemoryAdmission::Denied);
}

TEST(MemoryBudgetLifetime, processConsumersShareOneInstance)
{
	EXPECT_EQ(&MemoryBudget::instance(), &MemoryBudget::instance());
}

TEST(MemoryBudgetLifetime, nativeObservationKeepsFootprintAfterAdmission)
{
	const auto original = MemoryBudget::sampleProcess();
	MemoryBudget budget;
	auto ticket = budget.tryReserve(1);
	const auto observed = budget.observe();
	EXPECT_EQ(observed.sample.footprint.source, original.footprint.source);
	EXPECT_EQ(observed.sample.footprint.bytes.has_value(), original.footprint.bytes.has_value());
	EXPECT_GE(observed.sample.sampledAt, original.sampledAt);
}
TEST_F(MemoryBudgetTest, successfulUnknownHeadroomWarningDoesNotEvictRebuiltAssetsAgain)
{
	sample.headroom = {};
	std::vector<uint8_t> disposable(8 * 1024 * 1024, 42);
	MemoryReclaimer owner([&](uint64_t)
	{
	    const auto bytes = disposable.size();
	    std::vector<uint8_t>().swap(disposable);
	    return bytes;
	});
	budget.notifyPressureWarning();
	EXPECT_EQ(budget.reclaim(owner), 8 * 1024 * 1024);
	EXPECT_TRUE(disposable.empty());
	disposable.assign(8 * 1024 * 1024, 43);
	owner.notifyReclaimableChange();
	EXPECT_EQ(budget.reclaim(owner), 0);
	EXPECT_EQ(disposable.size(), 8 * 1024 * 1024);
	budget.notifyPressureWarning();
	EXPECT_EQ(budget.reclaim(owner), 8 * 1024 * 1024);
}

TEST_F(MemoryBudgetTest, measuredDeficitStillReclaimsAfterTheWarningWasHandled)
{
	sample.headroom = {};
	int calls = 0;
	MemoryReclaimer owner([&](uint64_t) { ++calls; return 100; });
	budget.notifyPressureWarning();
	EXPECT_EQ(budget.reclaim(owner), 100);
	owner.notifyReclaimableChange();
	sample.headroom = {0, MemorySource::Injected};
	EXPECT_EQ(budget.reclaim(owner, 20), 100);
	EXPECT_EQ(calls, 2);
}

TEST(MemoryBudgetLifetime, nativeUnknownReservationsKeepConcurrentAccountingAndOverflowChecks)
{
	if(MemoryBudget::sampleProcess().headroom.bytes)
	    GTEST_SKIP() << "Native process headroom is available";
	MemoryBudget budget;
	std::barrier reserved(9), release(9);
	std::vector<std::thread> workers;
	for(int worker = 0; worker != 8; ++worker)
	    workers.emplace_back([&]
	    {
	        auto ticket = budget.tryReserve(1024);
	        EXPECT_EQ(ticket.admission(), MemoryAdmission::Unknown);
	        reserved.arrive_and_wait();
	        release.arrive_and_wait();
	    });
	reserved.arrive_and_wait();
	EXPECT_EQ(budget.observe().pendingBytes, 8192);
	release.arrive_and_wait();
	for(auto & worker : workers)
	    worker.join();
	EXPECT_EQ(budget.observe().pendingBytes, 0);
	auto all = budget.tryReserve(std::numeric_limits<uint64_t>::max());
	EXPECT_EQ(all.admission(), MemoryAdmission::Unknown);
	EXPECT_EQ(budget.tryReserve(1).admission(), MemoryAdmission::Denied);
}

TEST_F(MemoryBudgetTest, calibrationDerivesHeadroomAndPreservesOneEighthReserve)
{
	sample.headroom = {};
	budget.configureCalibratedLimit(800);
	const auto observation = budget.observe();
	EXPECT_EQ(observation.sample.headroom.bytes, 400);
	EXPECT_EQ(observation.sample.headroom.source, MemorySource::DeviceCalibration);
	EXPECT_EQ(observation.calibratedLimitBytes, 800);
	EXPECT_EQ(observation.reserveBytes, 100);
	auto ticket = budget.tryReserve(300);
	EXPECT_EQ(ticket.admission(), MemoryAdmission::Granted);
	EXPECT_EQ(budget.tryReserve(1).admission(), MemoryAdmission::Denied);
	EXPECT_EQ(budget.observe().pendingBytes, 300);
}

TEST_F(MemoryBudgetTest, liveHeadroomTakesPrecedenceOverCalibration)
{
	budget.configureCalibratedLimit(800);
	sample.headroom = {600, MemorySource::IOSProcessAvailableMemory};
	EXPECT_EQ(budget.observe().sample.headroom.source, MemorySource::IOSProcessAvailableMemory);
	EXPECT_EQ(budget.observe().sample.headroom.bytes, 600);
	auto ticket = budget.tryReserve(500);
	EXPECT_EQ(ticket.admission(), MemoryAdmission::Granted);
	EXPECT_EQ(budget.tryReserve(1).admission(), MemoryAdmission::Denied);
}

TEST_F(MemoryBudgetTest, calibratedMissingStaleAndFutureSamplesDenyWithoutCharging)
{
	budget.configureCalibratedLimit(800);
	sample.headroom = {};
	now += 2s;
	EXPECT_EQ(budget.observe().state, MemorySampleState::Stale);
	EXPECT_EQ(budget.tryReserve(1).admission(), MemoryAdmission::Denied);
	sample.sampledAt = now + 1s;
	EXPECT_EQ(budget.observe().state, MemorySampleState::Unknown);
	EXPECT_EQ(budget.tryReserve(1).admission(), MemoryAdmission::Denied);
	sample = {};
	EXPECT_EQ(budget.observe().state, MemorySampleState::Unknown);
	EXPECT_FALSE(budget.observe().sample.headroom.bytes);
	EXPECT_EQ(budget.tryReserve(1).admission(), MemoryAdmission::Denied);
	EXPECT_EQ(budget.observe().pendingBytes, 0);
}

TEST_F(MemoryBudgetTest, calibratedReclamationIncludesReservePendingAndProjectedDemand)
{
	sample.headroom = {};
	budget.configureCalibratedLimit(800);
	auto ticket = budget.tryReserve(200);
	uint64_t requested = 0;
	MemoryReclaimer owner([&](uint64_t bytes) { requested = bytes; return bytes; });
	EXPECT_EQ(budget.reclaim(owner, 150), 50);
	EXPECT_EQ(requested, 50);
	sample.footprint.bytes = 900;
	EXPECT_EQ(budget.observe().sample.headroom.bytes, 0);
	EXPECT_EQ(budget.tryReserve(1).admission(), MemoryAdmission::Denied);
}

TEST_F(MemoryBudgetTest, simultaneousCalibratedRequestsCannotOverAdmit)
{
	sample.headroom = {};
	budget.configureCalibratedLimit(800);
	std::barrier start(3), finish(3);
	std::array<MemoryAdmission, 2> results{};
	auto request = [&](size_t index)
	{
		start.arrive_and_wait();
		auto ticket = budget.tryReserve(200);
		results[index] = ticket.admission();
		finish.arrive_and_wait();
	};
	std::thread first(request, 0), second(request, 1);
	start.arrive_and_wait();
	finish.arrive_and_wait();
	first.join();
	second.join();
	EXPECT_EQ(std::count(results.begin(), results.end(), MemoryAdmission::Granted), 1);
	EXPECT_EQ(std::count(results.begin(), results.end(), MemoryAdmission::Denied), 1);
	EXPECT_EQ(budget.observe().pendingBytes, 0);
}

TEST_F(MemoryBudgetTest, calibrationChangesKeepExistingReservationMovesAndReleaseBalanced)
{
	sample.headroom = {};
	budget.configureCalibratedLimit(1000);
	{
		auto first = budget.tryReserve(200);
		auto second = budget.tryReserve(200);
		ASSERT_EQ(first.admission(), MemoryAdmission::Granted);
		ASSERT_EQ(second.admission(), MemoryAdmission::Granted);
		budget.configureCalibratedLimit(800);
		EXPECT_EQ(budget.tryReserve(1).admission(), MemoryAdmission::Denied);
		first = std::move(second);
		EXPECT_EQ(budget.observe().pendingBytes, 200);
		EXPECT_EQ(budget.tryReserve(100).admission(), MemoryAdmission::Granted);
	}
	EXPECT_EQ(budget.observe().pendingBytes, 0);
	budget.configureCalibratedLimit(0);
	EXPECT_EQ(budget.tryReserve(1000).admission(), MemoryAdmission::Unknown);
}

TEST_F(MemoryBudgetTest, calibratedArithmeticDoesNotOverflow)
{
	sample.headroom = {};
	sample.footprint.bytes = 0;
	const auto maximum = std::numeric_limits<uint64_t>::max();
	budget.configureCalibratedLimit(maximum);
	auto ticket = budget.tryReserve(maximum - maximum / 8);
	EXPECT_EQ(ticket.admission(), MemoryAdmission::Granted);
	EXPECT_EQ(budget.tryReserve(1).admission(), MemoryAdmission::Denied);
}

TEST_F(MemoryBudgetTest, calibrationChangeDuringProbeRequiresFreshAdmission)
{
	sample.headroom = {};
	std::mutex mutex;
	std::condition_variable condition;
	bool blocked = false, released = false;
	std::atomic_int probes = 0;
	MemoryBudget changing([&]
	{
		if(++probes == 1)
		{
			std::unique_lock lock(mutex);
			blocked = true;
			condition.notify_all();
			condition.wait(lock, [&] { return released; });
		}
		return sample;
	}, [&] { return now; }, 1s);
	changing.configureCalibratedLimit(800);
	MemoryAdmission result = MemoryAdmission::Unknown;
	std::thread worker([&] { result = changing.tryReserve(100).admission(); });
	{
		std::unique_lock lock(mutex);
		condition.wait(lock, [&] { return blocked; });
		changing.configureCalibratedLimit(400);
		released = true;
	}
	condition.notify_all();
	worker.join();
	EXPECT_EQ(result, MemoryAdmission::Denied);
	EXPECT_GE(probes.load(), 2);
	EXPECT_EQ(changing.observe().pendingBytes, 0);
}

TEST_F(MemoryBudgetTest, explicitMarginLargerThanCalibrationReserveIsPreserved)
{
	sample.headroom = {};
	MemoryBudget largerMargin([&] { return sample; }, [&] { return now; }, 1s, 350);
	largerMargin.configureCalibratedLimit(800);
	EXPECT_EQ(largerMargin.observe().reserveBytes, 350);
	auto ticket = largerMargin.tryReserve(50);
	EXPECT_EQ(ticket.admission(), MemoryAdmission::Granted);
	EXPECT_EQ(largerMargin.tryReserve(1).admission(), MemoryAdmission::Denied);
}

TEST(MemoryBudgetLifetime, nativeCalibrationBypassesUnknownHeadroomFastPath)
{
	MemoryBudget budget;
	budget.configureCalibratedLimit(1);
	EXPECT_EQ(budget.tryReserve(1).admission(), MemoryAdmission::Denied);
	EXPECT_EQ(budget.observe().pendingBytes, 0);
}

}
