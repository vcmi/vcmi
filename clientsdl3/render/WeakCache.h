/*
 * WeakCache.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

/// Values by key, held weakly - a value is shared by all users of its key for as long as any of them keeps it
template<typename Key, typename Value>
class WeakCache : boost::noncopyable
{
	std::mutex mutex;
	std::map<Key, std::weak_ptr<Value>> entries;
	size_t sizeAtLastSweep = 0;
	size_t sweepMargin;

public:
	/// Expired entries are removed once the cache grows past twice its size after the previous sweep plus sweepMargin
	explicit WeakCache(size_t sweepMargin)
		: sweepMargin(sweepMargin)
	{
	}

	/// Returns the value of the key, calling create() without holding the lock if there is none
	template<typename Create>
	std::shared_ptr<Value> getOrCreate(const Key & key, const Create & create)
	{
		{
			std::lock_guard lock(mutex);
			auto it = entries.find(key);
			if(it != entries.end())
				if(auto existing = it->second.lock())
					return existing;
		}

		std::shared_ptr<Value> created = create();

		std::lock_guard lock(mutex);

		// another thread may have created the value meanwhile
		auto & entry = entries[key];
		if(auto existing = entry.lock())
			return existing;

		entry = created;

		if(entries.size() > 2 * sizeAtLastSweep + sweepMargin)
		{
			std::erase_if(entries, [](const auto & e){ return e.second.expired(); });
			sizeAtLastSweep = entries.size();
		}

		return created;
	}

	void clear()
	{
		std::lock_guard lock(mutex);
		entries.clear();
		sizeAtLastSweep = 0;
	}
};
