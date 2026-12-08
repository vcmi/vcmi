/*
 * SessionLogArchive.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */
#pragma once

#include <boost/filesystem.hpp>
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <limits>
#include <memory>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace SessionLogArchive
{
	enum class EPreparationResult { NoPreviousLog, Archived, PreserveAndAppend, UnsafePath };
	struct RetentionPolicy
	{
		std::size_t maxArchiveCount = 8;
		std::uintmax_t maxArchiveBytes = 32 * 1024 * 1024;
	};

	class Descriptor
	{
		int value = -1;
	public:
		Descriptor() = default;
		explicit Descriptor(int value) : value(value) {}
		Descriptor(const Descriptor &) = delete;
		Descriptor & operator=(const Descriptor &) = delete;
		Descriptor(Descriptor && other) noexcept : value(other.release()) {}
		Descriptor & operator=(Descriptor && other) noexcept
		{
			if(this != &other)
			{
				Descriptor previous(value);
				value = other.release();
			}
			return *this;
		}
		~Descriptor()
		{
			if(value != -1)
#if defined(_WIN32)
				::_close(value);
#else
				::close(value);
#endif
		}
		int get() const { return value; }
		int release() { return std::exchange(value, -1); }
		explicit operator bool() const { return value != -1; }
	};

	struct PreparationResult
	{
		EPreparationResult result;
		boost::filesystem::path archivePath;
		/// Keeps the copied session protected until the writer commits truncation.
		Descriptor archiveLock{};
	};

	struct ArchiveFile
	{
		boost::filesystem::path path;
		std::uintmax_t size = 0;
		std::uint64_t modified = 0;
		bool removable = false;
		std::uint64_t device = 0;
		std::uint64_t identity = 0;
	};

	inline std::string newSessionId()
	{
		try { return boost::filesystem::unique_path("%%%%%%%%-%%%%%%%%").string(); }
		catch(const std::exception &) { return std::to_string(std::chrono::system_clock::now().time_since_epoch().count()); }
	}

	inline boost::filesystem::path uniquePath(const boost::filesystem::path & path, const std::string & label)
	{
		return path.parent_path() / (path.stem().string() + ".session-" + label + "-" + newSessionId() + path.extension().string());
	}

#if !defined(_WIN32)
	namespace Detail
	{
		inline Descriptor openDirectory(const boost::filesystem::path & path)
		{
			if(path.empty())
				return {};
			Descriptor current(::open(path.is_absolute() ? "/" : ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
#if defined(__APPLE__)
			bool first = true;
#endif
			for(const auto & component : path.relative_path())
			{
				if(component.empty() || component == ".")
					continue;
				if(component == ".." || !current)
					return {};
				Descriptor next;
#if defined(__APPLE__)
				if(first && path.is_absolute() && (component == "var" || component == "tmp" || component == "etc"))
				{
					struct stat alias{};
					std::array<char, 64> target{};
					const auto length = ::readlinkat(current.get(), component.c_str(), target.data(), target.size());
					const std::string expected = "private/" + component.string();
					if(::fstatat(current.get(), component.c_str(), &alias, AT_SYMLINK_NOFOLLOW) == 0
						&& S_ISLNK(alias.st_mode) && alias.st_uid == 0 && length > 0
						&& (std::string(target.data(), length) == expected || std::string(target.data(), length) == "/" + expected))
					{
						Descriptor physical(::openat(current.get(), "private", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
						if(physical)
							next = Descriptor(::openat(physical.get(), component.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
					}
				}
#endif
				if(!next)
					next = Descriptor(::openat(current.get(), component.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
#if defined(__APPLE__)
				first = false;
#endif
				current = std::move(next);
			}
			return current;
		}

		inline bool lockDirectory(int directory)
		{
			int result;
			do { result = ::flock(directory, LOCK_EX); } while(result != 0 && errno == EINTR);
			return result == 0;
		}

		inline bool matches(const struct stat & information, const ArchiveFile & expected)
		{
			return S_ISREG(information.st_mode)
				&& static_cast<std::uint64_t>(information.st_dev) == expected.device
				&& static_cast<std::uint64_t>(information.st_ino) == expected.identity;
		}

		inline ArchiveFile describe(const boost::filesystem::path & path, const struct stat & information, bool removable)
		{
			return {path, static_cast<std::uintmax_t>(information.st_size), static_cast<std::uint64_t>(information.st_mtime),
				removable, static_cast<std::uint64_t>(information.st_dev), static_cast<std::uint64_t>(information.st_ino)};
		}

		inline bool inspectAt(int directory, const boost::filesystem::path & path, ArchiveFile & result)
		{
			Descriptor file(::openat(directory, path.filename().c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW));
			struct stat information{};
			if(!file || ::fstat(file.get(), &information) != 0 || !S_ISREG(information.st_mode))
				return false;
			result = describe(path, information, ::flock(file.get(), LOCK_EX | LOCK_NB) == 0);
			return true;
		}

		inline bool unlinkLockedAt(int directory, int descriptor, const ArchiveFile & expected)
		{
			struct stat held{}, current{};
			return ::fstat(descriptor, &held) == 0 && matches(held, expected)
				&& ::fstatat(directory, expected.path.filename().c_str(), &current, AT_SYMLINK_NOFOLLOW) == 0
				&& matches(current, expected) && ::unlinkat(directory, expected.path.filename().c_str(), 0) == 0;
		}

		inline Descriptor lockArchiveAt(int directory, const ArchiveFile & archive)
		{
			if(!archive.removable)
				return {};
			Descriptor file(::openat(directory, archive.path.filename().c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW));
			struct stat information{};
			if(!file || ::flock(file.get(), LOCK_EX | LOCK_NB) != 0
				|| ::fstat(file.get(), &information) != 0 || !matches(information, archive))
				return {};
			return file;
		}

		inline bool removeAt(int directory, const ArchiveFile & archive)
		{
			auto file = lockArchiveAt(directory, archive);
			return file && unlinkLockedAt(directory, file.get(), archive);
		}

		inline std::vector<ArchiveFile> listAt(int directory, const boost::filesystem::path & parent,
			const std::string & prefix, const std::string & extension, bool & failed)
		{
			std::vector<ArchiveFile> result;
			Descriptor duplicate(::fcntl(directory, F_DUPFD_CLOEXEC, 0));
			const auto closeDirectory = [](DIR * stream) { ::closedir(stream); };
			std::unique_ptr<DIR, decltype(closeDirectory)> entries(duplicate ? ::fdopendir(duplicate.get()) : nullptr, closeDirectory);
			if(!entries)
			{
				failed = true;
				return result;
			}
			duplicate.release();
			for(;;)
			{
				errno = 0;
				const auto * entry = ::readdir(entries.get());
				if(!entry)
				{
					failed |= errno != 0;
					break;
				}
				const std::string name(entry->d_name);
				if(name.size() < prefix.size() + extension.size() || !name.starts_with(prefix) || !name.ends_with(extension))
					continue;
				ArchiveFile archive{};
				if(inspectAt(directory, parent / name, archive))
					result.push_back(std::move(archive));
				else
				{
					struct stat information{};
					if(::fstatat(directory, name.c_str(), &information, AT_SYMLINK_NOFOLLOW) == 0)
						failed |= S_ISREG(information.st_mode);
					else if(errno != ENOENT)
						failed = true;
				}
			}
			return result;
		}

		inline Descriptor copyAt(int directory, int source, const boost::filesystem::path & destination,
			std::uintmax_t maximumBytes, ArchiveFile & copied)
		{
			struct stat sourceInfo{};
			if(::fstat(source, &sourceInfo) != 0)
				return {};
			if(!S_ISREG(sourceInfo.st_mode) || sourceInfo.st_size < 0) { errno = EINVAL; return {}; }
			if(static_cast<std::uintmax_t>(sourceInfo.st_size) > maximumBytes) { errno = EFBIG; return {}; }
			Descriptor output(::openat(directory, destination.filename().c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600));
			struct stat outputInfo{};
			if(!output || ::fstat(output.get(), &outputInfo) != 0 || !S_ISREG(outputInfo.st_mode))
				return {};
			copied = describe(destination, outputInfo, true);
			if(::flock(output.get(), LOCK_EX | LOCK_NB) != 0)
				return {};
			bool success = true;
			std::array<char, 65536> buffer{};
			off_t offset = 0;
			while(success && offset < sourceInfo.st_size)
			{
				const auto wanted = static_cast<std::size_t>(std::min<off_t>(sourceInfo.st_size - offset, buffer.size()));
				const auto count = ::pread(source, buffer.data(), wanted, offset);
				if(count < 0 && errno == EINTR)
					continue;
				if(count <= 0) { success = false; break; }
				std::size_t written = 0;
				while(written < static_cast<std::size_t>(count))
				{
					const auto amount = ::write(output.get(), buffer.data() + written, static_cast<std::size_t>(count) - written);
					if(amount < 0 && errno == EINTR)
						continue;
					if(amount <= 0) { success = false; break; }
					written += static_cast<std::size_t>(amount);
				}
				offset += count;
			}
			if(success && ::fsync(output.get()) != 0)
				success = false;
			if(!success)
			{
				unlinkLockedAt(directory, output.get(), copied);
				return {};
			}
			copied.size = static_cast<std::uintmax_t>(sourceInfo.st_size);
			return output;
		}

		inline PreparationResult archiveAt(int directory, int source, const boost::filesystem::path & path,
			const std::string & sessionId, RetentionPolicy retention)
		{
			if(!retention.maxArchiveCount)
				return {EPreparationResult::PreserveAndAppend, {}};
			bool failed = false;
			const std::string prefix = path.stem().string() + ".session-";
			auto archives = listAt(directory, path.parent_path(), prefix, path.extension().string(), failed);
			if(failed)
				return {EPreparationResult::PreserveAndAppend, {}};
			std::ranges::sort(archives, [](const auto & left, const auto & right)
			{
				return left.modified != right.modified ? left.modified < right.modified : left.path < right.path;
			});
			std::string safeId;
			for(const auto character : sessionId)
				safeId += ((character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z')
					|| (character >= '0' && character <= '9') || character == '-') ? character : '-';
			if(safeId.empty()) safeId = "session";
			for(std::size_t collision = 0; collision != 10000; ++collision)
			{
				const auto name = prefix + safeId + (collision ? "-" + std::to_string(collision) : "") + path.extension().string();
				ArchiveFile copied{};
				auto output = copyAt(directory, source, path.parent_path() / name, retention.maxArchiveBytes, copied);
				if(!output)
				{
					if(errno == EEXIST) continue;
					return {EPreparationResult::PreserveAndAppend, {}};
				}
				std::uintmax_t total = copied.size;
				for(const auto & archive : archives)
				{
					if(archive.size > std::numeric_limits<std::uintmax_t>::max() - total)
					{
						unlinkLockedAt(directory, output.get(), copied);
						return {EPreparationResult::PreserveAndAppend, {}};
					}
					total += archive.size;
				}
				std::size_t remaining = archives.size() + 1;
				std::vector<std::pair<ArchiveFile, Descriptor>> toRemove;
				for(const auto & archive : archives)
				{
					if(remaining <= retention.maxArchiveCount && total <= retention.maxArchiveBytes) break;
					auto held = lockArchiveAt(directory, archive);
					if(held)
					{
						toRemove.emplace_back(archive, std::move(held));
						--remaining;
						total -= archive.size;
					}
				}
				if(remaining > retention.maxArchiveCount || total > retention.maxArchiveBytes)
				{
					unlinkLockedAt(directory, output.get(), copied);
					return {EPreparationResult::PreserveAndAppend, {}};
				}
				for(const auto & [archive, held] : toRemove)
					if(!unlinkLockedAt(directory, held.get(), archive))
					{
						unlinkLockedAt(directory, output.get(), copied);
						return {EPreparationResult::PreserveAndAppend, {}};
					}
				return {EPreparationResult::Archived, copied.path, std::move(output)};
			}
			return {EPreparationResult::PreserveAndAppend, {}};
		}
	}
#else
	namespace Detail
	{
		class ParentHandles
		{
			using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
			std::vector<Handle> handles;
		public:
			bool valid = false;
			ParentHandles(const ParentHandles &) = delete;
			ParentHandles & operator=(const ParentHandles &) = delete;
			explicit ParentHandles(const boost::filesystem::path & parent)
			{
				const auto path = boost::filesystem::absolute(parent);
				if(path.root_name().native().size() != 2 || path.root_name().native()[1] != L':') return;
				auto current = path.root_path();
				auto pin = [&](const boost::filesystem::path & directory)
				{
					HANDLE handle = CreateFileW(directory.c_str(), FILE_READ_ATTRIBUTES | FILE_TRAVERSE, FILE_SHARE_READ, nullptr,
						OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
					if(handle == INVALID_HANDLE_VALUE) return false;
					Handle owned(handle, CloseHandle);
					handles.push_back(std::move(owned));
					BY_HANDLE_FILE_INFORMATION information{};
					return GetFileInformationByHandle(handle, &information)
						&& (information.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
						&& !(information.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
				};
				if(!pin(current)) return;
				for(const auto & component : path.relative_path())
				{
					if(component == L".") continue;
					if(component == L"..") return;
					current /= component;
					if(!pin(current)) return;
				}
				valid = true;
			}
			~ParentHandles() = default;
		};
	}
#endif

	inline bool inspectArchive(const boost::filesystem::path & path, ArchiveFile & result)
	{
#if defined(_WIN32)
		return false;
#else
		auto directory = Detail::openDirectory(path.parent_path());
		return directory && Detail::inspectAt(directory.get(), path, result);
#endif
	}

	inline bool removeOwnedArchive(const ArchiveFile & archive)
	{
#if defined(_WIN32)
		return false;
#else
		auto directory = Detail::openDirectory(archive.path.parent_path());
		return directory && Detail::lockDirectory(directory.get()) && Detail::removeAt(directory.get(), archive);
#endif
	}

	inline PreparationResult archiveExistingLog(const boost::filesystem::path & path, const std::string & sessionId, RetentionPolicy retention = {})
	{
#if defined(_WIN32)
		return {EPreparationResult::PreserveAndAppend, {}};
#else
		auto directory = Detail::openDirectory(path.parent_path());
		if(!directory || path.filename().empty()) return {EPreparationResult::UnsafePath, {}};
		if(!Detail::lockDirectory(directory.get())) return {EPreparationResult::PreserveAndAppend, {}};
		Descriptor source(::openat(directory.get(), path.filename().c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW));
		if(!source) return {errno == ENOENT ? EPreparationResult::NoPreviousLog : EPreparationResult::UnsafePath, {}};
		struct stat information{};
		if(::fstat(source.get(), &information) != 0 || !S_ISREG(information.st_mode)) return {EPreparationResult::UnsafePath, {}};
		if(::flock(source.get(), LOCK_EX | LOCK_NB) != 0) return {EPreparationResult::PreserveAndAppend, {}};
		return Detail::archiveAt(directory.get(), source.get(), path, sessionId, retention);
#endif
	}

	inline int openLogTarget(const boost::filesystem::path & path, bool append, bool & appendSelected,
		boost::filesystem::path & activePath, [[maybe_unused]] const boost::filesystem::path & trustedAppDirectory = {})
	{
		appendSelected = true;
		activePath = path;
		if(path.parent_path().empty() || path.filename().empty()) return -1;
#if defined(_WIN32)
		Detail::ParentHandles parents(path.parent_path());
		if(!parents.valid || path.filename().native().find(L':') != std::wstring::npos) return -1;
		auto open = [](const boost::filesystem::path & target, DWORD disposition)
		{
			HANDLE handle = CreateFileW(target.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
				disposition, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
			if(handle == INVALID_HANDLE_VALUE) return handle;
			BY_HANDLE_FILE_INFORMATION information{};
			if(!GetFileInformationByHandle(handle, &information)
				|| (information.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)))
			{
				CloseHandle(handle);
				SetLastError(ERROR_ACCESS_DENIED);
				return static_cast<HANDLE>(INVALID_HANDLE_VALUE);
			}
			return handle;
		};
		for(std::size_t attempt = 0; attempt != 10000; ++attempt)
		{
			const auto target = attempt ? uniquePath(path, "active") : path;
			HANDLE handle = open(target, attempt ? CREATE_NEW : OPEN_ALWAYS);
			if(handle == INVALID_HANDLE_VALUE)
			{
				if(attempt && GetLastError() == ERROR_FILE_EXISTS) continue;
				return -1;
			}
			OVERLAPPED lock{};
			if(!LockFileEx(handle, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &lock))
			{
				const auto error = GetLastError();
				CloseHandle(handle);
				if(error == ERROR_LOCK_VIOLATION) continue;
				return -1;
			}
				Descriptor descriptor(_open_osfhandle(reinterpret_cast<intptr_t>(handle), _O_BINARY | _O_APPEND | _O_NOINHERIT));
				if(!descriptor) CloseHandle(handle);
			activePath = target;
				return descriptor.release();
		}
		return -1;
#else
		const auto parent = path.parent_path();
		// The iOS sandbox can open its system-provided Documents path but deny opening its ancestors.
		auto directory = trustedAppDirectory.is_absolute() && parent == trustedAppDirectory
			? Descriptor(::open(parent.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW))
			: Detail::openDirectory(parent);
		if(!directory || !Detail::lockDirectory(directory.get())) return -1;
		for(std::size_t attempt = 0; attempt != 10000; ++attempt)
		{
			const auto target = attempt ? uniquePath(path, "active") : path;
			int flags = O_RDWR | O_APPEND | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW;
			bool readable = true;
			Descriptor file(::openat(directory.get(), target.filename().c_str(), flags | (attempt ? O_CREAT | O_EXCL : 0), 0600));
			if(!file && !attempt && errno == EACCES)
			{
				readable = false;
				file = Descriptor(::openat(directory.get(), target.filename().c_str(),
					O_WRONLY | O_APPEND | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW));
			}
			if(!file && !attempt && errno == ENOENT)
				file = Descriptor(::openat(directory.get(), target.filename().c_str(), flags | O_CREAT | O_EXCL, 0600));
			if(!file && !attempt && errno == EEXIST)
				file = Descriptor(::openat(directory.get(), target.filename().c_str(), flags));
			if(!file)
			{
				if(attempt && errno == EEXIST) continue;
				return -1;
			}
			struct stat information{};
			if(::fstat(file.get(), &information) != 0 || !S_ISREG(information.st_mode)) return -1;
			if(::flock(file.get(), LOCK_EX | LOCK_NB) != 0)
			{
				if(errno == EAGAIN || errno == EWOULDBLOCK) continue;
				return -1;
			}
			activePath = target;
			if(!append && information.st_size > 0 && readable)
			{
				try
				{
					auto prepared = Detail::archiveAt(directory.get(), file.get(), target,
						newSessionId(), {});
					if(prepared.result == EPreparationResult::Archived && ::ftruncate(file.get(), 0) == 0)
						appendSelected = false;
				}
				catch(const std::exception &) { /* Preserve the locked source by appending. */ }
			}
			else if(!append && information.st_size == 0) appendSelected = false;
			return file.release();
		}
		return -1;
#endif
	}
}
