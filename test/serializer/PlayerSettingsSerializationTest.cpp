/*
 * PlayerSettingsSerializationTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../../lib/StartInfo.h"
#include "../../lib/serializer/CMemorySerializer.h"

TEST(PlayerSettingsSerializationTest, opponentSurvivesSaveAndLoad)
{
	CMemorySerializer serializer;
	PlayerSettings saved;
	saved.color = PlayerColor(1);
	saved.name = "Blue";
	saved.opponent = "litellm:anthropic/claude-opus-5-5";
	serializer.oser & saved;

	PlayerSettings loaded;
	serializer.iser & loaded;
	EXPECT_TRUE(serializer.isFullyRead());
	EXPECT_EQ(loaded.opponent, saved.opponent);
	EXPECT_EQ(loaded.name, "Blue");
	EXPECT_EQ(loaded.color, PlayerColor(1));
}

TEST(PlayerSettingsSerializationTest, saveFromBeforeOpponentsHasNone)
{
	constexpr auto previousVersion = ESerializationVersion::BATTLE_ACTION_ID;
	CMemorySerializer serializer;
	serializer.oser.version = previousVersion;
	serializer.iser.version = previousVersion;

	PlayerSettings saved;
	saved.name = "Red";
	saved.opponent = "external:7777"; // not written by the older format
	serializer.oser & saved;

	PlayerSettings loaded;
	loaded.opponent = "leftover";
	serializer.iser & loaded;
	EXPECT_TRUE(serializer.isFullyRead());
	EXPECT_EQ(loaded.name, "Red");
	EXPECT_EQ(loaded.opponent, "leftover"); // untouched: a fresh PlayerSettings has none, so the default AI plays
}
