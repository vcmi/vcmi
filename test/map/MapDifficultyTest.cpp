/*
 * MapDifficultyTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../mock/TinyMapGameTest.h"

#include "../../lib/mapObjects/CGPandoraBox.h"
#include "../../lib/mapping/MapDifficulty.h"

class MapDifficultyTest : public TinyMapGameTest
{
protected:
	size_t countBoxes(uint32_t difficultyMask, EMapDifficulty difficulty)
	{
		TinyH3M::TinyH3MBuilder builder(EMapFormat::HOTA);
		builder.hotaVersion(6)
			.size(36, false)
			.playerActive(PlayerColor(0))
			.hero({5, 5, 0}, HeroTypeID(0), PlayerColor(0))
			.pandora({10, 10, 0})
			.presentOnDifficulties(difficultyMask);
		startWithMap(std::move(builder), difficulty);
		return findAll<CGPandoraBox>().size();
	}
};

TEST_F(MapDifficultyTest, garbageDoesNotRestrictObjectForAllDifficulties)
{
	// some maps have garbage in unused bits. This is a real value from a map, negative if interpreted as signed integer
	EXPECT_EQ(countBoxes(0xc2f0087f, EMapDifficulty::IMPOSSIBLE), 1);
}

TEST_F(MapDifficultyTest, objectIsMissingOnOtherDifficulties)
{
	EXPECT_EQ(countBoxes(1 << static_cast<int>(EMapDifficulty::HARD), EMapDifficulty::EASY), 0);
}
