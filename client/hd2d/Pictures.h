/*
 * Pictures.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../lib/hd2d/scene.h"
#include "../../lib/Rect.h"
#include "../render/ImageLocator.h"

class CAnimation;
class ObjectTemplate;

/// Reading images of the game and its mods for the 3D renderer
namespace hd2d
{

/// One stored frame. Frames from .def files keep the palette, which distinguishes water from land and shadows from objects
struct Frame
{
	Point full; ///< size of the whole image
	Rect rect; ///< area of the stored part
	std::vector<uint8_t> index; ///< rect.w x rect.h palette indices; empty: no palette
	std::vector<uint32_t> color; ///< same pixels, ABGR
	std::array<uint32_t, 256> palette{};

	bool bright(int i) const
	{
		return std::max({palette[i] & 255, palette[i] >> 8 & 255, palette[i] >> 16 & 255}) > 63;
	}
};

/// Returns false if the image does not exist or is not usable
bool readFrame(const ImageLocator & locator, Frame & out);

struct Animation
{
	AnimationPath path;
	std::shared_ptr<CAnimation> layout;
	uint32_t id = 0;
	uint8_t vent = 0; ///< volcanoes: 1 + index in hd::VENTS

	size_t size(size_t group) const;
};

/// A missing animation has no frames. withMovement: heroes and boats, whose westward groups are mirrored
Animation & animation(const AnimationPath & path, bool withMovement = false);

/// Owner of the flag colored pixels (0..7: player), and special handling of water around some objects
enum
{
	FLAG_NEUTRAL = -1,
	FLAG_NONE = -2, ///< no flag
	FLAG_SEA = -3, ///< no flag, water around the object becomes foam
	FLAG_RIVER = -4 ///< no flag, water of the object gets the river color
};

struct Picture
{
	hd::Img img; ///< w == 0: empty
	Point full;
	bool mirrored = false; ///< horizontally
};

/// Returns the image from the atlas, without shadow
const Picture & picture(const Animation & animation, size_t group, size_t frame, int flag);
const Picture & picture(const ImagePath & path);

/// Returns the number of the depth shape (for hd::Spr), based on the tiles the object blocks. Without object (hero or boat)
/// only the middle column is occupied
int shapeOf(Animation & animation, size_t group, const ObjectTemplate * object);

/// Cuts out the object without shadow, colors it and adds it to the atlas; w == 0: empty. solid: receives the solid pixels
/// (battles) and adds a rim around the image for outlines. soft: keep the transparency of the image
hd::Img cutOut(Frame & f, int flag, int vent, bool soft = false, std::vector<uint8_t> * solid = nullptr);

/// Pixel with transparency and shadows as in the original graphics, premultiplied by alpha
uint32_t softPixel(const Frame & f, size_t i);

/// Logs each distinct message once
void logOnce(const std::string & text);

}
