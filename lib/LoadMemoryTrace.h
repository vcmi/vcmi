/*
 * LoadMemoryTrace.h, part of VCMI engine
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include <cstdint>
#include <cstdio>
#include <new>

#if defined(VCMI_IOS) || defined(VCMI_MAC)
#include <mach/mach.h>
#include <malloc/malloc.h>
#endif

namespace loadMemoryTrace
{
struct Sample
{
	std::uint64_t footprint = 0;
	std::uint64_t resident = 0;
	std::uint64_t compressed = 0;
	std::uint64_t mallocInUse = 0;
	std::uint64_t mallocAllocated = 0;
	std::uint64_t mallocBlocks = 0;
	std::uint64_t vmInternal = 0;
	std::uint64_t vmExternal = 0;
	std::uint64_t vmDevice = 0;
	std::uint64_t vmReusable = 0;
	std::int64_t peakFootprint = 0;
	std::int64_t graphics = 0;
	std::int64_t graphicsCompressed = 0;
	std::int64_t media = 0;
	std::int64_t mediaCompressed = 0;
	bool known = false;
	bool ledgerKnown = false;
};

inline Sample sample()
{
	Sample result;
#if defined(VCMI_IOS) || defined(VCMI_MAC)
	task_vm_info_data_t info{};
	mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
	if(task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS
		&& count >= TASK_VM_INFO_REV1_COUNT)
	{
		result.footprint = info.phys_footprint;
		result.resident = info.resident_size;
		result.compressed = info.compressed;
		result.vmInternal = info.internal;
		result.vmExternal = info.external;
		result.vmDevice = info.device;
		result.vmReusable = info.reusable;
		result.known = true;
		if(count >= TASK_VM_INFO_REV3_COUNT)
		{
			result.peakFootprint = info.ledger_phys_footprint_peak;
			result.graphics = info.ledger_tag_graphics_footprint;
			result.graphicsCompressed = info.ledger_tag_graphics_footprint_compressed;
			result.media = info.ledger_tag_media_footprint;
			result.mediaCompressed = info.ledger_tag_media_footprint_compressed;
			result.ledgerKnown = true;
		}
	}
	malloc_statistics_t allocator{};
	malloc_zone_statistics(nullptr, &allocator);
	result.mallocInUse = allocator.size_in_use;
	result.mallocAllocated = allocator.size_allocated;
	result.mallocBlocks = allocator.blocks_in_use;
#endif
	return result;
}

template<typename Logger> void checkpoint(Logger * logger, const char * stage)
{
#if defined(VCMI_IOS) || defined(VCMI_MAC)
	const auto usage = sample();
	if(usage.known)
		logger->info("[load-memory] stage=%s footprint_bytes=%llu resident_bytes=%llu compressed_bytes=%llu malloc_in_use_bytes=%llu malloc_allocated_bytes=%llu malloc_blocks=%llu vm_internal_bytes=%llu vm_external_bytes=%llu vm_device_bytes=%llu vm_reusable_bytes=%llu ledger_known=%d ledger_peak_footprint_bytes=%lld ledger_graphics_bytes=%lld ledger_graphics_compressed_bytes=%lld ledger_media_bytes=%lld ledger_media_compressed_bytes=%lld",
			stage, static_cast<unsigned long long>(usage.footprint),
			static_cast<unsigned long long>(usage.resident), static_cast<unsigned long long>(usage.compressed),
			static_cast<unsigned long long>(usage.mallocInUse), static_cast<unsigned long long>(usage.mallocAllocated),
			static_cast<unsigned long long>(usage.mallocBlocks), static_cast<unsigned long long>(usage.vmInternal),
			static_cast<unsigned long long>(usage.vmExternal), static_cast<unsigned long long>(usage.vmDevice),
			static_cast<unsigned long long>(usage.vmReusable), static_cast<int>(usage.ledgerKnown),
			static_cast<long long>(usage.peakFootprint), static_cast<long long>(usage.graphics),
			static_cast<long long>(usage.graphicsCompressed), static_cast<long long>(usage.media),
			static_cast<long long>(usage.mediaCompressed));
	else
		logger->info("[load-memory] stage=%s memory=unknown", stage);
#else
	(void)logger;
	(void)stage;
#endif
}

template<typename Logger> void interactionCheckpoint(Logger * logger, const char * stage)
{
#ifdef VCMI_IOS
	try
	{
		checkpoint(logger, stage);
	}
	catch(const std::bad_alloc &)
	{
		std::fputs("[load-memory] interaction checkpoint unavailable\n", stderr);
	}
#else
	(void)logger;
	(void)stage;
#endif
}
}
