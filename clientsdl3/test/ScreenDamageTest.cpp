/*
 * ScreenDamageTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "Global.h"
#include "lib/Rect.h"
#include "clientsdl3/render/ScreenDamage.h"

#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>

namespace
{
	void require(bool condition, const char * message)
	{
		if(!condition)
			throw std::runtime_error(message);
	}

	void stagesFullSurfaceIntoOwnedPackedPixels()
	{
		ScreenDamage damage;
		damage.setBounds(Rect(0, 0, 3, 2));

		// Each row includes four padding bytes, which must not be copied as pixels.
		std::array<uint8_t, 32> source{};
		for(size_t i = 0; i < source.size(); ++i)
			source[i] = static_cast<uint8_t>(i);

		StagedScreenUpload upload;
		bool hasUpload = false;
		require(stageScreenUpload(damage, source.data(), 16, 4, upload, hasUpload), "full snapshot staging failed");
		require(hasUpload, "full snapshot did not produce a region");
		require(upload.destination.x == 0 && upload.destination.y == 0
			&& upload.destination.w == 3 && upload.destination.h == 2, "full snapshot destination is wrong");
		require(upload.pitch == 12 && upload.pixels.size() == 24, "full snapshot pitch/size is wrong");
		for(size_t i = 0; i < 12; ++i)
			require(upload.pixels[i] == source[i], "first row differs");
		for(size_t i = 0; i < 12; ++i)
			require(upload.pixels[12 + i] == source[16 + i], "second row or source pitch differs");

	// SDL_UpdateTexture runs after the interface lock is released; staged bytes must no longer
	// depend on the mutable source surface.
		const auto snapshot = upload.pixels;
		source.fill(0);
		require(upload.pixels == snapshot, "staged bytes still alias mutable source");
		const auto capacity = upload.pixels.capacity();
		require(stageScreenUpload(damage, source.data(), 16, 4, upload, hasUpload), "reused snapshot staging failed");
		require(upload.pixels.capacity() == capacity, "same-sized snapshot reallocated its backing storage");
	}

	void clipsDamageAndPreservesAlphaBytes()
	{
		ScreenDamage damage;
		damage.setBounds(Rect(0, 0, 4, 3));
		damage.clear();
		damage.mark(Rect(-1, 1, 3, 2));
		require(!damage.isFull() && damage.size() == 1, "clipped damage was not retained");
		require(damage[0].x == 0 && damage[0].y == 1 && damage[0].w == 2 && damage[0].h == 2,
			"damage clipping produced wrong rectangle");

		std::array<uint8_t, 48> source{};
		for(size_t i = 0; i < source.size(); ++i)
			source[i] = static_cast<uint8_t>(i ^ 0xA5);
		StagedScreenUpload upload;
		bool hasUpload = false;
		require(stageScreenUpload(damage, source.data(), 16, 4, upload, hasUpload), "partial snapshot staging failed");
		require(hasUpload && upload.destination.x == 0 && upload.destination.y == 1
			&& upload.destination.w == 2 && upload.destination.h == 2, "partial snapshot destination is wrong");
		require(upload.pitch == 8 && upload.pixels.size() == 16, "partial snapshot pitch/size is wrong");
		for(size_t i = 0; i < 8; ++i)
		{
			require(upload.pixels[i] == source[16 + i], "first clipped row lost pixel/alpha data");
			require(upload.pixels[8 + i] == source[32 + i], "second clipped row lost pixel/alpha data");
		}
	}

	void emptyAndOffscreenDamageStagesNothing()
	{
		ScreenDamage damage;
		damage.setBounds(Rect(0, 0, 20, 10));
		damage.clear();
		damage.mark(Rect(25, 4, 2, 2));
		damage.mark(Rect(0, 0, 0, 3));
		require(damage.size() == 0, "offscreen writes registered damage");

		std::array<uint8_t, 800> source{};
		StagedScreenUpload upload;
		bool hasUpload = true;
		require(stageScreenUpload(damage, source.data(), 80, 4, upload, hasUpload), "empty snapshot staging failed");
		require(!hasUpload, "empty damage staged an upload");
	}

	void boundingAreaAndCapacityOverflowFallBackToFullUpload()
	{
		ScreenDamage boundingDamage;
		boundingDamage.setBounds(Rect(0, 0, 100, 100));
		boundingDamage.clear();
		boundingDamage.mark(Rect(0, 0, 10, 10));
		boundingDamage.mark(Rect(70, 70, 10, 10));
		require(!boundingDamage.isFull(), "small disjoint rectangles unexpectedly forced full damage");

		std::array<uint8_t, 40000> source{};
		StagedScreenUpload upload;
		bool hasUpload = false;
		require(stageScreenUpload(boundingDamage, source.data(), 400, 4, upload, hasUpload), "bounding fallback staging failed");
		require(hasUpload && upload.destination.x == 0 && upload.destination.y == 0
			&& upload.destination.w == 100 && upload.destination.h == 100,
			"large bounding rectangle did not fall back to full upload");

		ScreenDamage overflowDamage;
		overflowDamage.setBounds(Rect(0, 0, 100, 100));
		overflowDamage.clear();
		for(int i = 0; i < 13; ++i)
			overflowDamage.mark(Rect(i * 3, 0, 1, 1));
		require(overflowDamage.isFull(), "damage overflow did not force full upload");
	}

	void rejectsInvalidSourcePitchWithoutPublishingPartialSnapshot()
	{
		ScreenDamage damage;
		damage.setBounds(Rect(0, 0, 4, 2));
		std::array<uint8_t, 8> source{};
		StagedScreenUpload upload;
		bool hasUpload = false;
		require(!stageScreenUpload(damage, source.data(), 8, 4, upload, hasUpload), "invalid source pitch was accepted");
		require(!hasUpload, "failed staging published partial upload data");
	}
}

int main()
{
	try
	{
		stagesFullSurfaceIntoOwnedPackedPixels();
		clipsDamageAndPreservesAlphaBytes();
		emptyAndOffscreenDamageStagesNothing();
		boundingAreaAndCapacityOverflowFallBackToFullUpload();
		rejectsInvalidSourcePitchWithoutPublishingPartialSnapshot();
		std::cout << "ScreenDamage tests passed\n";
		return 0;
	}
	catch(const std::exception & error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
}
