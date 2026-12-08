/*
 * MemoryBudgetedCache.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "render/ICacheableAsset.h"
#include "render/ImageLocator.h"

/// Retains recently used assets. Drawn assets form a working-set floor above the budget.
class MemoryBudgetedCache
{
public:
	using Key = std::variant<AnimationPath, SharedImageLocator>;

private:
	struct Entry
	{
		std::set<Key> keys;
		std::shared_ptr<ICacheableAsset> value;
		size_t bytes;
		uint64_t lastDraw = 0;
	};

	std::mutex mutex;
	std::list<Entry> order; // front = most recently used
	std::map<Key, std::list<Entry>::iterator> index;
	std::map<ICacheableAsset *, std::list<Entry>::iterator> identities;
	std::map<ICacheableAsset *, std::shared_ptr<ICacheableAsset>> evictedAssets;
	size_t usedBytes = 0;
	size_t budgetBytes = 0;
	size_t workingSetBytes = 0;
	size_t workingSetFloorBytes = 0;
	uint64_t frame = 1;
	std::chrono::steady_clock::time_point lastRefresh{};

	bool isProtected(const Entry & entry) const
	{
		return entry.lastDraw != 0 && frame - entry.lastDraw <= 1;
	}

	void eraseEntry(std::list<Entry>::iterator it)
	{
		usedBytes -= it->bytes;
		if(isProtected(*it))
			workingSetBytes -= it->bytes;
		for(const auto & key : it->keys)
			index.erase(key);
		identities.erase(it->value.get());
		order.erase(it);
	}

	void remove(std::list<Entry>::iterator it)
	{
		evictedAssets.try_emplace(it->value.get(), it->value);
		eraseEntry(it);
	}

	void evict()
	{
		const size_t capacity = std::max(budgetBytes, workingSetFloorBytes);
		for(auto it = order.end(); usedBytes > capacity && usedBytes > workingSetBytes && it != order.begin();)
		{
			--it;
			// Keep the current and last completed frame, including when their working set exceeds budget.
			if(isProtected(*it))
				continue;
			auto victim = it++;
			try
			{
				remove(victim);
			}
			catch(const std::bad_alloc &)
			{
				break; // Keep the valid entry until an owner pressure scan can release it directly.
			}
		}
	}

	void store(const Key & key, const std::shared_ptr<ICacheableAsset> & value, bool drawn)
	{
		if(!value)
			return;
		std::lock_guard lock(mutex);
		auto keyed = index.find(key);
		if(drawn && keyed != index.end() && keyed->second->value == value && keyed->second->lastDraw == frame)
			return;
		if(keyed != index.end() && keyed->second->value != value)
		{
			auto previous = keyed->second;
			previous->keys.erase(key);
			index.erase(keyed);
			if(previous->keys.empty())
				remove(previous);
		}

		auto found = identities.find(value.get());
		if(found == identities.end())
		{
			order.push_front(Entry{{key}, value, value->bytesUsed()});
			found = identities.emplace(value.get(), order.begin()).first;
			usedBytes += found->second->bytes;
		}
		auto entry = found->second;
		entry->keys.insert(key);
		index[key] = entry;
		evictedAssets.erase(value.get());

		if(!drawn || entry->lastDraw != frame)
		{
			order.splice(order.begin(), order, entry);
			if(drawn)
			{
				if(!isProtected(*entry))
					workingSetBytes += entry->bytes;
				entry->lastDraw = frame;
			}
		}
		evict();
	}

public:
	struct MemoryUsage
	{
		size_t entries = 0;
		size_t recordedBytes = 0;
		size_t measuredBytes = 0;
		size_t workingSetBytes = 0;
		size_t workingSetFloorBytes = 0;
		size_t pendingEntries = 0;
		size_t pendingBytes = 0;
	};

	/// Caller must exclude render-thread mutation of asset storage.
	MemoryUsage memoryUsage()
	{
		std::lock_guard lock(mutex);
		MemoryUsage result;
		result.entries = order.size();
		result.recordedBytes = usedBytes;
		result.workingSetBytes = workingSetBytes;
		result.workingSetFloorBytes = workingSetFloorBytes;
		for(const auto & entry : order)
			result.measuredBytes += entry.value->bytesUsed();
		result.pendingEntries = evictedAssets.size();
		for(const auto & entry : evictedAssets)
			result.pendingBytes += entry.second->bytesUsed();
		return result;
	}

	void setBudget(size_t bytes)
	{
		std::lock_guard lock(mutex);
		budgetBytes = bytes;
		evict();
	}

	void store(const Key & key, const std::shared_ptr<ICacheableAsset> & value)
	{
		store(key, value, false);
	}

	/// Re-admits surviving assets and updates draw recency once per identity per frame.
	void markDrawn(const Key & key, const std::shared_ptr<ICacheableAsset> & value)
	{
		store(key, value, true);
	}

	/// Called on the rendering thread before the next frame. Includes textures created during the last draw.
	void beginFrame()
	{
		std::lock_guard lock(mutex);
		const auto now = std::chrono::steady_clock::now();
		const bool refreshAll = now - lastRefresh >= std::chrono::milliseconds(250);
		if(refreshAll)
			lastRefresh = now;
		size_t completedDrawBytes = 0;
		for(auto & entry : order)
		{
			if(refreshAll || entry.lastDraw == frame)
			{
				usedBytes -= entry.bytes;
				entry.bytes = entry.value->bytesUsed();
				usedBytes += entry.bytes;
			}
			if(entry.lastDraw == frame)
				completedDrawBytes += entry.bytes;
		}
		workingSetFloorBytes = std::max(workingSetFloorBytes, completedDrawBytes);
		++frame;
		workingSetBytes = 0;
		for(const auto & entry : order)
			if(isProtected(entry))
				workingSetBytes += entry.bytes;
		evict();
	}

	/// Process pressure overrides historical retention capacity. Routine scans can exclude the last two frames.
	template<typename Eligible, typename Reclaim>
	uint64_t reclaimForPressure(uint64_t requestedBytes, const Eligible & eligible, const Reclaim & reclaim, bool includeRecentlyDrawn = true)
	{
		std::lock_guard lock(mutex);
		workingSetFloorBytes = 0;
		uint64_t released = 0;
		for(bool active : {false, true})
		{
			if(active && !includeRecentlyDrawn)
				break;
			for(auto it = order.end(); it != order.begin() && (!requestedBytes || released < requestedBytes);)
			{
				--it;
				if(isProtected(*it) != active || !eligible(it->value))
					continue;
				if(it->value.use_count() == 1)
				{
					released += it->value->bytesUsed();
					auto victim = it++;
					eraseEntry(victim);
					continue;
				}
				const size_t before = it->value->bytesUsed();
				reclaim(it->value);
				const size_t after = it->value->bytesUsed();
				usedBytes = usedBytes - it->bytes + after;
				if(isProtected(*it))
					workingSetBytes = workingSetBytes - it->bytes + after;
				it->bytes = after;
				if(before > after)
					released += before - after;
			}
		}
		return released;
	}

	/// Drops all retained and evicted assets. Rendering thread only, with no asset task running
	void clear()
	{
		std::lock_guard lock(mutex);
		order.clear();
		index.clear();
		identities.clear();
		evictedAssets.clear();
		usedBytes = 0;
		workingSetBytes = 0;
		workingSetFloorBytes = 0;
		lastRefresh = {};
	}

	/// A false result defers reclamation, e.g. until an asynchronous upscale finishes.
	/// The callback runs under the cache lock and must not call back into the cache.
	template<typename Reclaim>
	void reclaimEvicted(const Reclaim & reclaim)
	{
		std::lock_guard lock(mutex);
		for(auto it = evictedAssets.begin(); it != evictedAssets.end();)
			if(reclaim(it->second))
				it = evictedAssets.erase(it);
			else
				++it;
	}
};
