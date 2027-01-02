/*
 * ScreenHandler.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#pragma once

#include "lib/CConfigHandler.h"
#include "lib/Point.h"
#include "IScreenHandler.h"

struct SDL_Texture;
struct SDL_Window;
struct SDL_Renderer;
struct SDL_Surface;
struct SDL_GLContextState;

enum class EUpscalingFilter
{
	AUTO, // used only for loading from config, replaced with autoselected value on init
	NONE,
	//BILINEAR, // TODO?
	//BICUBIC, // TODO?
	XBRZ_2,
	XBRZ_2_RCAS, // xBRZ followed by an FSR RCAS sharpen pass, done in software on the same buffer
	XBRZ_3,
	XBRZ_3_RCAS,
	XBRZ_4,
	XBRZ_4_RCAS,
	// NOTE: xbrz also provides x5 and x6 filters, but those would require high-end gaming PC's due to huge memory usage with no visible gain
};

/// This class is responsible for management of game window and its main rendering surface
class ScreenHandler final : public IScreenHandler
{
	SDL_Window * mainWindow = nullptr;
	SDL_Texture * screenTexture = nullptr;

	/// Render target every window draws into while the GPU path is active. Replaces
	/// uploading `screen` each frame; `screen` stays allocated for screenshots and sizing.
	SDL_Texture * screenTarget = nullptr;

	/// Render targets composited under screenTexture, in GpuRenderLayer order
	std::array<SDL_Texture *, static_cast<size_t>(GpuRenderLayer::COUNT)> layerTextures = {};

	/// What presentFromCanvas() registered per layer: regions of an offscreen canvas drawn while
	/// the frame is composed, in place of that layer's own content. Kept across frames, like the
	/// layer textures themselves.
	struct PresentedCanvas
	{
		SDL_Texture * source = nullptr;
		std::vector<PresentedRegion> regions;
	};
	std::array<PresentedCanvas, static_cast<size_t>(GpuRenderLayer::COUNT)> presentedCanvases;

	/// Whether a layer currently holds content that should be composited
	std::array<bool, static_cast<size_t>(GpuRenderLayer::COUNT)> layerActive = {};

	/// Bitmask of layers whose owner is gone. Written from any thread, drained at the start
	/// of the next frame, which is where the layer may actually be cleared.
	std::atomic<uint32_t> layerReleasedMask{0};
	SDL_Surface * screen = nullptr;

	/// Textures registered by presentTexture(), per layer. The OpenGL texture is not owned, only its SDL wrapper
	struct PresentedTexture
	{
		SDL_Texture * wrapper = nullptr;
		uint32_t texture = 0;
		std::shared_ptr<void> surface; ///< macOS, see copyTexture()
		Point size;
		Rect target;
		bool shown = false;
	};
	std::array<PresentedTexture, static_cast<size_t>(GpuRenderLayer::COUNT)> presentedTextures;

	SDL_GLContextState * rendererContext = nullptr;
	SDL_GLContextState * sharedContext = nullptr;
	bool sharedContextFailed = false;
	bool usesMetal = false; ///< No context, the OpenGL functions are implemented with Metal. Only on Apple devices

#ifdef VCMI_APPLE
	/// Copies a texture to that of the SDL renderer, which can't share it. False on failure
	bool copyTexture(uint32_t texture, PresentedTexture & presented);
#endif
	void destroyPresentedTexture(PresentedTexture & presented);
	void destroyPresentedTextures();

	/// Window size the buffers above were built for. SDL applies window changes
	/// asynchronously, so it can differ from the window we are actually drawing into.
	Point buffersRenderResolution;

	/// Raised whenever the graphics device discards contents of render targets
	uint32_t canvasGeneration = 0;

	EUpscalingFilter upscalingFilter = EUpscalingFilter::AUTO;
	ColorScheme colorScheme = ColorScheme::NONE;

	/// False when the driver rasterizes on the CPU, where routing draws through render
	/// targets is slower than blitting surfaces
	bool gpuRenderingSupported = false;

	/// Dimensions of target surfaces/textures, this value is what game logic views as screen size
	Point getPreferredLogicalResolution() const;

	/// Dimensions of output window, if different from logicalResolution SDL will perform scaling
	/// This value is what player views as window size
	Point getPreferredWindowResolution() const;

	EDisplayMode getPreferredWindowMode() const;

	/// Returns index of display on which window should be created
	int getPreferredDisplayIndex() const;

	/// Returns name of rendering driver preferred by player or empty string if no preference
	std::string getPreferredRenderingDriver() const;

	/// Creates SDL window with specified parameters
	SDL_Window * createWindowImpl(Point dimensions, uint64_t flags, bool center);

	/// Creates SDL window using OS-specific settings & user-specific config
	SDL_Window * createWindow();

	/// Manages window and SDL renderer
	void initializeWindow();
	void destroyWindow();

	/// Manages surfaces & textures used for
	void initializeScreenBuffers();

	/// Creates the layer render targets
	void initializeLayerTextures(const Point & logicalSize);

	/// Clears one layer to its initial state; the bottom layer is opaque, the rest transparent
	void clearLayer(size_t index);

	/// Draws the layers and the screen target into the current render target, without cursor
	void composeFrame() const;
	void destroyScreenBuffers();

	/// Updates state (e.g. position) of game window after resolution/fullscreen change
	void updateWindowState();

	/// Initializes or reiniitalizes all screen state
	void recreateWindowAndScreenBuffers();

	/// Performs validation of settings and updates them to valid values if necessary
	void validateSettings();

	EUpscalingFilter loadUpscalingFilter() const;

	void selectDownscalingFilter();
	void selectUpscalingFilter();
public:

	/// Creates and initializes screen, window and SDL state
	ScreenHandler();
	~ScreenHandler();

	/// Updates and potentially recreates target screen to match selected fullscreen status
	bool onScreenResize(bool keepWindowResolution) final;
	void onRenderDeviceReset(bool texturesLost) final;

	/// Fills screen with black color, erasing any existing content
	void clearScreen() final;

	/// Dimensions of render output, usually same as window size except for high-DPI screens on macOS / iOS
	Point getRenderResolution() const final;

	/// Window has focus
	bool hasFocus() final;

	Point getLogicalResolution() const final;

	int getScalingFactor() const final;

	bool isSharpeningEnabled() const final;

	float getSharpeningStrength() const final;

	int getInterfaceScalingPercentage() const final;

	Canvas getScreenCanvas() const final;

	bool isGpuRenderingEnabled() const final;
	Canvas getLayerCanvas(GpuRenderLayer layer) final;
	Canvas getCanvasOver(GpuRenderLayer layer) final;
	void releaseLayer(GpuRenderLayer layer) final;
	void clearReleasedLayers() final;
	Canvas createOffscreenCanvas(const Point & size) const final;
	uint32_t offscreenCanvasGeneration() const final { return canvasGeneration; }
	int maxOffscreenCanvasSize() const final;
	void flushRenderCommands() final;
	void presentFromCanvas(GpuRenderLayer layer, const Canvas & source, const std::vector<PresentedRegion> & regions) final;
	void clearPresentedCanvas(GpuRenderLayer layer) final;
	bool enterGl() final;
	void leaveGl() final;
	void * glFunction(const char * name) const final;
	void presentTexture(GpuRenderLayer layer, uint32_t texture, const Point & size, const Rect & target) final;
	void updateScreenTexture() final;
	void presentScreenTexture() final;

	std::vector<Point> getSupportedResolutions() const final;
	std::vector<Point> getSupportedResolutions(int displayIndex) const;
	std::tuple<int, int> getSupportedScalingRange() const final;
	Rect convertLogicalPointsToWindow(const Rect & input) const final;

	void screenShot() const final;

	void setColorScheme(ColorScheme filter) final;

	void setTaskbarProgress(TaskbarProgress state, float value) final;

	void flashWindowIfUnfocused() final;
};
