/*
 * CSaveFile.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "CSaveFile.h"

#include "../texts/TextOperations.h"

#include <chrono>

#include <zlib.h>

CSaveFile::CSaveFile()
{
	saveData.reserve(128 * 1024);

	for(char symbol : SaveFileFormat::FILE_MAGIC)
		saveData.push_back(static_cast<std::byte>(symbol));
	SaveFileFormat::writeUInt32(saveData, static_cast<uint32_t>(ESerializationVersion::CURRENT));
}

void CSaveFile::addChunk(const SaveFileFormat::ChunkID & id, const std::vector<std::byte> & data, Compression compression)
{
	const std::string chunkName = SaveFileFormat::toString(id);

	if(chunksWritten >= SaveFileFormat::CHUNK_ORDER.size() || SaveFileFormat::CHUNK_ORDER[chunksWritten] != id)
		throw std::logic_error("Save chunk " + chunkName + " is written out of order!");

	if(data.empty() || data.size() > SaveFileFormat::MAX_CHUNK_SIZE)
		throw std::runtime_error("Save chunk " + chunkName + " has invalid size " + std::to_string(data.size()) + "!");

	uLongf compressedSize = compressBound(data.size());
	const bool stored = compression == Compression::Stored;
	const size_t previousSize = saveData.size();
	const size_t packedSizeOffset = previousSize + id.size();
	const size_t dataOffset = packedSizeOffset + 2 * sizeof(uint32_t);
	std::vector<std::byte> compressed;
	// Stored chunks are close to their upper bound. Write them into the final buffer
	// to avoid keeping another full-size copy alongside the serialized state.
	if(stored)
		saveData.resize(dataOffset + compressedSize);
	else
		compressed.resize(compressedSize);

	const auto started = std::chrono::steady_clock::now();
	const int level = stored ? Z_NO_COMPRESSION : (compression == Compression::Fast ? Z_BEST_SPEED : Z_DEFAULT_COMPRESSION);
	auto * destination = stored ? saveData.data() + dataOffset : compressed.data();
	const int result = compress2(reinterpret_cast<Bytef *>(destination), &compressedSize, reinterpret_cast<const Bytef *>(data.data()), data.size(), level);
	const auto compressionUs = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count();
	if(result != Z_OK || compressedSize > std::numeric_limits<uint32_t>::max())
	{
		if(stored)
			saveData.resize(previousSize);
		if(result != Z_OK)
			throw std::runtime_error("Failed to compress save chunk " + chunkName + ", zlib error " + std::to_string(result));
		throw std::runtime_error("Save chunk " + chunkName + " is too large after compression!");
	}

	if(stored)
		saveData.resize(dataOffset + compressedSize);
	else
		saveData.resize(dataOffset);
	std::transform(id.begin(), id.end(), saveData.begin() + previousSize, [](char symbol) { return static_cast<std::byte>(symbol); });
	SaveFileFormat::writeUInt32(saveData.data() + packedSizeOffset, compressedSize);
	SaveFileFormat::writeUInt32(saveData.data() + packedSizeOffset + sizeof(uint32_t), data.size());
	if(!stored)
		saveData.insert(saveData.end(), compressed.begin(), compressed.begin() + compressedSize);
	++chunksWritten;

	logGlobal->info("Save chunk %s compressed: %zu -> %lu bytes level=%d compression_us=%lld", chunkName,
		data.size(), compressedSize, level, static_cast<long long>(compressionUs));
}

void CSaveFile::write(const boost::filesystem::path & fileName)
{
	if(chunksWritten != SaveFileFormat::CHUNK_ORDER.size())
		throw std::logic_error("Attempt to write incomplete saved game!");

	std::ofstream sfile(fileName.c_str(), std::ios::out | std::ios::binary);

	sfile.exceptions(std::ifstream::failbit | std::ifstream::badbit); //we throw a lot anyway

	if(!sfile)
		throw std::runtime_error("Error: cannot open file '" + TextOperations::filesystemPathToUtf8(fileName) + "' for writing!");

	sfile.write(reinterpret_cast<const char *>(saveData.data()), saveData.size());
	sfile.close(); // reports buffered data that could not be written, e.g. if disk is full
	logGlobal->info("Saved game written: %d bytes", saveData.size());
}
