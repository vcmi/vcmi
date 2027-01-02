/*
 * datamigration.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "datamigration.h"

namespace bfs = boost::filesystem;

DataMigration::DataMigration(bfs::path legacy, bfs::path target)
	: legacy(std::move(legacy))
	, target(std::move(target))
{
}

bool DataMigration::legacyDataPresent() const
{
	boost::system::error_code ec;
	// dangling link, e.g. to a removable drive - report it instead of silently starting fresh
	if(!bfs::exists(legacy, ec))
		return bfs::is_symlink(bfs::symlink_status(legacy, ec));

	// legacy location that links to the new one needs no migration
	return bfs::exists(legacy / "config" / "settings.json", ec) && !overlapsTarget();
}

bool DataMigration::overlapsTarget() const
{
	const auto legacyResolved = bfs::canonical(legacy);
	// target was created on startup, so failure here is unexpected
	const auto targetResolved = bfs::canonical(target);

	auto isNested = [](const bfs::path & outer, const bfs::path & inner)
	{
		return std::mismatch(outer.begin(), outer.end(), inner.begin(), inner.end()).first == outer.end();
	};
	return isNested(legacyResolved, targetResolved) || isNested(targetResolved, legacyResolved);
}

bool DataMigration::isConfig(const bfs::path & entry)
{
	return boost::iequals(entry.filename().string(), "config");
}

void DataMigration::settingsLast(std::vector<bfs::path> & files)
{
	std::ranges::stable_partition(files, [](const bfs::path & file){ return !boost::iequals(file.filename().string(), "settings.json"); });
}

std::vector<bfs::path> DataMigration::entries() const
{
	std::vector<bfs::path> result;
	for(const auto & entry : bfs::directory_iterator(legacy))
	{
		// regenerated on demand, not worth transferring
		const auto name = entry.path().filename().string();
		if(boost::iequals(name, "cache") || boost::iequals(name, "logs"))
			continue;
		result.push_back(entry.path());
	}

	std::ranges::stable_partition(result, [](const bfs::path & entry){ return !isConfig(entry); });
	return result;
}

std::vector<bfs::path> DataMigration::entryFiles(const bfs::path & entry) const
{
	if(bfs::is_regular_file(entry))
		return {entry};

	std::vector<bfs::path> result;
	if(!bfs::is_directory(entry))
		return result;

	// default options do not recurse into nested links, which may point to an ancestor
	for(const auto & file : bfs::recursive_directory_iterator(entry))
	{
		if(bfs::is_regular_file(file.symlink_status()))
			result.push_back(file.path());
		else if(bfs::is_symlink(file.symlink_status()))
			logGlobal->warn("Data migration: skipping nested link %s", file.path().string());
	}
	return result;
}

DataMigration::Blocker DataMigration::copyBlocker() const
{
	boost::system::error_code ec;
	if(!bfs::exists(legacy, ec))
		return Blocker::LEGACY_UNAVAILABLE;

	// copying a directory into itself would truncate source files
	if(overlapsTarget())
		throw std::runtime_error("Old and new data locations overlap");

	return Blocker::NONE;
}

DataMigration::Blocker DataMigration::moveBlocker() const
{
	auto blocker = copyBlocker();
	if(blocker != Blocker::NONE)
		return blocker;

	// canonical paths start with the real volume, even for junctions and substituted drives
	if(bfs::canonical(legacy).root_name() != bfs::canonical(target).root_name())
		return Blocker::DIFFERENT_VOLUME;

	for(const auto & entry : entries())
	{
		const auto destination = target / entry.filename();
		boost::system::error_code ec;
		const auto status = bfs::symlink_status(destination, ec);
		if(isConfig(entry) || !bfs::exists(status))
			continue;
		if(!bfs::is_directory(status) || !bfs::is_empty(destination))
			return Blocker::TARGET_NOT_EMPTY;
	}
	return Blocker::NONE;
}

std::vector<std::pair<bfs::path, bfs::path>> DataMigration::filesToCopy() const
{
	std::vector<std::pair<bfs::path, bfs::path>> result;
	for(const auto & entry : entries())
	{
		auto files = entryFiles(entry);
		if(isConfig(entry))
			settingsLast(files);
		for(const auto & file : files)
		{
			const auto destination = target / file.lexically_relative(legacy);
			// existing files are either user data or result of interrupted copy - keep them
			if(isConfig(entry) || !bfs::exists(destination))
				result.emplace_back(file, destination);
		}
	}
	return result;
}

uintmax_t DataMigration::bytesToCopy() const
{
	uintmax_t result = 0;
	for(const auto & file : filesToCopy())
		result += bfs::file_size(file.first);
	return result;
}

uintmax_t DataMigration::availableSpace() const
{
	return bfs::space(target).available;
}

void DataMigration::move() const
{
	auto removeIfEmptyDirectory = [](const bfs::path & path)
	{
		boost::system::error_code ec;
		if(bfs::is_directory(bfs::symlink_status(path, ec)) && bfs::is_empty(path))
			bfs::remove(path);
	};

	for(const auto & entry : entries())
	{
		const auto destination = target / entry.filename();
		if(!isConfig(entry))
		{
			removeIfEmptyDirectory(destination);
			bfs::rename(entry, destination);
			continue;
		}

		// target config was written by the current, unfinished setup - legacy one takes priority
		bfs::create_directories(destination);
		std::vector<bfs::path> children(bfs::directory_iterator(entry), bfs::directory_iterator{});
		settingsLast(children);
		for(const auto & child : children)
		{
			removeIfEmptyDirectory(destination / child.filename());
			bfs::rename(child, destination / child.filename());
		}
		bfs::remove(entry);
	}
}

void DataMigration::copy(const std::function<void(float)> & progress) const
{
	const auto files = filesToCopy();
	uintmax_t totalBytes = 0;
	for(const auto & file : files)
		totalBytes += bfs::file_size(file.first);

	uintmax_t copiedBytes = 0;
	for(const auto & [source, destination] : files)
	{
		// write under temporary name, so failed read of e.g. offline cloud file can't leave truncated file behind
		auto partial = destination;
		partial += ".part";
		try
		{
			bfs::create_directories(destination.parent_path());
			bfs::copy_file(source, partial, bfs::copy_options::overwrite_existing);
			bfs::rename(partial, destination);
		}
		catch(const bfs::filesystem_error &)
		{
			boost::system::error_code ec;
			bfs::remove(partial, ec);
			throw;
		}

		copiedBytes += bfs::file_size(destination);
		progress(totalBytes ? static_cast<float>(copiedBytes) / totalBytes : 1.f);
	}
}
