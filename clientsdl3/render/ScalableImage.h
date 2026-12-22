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

/// Whether given mode draws body, shadow or overlay layer of an image
bool blitModeHasBody(EImageBlitMode mode);
bool blitModeHasShadow(EImageBlitMode mode);
bool blitModeHasOverlay(EImageBlitMode mode);
/// Mode in which an image shared by instances of given mode is loaded: interface images have only body, sprites have all layers
EImageBlitMode sharedImageMode(EImageBlitMode mode);

/// Separately drawn parts of an image at 1x scale. Shadow and overlay may be null
struct ImageLayers
{
	std::shared_ptr<const ISharedImage> body;
	std::shared_ptr<const ISharedImage> shadow;
	std::shared_ptr<const ISharedImage> overlay;
};

struct ScalableImageParameters : boost::noncopyable
{
	SDL_Palette * palette = nullptr;

	ColorRGBA colorMultiplier = Colors::WHITE_TRUE;
	ColorRGBA ovelayColorMultiplier = Colors::WHITE_TRUE;
	ColorRGBA effectColorMultiplier = Colors::TRANSPARENCY;

	PlayerColor player = PlayerColor::CANNOT_DETERMINE;
	EImageBlitMode blitMode;
	uint8_t alphaValue = 255;

	bool flipVertical = false;
	bool flipHorizontal = false;

	ScalableImageParameters(const SDL_Palette * originalPalette, EImageBlitMode blitMode);
	~ScalableImageParameters();

	void shiftPalette(const SDL_Palette * originalPalette, uint32_t firstColorID, uint32_t colorsToMove, uint32_t distanceToMove);
	void playerColored(PlayerColor player);
	void preparePalette(const SDL_Palette * originalPalette, EImageBlitMode blitMode);
	void adjustPalette(const SDL_Palette * originalPalette, EImageBlitMode blitMode, const ColorFilter & shifter, uint32_t colorsToSkipMask);
};

class ScalableImageShared final : public ICacheableAsset, public std::enable_shared_from_this<ScalableImageShared>, boost::noncopyable
{
	static constexpr int scalingSize = 5; // 0-4 range. TODO: switch to 1-4 since there is no '0' scaling
	static constexpr int maxFlips = 4;

	using ImageType = std::shared_ptr<const ISharedImage>;
	using FlippedImages = std::array<ImageType, maxFlips>;
	using PlayerColoredImages = std::array<ImageType, PlayerColor::PLAYER_LIMIT_I + 1>; // all valid colors+neutral

	struct ScaledImage
	{
		/// Upscaled shadow of our image, may be null
		FlippedImages shadow;

		/// Upscaled main part of our image, may be null
		FlippedImages body;

		/// Upscaled overlay (player color, selection highlight) of our image, may be null
		FlippedImages overlay;

		/// Upscaled grayscale version of body, for special effects in combat (e.g clone / petrify / berserk)
		FlippedImages bodyGrayscale;

		/// player-colored images of this particular scale, mostly for UI. These are never flipped in h3
		PlayerColoredImages playerColored;
	};

	/// 1x-4x images. body for 1x scaling is guaranteed to be loaded, shadow and overlay for 1x come from the same file
	std::array<ScaledImage, scalingSize> scaled;

	/// Locator of this image, for loading additional (e.g. upscaled) images
	const SharedImageLocator locator;

	/// Set by releaseMemory() for every player color slot (1 + player, 0 for no player) and for the effect image.
	/// A draw clears and rebuilds only the slots it needs, standing in with the stretched 1x image until that finishes.
	static constexpr size_t effectSlot = PlayerColor::PLAYER_LIMIT_I + 2;
	std::bitset<effectSlot + 1> releasedVariants;

	/// If set, releaseMemory() keeps everything
	bool permanent = false;

	/// Layers that instances of this image draw. Only these are upscaled
	bool bodyRequested = false;
	bool shadowRequested = false;
	bool overlayRequested = false;

	std::shared_ptr<const ISharedImage> loadOrGenerateImage(EImageBlitMode mode, int8_t scalingFactor, PlayerColor color, ImageType upscalingSource) const;

	/// Picks the variant matching the requested flips, generating it on first use
	static const ImageType & selectFlipped(FlippedImages & images, const ScalableImageParameters & parameters);

	/// Walks the composed layers back to front: drawScaled while an upscale is pending, drawNative
	/// otherwise. Both take (const ImageType &, SDL_Palette *, const ColorRGBA &, uint8_t, const ImageFlip &) -> bool, conjoined.
	template<typename DrawScaled, typename DrawNative>
	bool forEachLayer(int scalingFactor, const ScalableImageParameters & parameters, bool mirrorWhileDrawing, const DrawScaled & drawScaled, const DrawNative & drawNative);

	/// True while any variant needed for this draw is still being upscaled, in which case
	/// only the 1x image may be used
	bool anyVariantLoading(int scalingFactor, const ScalableImageParameters & parameters) const;

	void loadScaledImages(int8_t scalingFactor, PlayerColor color);

public:
	ScalableImageShared(const SharedImageLocator & locator, const ImageLayers & layers);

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

	/// Makes the image keep all its variants when cache drops it
	void setPermanent();

	/// Makes this image prepare layers that are drawn in given mode
	void requestLayers(EImageBlitMode mode);
	std::shared_ptr<ScalableImageInstance> createImageReference(EImageBlitMode mode);

	void prepareEffectImage();
	void preparePlayerColoredImage(PlayerColor color);
};

class ScalableImageInstance final : public IImage
{
	friend class ScalableImageShared;

	std::shared_ptr<ScalableImageShared> image;
	std::shared_ptr<CanvasImage> scaledImage;

	ScalableImageParameters parameters;

public:
	ScalableImageInstance(const std::shared_ptr<ScalableImageShared> & image, EImageBlitMode blitMode);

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

