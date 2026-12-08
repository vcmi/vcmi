/*
 * ScreenDamage.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "lib/Rect.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <new>
#include <vector>

/// Bounded damage list for the persistent software screen surface. Overflow degrades to a full upload.
class ScreenDamage
{
	static constexpr size_t capacity = 12;
	std::array<Rect, capacity> rectangles{};
	Rect bounds;
	size_t count = 0;
	bool full = true;

public:
	void setBounds(const Rect & value)
	{
		bounds = value;
		markFull();
	}

	void markFull()
	{
		full = true;
		count = 0;
	}

	void mark(const Rect & value)
	{
		if(full || value.w <= 0 || value.h <= 0)
			return;

		Rect clipped = bounds.intersect(value);
		if(clipped.w <= 0 || clipped.h <= 0)
			return;

		for(size_t i = 0; i < count; ++i)
		{
			const Rect & current = rectangles[i];
			if(current.intersectionTest(clipped)
				|| current.right() == clipped.left() || clipped.right() == current.left()
				|| current.bottom() == clipped.top() || clipped.bottom() == current.top())
			{
				rectangles[i] = current.include(clipped);
				return;
			}
		}

		if(count == capacity)
		{
			markFull();
			return;
		}
		rectangles[count++] = clipped;

		uint64_t damagedArea = 0;
		for(size_t i = 0; i < count; ++i)
			damagedArea += static_cast<uint64_t>(rectangles[i].w) * rectangles[i].h;

		const uint64_t surfaceArea = static_cast<uint64_t>(bounds.w) * bounds.h;
		if(surfaceArea == 0 || damagedArea * 2 >= surfaceArea)
			markFull();
	}

	bool isFull() const { return full; }
	size_t size() const { return count; }
	const Rect & operator[](size_t index) const { return rectangles[index]; }
	Rect boundingRect() const
	{
		if(count == 0)
			return Rect(0, 0, 0, 0);
		Rect result = rectangles[0];
		for(size_t i = 1; i < count; ++i)
			result = result.include(rectangles[i]);
		return result;
	}
	const Rect & getBounds() const { return bounds; }

	void clear()
	{
		full = false;
		count = 0;
	}
};

/// An owned, tightly packed snapshot ready for SDL_UpdateTexture after interfaceMutex is released.
struct StagedScreenUpload
{
	Rect destination;
	int pitch = 0;
	std::vector<uint8_t> pixels;
};

/// Copies the bounded damaged region from a software surface into reusable owned memory. The caller
/// must only clear damage after this succeeds. SDL texture calls deliberately remain outside this helper.
inline bool stageScreenUpload(const ScreenDamage & damage, const uint8_t * source, int sourcePitch,
	int bytesPerPixel, StagedScreenUpload & upload, bool & hasUpload)
{
	hasUpload = false;
	if(!source || sourcePitch <= 0 || bytesPerPixel <= 0)
		return false;

	if(!damage.isFull() && damage.size() == 0)
		return true;

	Rect region = damage.isFull() ? damage.getBounds() : damage.boundingRect();
	const Rect & bounds = damage.getBounds();
	if(!damage.isFull()
		&& static_cast<uint64_t>(region.w) * static_cast<uint64_t>(region.h) * 2
			>= static_cast<uint64_t>(bounds.w) * static_cast<uint64_t>(bounds.h))
		region = bounds;
	if(region.w <= 0 || region.h <= 0 || region.x < 0 || region.y < 0
		|| region.right() > bounds.right() || region.bottom() > bounds.bottom())
		return false;

	const size_t rowBytes = static_cast<size_t>(region.w) * static_cast<size_t>(bytesPerPixel);
	if(rowBytes > static_cast<size_t>(sourcePitch)
		|| rowBytes > static_cast<size_t>(std::numeric_limits<int>::max())
		|| static_cast<size_t>(region.h) > std::numeric_limits<size_t>::max() / rowBytes)
		return false;

	upload.destination = region;
	upload.pitch = static_cast<int>(rowBytes);
	try
	{
		upload.pixels.resize(rowBytes * static_cast<size_t>(region.h));
	}
	catch(const std::bad_alloc &)
	{
		return false;
	}

	for(int y = 0; y < region.h; ++y)
	{
		const auto * src = source + static_cast<size_t>(region.y + y) * static_cast<size_t>(sourcePitch)
			+ static_cast<size_t>(region.x) * static_cast<size_t>(bytesPerPixel);
		auto * dst = upload.pixels.data() + static_cast<size_t>(y) * rowBytes;
		std::memcpy(dst, src, rowBytes);
	}

	hasUpload = true;
	return true;
}
