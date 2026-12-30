/*
 * IImage.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "lib/filesystem/ResourcePath.h"

class PlayerColor;
class Rect;
class Point;
class ColorRGBA;

struct SDL_Surface;
struct SDL_Palette;
struct SDL_Renderer;
class ColorFilter;
class ISharedImage;

/// Defines which blit method will be selected when image is used for rendering
/// Mirroring applied while an image is drawn, so that a mirrored image needs no mirrored copy.
/// Named after the axis the pixels move along, unlike ISharedImage::horizontalFlip() which is
/// named after the axis it mirrors about.
struct ImageFlip
{
	bool x = false; ///< left becomes right
	bool y = false; ///< top becomes bottom

	bool any() const { return x || y; }
};

enum class EImageBlitMode : uint8_t
{
	/// Image has no transparency and can be only used as background
	OPAQUE,

	/// Entire image, without splitting it into layers. For interface and for tiles: edges of upscaled image match those of its neighbours
	COLORKEY,

	/// Sprite without its overlay
	WITH_SHADOW,

	/// Sprite with overlay (selection highlight or player flag), color of which is set separately
	WITH_SHADOW_AND_OVERLAY,

	/// Single layer of a sprite, to draw layers of many sprites one after another
	ONLY_BODY,
	ONLY_SHADOW,
	ONLY_OVERLAY,

	/// Grayscale body, for special effects in combat. Internal use only
	GRAYSCALE_BODY,
};

/// Interface images are drawn as a whole, sprites consist of separate body, shadow and overlay
inline bool isSpriteMode(EImageBlitMode mode)
{
	return mode != EImageBlitMode::OPAQUE && mode != EImageBlitMode::COLORKEY;
}

enum class EScalingAlgorithm : int8_t
{
	NEAREST,
	BILINEAR,
	XBRZ_OPAQUE, // xbrz, image edges are considered to have same color as pixel inside image. Only for integer scaling
	XBRZ_ALPHA // xbrz, image edges are considered to be transparent. Only for integer scaling
};

/// Base class for images for use in client code.
/// This class represents current state of image, with potential transformations applied, such as player coloring
class IImage
{
public:
	//draws image on surface "where" at position
	virtual void draw(SDL_Surface * where, const Point & pos, const Rect * src, int scalingFactor) const = 0;

	virtual void scaleTo(const Point & size, EScalingAlgorithm algorithm) = 0;

	virtual void exportBitmap(const boost::filesystem::path & path) const = 0;

	//Change palette to specific player
	virtual void playerColored(const PlayerColor & player) = 0;

	//test transparency of specific pixel
	virtual bool isTransparent(const Point & coords) const = 0;

	virtual Rect contentRect() const = 0;

	virtual Point dimensions() const = 0;
	int width() const;
	int height() const;

	//only indexed bitmaps, 16 colors maximum
	virtual void shiftPalette(uint32_t firstColorID, uint32_t colorsToMove, uint32_t distanceToMove) = 0;
	virtual void adjustPalette(const ColorFilter & shifter, uint32_t colorsToSkipMask) = 0;

	virtual void setAlpha(uint8_t value) = 0;

	virtual void setOverlayColor(const ColorRGBA & color) = 0;
	virtual void setEffectColor(const ColorRGBA & color) = 0;

	/// Like draw(), but onto the renderer's current target. False when there is no texture yet.
	virtual bool drawTexture(SDL_Renderer * renderer, const Point & pos, const Rect * src, int scalingFactor) const = 0;

	virtual ~IImage() = default;
};

/// Base class for image data, mostly for internal use
/// Represents unmodified pixel data, usually loaded from file
/// This image can be shared between multiple image handlers (IImage instances)
class ISharedImage
{
public:
	virtual Point dimensions() const = 0;
	virtual void exportBitmap(const boost::filesystem::path & path, SDL_Palette * palette) const = 0;
	virtual bool isTransparent(const Point & coords) const = 0;
	virtual Rect contentRect() const = 0;

	virtual void scaledDraw(SDL_Surface * where, SDL_Palette * palette, const Point & scaling, const Point & dest, const Rect * src, const ColorRGBA & colorMultiplier, uint8_t alpha, EImageBlitMode mode) const = 0;
	virtual void draw(SDL_Surface * where, SDL_Palette * palette, const Point & dest, const Rect * src, const ColorRGBA & colorMultiplier, uint8_t alpha, EImageBlitMode mode) const = 0;

	/// Returns true if this image is still loading and can't be used
	virtual bool isLoading() const = 0;

	/// Estimated memory footprint, for cache accounting
	virtual size_t bytesUsed() const = 0;

	/// When disabled upscaling needs to be done in sync (e.g. because there is no 1x base image)
	virtual void setAsyncUpscale(bool on) = 0;

	/// Allows freeing the pixels once they are uploaded to a texture. Only for images that can be generated again
	virtual void allowPixelRelease() const = 0;
	/// Frees the texture made for the given palette (null for an image without palette) if the image still has its pixels
	virtual void releaseTexture(const SDL_Palette * palette) const = 0;

	virtual ~ISharedImage() = default;

	virtual const SDL_Palette * getPalette() const = 0;

	[[nodiscard]] virtual std::shared_ptr<const ISharedImage> horizontalFlip() const = 0;
	[[nodiscard]] virtual std::shared_ptr<const ISharedImage> verticalFlip() const = 0;
	/// With async set, upscaling runs on a worker thread unless disabled by setAsyncUpscale() or settings
	[[nodiscard]] virtual std::shared_ptr<const ISharedImage> scaleInteger(int factor, SDL_Palette * palette, EImageBlitMode blitMode, bool async) const = 0;
	[[nodiscard]] virtual std::shared_ptr<const ISharedImage> scaleTo(const Point & size, SDL_Palette * palette) const = 0;

	/// Same as draw(), but onto the renderer's current target. False if no texture is available.
	virtual bool drawTexture(SDL_Renderer * renderer, SDL_Palette * palette, const Point & dest, const Rect * src, const ColorRGBA & colorMultiplier, uint8_t alpha, EImageBlitMode mode, const ImageFlip & flip) const = 0;
	virtual bool scaledDrawTexture(SDL_Renderer * renderer, SDL_Palette * palette, const Point & scaleTo, const Point & dest, const Rect * src, const ColorRGBA & colorMultiplier, uint8_t alpha, EImageBlitMode mode, const ImageFlip & flip) const = 0;

};
