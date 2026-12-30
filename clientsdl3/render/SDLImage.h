/*
 * SDLImage.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "IImage.h"
#include "lib/Point.h"

#include <functional>

class JsonNode;

class CDefFile;

struct SDL_Surface;
struct SDL_Palette;
struct SDL_Texture;
struct SDL_Renderer;

/*
 * Wrapper around SDL_Surface
 */
class SDLImageShared final : public ISharedImage, public std::enable_shared_from_this<SDLImageShared>, boost::noncopyable
{
	//Surface without empty borders. Freed by getTexture() once uploaded, if allowPixelRelease() was called
	mutable SDL_Surface * surf = nullptr;

	//size of left and top borders
	Point margins;
	//total size including borders
	Point fullSize;
	std::string sourceName = "generated image";

	std::atomic_bool upscalingInProgress = false;
	bool asyncUpscale = true;

	/// Set when the source surface already holds color multiplied by its alpha, as compositing
	/// onto a transparent surface leaves it - such a texture must not be multiplied a second time
	bool premultipliedAlpha = false;

	/// Set for a black image with 8-bit pixels that hold alpha. It has a palette of its own, palettes passed to draws are ignored
	bool shadowMask = false;

	/// GPU copy of surf drawn with one palette. The palette is changed in place (recoloring, overlay pulses, ...),
	/// so its pointer stays the same - a stale build is detected by SDL_Palette::version instead
	struct PaletteTexture
	{
		SDL_Texture * texture;
		SDL_Palette * palette; ///< null for an image without palette
		uint32_t paletteVersion;
		uint32_t generation; ///< generation of the renderer the texture belongs to
	};

	/// Images shared by several layers are drawn with a palette for each of them
	static constexpr size_t MAX_TEXTURES = 4;

	/// Built on first use by getTexture(), least recently used first. Rendering thread only
	mutable std::vector<PaletteTexture> textures;
	/// Number of textures, for bytesUsed() which runs on other threads
	mutable std::atomic<size_t> textureCount = 0;
	mutable std::atomic<size_t> textureBytesPerPixel = 4;

	mutable std::atomic_bool pixelReleaseAllowed = false;
	/// Set once the pixels were freed, after which the texture is the only copy of the image
	mutable std::atomic_bool pixelsReleased = false;
	/// Size of the freed surface
	mutable Point releasedPixelSize;
	/// Guards freeing of the surface against bytesUsed(), which runs on other threads
	mutable std::mutex pixelMutex;

	/// Size of the image without empty borders, also known after its pixels were freed
	Point pixelSize() const;

	/// True if colors of the image come from the palette passed to a draw
	bool usesPaletteOfDraw() const;

	using SurfaceView = std::unique_ptr<SDL_Surface, void(*)(SDL_Surface *)>;

	/// Surface over the pixels of this image, with the given palette or the original one if null. Nothing is copied. Null for an empty image
	/// The image is used through it instead of changing its own surface, which other threads may read at the same time
	SurfaceView createView(SDL_Palette * palette) const;

	/// Frees the texture unless the renderer that owned it is already gone
	static void destroyTexture(const PaletteTexture & entry);
	/// Frees all textures
	void dropTexture() const;


	void optimizeSurface();

	/// Runs the generator on the part of the image that has pixels. The result equals running it on the whole surface padded to a multiple of 4 rows
	std::shared_ptr<SDLImageShared> generateCropped(const std::function<SDL_Surface *(SDL_Surface *)> & generate, int border, double shearX) const;

public:
	//Load image from def file
	SDLImageShared(const CDefFile * data, const AnimationPath & filename, size_t frame, size_t group = 0);
	//Load from bitmap file
	SDLImageShared(const ImagePath & filename, bool optimizeImage=true);
	//Create using existing surface, extraRef will increase refcount on SDL_Surface
	SDLImageShared(SDL_Surface * from, bool premultipliedAlpha = false);
	~SDLImageShared();

	/// Creates image at specified scaling factor from source image
	static std::shared_ptr<SDLImageShared> createScaled(const SDLImageShared * from, SDL_Surface * source, int integerScaleFactor, EScalingAlgorithm algorithm, bool async);

	void scaledDraw(SDL_Surface * where, SDL_Palette * palette, const Point & scaling, const Point & dest, const Rect * src, const ColorRGBA & colorMultiplier, uint8_t alpha, EImageBlitMode mode) const override;
	void draw(SDL_Surface * where, SDL_Palette * palette, const Point & dest, const Rect * src, const ColorRGBA & colorMultiplier, uint8_t alpha, EImageBlitMode mode) const override;
	bool drawTexture(SDL_Renderer * renderer, SDL_Palette * palette, const Point & dest, const Rect * src, const ColorRGBA & colorMultiplier, uint8_t alpha, EImageBlitMode mode, const ImageFlip & flip) const override;
	bool scaledDrawTexture(SDL_Renderer * renderer, SDL_Palette * palette, const Point & scaleTo, const Point & dest, const Rect * src, const ColorRGBA & colorMultiplier, uint8_t alpha, EImageBlitMode mode, const ImageFlip & flip) const override;

	/// Returns a GPU texture holding this image, or nullptr if one cannot be created.
	/// Owned by this image; never destroy the returned pointer.
	SDL_Texture * getTexture(SDL_Palette * palette) const;

	void exportBitmap(const boost::filesystem::path & path, SDL_Palette * palette) const override;
	Point dimensions() const override;
	bool isTransparent(const Point & coords) const override;
	Rect contentRect() const override;

	bool isLoading() const override;
	size_t bytesUsed() const override;
	void setAsyncUpscale(bool on) override;
	bool getAsyncUpscale() const override;
	void allowPixelRelease() const override;
	bool isLost() const override;
	void releaseTexture(SDL_Palette * palette) const override;

	const SDL_Palette * getPalette() const override;

	[[nodiscard]] std::shared_ptr<const ISharedImage> horizontalFlip() const override;
	[[nodiscard]] std::shared_ptr<const ISharedImage> verticalFlip() const override;
	[[nodiscard]] std::shared_ptr<const ISharedImage> scaleInteger(int factor, SDL_Palette * palette, EImageBlitMode blitMode, bool async) const override;
	[[nodiscard]] std::shared_ptr<const ISharedImage> scaleTo(const Point & size, SDL_Palette * palette) const override;
	[[nodiscard]] std::shared_ptr<const ISharedImage> extractShadow(SDL_Palette * palette) const override;

	std::shared_ptr<SDLImageShared> drawShadow(bool doSheer) const;
	std::shared_ptr<SDLImageShared> drawOutline(const ColorRGBA & color, int thickness) const;

	void setMargins(const Point & newMargins);
	void setFullSize(const Point & newSize);

	friend class SDLImageLoader;
};
