/*
 * BinarySerializer.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "CSerializer.h"
#include "CTypeList.h"
#include "ESerializationVersion.h"
#include "SerializerReflection.h"

/// Main class for serialization of classes into binary form, written into a memory buffer
/// Behaviour for various classes is following:
/// Primitives:    copy memory into the buffer
/// Containers:    custom overloaded method that decouples class into primitives
/// VCMI Classes:  recursively serialize them via ClassName::serialize( BinarySerializer &, int version) call
class BinarySerializer
{
public:
	using Version = ESerializationVersion;
	static constexpr bool saving = true;

	Version version = Version::CURRENT;
	bool loadingGamestate = false;

	BinarySerializer() = default;

	/// Starts serialization after existing data
	explicit BinarySerializer(std::vector<std::byte> initialData)
		: buffer(std::move(initialData))
	{
	}

	template<class T>
	BinarySerializer & operator&(const T & t)
	{
		this->save(t);
		return *this;
	}

	/// Forgets pointers that were already written, and data written so far
	void clear()
	{
		// clear() keeps buckets allocated for the game state and resets all of them on every call
		savedPointers = decltype(savedPointers)();
		buffer.clear();
	}

	bool hasFeature(Version v) const
	{
		return version >= v;
	}

	const std::vector<std::byte> & getBuffer() const
	{
		return buffer;
	}

	/// Hands out everything written so far and leaves the buffer empty
	std::vector<std::byte> extractBuffer()
	{
		std::vector<std::byte> result = std::move(buffer);
		buffer.clear();
		return result;
	}

private:
	// unordered_map: only ever looked up / inserted by key, never iterated,
	// so hash-map lookup (O(1) avg) is a safe drop-in win over the O(log n) tree lookup.
	std::unordered_map<std::string, uint32_t> savedStrings;
	std::unordered_map<const Serializeable*, uint32_t> savedPointers;
	std::vector<std::byte> buffer;

	static constexpr bool trackSerializedPointers = true;

	template<typename Handler>
	struct VariantVisitorSaver
	{
		Handler & h;
		VariantVisitorSaver(Handler & H)
			: h(H)
		{
		}

		template<typename T>
		void operator()(const T & t)
		{
			h & t;
		}
	};

	void write(const void * data, size_t size)
	{
		const auto * bytes = static_cast<const std::byte *>(data);
		buffer.insert(buffer.end(), bytes, bytes + size);
	}

	void saveEncodedInteger(int64_t value)
	{
		uint64_t valueUnsigned = std::abs(value);
		// 7 bits per byte, 6 in the last one
		std::array<uint8_t, 10> encoded;
		size_t length = 0;

		while(valueUnsigned > 0x3f)
		{
			encoded[length++] = (valueUnsigned & 0x7f) | 0x80;
			valueUnsigned = valueUnsigned >> 7;
		}

		uint8_t lastByteValue = valueUnsigned & 0x3f;
		if(value < 0)
			lastByteValue |= 0x40;
		encoded[length++] = lastByteValue;

		write(encoded.data(), length);
	}

	template<typename T, typename std::enable_if_t<std::is_same_v<T, bool>, int> = 0>
	void save(const T & data)
	{
		uint8_t writ = static_cast<uint8_t>(data);
		assert(writ == 0 || writ == 1);
		save(writ);
	}

	template<class T, typename std::enable_if_t<std::is_floating_point_v<T>, int> = 0>
	void save(const T & data)
	{
		// save primitive - simply dump binary data to output
		this->write(static_cast<const void *>(&data), sizeof(data));
	}

	template<class T, typename std::enable_if_t<std::is_integral_v<T> && !std::is_same_v<T, bool>, int> = 0>
	void save(const T & data)
	{
		if constexpr(sizeof(T) == 1)
		{
			// save primitive - simply dump binary data to output
			this->write(static_cast<const void *>(&data), sizeof(data));
		}
		else
		{
			saveEncodedInteger(data);
		}
	}

	void save(const Version & data)
	{
		this->write(static_cast<const void *>(&data), sizeof(data));
	}

	template<typename T, typename std::enable_if_t<std::is_enum_v<T>, int> = 0>
	void save(const T & data)
	{
		int32_t writ = static_cast<int32_t>(data);
		*this & writ;
	}

	template<typename T, typename std::enable_if_t<std::is_array_v<T>, int> = 0>
	void save(const T & data)
	{
		uint32_t size = std::size(data);
		for(uint32_t i = 0; i < size; i++)
			*this & data[i];
	}

	template<class T, typename std::enable_if_t<std::is_pointer_v<T>, int> = 0>
	void save(const T & data)
	{
		//write if pointer is not nullptr
		bool isNull = (data == nullptr);
		save(isNull);

		//if pointer is nullptr then we don't need anything more...
		if(data == nullptr)
			return;

		if(trackSerializedPointers)
		{
			// We might have an object that has multiple inheritance and store it via the non-first base pointer.
			// Therefore, all pointers need to be normalized to the actual object address.
			const auto * actualPointer = static_cast<const Serializeable *>(data);
			auto i = savedPointers.find(actualPointer);
			if(i != savedPointers.end())
			{
				//this pointer has been already serialized - write only it's id
				save(i->second);
				return;
			}

			//give id to this pointer
			uint32_t pid = savedPointers.size();
			savedPointers[actualPointer] = pid;
			save(pid);
		}

		//write type identifier
		uint16_t tid = CTypeList::getInstance().getTypeID(data);
		save(tid);

		if(!tid)
			save(*data); //if type is unregistered simply write all data in a standard way
		else
			CSerializationApplier::getInstance().getApplier(tid)->savePtr(*this, static_cast<const Serializeable*>(data));  //call serializer specific for our real type
	}

	template<typename T, typename std::enable_if_t<is_serializeable<BinarySerializer, T>::value, int> = 0>
	void save(const T & data)
	{
		const_cast<T &>(data).serialize(*this);
	}

	void save(const std::monostate & data)
	{
		// no-op
	}

	template<typename T>
	void save(const std::shared_ptr<T> & data)
	{
		T * internalPtr = data.get();
		save(internalPtr);
	}
	template<typename T>
	void save(const std::shared_ptr<const T> & data)
	{
		const T * internalPtr = data.get();
		save(internalPtr);
	}
	template<typename T>
	void save(const std::unique_ptr<T> & data)
	{
		T * internalPtr = data.get();
		save(internalPtr);
	}
	/// raw blob of bytes, e.g. a gamestate snapshot - written in bulk instead of byte by byte
	void save(const std::vector<std::byte> & data)
	{
		uint32_t length = data.size();
		*this & length;
		if(length != 0)
			write(data.data(), length);
	}

	template<typename T, typename std::enable_if_t<!std::is_same_v<T, bool>, int> = 0>
	void save(const std::vector<T> & data)
	{
		uint32_t length = data.size();
		*this & length;
		for(uint32_t i = 0; i < length; i++)
			save(data[i]);
	}
	template<typename T, size_t N>
	void save(const boost::container::small_vector<T, N> & data)
	{
		uint32_t length = data.size();
		*this & length;
		for(uint32_t i = 0; i < length; i++)
			save(data[i]);
	}

	template<typename T, size_t N>
	void save(const std::array<T, N> & data)
	{
		for(uint32_t i = 0; i < N; i++)
			save(data[i]);
	}
	template<typename T>
	void save(const std::set<T> & data)
	{
		uint32_t length = data.size();
		save(length);
		for(auto i = data.begin(); i != data.end(); i++)
			save(*i);
	}
	template<typename T, typename U>
	void save(const std::unordered_set<T, U> & data)
	{
		uint32_t length = data.size();
		*this & length;
		for(auto i = data.begin(); i != data.end(); i++)
			save(*i);
	}

	void save(const std::string & data)
	{
		if(data.empty())
		{
			save(static_cast<uint32_t>(0));
			return;
		}

		auto it = savedStrings.find(data);

		if(it == savedStrings.end())
		{
			save(static_cast<uint32_t>(data.length()));
			this->write(static_cast<const void *>(data.data()), data.size());

			// -1, -2...
			int32_t newStringID = -1 - savedStrings.size();

			savedStrings[data] = newStringID;
		}
		else
		{
			int32_t index = it->second;
			save(index);
		}
	}

	template<typename T1, typename T2>
	void save(const std::pair<T1, T2> & data)
	{
		save(data.first);
		save(data.second);
	}
	template<typename T1, typename T2>
	void save(const std::unordered_map<T1, T2> & data)
	{
		*this & static_cast<uint32_t>(data.size());
		for(auto i = data.begin(); i != data.end(); i++)
		{
			save(i->first);
			save(i->second);
		}
	}
	template<typename T1, typename T2>
	void save(const std::map<T1, T2> & data)
	{
		*this & static_cast<uint32_t>(data.size());
		for(auto i = data.begin(); i != data.end(); i++)
		{
			save(i->first);
			save(i->second);
		}
	}
	template<typename T1, typename T2>
	void save(const boost::container::flat_map<T1, T2> & data)
	{
		*this & static_cast<uint32_t>(data.size());
		for(const auto & [key, value] : data)
		{
			save(key);
			save(value);
		}
	}
	template<typename T1, typename T2>
	void save(const std::multimap<T1, T2> & data)
	{
		*this & static_cast<uint32_t>(data.size());
		for(auto i = data.begin(); i != data.end(); i++)
		{
			save(i->first);
			save(i->second);
		}
	}
	template<typename T0, typename... TN>
	void save(const std::variant<T0, TN...> & data)
	{
		int32_t which = data.index();
		save(which);

		VariantVisitorSaver<BinarySerializer> visitor(*this);
		std::visit(visitor, data);
	}
	template<typename T>
	void save(const std::optional<T> & data)
	{
		if(data)
		{
			save(static_cast<uint8_t>(1));
			save(*data);
		}
		else
		{
			save(static_cast<uint32_t>(0));
		}
	}

	template<std::size_t T>
	void save(const std::bitset<T> & data)
	{
		static_assert(T <= 64);
		if constexpr(T <= 16)
		{
			auto writ = static_cast<uint16_t>(data.to_ulong());
			save(writ);
		}
		else if constexpr(T <= 32)
		{
			auto writ = static_cast<uint32_t>(data.to_ulong());
			save(writ);
		}
		else if constexpr(T <= 64)
		{
			auto writ = static_cast<uint64_t>(data.to_ulong());
			save(writ);
		}
	}
};
