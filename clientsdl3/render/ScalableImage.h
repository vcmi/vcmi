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

struct SDL_Palette;

class ScalableImageInstance;
class CanvasImage;

struct ScalableImageParameters : boost::noncopyable
{
	SDL_Palette * palette = nullptr;

	ColorRGBA colorMultiplier = Colors::WHITE_TRUE;
	ColorRGBA ovelayColorMultiplier = Colors::WHITE_TRUE;
	ColorRGBA effectColorMultiplier = Colors::TRANSPARENCY;

	PlayerColor player = PlayerColor::CANNOT_DETERMINE;
	uint8_t alphaValue = 255;

	bool flipVertical = false;
	bool flipHorizontal = false;

	ScalableImageParameters(const SDL_Palette * originalPalette, EImageBlitMode blitMode);
	~ScalableImageParameters();

	void setShadowTransparency(const SDL_Palette * originalPalette, float factor);
	void shiftPalette(const SDL_Palette * originalPalette, uint32_t firstColorID, uint32_t colorsToMove, uint32_t distanceToMove);
	void playerColored(PlayerColor player);
	void setOverlayColor(const SDL_Palette * originalPalette, const ColorRGBA & color, bool includeShadow);
	void preparePalette(const SDL_Palette * originalPalette, EImageBlitMode blitMode);
	void adjustPalette(const SDL_Palette * originalPalette, EImageBlitMode blitMode, const ColorFilter & shifter, uint32_t colorsToSkipMask);
};

class ScalableImageShared final : public ICacheableAsset, public std::enable_shared_from_this<ScalableImageShared>, boost::noncopyable
{
	static constexpr int scalingSize = 5; // 0-4 range. TODO: switch to 1-4 since there is no '0' scaling

	using ImageType = std::shared_ptr<const ISharedImage>;
	using PlayerColoredImages = std::array<ImageType, PlayerColor::PLAYER_LIMIT_I + 1>; // all valid colors+neutral

	/// Mirrored images are drawn from these by mirroring during the draw
	struct ScaledImage
	{
		/// Shadow of our image, may be null. Can be of a lower scale if upscaleShadows is not set
		ImageType shadow;

		/// Upscaled main part of our image, may be null
		ImageType body;

		/// Upscaled overlay (player color, selection highlight) of our image, may be null
		ImageType overlay;

		/// Upscaled grayscale version of body, for special effects in combat (e.g clone / petrify / berserk)
		ImageType bodyGrayscale;

		/// player-colored images of this particular scale, mostly for UI. These are never flipped in h3
		PlayerColoredImages playerColored;
	};

	/// 1x-4x images. body for 1x scaling is guaranteed to be loaded
	std::array<ScaledImage, scalingSize> scaled;

	/// Locator of this image, for loading additional (e.g. upscaled) images
	const SharedImageLocator locator;

	/// Set by releaseMemory() for every player color slot (1 + player, 0 for no player) and for the effect image.
	/// A draw clears and rebuilds only the slots it needs, standing in with the stretched 1x image until that finishes.
	static constexpr size_t effectSlot = PlayerColor::PLAYER_LIMIT_I + 2;
	std::bitset<effectSlot + 1> releasedVariants;

	/// If set, releaseMemory() keeps everything
	bool permanent = false;

	/// Generation of the renderer that textures of upscaled variants belong to
	uint32_t rendererGeneration;

	/// If not set, shadows are kept in their original size and stretched when drawn
	const bool upscaleShadows;

	/// Set on first upscaled draw onto a surface (e.g. software rendering), which needs the pixels of upscaled variants. Disables freeing them after upload
	bool keepPixelsInMemory = false;

	/// Drops everything except the 1x body. Dropped variants are generated again when drawn
	void dropVariants();

	std::shared_ptr<const ISharedImage> loadOrGenerateImage(EImageBlitMode mode, int8_t scalingFactor, PlayerColor color, ImageType upscalingSource) const;
	std::shared_ptr<const ISharedImage> generateImage(EImageBlitMode mode, int8_t scalingFactor, PlayerColor color, ImageType upscalingSource) const;

	/// Returns a temporary mirrored copy of the image, for drawing onto a surface
	static ImageType flippedCopy(const ImageType & image, const ImageFlip & flip);

	/// Walks the composed layers back to front: drawScaled for images that can be of another scale (the 1x image while an upscale
	/// is pending, shadows), drawNative otherwise. Both take (const ImageType &, const ColorRGBA &, uint8_t, const ImageFlip &) -> bool, conjoined.
	template<typename DrawScaled, typename DrawNative>
	bool forEachLayer(int scalingFactor, const ScalableImageParameters & parameters, const DrawScaled & drawScaled, const DrawNative & drawNative);

	/// True while any variant needed for this draw is still being upscaled, in which case
	/// only the 1x image may be used
	bool anyVariantLoading(int scalingFactor, const ScalableImageParameters & parameters) const;

	void loadScaledImages(int8_t scalingFactor, PlayerColor color);

public:
	ScalableImageShared(const SharedImageLocator & locator, const std::shared_ptr<const ISharedImage> & baseImage);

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

	std::shared_ptr<ScalableImageInstance> createImageReference();

	void prepareEffectImage();
	void preparePlayerColoredImage(PlayerColor color);
};

class ScalableImageInstance final : public IImage
{
	friend class ScalableImageShared;

	std::shared_ptr<ScalableImageShared> image;
	/// Replacement made by scaleTo()
	std::shared_ptr<IImage> scaledImage;

	ScalableImageParameters parameters;
	EImageBlitMode blitMode;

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

