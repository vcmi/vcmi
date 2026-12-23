/*
 * SaveFileFormat.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "ESerializationVersion.h"

/// Thrown if saved game was created by a version of VCMI that is no longer supported
class DLL_LINKAGE SaveTooOldException : public std::runtime_error
{
public:
	using std::runtime_error::runtime_error;
	~SaveTooOldException() override;
};

/// Thrown if saved game was created by a newer version of VCMI. Its metadata can still be read by CLoadFile::readMetadata
class DLL_LINKAGE SaveTooNewException : public std::runtime_error
{
public:
	using std::runtime_error::runtime_error;
	~SaveTooNewException() override;
};

/// Layout of a saved game: file magic, serialization version, then chunks listed in CHUNK_ORDER.
/// Every chunk consists of its ID, compressed size, uncompressed size and zlib-compressed data.
/// All integers are stored as little-endian
namespace SaveFileFormat
{
using ChunkID = std::array<char, 4>;

constexpr ChunkID FILE_MAGIC = {'V', 'C', 'M', 'I'};

/// Json with information on the save that can be read without loading mods used by the save.
/// First chunk in saves of every version, so that saves of newer versions can be listed
constexpr ChunkID CHUNK_METADATA = {'M', 'E', 'T', 'A'};
/// Map header and start info, required to select the save in lobby
constexpr ChunkID CHUNK_HEADER = {'H', 'E', 'A', 'D'};
/// State of the game and of the server
constexpr ChunkID CHUNK_GAMESTATE = {'G', 'A', 'M', 'E'};
/// Gamestate snapshots of the replay log. Compressed already, so the chunk is stored with zlib compression level 0
constexpr ChunkID CHUNK_REPLAY = {'R', 'P', 'L', 'Y'};

inline constexpr std::array CHUNK_ORDER = {CHUNK_METADATA, CHUNK_HEADER, CHUNK_GAMESTATE, CHUNK_REPLAY};

constexpr size_t FILE_HEADER_SIZE = 8;
constexpr size_t CHUNK_HEADER_SIZE = 12;

/// Limit for size of uncompressed chunk, to reject corrupted size before allocating memory for it
constexpr uint32_t MAX_CHUNK_SIZE = 1024 * 1024 * 1024;

DLL_LINKAGE std::string toString(const ChunkID & id);

DLL_LINKAGE void writeUInt32(std::vector<std::byte> & target, uint32_t value);
DLL_LINKAGE uint32_t readUInt32(const std::byte * source);

/// Compresses data with zlib using specified compression level
DLL_LINKAGE std::vector<std::byte> compress(const std::vector<std::byte> & data, int level);
/// Decompresses zlib data of known uncompressed size. Throws std::runtime_error if data is corrupted
DLL_LINKAGE std::vector<std::byte> decompress(const std::vector<std::byte> & data, size_t uncompressedSize);
}
