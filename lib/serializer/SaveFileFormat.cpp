/*
 * SaveFileFormat.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "SaveFileFormat.h"

#include <zlib.h>

SaveTooOldException::~SaveTooOldException() = default;
SaveTooNewException::~SaveTooNewException() = default;

std::string SaveFileFormat::toString(const ChunkID & id)
{
	return std::string(id.begin(), id.end());
}

void SaveFileFormat::writeUInt32(std::vector<std::byte> & target, uint32_t value)
{
	for(int shift = 0; shift < 32; shift += 8)
		target.push_back(static_cast<std::byte>((value >> shift) & 0xff));
}

uint32_t SaveFileFormat::readUInt32(const std::byte * source)
{
	uint32_t result = 0;
	for(int index = 0; index < 4; ++index)
		result |= std::to_integer<uint32_t>(source[index]) << (index * 8);
	return result;
}

std::vector<std::byte> SaveFileFormat::compress(const std::vector<std::byte> & data, int level)
{
	uLongf compressedSize = compressBound(data.size());
	std::vector<std::byte> result(compressedSize);

	int status = compress2(reinterpret_cast<Bytef *>(result.data()), &compressedSize, reinterpret_cast<const Bytef *>(data.data()), data.size(), level);
	if(status != Z_OK)
		throw std::runtime_error("Failed to compress data, zlib error " + std::to_string(status));

	result.resize(compressedSize);
	result.shrink_to_fit(); // allocated for the worst case, while results may be kept for long
	return result;
}

std::vector<std::byte> SaveFileFormat::decompress(const std::vector<std::byte> & data, size_t uncompressedSize)
{
	std::vector<std::byte> result(uncompressedSize);
	uLongf resultSize = result.size();

	// not uncompress2 - it is missing in zlib shipped with older Android NDK
	int status = uncompress(reinterpret_cast<Bytef *>(result.data()), &resultSize, reinterpret_cast<const Bytef *>(data.data()), data.size());
	if(status != Z_OK)
		throw std::runtime_error("Data is corrupted, zlib error " + std::to_string(status));

	if(resultSize != result.size())
		throw std::runtime_error("Data has unexpected size after decompression");

	return result;
}
