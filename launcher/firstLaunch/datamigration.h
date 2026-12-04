/*
 * datamigration.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

/// Transfers user data from an old user data directory into the current one.
/// Never deletes anything except empty directories and target config written by the current setup,
/// so an interrupted transfer leaves every entry intact in one of the locations and can simply be repeated.
class DataMigration
{
public:
	enum class Blocker
	{
		NONE,
		LEGACY_UNAVAILABLE, // legacy path is a link to a location that does not exist
		DIFFERENT_VOLUME,
		TARGET_NOT_EMPTY
	};

	DataMigration(boost::filesystem::path legacy, boost::filesystem::path target);

	/// True if legacy location contains data that may need migration
	bool legacyDataPresent() const;

	/// Blockers are valid only if legacyDataPresent() is true; free space for copy is checked by caller
	Blocker moveBlocker() const;
	Blocker copyBlocker() const;

	/// Total size of files that copy() would transfer
	uintmax_t bytesToCopy() const;
	uintmax_t availableSpace() const;

	/// Renames every entry into target; throws on first failure
	void move() const;

	/// Copies every entry into target without overwriting user data; throws on first failure
	void copy(const std::function<void(float)> & progress) const;

private:
	boost::filesystem::path legacy;
	boost::filesystem::path target;

	/// True if legacy and target resolve to the same or nested directories
	bool overlapsTarget() const;

	/// Top-level entries to transfer, with config last so legacy data stays detectable until everything else is done
	/// (settings.json within config goes last for the same reason)
	std::vector<boost::filesystem::path> entries() const;

	/// Regular files of an entry; follows the entry itself if it is a link, but not links nested inside
	std::vector<boost::filesystem::path> entryFiles(const boost::filesystem::path & entry) const;

	/// Source and destination of every file that copy() would transfer
	std::vector<std::pair<boost::filesystem::path, boost::filesystem::path>> filesToCopy() const;

	static bool isConfig(const boost::filesystem::path & entry);
	static void settingsLast(std::vector<boost::filesystem::path> & files);
};
