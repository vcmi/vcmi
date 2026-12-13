/*
 * CMemorySerializer.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "CMemorySerializer.h"

int CMemorySerializer::read(std::byte * data, unsigned size)
{
	const auto & buffer = oser.getBuffer();
	if(buffer.size() < readPos + size)
		throw std::runtime_error(boost::str(boost::format("Cannot read past the buffer (accessing index %d, while size is %d)!") % (readPos + size - 1) % buffer.size()));

	std::copy_n(buffer.data() + readPos, size, data);
	readPos += size;
	return size;
}

CMemorySerializer::CMemorySerializer(): CMemorySerializer(std::vector<std::byte>())
{
}

CMemorySerializer::CMemorySerializer(std::vector<std::byte> data): readPos(0), iser(this), oser(std::move(data))
{
	iser.version = ESerializationVersion::CURRENT;
}

bool CMemorySerializer::isFullyRead() const
{
	return readPos == oser.getBuffer().size();
}

std::vector<std::byte> CMemorySerializer::extractBuffer()
{
	readPos = 0;
	return oser.extractBuffer();
}
