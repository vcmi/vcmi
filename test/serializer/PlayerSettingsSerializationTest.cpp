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

TEST(PlayerSettingsSerializationTest, battleOnlyStartInfoRoundTripAndVersionGate)
{
	BattleOnlyModeStartInfo saved;
	saved.selectedTerrain = TerrainId::GRASS;
	saved.selectedTown = FactionID::CASTLE;
	saved.selectedBattlefield = BattleField(1);
	saved.fortLevel = BattleOnlyModeStartInfo::EFortLevel::CITADEL;
	saved.obstacleMode = BattleOnlyModeStartInfo::EObstacleMode::SEED;
	saved.obstacleSeed = 4242;
	saved.battleSeed = 777;
	saved.setupSeed = 999;
	saved.heroLevel = {7, 12};
	saved.moraleModifier = {2, -1};
	saved.luckModifier = {-2, 3};
	saved.ballista = {true, false};
	saved.ammoCart = {false, true};
	saved.firstAidTent = {true, true};
	saved.controller = {"human", "litellm:mock/chat-large"};

	{
		CMemorySerializer serializer;
		serializer.oser & saved;

		BattleOnlyModeStartInfo loaded;
		serializer.iser & loaded;
		EXPECT_TRUE(serializer.isFullyRead());
		EXPECT_EQ(loaded.selectedBattlefield, saved.selectedBattlefield);
		EXPECT_EQ(loaded.fortLevel, BattleOnlyModeStartInfo::EFortLevel::CITADEL);
		EXPECT_EQ(loaded.obstacleMode, BattleOnlyModeStartInfo::EObstacleMode::SEED);
		EXPECT_EQ(loaded.obstacleSeed, 4242);
		EXPECT_EQ(loaded.battleSeed, 777);
		EXPECT_EQ(loaded.setupSeed, 999);
		EXPECT_EQ(loaded.heroLevel, saved.heroLevel);
		EXPECT_EQ(loaded.moraleModifier, saved.moraleModifier);
		EXPECT_EQ(loaded.luckModifier, saved.luckModifier);
		EXPECT_EQ(loaded.ballista, saved.ballista);
		EXPECT_EQ(loaded.ammoCart, saved.ammoCart);
		EXPECT_EQ(loaded.firstAidTent, saved.firstAidTent);
		EXPECT_EQ(loaded.controller, saved.controller);
	}

	// Older lobby peer before BATTLE_LAB_SETUP: loads defaults and propagates warMachines to individual machines
	{
		constexpr auto previousVersion = ESerializationVersion::AI_OPPONENT_ID;
		CMemorySerializer serializer;
		serializer.oser.version = previousVersion;
		serializer.iser.version = previousVersion;

		saved.warMachines = {true, false};
		serializer.oser & saved;

		BattleOnlyModeStartInfo loaded;
		serializer.iser & loaded;
		EXPECT_TRUE(serializer.isFullyRead());
		EXPECT_EQ(loaded.selectedBattlefield, BattleField::NONE);
		EXPECT_EQ(loaded.fortLevel, BattleOnlyModeStartInfo::EFortLevel::CASTLE);
		EXPECT_EQ(loaded.obstacleMode, BattleOnlyModeStartInfo::EObstacleMode::RANDOM);
		EXPECT_EQ(loaded.heroLevel, (std::array<int, 2>{1, 1}));
		EXPECT_EQ(loaded.moraleModifier, (std::array<int, 2>{0, 0}));
		EXPECT_EQ(loaded.luckModifier, (std::array<int, 2>{0, 0}));
		EXPECT_EQ(loaded.ballista, (std::array<bool, 2>{true, false}));
		EXPECT_EQ(loaded.ammoCart, (std::array<bool, 2>{true, false}));
		EXPECT_EQ(loaded.firstAidTent, (std::array<bool, 2>{true, false}));
		EXPECT_EQ(loaded.controller, (std::array<std::string, 2>{"", ""}));
	}
}
