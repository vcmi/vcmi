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

/// Cache of weak pointers. A value is reused while anything references it
template<typename Key, typename Value>
class WeakCache : boost::noncopyable
{
	std::mutex mutex;
	std::map<Key, std::weak_ptr<Value>> entries;
	size_t sizeAtLastSweep = 0;
	static constexpr size_t sweepMargin = 1024;

public:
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

		// memory of a value from std::make_shared is freed only once its last weak pointer is removed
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
