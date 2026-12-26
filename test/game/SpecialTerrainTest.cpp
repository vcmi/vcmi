/*
 * SpecialTerrainTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */
#include "StdInc.h"

#include "../mock/TinyH3MBuilder.h"
#include "../mock/TinyMapGameTest.h"

#include "../../lib/CPlayerState.h"
#include "../../lib/callback/CCallback.h"
#include "../../lib/gameState/CGameState.h"
#include "../../lib/mapObjects/MiscObjects.h"
#include "../../lib/mapping/CMap.h"

namespace
{
const PlayerColor PLAYER(0);
const int MAP_SIZE = 36;

class SpecialTerrainTest : public TinyMapGameTest
{
protected:
	/// Battlefield of the first terrain patch covering the tile, as objects are ordered on the map
	BattleField scanPatches(const int3 & tile) const
	{
		// the game state map, since loading a save replaces the map the test started with
		for(const auto & object : gameState()->getMap().objects)
		{
			const auto * patch = dynamic_cast<const CGTerrainPatch *>(object.get());
			if(patch && patch->coveringAt(tile) && patch->getBattlefield() != BattleField::NONE)
				return patch->getBattlefield();
		}
		return BattleField::NONE;
	}
};
}

TEST_F(SpecialTerrainTest, indexMatchesTerrainPatchesOnEveryTile)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder
		.size(MAP_SIZE, false)
		.playerActive(PLAYER)
		.terrainOverlay({10, 10, 0}, Obj::CURSED_GROUND1)
		.terrainOverlay({11, 11, 0}, Obj::MAGIC_PLAINS1) // overlaps the cursed ground
		.terrainOverlay({25, 20, 0}, Obj::MAGIC_PLAINS1);
	startWithMap(std::move(builder));

	// the index is not saved, so loading has to rebuild it
	for(bool reloaded : {false, true})
	{
		if(reloaded)
			gameState()->loadFromMemory(gameState()->saveToMemory(), nullptr);

		int specialTiles = 0;
		for(int x = 0; x < MAP_SIZE; ++x)
		{
			for(int y = 0; y < MAP_SIZE; ++y)
			{
				const int3 tile(x, y, 0);
				const BattleField expected = scanPatches(tile);
				EXPECT_EQ(gameState()->getSpecialTerrainAt(tile), expected) << tile.toString() << (reloaded ? " after loading" : "");
				specialTiles += expected != BattleField::NONE;
			}
		}
		EXPECT_GT(specialTiles, 0);
	}
}

TEST_F(SpecialTerrainTest, callbackHidesTerrainOfUnexploredTiles)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder
		.size(MAP_SIZE, false)
		.playerActive(PLAYER)
		.terrainOverlay({10, 10, 0}, Obj::CURSED_GROUND1);
	startWithMap(std::move(builder));

	const auto * patch = findAll<CGTerrainPatch>().front();
	const int3 tile = patch->anchorPos();
	ASSERT_TRUE(patch->coveringAt(tile));
	const auto callback = makeCallback(PLAYER);

	setMapVisibility(PLAYER, false);
	EXPECT_EQ(callback->getSpecialTerrain(tile), BattleField::NONE);

	setMapVisibility(PLAYER, true);
	EXPECT_EQ(callback->getSpecialTerrain(tile), patch->getBattlefield());
	EXPECT_NE(patch->getBattlefield(), BattleField::NONE);
}
