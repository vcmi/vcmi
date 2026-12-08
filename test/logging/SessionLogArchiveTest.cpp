/*
 * SessionLogArchiveTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../../lib/logging/CBasicLogConfigurator.h"
#include "../../lib/logging/CLogger.h"
#include "../../lib/logging/SessionLogArchive.h"

class SessionLogArchiveTest : public ::testing::Test
{
protected:
	boost::filesystem::path directory;

	void SetUp() override
	{
		directory = boost::filesystem::current_path() / boost::filesystem::unique_path("vcmi-session-log-%%%%-%%%%-%%%%-%%%%");
		ASSERT_TRUE(boost::filesystem::create_directory(directory));
	}

	void TearDown() override
	{
		boost::filesystem::remove_all(directory);
	}

	boost::filesystem::path logPath() const
	{
		return directory / "VCMI_Client_log.txt";
	}

	void writeLog(const std::string & content) const
	{
		std::ofstream output(logPath().string(), std::ios::binary);
		output << content;
	}

	std::string readFile(const boost::filesystem::path & path) const
	{
		std::ifstream input(path.string(), std::ios::binary);
		return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
	}
};

TEST_F(SessionLogArchiveTest, archivesPreviousLogAndLeavesSourceForCallerToReopen)
{
#if defined(_WIN32)
	GTEST_SKIP() << "Windows session rotation and retention are disabled; append-only coverage is separate.";
#endif
	writeLog("previous session");

	const auto result = SessionLogArchive::archiveExistingLog(logPath(), "session-1");

	ASSERT_EQ(result.result, SessionLogArchive::EPreparationResult::Archived);
	EXPECT_EQ(result.archivePath.extension().string(), ".txt");
	EXPECT_NE(result.archivePath, logPath());
	EXPECT_TRUE(boost::filesystem::exists(result.archivePath));
	EXPECT_EQ(boost::filesystem::file_size(result.archivePath), std::string("previous session").size());
	EXPECT_EQ(boost::filesystem::file_size(logPath()), std::string("previous session").size());
}

TEST_F(SessionLogArchiveTest, collidingSessionNamesDoNotOverwriteAnEarlierArchive)
{
#if defined(_WIN32)
	GTEST_SKIP() << "Windows session rotation and retention are disabled; append-only coverage is separate.";
#endif
	writeLog("first");
	const auto first = SessionLogArchive::archiveExistingLog(logPath(), "same-session");
	ASSERT_EQ(first.result, SessionLogArchive::EPreparationResult::Archived);

	writeLog("second");
	const auto second = SessionLogArchive::archiveExistingLog(logPath(), "same-session");
	ASSERT_EQ(second.result, SessionLogArchive::EPreparationResult::Archived);

	EXPECT_NE(first.archivePath, second.archivePath);
	EXPECT_EQ(boost::filesystem::file_size(first.archivePath), 5);
	EXPECT_EQ(boost::filesystem::file_size(second.archivePath), 6);
}

TEST_F(SessionLogArchiveTest, retentionRemovesOnlyOldOwnedArchivesWithinBothLimits)
{
#if defined(_WIN32)
	GTEST_SKIP() << "Windows session rotation and retention are disabled; append-only coverage is separate.";
#endif
	const SessionLogArchive::RetentionPolicy retention{2, 16};
	writeLog("one");
	ASSERT_EQ(SessionLogArchive::archiveExistingLog(logPath(), "first", retention).result, SessionLogArchive::EPreparationResult::Archived);
	writeLog("two");
	ASSERT_EQ(SessionLogArchive::archiveExistingLog(logPath(), "second", retention).result, SessionLogArchive::EPreparationResult::Archived);
	writeLog("three");
	ASSERT_EQ(SessionLogArchive::archiveExistingLog(logPath(), "third", retention).result, SessionLogArchive::EPreparationResult::Archived);

	std::vector<boost::filesystem::path> archives;
	for(const auto & entry : boost::filesystem::directory_iterator(directory))
		if(entry.path().filename().string().find("VCMI_Client_log.session-") == 0)
			archives.push_back(entry.path());

	ASSERT_EQ(archives.size(), 2);
	EXPECT_FALSE(boost::filesystem::exists(directory / "VCMI_Client_log.session-first.txt"));
}

TEST_F(SessionLogArchiveTest, refusesOversizedArchiveAndPreservesActiveLog)
{
	writeLog("too large");
	const SessionLogArchive::RetentionPolicy retention{3, 2};

	const auto result = SessionLogArchive::archiveExistingLog(logPath(), "session-1", retention);

	EXPECT_EQ(result.result, SessionLogArchive::EPreparationResult::PreserveAndAppend);
	EXPECT_EQ(boost::filesystem::file_size(logPath()), std::string("too large").size());
	EXPECT_EQ(std::distance(boost::filesystem::directory_iterator(directory), boost::filesystem::directory_iterator()), 1);
}

TEST_F(SessionLogArchiveTest, failedTargetConstructionReleasesItsDescriptorAndLock)
{
	class ThrowingTarget : public ILogTarget
	{
	public:
		void write(const LogRecord &) override { throw std::runtime_error("target failure"); }
	};
	writeLog("previous session");
	boost::filesystem::resize_file(logPath(), 32 * 1024 * 1024 + 1);
	auto * logger = CLogger::getGlobalLogger();
	const auto previousLevel = logger->getLevel();
	logger->setLevel(ELogLevel::WARN);
	logger->clearTargets();
	logger->addTarget(std::make_unique<ThrowingTarget>());
	EXPECT_THROW(CLogFileTarget(logPath(), false), std::runtime_error);
	logger->clearTargets();
	logger->setLevel(previousLevel);
	CLogFileTarget retry(logPath(), true);
	ASSERT_TRUE(retry.isOpen());
	EXPECT_EQ(retry.getFilePath(), logPath());
	EXPECT_EQ(boost::filesystem::file_size(logPath()), 32 * 1024 * 1024 + 1);
}

TEST_F(SessionLogArchiveTest, refusesSymlinkLogWithoutReadingOrChangingItsTarget)
{
	const auto target = directory / "outside.txt";
	{
		std::ofstream output(target.string());
		output << "outside data";
	}
	boost::system::error_code error;
	boost::filesystem::create_symlink(target, logPath(), error);
	if(error)
		GTEST_SKIP() << "File symlinks are unavailable: " << error.message();

	const auto result = SessionLogArchive::archiveExistingLog(logPath(), "session-1");

	#if defined(_WIN32)
	EXPECT_EQ(result.result, SessionLogArchive::EPreparationResult::PreserveAndAppend);
#else
	EXPECT_EQ(result.result, SessionLogArchive::EPreparationResult::UnsafePath);
#endif
	EXPECT_TRUE(boost::filesystem::is_symlink(boost::filesystem::symlink_status(logPath())));
	EXPECT_EQ(boost::filesystem::file_size(target), std::string("outside data").size());
}

TEST_F(SessionLogArchiveTest, retentionDoesNotFollowOrDeleteSymlinkArchives)
{
#if defined(_WIN32)
	GTEST_SKIP() << "Windows session rotation and retention are disabled; append-only coverage is separate.";
#endif
	const auto target = directory / "outside.txt";
	{
		std::ofstream output(target.string());
		output << "outside data";
	}
	const auto archiveLink = directory / "VCMI_Client_log.session-old.txt";
	boost::system::error_code error;
	boost::filesystem::create_symlink(target, archiveLink, error);
	if(error)
		GTEST_SKIP() << "File symlinks are unavailable: " << error.message();

	writeLog("new");
	const auto result = SessionLogArchive::archiveExistingLog(logPath(), "new", {1, 16});

	EXPECT_EQ(result.result, SessionLogArchive::EPreparationResult::Archived);
	EXPECT_TRUE(boost::filesystem::is_symlink(boost::filesystem::symlink_status(archiveLink)));
	EXPECT_EQ(boost::filesystem::file_size(target), std::string("outside data").size());
}

TEST_F(SessionLogArchiveTest, configuratorArchivesPreviousSessionAndContinuesInNewActiveLog)
{
#if defined(_WIN32)
	GTEST_SKIP() << "Windows session rotation and retention are disabled; append-only coverage is separate.";
#endif
	CLogger::getGlobalLogger()->clearTargets();
	{
		CBasicLogConfigurator first(logPath(), nullptr);
		first.configureDefault();
		CLogger::getGlobalLogger()->info("first session marker");
		first.deconfigure();
	}

	{
		CBasicLogConfigurator second(logPath(), nullptr);
		second.configureDefault();
		CLogger::getGlobalLogger()->info("second session marker");
		second.deconfigure();
	}
	CLogger::getGlobalLogger()->clearTargets();

	boost::filesystem::path archivedLog;
	for(const auto & entry : boost::filesystem::directory_iterator(directory))
		if(entry.path().filename().string().find("VCMI_Client_log.session-") == 0)
			archivedLog = entry.path();

	ASSERT_FALSE(archivedLog.empty());
	EXPECT_NE(readFile(archivedLog).find("first session marker"), std::string::npos);
	EXPECT_EQ(readFile(archivedLog).find("second session marker"), std::string::npos);
	EXPECT_EQ(readFile(logPath()).find("first session marker"), std::string::npos);
	EXPECT_NE(readFile(logPath()).find("second session marker"), std::string::npos);
}

TEST_F(SessionLogArchiveTest, concurrentLogTargetsDoNotTruncateAnActiveSession)
{
	CLogFileTarget first(logPath(), false);
	CLogFileTarget second(logPath(), false);
	ASSERT_TRUE(first.isOpen());
	ASSERT_TRUE(second.isOpen());
	EXPECT_NE(first.getFilePath(), second.getFilePath());

	first.write(LogRecord(CLoggerDomain("test"), ELogLevel::INFO, "first active marker"));
	second.write(LogRecord(CLoggerDomain("test"), ELogLevel::INFO, "second active marker"));

	EXPECT_NE(readFile(first.getFilePath()).find("first active marker"), std::string::npos);
	EXPECT_NE(readFile(second.getFilePath()).find("second active marker"), std::string::npos);
}

#if !defined(_WIN32)
TEST_F(SessionLogArchiveTest, opensTrustedAppDirectoryWithoutWalkingItsAncestors)
{
	const auto container = directory / "container";
	boost::filesystem::create_directories(container / "Documents");
	boost::filesystem::create_directory_symlink(container, directory / "system-alias");
	const auto documents = directory / "system-alias" / "Documents";
	const auto path = documents / logPath().filename();
	{
		std::ofstream previous(path.string());
		previous << "previous app session";
	}

	bool appendSelected = true;
	boost::filesystem::path active;
	SessionLogArchive::Descriptor log(SessionLogArchive::openLogTarget(path, false, appendSelected, active, documents));
	ASSERT_TRUE(log);
	EXPECT_FALSE(appendSelected);
	EXPECT_EQ(active, path);
	EXPECT_TRUE(readFile(path).empty());
	bool archiveFound = false;
	for(const auto & entry : boost::filesystem::directory_iterator(documents))
		if(entry.path() != path)
			archiveFound |= readFile(entry.path()) == "previous app session";
	EXPECT_TRUE(archiveFound);
}

TEST_F(SessionLogArchiveTest, trustedAppDirectoryDoesNotPermitSymlinkLog)
{
	writeLog("keep this file");
	const auto link = directory / "server_log.txt";
	boost::filesystem::create_symlink(logPath(), link);
	bool appendSelected = true;
	boost::filesystem::path active;
	SessionLogArchive::Descriptor log(SessionLogArchive::openLogTarget(link, false, appendSelected, active, directory));
	EXPECT_FALSE(log);
	EXPECT_EQ(readFile(logPath()), "keep this file");
}
#endif

TEST_F(SessionLogArchiveTest, retentionRechecksAFileThatBecameActiveAfterInspection)
{
#if defined(_WIN32)
	GTEST_SKIP() << "Windows session rotation and retention are disabled; append-only coverage is separate.";
#endif
	const auto archive = directory / "VCMI_Client_log.session-active-old.txt";
	{
		std::ofstream output(archive.string());
		output << "previous";
	}
	SessionLogArchive::ArchiveFile snapshot{};
	ASSERT_TRUE(SessionLogArchive::inspectArchive(archive, snapshot));
	ASSERT_TRUE(snapshot.removable);
	CLogFileTarget active(archive, true);
	ASSERT_TRUE(active.isOpen());
	ASSERT_EQ(active.getFilePath(), archive);
	EXPECT_FALSE(SessionLogArchive::removeOwnedArchive(snapshot));
	EXPECT_TRUE(boost::filesystem::exists(archive));
}

TEST_F(SessionLogArchiveTest, retentionDoesNotDeleteAReplacementFile)
{
#if defined(_WIN32)
	GTEST_SKIP() << "Windows session rotation and retention are disabled; append-only coverage is separate.";
#endif
	const auto archive = directory / "VCMI_Client_log.session-old.txt";
	{
		std::ofstream output(archive.string());
		output << "old";
	}
	SessionLogArchive::ArchiveFile snapshot{};
	ASSERT_TRUE(SessionLogArchive::inspectArchive(archive, snapshot));
	boost::filesystem::rename(archive, directory / "moved-original.txt");
	{
		std::ofstream output(archive.string());
		output << "replacement data";
	}
	EXPECT_FALSE(SessionLogArchive::removeOwnedArchive(snapshot));
	EXPECT_EQ(readFile(archive), "replacement data");
}

TEST_F(SessionLogArchiveTest, writerPreservesDataWrittenAfterAnEarlierArchiveSnapshot)
{
#if defined(_WIN32)
	GTEST_SKIP() << "Windows session rotation and retention are disabled; append-only coverage is separate.";
#endif
	writeLog("previous");
	ASSERT_EQ(SessionLogArchive::archiveExistingLog(logPath(), "earlier").result,
		SessionLogArchive::EPreparationResult::Archived);
	{
		CLogFileTarget intervening(logPath(), true);
		ASSERT_TRUE(intervening.isOpen());
		intervening.write(LogRecord(CLoggerDomain("test"), ELogLevel::INFO, "intervening session marker"));
	}
	{
		CLogFileTarget next(logPath(), false);
		ASSERT_TRUE(next.isOpen());
	}
	bool preserved = false;
	for(const auto & entry : boost::filesystem::directory_iterator(directory))
		if(entry.path().filename().string().find("VCMI_Client_log.session-") == 0)
			preserved |= readFile(entry.path()).find("intervening session marker") != std::string::npos;
	EXPECT_TRUE(preserved);
}

TEST_F(SessionLogArchiveTest, writerRejectsASymlinkInAnAncestorDirectory)
{
	const auto outside = directory / "outside";
	boost::filesystem::create_directories(outside / "nested");
	const auto victim = outside / "nested" / "log.txt";
	{
		std::ofstream output(victim.string());
		output << "outside data";
	}
	boost::system::error_code error;
	boost::filesystem::create_directory_symlink(outside, directory / "redirect", error);
	if(error)
		GTEST_SKIP() << "Directory symlinks are unavailable: " << error.message();
	CLogFileTarget target(directory / "redirect" / "nested" / "log.txt", false);
	EXPECT_FALSE(target.isOpen());
	EXPECT_EQ(readFile(victim), "outside data");
}

TEST_F(SessionLogArchiveTest, unachievableRetentionPreservesExistingArchives)
{
#if defined(_WIN32)
	GTEST_SKIP() << "Windows session rotation and retention are disabled; append-only coverage is separate.";
#endif
	writeLog("old");
	const auto older = directory / "VCMI_Client_log.session-older.txt";
	ASSERT_EQ(SessionLogArchive::archiveExistingLog(logPath(), "older").result,
		SessionLogArchive::EPreparationResult::Archived);
	const auto busy = directory / "VCMI_Client_log.session-active-busy.txt";
	{
		std::ofstream output(busy.string());
		output << "busy session data";
	}
	CLogFileTarget active(busy, true);
	ASSERT_TRUE(active.isOpen());
	writeLog("new");
	EXPECT_EQ(SessionLogArchive::archiveExistingLog(logPath(), "next", {1, 16}).result,
		SessionLogArchive::EPreparationResult::PreserveAndAppend);
	EXPECT_EQ(readFile(older), "old");
	EXPECT_EQ(readFile(logPath()), "new");
}

#if !defined(_WIN32)
TEST_F(SessionLogArchiveTest, unreadableArchiveDoesNotBypassRetentionLimits)
{
	writeLog("current");
	const auto archive = directory / "VCMI_Client_log.session-unreadable.txt";
	{
		std::ofstream output(archive.string());
		output << "older session data";
	}
	ASSERT_EQ(::chmod(archive.c_str(), 0000), 0);
	if(::access(archive.c_str(), R_OK) == 0)
		GTEST_SKIP() << "This account bypasses file read permissions.";
	const auto result = SessionLogArchive::archiveExistingLog(logPath(), "next", {1, 8});
	EXPECT_EQ(result.result, SessionLogArchive::EPreparationResult::PreserveAndAppend);
	EXPECT_EQ(readFile(logPath()), "current");
	EXPECT_TRUE(boost::filesystem::exists(archive));
}

TEST_F(SessionLogArchiveTest, writeOnlySourceRemainsWritableWithoutTruncation)
{
	writeLog("previous session");
	ASSERT_EQ(::chmod(logPath().c_str(), 0200), 0);
	if(::access(logPath().c_str(), R_OK) == 0)
		GTEST_SKIP() << "This account bypasses file read permissions.";
	{
		CLogFileTarget target(logPath(), false);
		EXPECT_TRUE(target.isOpen());
		target.write(LogRecord(CLoggerDomain("test"), ELogLevel::INFO, "current session marker"));
	}
	ASSERT_EQ(::chmod(logPath().c_str(), 0600), 0);
	EXPECT_NE(readFile(logPath()).find("previous session"), std::string::npos);
	EXPECT_NE(readFile(logPath()).find("current session marker"), std::string::npos);
}
#endif

#if defined(__APPLE__)
TEST_F(SessionLogArchiveTest, writerSupportsRootOwnedSystemTemporaryDirectoryAlias)
{
	const auto original = directory;
	directory = boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("vcmi-log-alias-%%%%%%%%");
	ASSERT_TRUE(boost::filesystem::create_directory(directory));
	boost::filesystem::remove_all(original);
	CLogFileTarget target(logPath(), false);
	EXPECT_TRUE(target.isOpen());
}
#endif

#if defined(_WIN32)
TEST_F(SessionLogArchiveTest, windowsStartupAppendsWithoutRotatingOrTruncating)
{
	writeLog("previous session");
	{
		CLogFileTarget target(logPath(), false);
		ASSERT_TRUE(target.isOpen());
		target.write(LogRecord(CLoggerDomain("test"), ELogLevel::INFO, "current session marker"));
	}
	EXPECT_NE(readFile(logPath()).find("previous session"), std::string::npos);
	EXPECT_NE(readFile(logPath()).find("current session marker"), std::string::npos);
	EXPECT_EQ(std::distance(boost::filesystem::directory_iterator(directory), boost::filesystem::directory_iterator()), 1);
}

TEST_F(SessionLogArchiveTest, windowsParentPinsRejectRenameAndMutationHandles)
{
	SessionLogArchive::Detail::ParentHandles pins(directory);
	ASSERT_TRUE(pins.valid);
	const auto moved = directory.parent_path() / (directory.filename().wstring() + L"-moved");
	EXPECT_FALSE(MoveFileExW(directory.c_str(), moved.c_str(), 0));
	HANDLE mutation = CreateFileW(directory.c_str(), GENERIC_WRITE | DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
	EXPECT_EQ(mutation, INVALID_HANDLE_VALUE);
	if(mutation != INVALID_HANDLE_VALUE) CloseHandle(mutation);
}
#endif
