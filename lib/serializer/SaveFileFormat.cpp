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

SaveTooOldException::~SaveTooOldException() = default;
SaveTooNewException::~SaveTooNewException() = default;

std::string SaveFileFormat::toString(const ChunkID & id)
{
	return std::string(id.begin(), id.end());
}

void SaveFileFormat::writeUInt32(std::vector<std::byte> & target, uint32_t value)
{
	const auto offset = target.size();
	target.resize(offset + sizeof(value));
	writeUInt32(target.data() + offset, value);
}

void SaveFileFormat::writeUInt32(std::byte * target, uint32_t value)
{
	for(int index = 0; index < 4; ++index)
		target[index] = static_cast<std::byte>((value >> (index * 8)) & 0xff);
}

uint32_t SaveFileFormat::readUInt32(const std::byte * source)
{
	uint32_t result = 0;
	for(int index = 0; index < 4; ++index)
		result |= std::to_integer<uint32_t>(source[index]) << (index * 8);
	return result;
}
