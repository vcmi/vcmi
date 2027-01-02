/*
 * CDefFile.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "CDefFile.h"

#include "../../lib/filesystem/Filesystem.h"
#include "../../lib/Point.h"

#ifdef VCMI_SDL3
#include <SDL3/SDL_pixels.h>
#else
#include <SDL_pixels.h>
#endif

enum class DefType : uint32_t
{
	SPELL = 0x40,
	SPRITE = 0x41,
	CREATURE = 0x42,
	MAP = 0x43,
	MAP_HERO = 0x44,
	TERRAIN = 0x45,
	CURSOR = 0x46,
	INTERFACE = 0x47,
	SPRITE_FRAME = 0x48,
	BATTLE_HERO = 0x49
};

/*************************************************************************
 *  DefFile, class used for def loading                                  *
 *************************************************************************/

/// First colors of H3 palettes have special meaning
struct SpecialColor
{
	SDL_Color marker; ///< color that this index has in palettes of H3
	uint8_t shadowAlpha;
	bool isOverlay;

	bool matches(const SDL_Color & color) const
	{
		// H3 does not require exact match, possibly because it uses 16-bit (565) colors
		static constexpr int threshold = 8;
		return std::abs(marker.r - color.r) < threshold && std::abs(marker.g - color.g) < threshold && std::abs(marker.b - color.b) < threshold;
	}
};

static constexpr std::array<SpecialColor, 8> specialColors = {{
	{{0,   255, 255, SDL_ALPHA_OPAQUE}, 0,   false}, // transparency
	{{255, 150, 255, SDL_ALPHA_OPAQUE}, 64,  false}, // shadow border
	{{255, 100, 255, SDL_ALPHA_OPAQUE}, 64,  false}, // shadow border, used by fog of war
	{{255, 50,  255, SDL_ALPHA_OPAQUE}, 128, false}, // shadow body, used by fog of war
	{{255, 0,   255, SDL_ALPHA_OPAQUE}, 128, false}, // shadow body
	{{255, 255, 0,   SDL_ALPHA_OPAQUE}, 0,   true }, // selection in combat or owner flag on adventure map
	{{180, 0,   255, SDL_ALPHA_OPAQUE}, 128, true }, // shadow body below selection
	{{0,   255, 0,   SDL_ALPHA_OPAQUE}, 64,  true }  // shadow border below selection
}};

/// Marks pixels of a special color in shadow and overlay layers, creating a layer on its first pixel
static void addSpecialPixels(DefFrame & frame, uint8_t color, size_t position, size_t count)
{
	const auto & fill = [&](std::vector<uint8_t> & layer, uint8_t alpha)
	{
		layer.resize(frame.body.size());
		std::memset(layer.data() + position, alpha, count);
	};

	if (specialColors[color].shadowAlpha != 0)
		fill(frame.shadow, specialColors[color].shadowAlpha);
	if (specialColors[color].isOverlay)
		fill(frame.overlay, SDL_ALPHA_OPAQUE);
}

CDefFile::CDefFile(const AnimationPath & Name):
	data(nullptr),
	palette(nullptr),
	fileName(Name.getOriginalName())
{
	auto loaded = CResourceHandler::get()->load(Name)->readAll();
	data = std::move(loaded.first);
	dataSize = loaded.second;

	palette = std::make_unique<SDL_Color[]>(256);

	try
	{
		loadHeader();
	}
	catch(const std::runtime_error & e)
	{
		logMod->error("Failed to load def file: %s", e.what());
		offset.clear();
		name.clear();
	}
}

void CDefFile::loadHeader()
{
	size_t it = 0;

	const auto type = static_cast<DefType>(read_le_u32(dataAt(it, 4)));
	it+=4;
	//int width  = read_le_u32(data + it); it+=4;//not used
	//int height = read_le_u32(data + it); it+=4;
	it+=8;
	ui32 totalBlocks = read_le_u32(dataAt(it, 4));
	it+=4;

	const ui8 * paletteData = dataAt(it, 256 * 3);
	for (ui32 i= 0; i<256; i++)
	{
		palette[i].r = paletteData[i * 3 + 0];
		palette[i].g = paletteData[i * 3 + 1];
		palette[i].b = paletteData[i * 3 + 2];
		palette[i].a = SDL_ALPHA_OPAQUE;
	}
	palette[0] = {0, 0, 0, SDL_ALPHA_TRANSPARENT}; // has to be equal to pixels outside of the image, which are read when it is upscaled

	// for frames that are not split into layers, e.g. fog of war. Interface images use these colors as they are
	for (size_t i = 1; i < specialColors.size(); ++i)
		if (type != DefType::INTERFACE && specialColors[i].shadowAlpha != 0 && specialColors[i].matches(palette[i]))
			palette[i] = {0, 0, 0, specialColors[i].shadowAlpha};
	it += 256 * 3;

	for (ui32 i=0; i<totalBlocks; i++)
	{
		size_t blockID = read_le_u32(dataAt(it, 4));
		it+=4;
		size_t totalEntries = read_le_u32(dataAt(it, 4));
		it+=12;
		//8 unknown bytes - skipping

		const ui8 * namesData = dataAt(it, totalEntries * 13);
		std::vector<std::string> names;
		names.reserve(totalEntries);
		for (ui32 j = 0; j < totalEntries; j++)
		{
			std::string n(reinterpret_cast<const char*>(namesData + j * 13), 13);
			if (auto pos = n.find('\0'); pos != std::string::npos)
				n.erase(pos);
			names.push_back(std::move(n));
		}
		it += totalEntries * 13;
		name[blockID] = std::move(names);

		const ui8 * offsetsData = dataAt(it, totalEntries * 4);
		for (ui32 j=0; j<totalEntries; j++)
		{
			offset[blockID].push_back(read_le_u32(offsetsData + j * 4));
			dataAt(offset[blockID].back(), sizeof(SSpriteDef)); // throws if there is no such frame
		}
		it += totalEntries * 4;
	}
}

const ui8 * CDefFile::dataAt(size_t position, size_t bytes) const
{
	if (position > dataSize || bytes > dataSize - position)
		throw std::runtime_error(fileName + " is corrupted, it has no " + std::to_string(bytes) + " bytes at " + std::to_string(position));

	return data.get() + position;
}

const SDL_Color * CDefFile::getPalette() const
{
	return palette.get();
}

template<uint8_t colorValue>
static const SDL_Color * getAlphaPalette()
{
	static const auto alphaPalette = []()
	{
		std::array<SDL_Color, 256> result;
		for (size_t i = 0; i < result.size(); ++i)
			result[i] = {colorValue, colorValue, colorValue, static_cast<uint8_t>(i)};
		result[0] = {0, 0, 0, 0}; // SDL can not copy surfaces with entirely white palette
		return result;
	}();
	return alphaPalette.data();
}

const SDL_Color * CDefFile::getShadowPalette()
{
	return getAlphaPalette<0>();
}

const SDL_Color * CDefFile::getOverlayPalette()
{
	return getAlphaPalette<255>();
}

void CDefFile::splitLayersByColor(DefFrame & frame, const SDL_Color * palette)
{
	// moved pixels are replaced with color 0
	if (palette[0].a != SDL_ALPHA_TRANSPARENT)
		return;

	std::array<bool, 256> isSpecial = {};
	for (size_t i = 1; i < specialColors.size(); ++i)
		isSpecial[i] = specialColors[i].matches(palette[i]);

	for (size_t i = 0; i < frame.body.size(); ++i)
	{
		if (!isSpecial[frame.body[i]])
			continue;

		addSpecialPixels(frame, frame.body[i], i, 1);
		frame.body[i] = 0;
	}
}

DefFrame CDefFile::loadFrame(size_t frame, size_t group, bool splitLayers) const
{
	assert(hasFrame(frame, group));		// hasFrame() should be called before calling loadFrame()

	const size_t frameOffset = offset.at(group)[frame];

	SSpriteDef sprite = getFrameInfo(frame, group);

	size_t currentOffset = sizeof(SSpriteDef);

	//special case for some "old" format defs (SGTWMTA.DEF and SGTWMTB.DEF)

	if(sprite.format == 1 && sprite.width > sprite.fullWidth && sprite.height > sprite.fullHeight)
	{
		sprite.leftMargin = 0;
		sprite.topMargin = 0;
		sprite.width = sprite.fullWidth;
		sprite.height = sprite.fullHeight;

		currentOffset -= 16;
	}

	const size_t baseOffset = frameOffset + currentOffset;
	const size_t width = sprite.width;
	const size_t height = sprite.height;

	DefFrame result;
	result.size = Point(sprite.width, sprite.height);
	result.margins = Point(sprite.leftMargin, sprite.topMargin);
	result.fullSize = Point(sprite.fullWidth, sprite.fullHeight);
	result.body.resize(width * height);

	// empty frames, such as null.def placeholders in mods, may have no pixel data at all
	if(result.body.empty())
		return result;

	// segments that run past the end of the row are cut, instead of spilling into the next one
	const auto & decodeRow = [&](size_t row, size_t position, auto && readSegment)
	{
		size_t column = 0;

		while(column < width)
		{
			auto [length, color, isRaw] = readSegment(position);
			const size_t written = std::min(length, width - column);
			const size_t target = row * width + column;

			if(isRaw)
			{
				// never split: many mods use indices of special colors for colors of the body, but only in raw pixels
				std::memcpy(result.body.data() + target, dataAt(position, length), written);
				position += length;
			}
			else if(splitLayers && color > 0 && color < specialColors.size())
			{
				addSpecialPixels(result, color, target, written);
			}
			else
			{
				std::memset(result.body.data() + target, color, written);
			}
			column += written;
		}
		return position;
	};

	// returns length, color and whether this segment is followed by raw pixels
	const auto & readSegmentFormat1 = [&](size_t & position)
	{
		const ui8 * segment = dataAt(position, 2);
		position += 2;
		return std::tuple<size_t, ui8, bool>(segment[1] + 1, segment[0], segment[0] == 0xFF);
	};

	const auto & readSegmentFormat23 = [&](size_t & position)
	{
		const ui8 segment = *dataAt(position, 1);
		position += 1;
		const ui8 code = segment / 32;
		return std::tuple<size_t, ui8, bool>((segment & 31) + 1, code, code == 7);
	};

	try
	{
		switch(sprite.format)
		{
		case 0:
			{
				//pixel data is not compressed, copy data to surface
				std::memcpy(result.body.data(), dataAt(baseOffset, width * height), width * height);
				break;
			}
		case 1:
			{
				//for each line we have offset of pixel data
				const ui8 * rowOffsets = dataAt(baseOffset, sizeof(ui32) * height);

				for(size_t i=0; i<height; i++)
					decodeRow(i, baseOffset + read_le_u32(rowOffsets + i * sizeof(ui32)), readSegmentFormat1);
				break;
			}
		case 2:
			{
				size_t position = baseOffset + read_le_u16(dataAt(baseOffset, 2));

				for(size_t i=0; i<height; i++)
					position = decodeRow(i, position, readSegmentFormat23);
				break;
			}
		case 3:
			{
				for(size_t i=0; i<height; i++)
				{
					const size_t rowOffset = read_le_u16(dataAt(baseOffset + i * 2 * (width / 32), 2));
					decodeRow(i, baseOffset + rowOffset, readSegmentFormat23);
				}
				break;
			}
		default:
			logMod->error("Unsupported format of def file %s: %d", fileName, sprite.format);
			break;
		}
	}
	catch(const std::runtime_error & e)
	{
		// rows that were decoded so far are kept
		logMod->error("Failed to load frame %d of group %d: %s", frame, group, e.what());
	}

	return result;
}

bool CDefFile::hasFrame(size_t frame, size_t group) const
{
	std::map<size_t, std::vector <size_t> >::const_iterator it;
	it = offset.find(group);
	if(it == offset.end())
	{
		return false;
	}

	if(frame >= it->second.size())
	{
		return false;
	}

	return true;
}

std::string CDefFile::getName(size_t frame, size_t group) const
{
	std::map<size_t, std::vector <std::string> >::const_iterator it;
	it = name.find(group);
	if(it == name.end())
	{
		return "";
	}

	if(frame >= it->second.size())
	{
		return "";
	}

	return name.at(group)[frame];
}

CDefFile::SSpriteDef CDefFile::getFrameInfo(size_t frame, size_t group) const
{
	if(!hasFrame(frame, group))
		return SSpriteDef();

	SSpriteDef sd;
	std::memcpy(&sd, dataAt(offset.at(group)[frame], sizeof(SSpriteDef)), sizeof(SSpriteDef));

	SSpriteDef sprite;

	sprite.format = read_le_u32(&sd.format);
	sprite.fullWidth = read_le_u32(&sd.fullWidth);
	sprite.fullHeight = read_le_u32(&sd.fullHeight);
	sprite.width = read_le_u32(&sd.width);
	sprite.height = read_le_u32(&sd.height);
	sprite.leftMargin = read_le_u32(&sd.leftMargin);
	sprite.topMargin = read_le_u32(&sd.topMargin);

	return sprite;
}

CDefFile::~CDefFile() = default;

size_t CDefFile::bytesUsed() const
{
	size_t result = dataSize + 256 * sizeof(SDL_Color) + sizeof(CDefFile);

	for(const auto & group : offset)
		result += group.second.size() * sizeof(size_t);

	for(const auto & group : name)
		for(const auto & entry : group.second)
			result += entry.capacity() + sizeof(std::string);

	return result;
}

const std::map<size_t, size_t > CDefFile::getEntries() const
{
	std::map<size_t, size_t > ret;

	for (auto & elem : offset)
		ret[elem.first] =  elem.second.size();
	return ret;
}

std::map<CDefFile::FrameID, CDefFile::FrameID> CDefFile::getRepeatedFrames() const
{
	std::map<std::pair<size_t, std::string>, FrameID> firstFrames;
	std::map<FrameID, FrameID> result;

	for(const auto & [group, offsets] : offset)
	{
		for(size_t frame = 0; frame < offsets.size(); ++frame)
		{
			const auto [first, isNew] = firstFrames.try_emplace({offsets[frame], getName(frame, group)}, group, frame);
			if(!isNew)
				result[{group, frame}] = first->second;
		}
	}
	return result;
}
