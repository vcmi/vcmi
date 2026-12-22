/*
 * CDefFile.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "ICacheableAsset.h"

#include "../../lib/vcmi_endian.h"
#include "../../lib/filesystem/ResourcePath.h"
#include "../../lib/Point.h"

struct SDL_Color;

/// Pixels of a single def frame, as palette indices, size.x * size.y each, row by row
struct DefFrame
{
	Point size; /// size of pixel data, borders excluded
	Point margins;
	Point fullSize;
	std::vector<uint8_t> body; /// indices into def palette
	std::vector<uint8_t> shadow; /// indices into shadow palette, empty if frame has no shadow
	std::vector<uint8_t> overlay; /// indices into overlay palette, empty if frame has no overlay
};

/// Class for def loading
/// After loading will store general info (palette and frame offsets) and pointer to file itself
class CDefFile : public ICacheableAsset
{
public:
	PACKED_STRUCT_BEGIN
	struct SSpriteDef
	{
		ui32 size;
		ui32 format;    /// format in which pixel data is stored
		ui32 fullWidth; /// full width and height of frame, including borders
		ui32 fullHeight;
		ui32 width;     /// width and height of pixel data, borders excluded
		ui32 height;
		si32 leftMargin;
		si32 topMargin;
	} PACKED_STRUCT_END;
private:

	//offset[group][frame] - offset of frame data in file
	std::map<size_t, std::vector <size_t> > offset;
	//name[group][frame] - name of frame data in file
	std::map<size_t, std::vector <std::string> > name;

	std::unique_ptr<ui8[]>       data;
	size_t                       dataSize = 0;
	std::unique_ptr<SDL_Color[]> palette;
	std::string fileName;

	/// Returns pointer to `bytes` bytes at `position` in file, throws if file is too short
	const ui8 * dataAt(size_t position, size_t bytes) const;

public:
	CDefFile(const AnimationPath & Name);

	/// Estimated memory footprint, for cache accounting
	size_t bytesUsed() const override;
	~CDefFile() override;

	DefFrame loadFrame(size_t frame, size_t group) const;
	/// 256 colors of body of all frames of this file
	const SDL_Color * getPalette() const;

	/// H3 uses palette indices 1-7 for shadow and for overlay (selection or player flag)
	static bool isShadowColor(uint8_t index);
	static bool isOverlayColor(uint8_t index);
	/// 256 colors for shadow and overlay layers. Overlay is white, to be tinted by its user
	static const SDL_Color * getShadowPalette();
	static const SDL_Color * getOverlayPalette();
	bool hasFrame(size_t frame, size_t group) const;
	std::string getName(size_t frame, size_t group) const;
	SSpriteDef getFrameInfo(size_t frame, size_t group) const;

	const std::map<size_t, size_t> getEntries() const;
};


