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
#include "../../lib/mapping/CMapHeader.h"
#include "../../lib/mapping/CMapInfo.h"
#include "../../lib/serializer/CMemorySerializer.h"
#include "../../server/CVCMIServer.h"

#include <boost/filesystem.hpp>
#include <fstream>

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

namespace
{
boost::filesystem::path writeTempJson(const std::string & name, const std::string & content)
{
	auto path = boost::filesystem::temp_directory_path() / ("vcmi_test_" + name + ".json");
	std::ofstream out(path.string(), std::ios::trunc);
	out << content;
	return path;
}
}

TEST(PlayerSettingsSerializationTest, battleOnlyJsonLoadLegacyAndValidation)
{
	// Legacy JSON using warMachines boolean without new battle-lab fields loads with defaults
	{
		const auto path = writeTempJson("legacy_battle", R"({
			"selectedTerrain": "core:grass",
			"slots": [
				{ "selectedHero": "core:orrin", "warMachines": true, "spellBook": true },
				{ "selectedHero": "core:straker", "warMachines": false, "spellBook": false }
			]
		})");
		auto loaded = BattleOnlyModeStartInfo::loadFromJsonFile(path.string());
		boost::filesystem::remove(path);

		EXPECT_EQ(loaded.selectedTerrain, TerrainId::GRASS);
		EXPECT_EQ(loaded.selectedTown, FactionID::ANY);
		EXPECT_EQ(loaded.fortLevel, BattleOnlyModeStartInfo::EFortLevel::CASTLE);
		EXPECT_EQ(loaded.obstacleMode, BattleOnlyModeStartInfo::EObstacleMode::RANDOM);
		EXPECT_EQ(loaded.heroLevel, (std::array<int, 2>{1, 1}));
		EXPECT_EQ(loaded.ballista, (std::array<bool, 2>{true, false}));
		EXPECT_EQ(loaded.ammoCart, (std::array<bool, 2>{true, false}));
		EXPECT_EQ(loaded.firstAidTent, (std::array<bool, 2>{true, false}));
	}

	// Broken JSON syntax is rejected with std::runtime_error mentioning the file path
	{
		const auto path = writeTempJson("broken_syntax", "{ not valid json");
		EXPECT_THROW(BattleOnlyModeStartInfo::loadFromJsonFile(path.string()), std::runtime_error);
		boost::filesystem::remove(path);
	}

	// Missing terrain and town is rejected
	{
		const auto path = writeTempJson("no_ground", R"({
			"slots": [
				{ "selectedHero": "core:orrin" },
				{ "selectedHero": "core:straker" }
			]
		})");
		EXPECT_THROW(BattleOnlyModeStartInfo::loadFromJsonFile(path.string()), std::runtime_error);
		boost::filesystem::remove(path);
	}

	// Missing attacker hero is rejected
	{
		const auto path = writeTempJson("no_attacker", R"({
			"selectedTerrain": "core:dirt",
			"slots": [
				{},
				{ "selectedHero": "core:straker" }
			]
		})");
		EXPECT_THROW(BattleOnlyModeStartInfo::loadFromJsonFile(path.string()), std::runtime_error);
		boost::filesystem::remove(path);
	}

	// Non-existent file is rejected
	EXPECT_THROW(BattleOnlyModeStartInfo::loadFromJsonFile("/nonexistent/vcmi_battle_setup_missing.json"), std::runtime_error);
}

TEST(PlayerSettingsSerializationTest, battleOnlyServerControllerMapping)
{
	auto makeBattleMapInfo = []()
	{
		auto mi = std::make_shared<CMapInfo>();
		mi->fileURI = "Maps/BattleOnlyMode_test";
		mi->mapHeader = std::make_unique<CMapHeader>();
		mi->mapHeader->battleOnly = true;
		mi->mapHeader->players[0].canHumanPlay = true;
		mi->mapHeader->players[0].canComputerPlay = true;
		mi->mapHeader->players[1].canHumanPlay = true;
		mi->mapHeader->players[1].canComputerPlay = true;
		return mi;
	};

	// Single human host + model defender; invalid/subscription controllers fall back to builtin:BattleAI
	{
		CVCMIServer srv(0, true);
		srv.si->mode = EStartMode::NEW_GAME;
		srv.playerNames[PlayerConnectionID::FIRST_HUMAN] = ClientPlayer{GameConnectionID::FIRST_CONNECTION, "Host"};
		srv.battleOnlyModeStartInfo = std::make_shared<BattleOnlyModeStartInfo>();
		srv.battleOnlyModeStartInfo->controller = {"human", "litellm:mock/chat-large"};
		srv.updateStartInfoOnMapChange(makeBattleMapInfo());

		EXPECT_TRUE(srv.si->playerInfos.at(PlayerColor(0)).isControlledByHuman());
		EXPECT_TRUE(srv.si->playerInfos.at(PlayerColor(1)).isControlledByAI());
		EXPECT_EQ(srv.si->playerInfos.at(PlayerColor(1)).opponent, "litellm:mock/chat-large");

		// Subscription CLI or garbage controller is rejected by server
		srv.battleOnlyModeStartInfo->controller = {"human", "cli-claude:haiku"};
		srv.updateStartInfoOnMapChange(makeBattleMapInfo());
		EXPECT_EQ(srv.si->playerInfos.at(PlayerColor(1)).opponent, "builtin:BattleAI");

		srv.battleOnlyModeStartInfo->controller = {"human", "not-a-valid-opponent"};
		srv.updateStartInfoOnMapChange(makeBattleMapInfo());
		EXPECT_EQ(srv.si->playerInfos.at(PlayerColor(1)).opponent, "builtin:BattleAI");
	}

	// Two-player lobby: guest gets side 2 even if setup still had default builtin:BattleAI on side 2
	{
		CVCMIServer srv(0, true);
		srv.si->mode = EStartMode::NEW_GAME;
		srv.playerNames[PlayerConnectionID::FIRST_HUMAN] = ClientPlayer{GameConnectionID::FIRST_CONNECTION, "Host"};
		srv.playerNames[vstd::next(PlayerConnectionID::FIRST_HUMAN, 1)] = ClientPlayer{vstd::next(GameConnectionID::FIRST_CONNECTION, 1), "Guest"};
		srv.battleOnlyModeStartInfo = std::make_shared<BattleOnlyModeStartInfo>();
		srv.battleOnlyModeStartInfo->controller = {"human", "builtin:BattleAI"};
		srv.updateStartInfoOnMapChange(makeBattleMapInfo());

		EXPECT_TRUE(srv.si->playerInfos.at(PlayerColor(0)).isControlledByHuman());
		EXPECT_TRUE(srv.si->playerInfos.at(PlayerColor(1)).isControlledByHuman());
	}
}
