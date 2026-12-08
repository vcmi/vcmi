/*
 * DdsFormat.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "DdsFormat.h"

#ifdef VCMI_SDL3
#include <SDL3/SDL_surface.h>
#else
#include <SDL_surface.h>
#endif
#include <squish.h>

#include "../../../lib/filesystem/CInputStream.h"
#include "../../../lib/LoadMemoryTrace.h"

void DdsFormat::touchLRU(CacheEntry & entry)
{
	lruList.splice(lruList.begin(), lruList, entry.lruIt);
}

void DdsFormat::evictIfNeeded()
{
	while (currentDDSMemory > DDS_CACHE_MEMORY_CAP && !lruList.empty())
	{
		const std::string &oldKey = lruList.back();
		auto it = ddsCache.find(oldKey);
		if (it != ddsCache.end())
		{
			currentDDSMemory -= it->second.data.memSize;
			lruList.pop_back();
			ddsCache.erase(it);
		}
		else
		{
			lruList.pop_back();
		}
	}
}

void DdsFormat::insertIntoCache(const std::string & key, const CachedDDS & cd)
{
	auto it = ddsCache.find(key);
	if (it != ddsCache.end())
	{
		currentDDSMemory -= it->second.data.memSize;
		it->second.data = cd;
		touchLRU(it->second);
	}
	else
	{
		lruList.push_front(key);
		try
		{
			ddsCache.emplace(key, CacheEntry{cd, lruList.begin()});
		}
		catch(...)
		{
			lruList.pop_front();
			throw;
		}
	}

	currentDDSMemory += cd.memSize;
	evictIfNeeded();
#if defined(VCMI_IOS) || defined(VCMI_MAC)
	logGlobal->info("[load-memory-dds] cache_bytes=%llu entries=%llu",
		static_cast<unsigned long long>(currentDDSMemory), static_cast<unsigned long long>(ddsCache.size()));
	loadMemoryTrace::checkpoint(logGlobal, "dds.cache.inserted");
#endif
}

DdsFormat::DdsFormat(MemoryBudget & budget) : budget(budget)
{
}

uint64_t DdsFormat::reclaimMemory(uint64_t requestedBytes)
{
	std::lock_guard lock(cacheMutex);
	uint64_t released = 0;
	for(auto it = lruList.end(); it != lruList.begin() && (!requestedBytes || released < requestedBytes);)
	{
		--it;
		auto entry = ddsCache.find(*it);
		if(entry->second.data.rgba.use_count() != 1)
			continue;
		const auto bytes = entry->second.data.memSize;
		currentDDSMemory -= bytes;
		released += bytes;
		ddsCache.erase(entry);
		it = lruList.erase(it);
	}
	return released;
}

MemoryBudget::Reservation DdsFormat::reserveMemory(uint64_t bytes)
{
#ifdef VCMI_SDL3
	auto admitted = [&](const auto & ticket)
	{
		if(ticket.admission() == MemoryAdmission::Granted)
			return true;
#ifndef VCMI_IOS
		return ticket.admission() == MemoryAdmission::Unknown;
#else
		return false;
#endif
	};
	auto ticket = budget.tryReserve(bytes);
	if(admitted(ticket))
		return ticket;
	reclaimMemory(bytes);
	ticket = budget.tryReserve(bytes);
	if(admitted(ticket))
		return ticket;
	budget.notifyPressureWarning();
	throw MemoryAllocationDeferred(bytes);
#else
	return {};
#endif
}

SDL_Surface * DdsFormat::load(CInputStream * stream, const std::string & cacheName, const Rect * rect)
{
	uint64_t requiredBytes = 0;
	try
	{
		std::shared_ptr<std::vector<uint8_t>> rgba;
		uint32_t w = 0, h = 0;
		size_t cachedBytesBefore = 0;
		{
			std::lock_guard lock(cacheMutex);
			cachedBytesBefore = currentDDSMemory;
			auto found = ddsCache.find(cacheName);
			if(found != ddsCache.end())
			{
				touchLRU(found->second);
				w = found->second.data.w;
				h = found->second.data.h;
				rgba = found->second.data.rgba;
			}
		}

		int squishFlags = 0;
		uint64_t compressedBytes = 0;
		uint64_t rgbaBytes = 0;
		if(!rgba)
		{
			if(!stream)
				return nullptr;
			const auto read = [&](void * destination, size_t bytes)
			{
				const auto before = stream->tell();
				return stream->read(static_cast<ui8 *>(destination), bytes) == bytes
					&& stream->tell() - before == bytes;
			};
			uint32_t magic = 0;
			DDSHeader header{};
			if(!read(&magic, sizeof(magic)) || magic != FOURCC('D','D','S',' ')
				|| !read(&header, sizeof(header)) || header.size != sizeof(header)
				|| header.pixel_format.size != sizeof(DDSPixelFormat))
				return nullptr;
			w = header.width;
			h = header.height;
			if(!w || !h || w > INT_MAX || h > INT_MAX)
				return nullptr;
			if(header.pixel_format.fourCC == FOURCC('D','X','T','1'))
				squishFlags = squish::kDxt1;
			else if(header.pixel_format.fourCC == FOURCC('D','X','T','5'))
				squishFlags = squish::kDxt5;
			else
				return nullptr;
			const uint64_t pixels = uint64_t(w) * h;
			if(pixels > SIZE_MAX / 4 || pixels > INT_MAX / 4)
				return nullptr;
			rgbaBytes = pixels * 4;
			compressedBytes = ((uint64_t(w) + 3) / 4) * ((uint64_t(h) + 3) / 4)
				* (squishFlags == squish::kDxt1 ? 8 : 16);
			if(compressedBytes > INT_MAX)
				return nullptr;
		}

		int rx = 0, ry = 0, rw = static_cast<int>(w), rh = static_cast<int>(h);
		if(rect)
		{
			rx = std::max(0, rect->x);
			ry = std::max(0, rect->y);
			if(rx >= w || ry >= h)
				return nullptr;
			rw = std::min(rect->w, static_cast<int>(w) - rx);
			rh = std::min(rect->h, static_cast<int>(h) - ry);
			if(rw <= 0 || rh <= 0)
				return nullptr;
		}
		const uint64_t cropBytes = uint64_t(rw) * rh * 4;
		// The stream keeps up to two encoded bodies while comp keeps another copy.
		// Its earlier buffer-growth transient precedes RGBA allocation and fits this peak.
		constexpr uint64_t streamOverhead = 128 * 1024;
		const uint64_t decodeBytes = rgba ? 0 : rgbaBytes + compressedBytes * 3 + streamOverhead;
		if(cropBytes > SIZE_MAX || decodeBytes > SIZE_MAX - cropBytes)
			return nullptr;
		requiredBytes = decodeBytes + cropBytes;
		auto reservation = reserveMemory(requiredBytes);
		if(!rgba)
		{
#if defined(VCMI_IOS) || defined(VCMI_MAC)
			logGlobal->info("[load-memory-dds] decode=%s width=%u height=%u rgba_bytes=%llu compressed_bytes=%llu cache_before_bytes=%llu admitted_peak_bytes=%llu",
				cacheName, w, h, static_cast<unsigned long long>(rgbaBytes),
				static_cast<unsigned long long>(compressedBytes), static_cast<unsigned long long>(cachedBytesBefore),
				static_cast<unsigned long long>(requiredBytes));
			loadMemoryTrace::checkpoint(logGlobal, "dds.decode.begin");
#else
			(void)cachedBytesBefore;
#endif
			std::vector<uint8_t> comp(static_cast<size_t>(compressedBytes));
			const auto before = stream->tell();
			if(stream->read(comp.data(), compressedBytes) != compressedBytes
				|| stream->tell() - before != compressedBytes)
				return nullptr;
			rgba = std::make_shared<std::vector<uint8_t>>(static_cast<size_t>(rgbaBytes));
			squish::DecompressImage(rgba->data(), static_cast<int>(w), static_cast<int>(h), comp.data(), squishFlags);
			loadMemoryTrace::checkpoint(logGlobal, "dds.decode.end");
			std::lock_guard lock(cacheMutex);
			insertIntoCache(cacheName, CachedDDS{w, h, static_cast<size_t>(rgbaBytes), rgba});
		}
#ifdef VCMI_SDL3
		SDL_Surface * surface = SDL_CreateSurface(rw, rh, SDL_PIXELFORMAT_RGBA32);
#else
		SDL_Surface * surface = SDL_CreateRGBSurfaceWithFormat(0, rw, rh, 32, SDL_PIXELFORMAT_RGBA32);
#endif
		if(!surface)
		{
#ifdef VCMI_SDL3
			budget.notifyPressureWarning();
			throw MemoryAllocationDeferred(requiredBytes);
#else
			return nullptr;
#endif
		}
		auto * destination = static_cast<uint8_t *>(surface->pixels);
		for(int y = 0; y < rh; ++y)
		{
			const auto * source = rgba->data() + (uint64_t(ry + y) * w + rx) * 4;
			std::copy_n(source, size_t(rw) * 4, destination + size_t(y) * surface->pitch);
		}
		return surface;
	}
	catch(const std::bad_alloc &)
	{
#ifdef VCMI_SDL3
		budget.notifyPressureWarning();
		throw MemoryAllocationDeferred(requiredBytes);
#else
		throw;
#endif
	}
}
