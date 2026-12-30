/*
 * ScalableImage.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "IImage.h"
#include "render/ICacheableAsset.h"
#include "render/ImageLocator.h"
#include "render/Colors.h"

#include "lib/Color.h"

#include <boost/container/static_vector.hpp>

struct SDL_Palette;

class ScalableImageInstance;

/// Layers of an image in its original size. Shadow and overlay may be null
struct ImageLayers
{
	std::shared_ptr<ISharedImage> body;
	std::shared_ptr<ISharedImage> shadow = nullptr;
	std::shared_ptr<ISharedImage> overlay = nullptr;
};

struct ScalableImageParameters : boost::noncopyable
{
	const EImageBlitMode blitMode;

	/// Changed colors of the body. Null if they are not changed, so that all such instances share one texture
	SDL_Palette * palette = nullptr;

	ColorRGBA overlayColorMultiplier = Colors::WHITE_TRUE;
	ColorRGBA effectColorMultiplier = Colors::TRANSPARENCY;

	PlayerColor player = PlayerColor::CANNOT_DETERMINE;
	uint8_t alphaValue = 255;

	bool flipVertical = false;
	bool flipHorizontal = false;

	/// Original palette is null if image is not indexed. In this case its colors can not be changed
	ScalableImageParameters(const SDL_Palette * originalPalette, EImageBlitMode blitMode);
	~ScalableImageParameters();

	void shiftPalette(uint32_t firstColorID, uint32_t colorsToMove, uint32_t distanceToMove);
	void recolorForPlayer(PlayerColor player);
	void adjustPalette(const ColorFilter & shifter, uint32_t colorsToSkipMask);

private:
	const SDL_Palette * originalPalette;

	/// Creates palette, unless image has none. Returns whether palette exists
	bool createPalette();
};

/// Image shared by everything that draws the same source, no matter in which mode. Layers are loaded and upscaled when first needed
class ScalableImageShared final : public ICacheableAsset, public std::enable_shared_from_this<ScalableImageShared>, boost::noncopyable
{
	static constexpr int scalingSize = 5; // 0-4 range. TODO: switch to 1-4 since there is no '0' scaling

	using ImageType = std::shared_ptr<const ISharedImage>;

	/// Separately loaded parts of an image
	enum Layer : uint8_t
	{
		/// Can be of a lower scale if upscaleShadows is not set
		SHADOW,
		BODY,
		/// Grayscale version of body, for special effects in combat (e.g clone / petrify / berserk)
		GRAYSCALE,
		/// Player color or selection highlight
		OVERLAY,
		/// Body in color of the first player, followed by bodies of other players and of neutral one
		PLAYER_COLORED,
		LAYERS_COUNT = PLAYER_COLORED + PlayerColor::PLAYER_LIMIT_I + 1
	};

	/// All layers in a single scale
	struct ScaledImage
	{
		/// Null if image has no such layer
		std::array<ImageType, LAYERS_COUNT> layers;
		/// Not a bitset, since layers can be loaded in parallel
		std::array<bool, LAYERS_COUNT> isLoaded = {};
	};

	struct DrawnLayer
	{
		Layer layer;
		ColorRGBA color;
		uint8_t alpha;
	};
	using DrawnLayers = boost::container::static_vector<DrawnLayer, 4>;

	/// Layers in the original size, from which all others are generated
	const ImageLayers source;

	/// 1x-4x images
	std::array<ScaledImage, scalingSize> scaled;

	/// Locator of this image, for loading additional (e.g. upscaled) images
	const SharedImageLocator locator;

	/// If set, releaseMemory() keeps everything
	bool permanent = false;

	/// Generation of the renderer that textures of upscaled variants belong to
	uint32_t rendererGeneration;

	/// If not set, shadows are kept in their original size and stretched when drawn
	const bool upscaleShadows;

	/// Set on first upscaled draw onto a surface (e.g. software rendering), which needs the pixels of upscaled variants. Disables freeing them after upload
	bool keepPixelsInMemory = false;

	/// Drops everything except the source layers
	void dropVariants();

	/// Returns player of a player-colored layer
	static PlayerColor getPlayer(Layer layer);

	/// Returns all layers that are drawn with given parameters, back to front
	static DrawnLayers getDrawnLayers(const ScalableImageParameters & parameters);
	void loadLayers(const DrawnLayers & drawnLayers, int scalingFactor);

	ImageType getLayer(Layer layer, int scalingFactor);
	ImageType generateLayer(Layer layer, int scalingFactor);
	/// Loads the layer from its own file, returns null if there is none
	ImageType loadLayerFile(Layer layer, int scalingFactor) const;

	/// Returns a temporary mirrored copy of the image, for drawing onto a surface
	static ImageType flippedCopy(const ImageType & image, const ImageFlip & flip);

	/// Draws all layers via drawImage(const ImageType &, SDL_Palette *, const Point & size, const DrawnLayer &) -> bool. Returns false if any draw did
	template<typename DrawImage>
	bool drawLayers(int scalingFactor, const ScalableImageParameters & parameters, const DrawImage & drawImage);

public:
	ScalableImageShared(const SharedImageLocator & locator, const ImageLayers & source);

	Point dimensions() const;
	void exportBitmap(const boost::filesystem::path & path, const ScalableImageParameters & parameters) const;
	bool isTransparent(const Point & coords) const;
	Rect contentRect() const;
	void draw(SDL_Surface * where, const Point & dest, const Rect * src, const ScalableImageParameters & parameters, int scalingFactor);
	bool drawTexture(SDL_Renderer * renderer, const Point & dest, const Rect * src, const ScalableImageParameters & parameters, int scalingFactor);

	const SDL_Palette * getPalette() const;

	/// Estimated memory footprint, for cache accounting
	size_t bytesUsed() const override;
	void releaseMemory() override;

	/// Frees textures made for the given palette
	void releaseTextures(const SDL_Palette * palette) const;

	/// Makes the image keep all its variants when cache drops it
	void setPermanent();

	std::shared_ptr<ScalableImageInstance> createImageReference(EImageBlitMode mode);

	/// Starts loading of layers that are drawn with given parameters. Without it they are loaded on first draw
	void prepareLayers(const ScalableImageParameters & parameters);
};

class ScalableImageInstance final : public IImage
{
	friend class ScalableImageShared;

	std::shared_ptr<ScalableImageShared> image;
	/// Replacement made by scaleTo()
	std::shared_ptr<IImage> scaledImage;

	ScalableImageParameters parameters;

public:
	ScalableImageInstance(const std::shared_ptr<ScalableImageShared> & image, EImageBlitMode blitMode);
	~ScalableImageInstance();

	void scaleTo(const Point & size, EScalingAlgorithm algorithm) override;
	void exportBitmap(const boost::filesystem::path & path) const override;
	bool isTransparent(const Point & coords) const override;
	Rect contentRect() const override;
	Point dimensions() const override;
	void setAlpha(uint8_t value) override;
	void draw(SDL_Surface * where, const Point & pos, const Rect * src, int scalingFactor) const override;
	bool drawTexture(SDL_Renderer * renderer, const Point & pos, const Rect * src, int scalingFactor) const override;
	void setOverlayColor(const ColorRGBA & color) override;
	void setEffectColor(const ColorRGBA & color) override;
	void playerColored(const PlayerColor & player) override;
	void shiftPalette(uint32_t firstColorID, uint32_t colorsToMove, uint32_t distanceToMove) override;
	void adjustPalette(const ColorFilter & shifter, uint32_t colorsToSkipMask) override;

	void horizontalFlip();
	void verticalFlip();
};

