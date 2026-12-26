/*
 * DataMigrationTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../../launcher/firstLaunch/datamigration.h"

namespace bfs = boost::filesystem;

class DataMigrationTest : public ::testing::Test
{
protected:
	bfs::path root;
	bfs::path legacy;
	bfs::path target;

	void SetUp() override
	{
		root = bfs::current_path() / bfs::unique_path("vcmi-migration-%%%%-%%%%-%%%%-%%%%");
		legacy = root / "legacy";
		target = root / "target";

		write(legacy / "Data" / "h3bitmap.lod", "data");
		write(legacy / "Saves" / "game.vsgm1", "save");
		write(legacy / "config" / "settings.json", "legacy");
		write(legacy / "cache" / "generated.png", "cache");
		write(legacy / "logs" / "log.txt", "log");

		// state of target after startup and language selection
		bfs::create_directories(target / "Saves");
		write(target / "config" / "settings.json", "fresh");
	}

	void TearDown() override
	{
		boost::system::error_code ec;
		bfs::remove_all(root, ec);
	}

	static void write(const bfs::path & path, const std::string & content)
	{
		bfs::create_directories(path.parent_path());
		std::ofstream(path.string()) << content;
	}

	static std::string read(const bfs::path & path)
	{
		std::ifstream file(path.string());
		return std::string(std::istreambuf_iterator<char>(file), {});
	}
};

TEST_F(DataMigrationTest, MoveTransfersDataAndLegacyConfigWins)
{
	DataMigration migration(legacy, target);
	ASSERT_TRUE(migration.legacyDataPresent());
	ASSERT_EQ(migration.moveBlocker(), DataMigration::Blocker::NONE);

	migration.move();

	EXPECT_EQ(read(target / "Data" / "h3bitmap.lod"), "data");
	EXPECT_EQ(read(target / "Saves" / "game.vsgm1"), "save");
	EXPECT_EQ(read(target / "config" / "settings.json"), "legacy");
	EXPECT_FALSE(bfs::exists(target / "cache"));
	EXPECT_TRUE(bfs::exists(legacy / "cache" / "generated.png"));
	EXPECT_FALSE(migration.legacyDataPresent());
}

TEST_F(DataMigrationTest, MoveBlockedByExistingTargetData)
{
	write(target / "Data" / "other.lod", "other");
	EXPECT_EQ(DataMigration(legacy, target).moveBlocker(), DataMigration::Blocker::TARGET_NOT_EMPTY);
}

TEST_F(DataMigrationTest, CopyKeepsSourceAndExistingTargetFiles)
{
	write(target / "Data" / "h3bitmap.lod", "existing");
	DataMigration migration(legacy, target);
	ASSERT_EQ(migration.copyBlocker(), DataMigration::Blocker::NONE);

	float lastProgress = 0;
	migration.copy([&](float progress){ lastProgress = progress; });

	EXPECT_FLOAT_EQ(lastProgress, 1.f);
	EXPECT_EQ(read(target / "Data" / "h3bitmap.lod"), "existing");
	EXPECT_EQ(read(target / "Saves" / "game.vsgm1"), "save");
	EXPECT_EQ(read(target / "config" / "settings.json"), "legacy");
	EXPECT_EQ(read(legacy / "Saves" / "game.vsgm1"), "save");
	EXPECT_FALSE(bfs::exists(target / "logs"));
}

TEST_F(DataMigrationTest, CopyFailureIsReported)
{
	write(legacy / "Mods" / "unreadable.zip", "mod");
	bfs::permissions(legacy / "Mods" / "unreadable.zip", bfs::perms::no_perms);
	if(std::ifstream((legacy / "Mods" / "unreadable.zip").string()).is_open())
		GTEST_SKIP() << "file permissions are not enforced for this user";

	EXPECT_THROW(DataMigration(legacy, target).copy([](float){}), bfs::filesystem_error);
}

TEST_F(DataMigrationTest, InterruptedMoveCanBeRepeated)
{
	bfs::rename(legacy / "Data", target / "Data");
	DataMigration migration(legacy, target);
	ASSERT_EQ(migration.moveBlocker(), DataMigration::Blocker::NONE);

	migration.move();

	EXPECT_EQ(read(target / "Saves" / "game.vsgm1"), "save");
	EXPECT_EQ(read(target / "config" / "settings.json"), "legacy");
}

#ifndef VCMI_WINDOWS
TEST_F(DataMigrationTest, LinkIntoTargetNeedsNoMigration)
{
	const auto link = root / "link";
	bfs::create_directory_symlink(target, link);

	EXPECT_FALSE(DataMigration(link, target).legacyDataPresent());
}

TEST_F(DataMigrationTest, DanglingLinkIsReported)
{
	const auto link = root / "link";
	bfs::create_directory_symlink(root / "missing", link);

	DataMigration migration(link, target);
	EXPECT_TRUE(migration.legacyDataPresent());
	EXPECT_EQ(migration.moveBlocker(), DataMigration::Blocker::LEGACY_UNAVAILABLE);
	EXPECT_EQ(migration.copyBlocker(), DataMigration::Blocker::LEGACY_UNAVAILABLE);
}

TEST_F(DataMigrationTest, CopyDoesNotFollowNestedLinks)
{
	bfs::create_directory_symlink(legacy, legacy / "Data" / "loop");

	DataMigration(legacy, target).copy([](float){});

	EXPECT_TRUE(bfs::exists(target / "Data" / "h3bitmap.lod"));
	EXPECT_FALSE(bfs::exists(bfs::symlink_status(target / "Data" / "loop")));
}
#endif
