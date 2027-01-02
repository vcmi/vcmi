/*
 * ScreenHandler.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "ScreenHandler.h"
#include "GpuResources.h"

#include "SDL_Extensions.h"

#include "CMT.h"
#include "../events/NotificationHandler.h"
#include "GameEngine.h"
#include "GameInstance.h"
#include "CServerHandler.h"
#include "GameChatHandler.h"
#include "gui/CursorHandler.h"
#include "gui/WindowHandler.h"
#include "Canvas.h"
#include "SDLImage.h"
#include "render/IRenderHandler.h"
#include "hd2d/Hd2d.h"
#ifdef VCMI_APPLE
#	include "../../client/lib/hd2d/apple/GlSurface.h"
#	include "../../client/lib/hd2d/apple/MetalGl.h"
#endif

#include "lib/CConfigHandler.h"
#include "lib/GameConstants.h"
#include "lib/Rect.h"
#include "lib/constants/StringConstants.h"
#include "lib/VCMIDirs.h"
#include "lib/texts/MetaString.h"
#include "lib/texts/TextOperations.h"

#include <vstd/DateUtils.h>

#ifdef VCMI_ANDROID
#include "lib/CAndroidVMHelper.h"
#endif

#ifdef VCMI_IOS
#	include "ios/utils.h"
#endif

#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>

static constexpr Point heroes3Resolution = Point(800, 600);

/// SDL3 identifies displays by opaque ID's while our settings store a plain index
static SDL_DisplayID displayIndexToID(int displayIndex)
{
	int displaysCount = 0;
	SDL_DisplayID * displays = SDL_GetDisplays(&displaysCount);

	SDL_DisplayID result = 0;
	if (displays && displayIndex >= 0 && displayIndex < displaysCount)
		result = displays[displayIndex];

	SDL_free(displays);

	if (result == 0)
		result = SDL_GetPrimaryDisplay();

	return result;
}

[[maybe_unused]] static int displayIDToIndex(SDL_DisplayID displayID)
{
	int displaysCount = 0;
	SDL_DisplayID * displays = SDL_GetDisplays(&displaysCount);

	int result = -1;
	for (int i = 0; displays && i < displaysCount; ++i)
		if (displays[i] == displayID)
			result = i;

	SDL_free(displays);
	return result;
}

std::tuple<int, int> ScreenHandler::getSupportedScalingRange() const
{
	// H3 resolution, any resolution smaller than that is not correctly supported
	static constexpr Point minResolution = heroes3Resolution;
	// arbitrary limit on *downscaling*. Allow some downscaling, if requested by user. Should be generally limited to 100+ for all but few devices
	static constexpr double minimalScaling = 50;

	Point renderResolution = getRenderResolution();
	double reservedAreaWidth = settings["video"]["reservedWidth"].Float();
	Point availableResolution = Point(renderResolution.x * (1 - reservedAreaWidth), renderResolution.y);
	if(renderResolution.x < renderResolution.y) // reserved in portrait mode
		availableResolution = Point(renderResolution.x, renderResolution.y * (1 - reservedAreaWidth));

	double maximalScalingWidth = 100.0 * availableResolution.x / minResolution.x;
	double maximalScalingHeight = 100.0 * availableResolution.y / minResolution.y;
	double maximalScaling = std::min(maximalScalingWidth, maximalScalingHeight);

	return { minimalScaling, maximalScaling };
}

Rect ScreenHandler::convertLogicalPointsToWindow(const Rect & input) const
{
	SDL_Renderer * renderer = GpuResources::get().renderer();

	// SDL_GetRenderScale no longer reflects the logical presentation in SDL3, so let the
	// renderer convert - interface coordinates have to be in its (upscaled) space first.
	int scaling = getScalingFactor();

	float x0;
	float y0;
	float x1;
	float y1;

	SDL_RenderCoordinatesToWindow(renderer, input.x * scaling, input.y * scaling, &x0, &y0);
	SDL_RenderCoordinatesToWindow(renderer, (input.x + input.w) * scaling, (input.y + input.h) * scaling, &x1, &y1);

	Rect result;
	result.x = x0;
	result.y = y0;
	result.w = x1 - x0;
	result.h = y1 - y0;

	return result;
}

int ScreenHandler::getInterfaceScalingPercentage() const
{
	auto [minimalScaling, maximalScaling] = getSupportedScalingRange();

	int userScaling = settings["video"]["resolution"]["scaling"].Integer();

	if (userScaling == 0) // autodetection
	{
#ifdef VCMI_MOBILE
		// for mobiles - stay at maximum scaling unless we have large screen
		// might be better to check screen DPI / physical dimensions, but way more complex, and may result in different edge cases, e.g. chromebooks / tv's
		int preferredMinimalScaling = 200;
#else
		// for PC - avoid downscaling if possible
		int preferredMinimalScaling = 100;
#endif
		// prefer a little below maximum - to give space for extended UI
		int preferredMaximalScaling = maximalScaling * 10 / 12;
		userScaling = std::max(std::min(maximalScaling, preferredMinimalScaling), preferredMaximalScaling);
	}

	int scaling = std::clamp(userScaling, minimalScaling, maximalScaling);
	return scaling;
}

Point ScreenHandler::getPreferredLogicalResolution() const
{
	Point renderResolution = getRenderResolution();
	double reservedAreaWidth = settings["video"]["reservedWidth"].Float();

	int scaling = getInterfaceScalingPercentage();
	Point availableResolution = Point(renderResolution.x * (1 - reservedAreaWidth), renderResolution.y);
	if(renderResolution.x < renderResolution.y) // reserved in portrait mode
		availableResolution = Point(renderResolution.x, renderResolution.y * (1 - reservedAreaWidth));
	Point logicalResolution = availableResolution * 100.0 / scaling;

	// a window smaller than this in one axis keeps that axis at the limit, while the other
	// still follows the window - so the map gains space instead of the view being refused
	logicalResolution.x = std::max(logicalResolution.x, heroes3Resolution.x);
	logicalResolution.y = std::max(logicalResolution.y, heroes3Resolution.y);

	return logicalResolution;
}

int ScreenHandler::getScalingFactor() const
{
	switch (upscalingFilter)
	{
		case EUpscalingFilter::NONE: return 1;
		case EUpscalingFilter::XBRZ_2:
		case EUpscalingFilter::XBRZ_2_RCAS: return 2;
		case EUpscalingFilter::XBRZ_3:
		case EUpscalingFilter::XBRZ_3_RCAS: return 3;
		case EUpscalingFilter::XBRZ_4:
		case EUpscalingFilter::XBRZ_4_RCAS: return 4;
	}

	throw std::runtime_error("invalid upscaling filter");
}

bool ScreenHandler::isSharpeningEnabled() const
{
	switch (upscalingFilter)
	{
		case EUpscalingFilter::XBRZ_2_RCAS:
		case EUpscalingFilter::XBRZ_3_RCAS:
		case EUpscalingFilter::XBRZ_4_RCAS:
			return true;
		default:
			return false;
	}
}

float ScreenHandler::getSharpeningStrength() const
{
	return settings["video"]["upscalingFilterSharpness"].Float();
}

Point ScreenHandler::getLogicalResolution() const
{
	return Point(screen->w, screen->h) / getScalingFactor();
}

Point ScreenHandler::getRenderResolution() const
{
	SDL_Renderer * renderer = GpuResources::get().renderer();

	assert(renderer != nullptr);

	Point result;
	// not the "current" size - that one reports the letterboxed logical area, not the window
	SDL_GetRenderOutputSize(renderer, &result.x, &result.y);

	return result;
}

Point ScreenHandler::getPreferredWindowResolution() const
{
	if (getPreferredWindowMode() == EDisplayMode::FULLSCREEN)
	{
		SDL_Rect bounds;
		if (SDL_GetDisplayBounds(displayIndexToID(getPreferredDisplayIndex()), &bounds))
			return Point(bounds.w, bounds.h);
	}

	const JsonNode & video = settings["video"];
	int width = video["resolution"]["width"].Integer();
	int height = video["resolution"]["height"].Integer();

	return Point(width, height);
}

int ScreenHandler::getPreferredDisplayIndex() const
{
#ifdef VCMI_MOBILE
	// Assuming no multiple screens on Android / ios?
	return 0;
#else
	if (mainWindow != nullptr)
	{
		int result = displayIDToIndex(SDL_GetDisplayForWindow(mainWindow));
		if (result >= 0)
			return result;
	}

	return settings["video"]["displayIndex"].Integer();
#endif
}

EDisplayMode ScreenHandler::getPreferredWindowMode() const
{
#ifdef VCMI_MOBILE
	// On Android / ios game will always render to screen size
	return EDisplayMode::FULLSCREEN;
#else
	return getDisplayMode();
#endif
}

/// Fills in the metadata SDL3 uses for OS integration (About dialogs, window manager
/// tooltips, crash reporters, etc). Must run before SDL_Init to take effect everywhere.
static void setApplicationMetadata()
{
	const char * appIdentifier = VCMIDirs::appIdentifier().c_str();

	SDL_SetAppMetadata(GameConstants::VCMI_PROJECT_NAME, GameConstants::VCMI_VERSION, appIdentifier);

	auto time = std::time(nullptr);
	std::tm tm = vstd::safeLocalTime(time);
	std::string copyright = "Copyright (C) 2007-" + std::to_string(tm.tm_year + 1900) + " VCMI dev team";
	std::string version = std::string("VCMI ") + GameConstants::VCMI_VERSION;

	SDL_SetAppMetadataProperty(SDL_PROP_APP_METADATA_NAME_STRING, GameConstants::VCMI_PROJECT_NAME);
	SDL_SetAppMetadataProperty(SDL_PROP_APP_METADATA_VERSION_STRING, version.c_str());
	SDL_SetAppMetadataProperty(SDL_PROP_APP_METADATA_IDENTIFIER_STRING, appIdentifier);
	SDL_SetAppMetadataProperty(SDL_PROP_APP_METADATA_CREATOR_STRING, "VCMI Team");
	SDL_SetAppMetadataProperty(SDL_PROP_APP_METADATA_COPYRIGHT_STRING, copyright.c_str());
	SDL_SetAppMetadataProperty(SDL_PROP_APP_METADATA_URL_STRING, "https://vcmi.eu");
	SDL_SetAppMetadataProperty(SDL_PROP_APP_METADATA_TYPE_STRING, "game");
}

ScreenHandler::ScreenHandler()
{
	setApplicationMetadata();

	// NOTE: SDL3 is always per-monitor DPI aware, so the Windows-specific
	// SDL_HINT_WINDOWS_DPI_AWARENESS of SDL2 has no equivalent here
	if(settings["video"]["allowPortrait"].Bool())
		SDL_SetHint(SDL_HINT_ORIENTATIONS, "Portrait PortraitUpsideDown LandscapeLeft LandscapeRight");
	else
		SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");

#ifdef VCMI_IOS
	if(!settings["general"]["ignoreMuteSwitch"].Bool())
		SDL_SetHint(SDL_HINT_AUDIO_CATEGORY, "AVAudioSessionCategoryAmbient");
#endif

	if(!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD))
	{
		logGlobal->error("Something was wrong: %s", SDL_GetError());
		exit(-1);
	}

	const auto & logCallback = [](void * userdata, int category, SDL_LogPriority priority, const char * message)
	{
		logGlobal->debug("SDL(category %d; priority %d) %s", category, priority, message);
	};

	SDL_SetLogOutputFunction(logCallback, nullptr);

#ifdef VCMI_ANDROID
	// manually setting egl pixel format, as a possible solution for sdl2<->android problem
	// https://bugzilla.libsdl.org/show_bug.cgi?id=2291
	SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 5);
	SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 6);
	SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 5);
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
#endif // VCMI_ANDROID

	hd2d::start();
	validateSettings();
	recreateWindowAndScreenBuffers();
}

void ScreenHandler::recreateWindowAndScreenBuffers()
{
	destroyScreenBuffers();

	if(mainWindow == nullptr)
		initializeWindow();
	else
		updateWindowState();

	initializeScreenBuffers();

	// SDL recommends keeping a newly-created window hidden until its renderer is ready, otherwise the native window may be shown and recreated briefly
	if(SDL_GetWindowFlags(mainWindow) & SDL_WINDOW_HIDDEN)
	{
		SDL_ShowWindow(mainWindow);
		SDL_SyncWindow(mainWindow);
	}

	if(!settings["session"]["headless"].Bool() && settings["general"]["notifications"].Bool())
	{
		NotificationHandler::init(mainWindow);
	}
}

#ifndef VCMI_MOBILE
static void setWindowedGeometry(SDL_Window * window, SDL_DisplayID displayID, Point resolution, bool center)
{
	SDL_Rect displayBounds;
	if(!SDL_GetDisplayUsableBounds(displayID, &displayBounds))
	{
		SDL_SetWindowSize(window, resolution.x, resolution.y);
		return;
	}

	int top = 0;
	int left = 0;
	int bottom = 0;
	int right = 0;
	SDL_GetWindowBordersSize(window, &top, &left, &bottom, &right);

	Rect usableBounds(displayBounds.x + left, displayBounds.y + top, std::max(1, displayBounds.w - left - right), std::max(1, displayBounds.h - top - bottom));
	resolution.x = std::clamp(resolution.x, 1, usableBounds.w);
	resolution.y = std::clamp(resolution.y, 1, usableBounds.h);
	SDL_SetWindowSize(window, resolution.x, resolution.y);

	if(center)
	{
		Point position = Rect::createCentered(usableBounds, resolution).topLeft();
		SDL_SetWindowPosition(window, position.x, position.y);
	}
}
#endif

void ScreenHandler::updateWindowState()
{
#ifndef VCMI_MOBILE
	int displayIndex = getPreferredDisplayIndex();

	switch(getPreferredWindowMode())
	{
		case EDisplayMode::FULLSCREEN_EXCLUSIVE:
		{
			// for some reason, VCMI fails to switch from FULLSCREEN to FULLSCREEN_EXCLUSIVE directly
			// Switch to windowed mode first to avoid this bug
			SDL_SetWindowFullscreen(mainWindow, false);

			SDL_DisplayID displayID = displayIndexToID(displayIndex);
			Point resolution = getPreferredWindowResolution();

			SDL_DisplayMode mode;
			if (SDL_GetClosestFullscreenDisplayMode(displayID, resolution.x, resolution.y, 0.0f, false, &mode))
				SDL_SetWindowFullscreenMode(mainWindow, &mode);

			SDL_SetWindowPosition(mainWindow, SDL_WINDOWPOS_UNDEFINED_DISPLAY(displayID), SDL_WINDOWPOS_UNDEFINED_DISPLAY(displayID));
			SDL_SetWindowFullscreen(mainWindow, true);

			break;
		}
		case EDisplayMode::FULLSCREEN:
		{
			SDL_DisplayID displayID = displayIndexToID(displayIndex);
			// a null fullscreen mode means borderless fullscreen at desktop resolution
			SDL_SetWindowFullscreenMode(mainWindow, nullptr);
			SDL_SetWindowPosition(mainWindow, SDL_WINDOWPOS_UNDEFINED_DISPLAY(displayID), SDL_WINDOWPOS_UNDEFINED_DISPLAY(displayID));
			SDL_SetWindowFullscreen(mainWindow, true);
			break;
		}
		case EDisplayMode::WINDOWED:
		{
			Point resolution = getPreferredWindowResolution();
			bool wasFullscreen = SDL_GetWindowFlags(mainWindow) & SDL_WINDOW_FULLSCREEN;
			SDL_DisplayID windowDisplayID = SDL_GetDisplayForWindow(mainWindow);
			if(windowDisplayID == 0)
				windowDisplayID = displayIndexToID(displayIndex);
			SDL_SetWindowFullscreen(mainWindow, false);
			SDL_SetWindowResizable(mainWindow, true);
			if(settings["video"]["windowMaximized"].Bool())
				SDL_MaximizeWindow(mainWindow);
			else
			{
				SDL_RestoreWindow(mainWindow);
				setWindowedGeometry(mainWindow, windowDisplayID, resolution, wasFullscreen);
			}
			break;
		}
	}

	// SDL3 applies these asynchronously on some backends, so the caller would size the
	// screen buffers for the previous window - letterboxing them into the new one
	SDL_SyncWindow(mainWindow);
#endif
}

void ScreenHandler::initializeWindow()
{
	mainWindow = createWindow();

	if(mainWindow == nullptr)
	{
		const char * error = SDL_GetError();
		Point dimensions = getPreferredWindowResolution();

		std::string messagePattern = "Failed to create SDL Window of size %d x %d. Reason: %s";
		std::string message = boost::str(boost::format(messagePattern) % dimensions.x % dimensions.y % error);

		handleFatalError(message, true);
	}

	// window state requested on creation, such as fullscreen, is applied asynchronously on some backends
	SDL_SyncWindow(mainWindow);

	// create first available renderer if no preferred one is set
	std::string preferredDriver = getPreferredRenderingDriver();

	// The 3D rendering shares textures with the renderer. This is impossible with the software renderer, so keep it if the player chose it
	if(hd2d::requested() && preferredDriver != "software")
	{
#ifdef VCMI_APPLE
		GpuResources::get().setRenderer(SDL_CreateRenderer(mainWindow, preferredDriver == "opengl" ? "opengl" : "metal"));
#elif defined(VCMI_MOBILE)
		GpuResources::get().setRenderer(SDL_CreateRenderer(mainWindow, "opengles2"));
#else
		GpuResources::get().setRenderer(SDL_CreateRenderer(mainWindow, "opengl"));
#endif
	}
	if(GpuResources::get().renderer() == nullptr)
		GpuResources::get().setRenderer(SDL_CreateRenderer(mainWindow, preferredDriver.empty() ? nullptr : preferredDriver.c_str()));

	if(GpuResources::get().renderer() == nullptr)
	{
		const char * error = SDL_GetError();
		std::string messagePattern = "Failed to create SDL renderer. Reason: %s";
		std::string message = boost::str(boost::format(messagePattern) % error);
		handleFatalError(message, true);
	}

	SDL_SetRenderVSync(GpuResources::get().renderer(), settings["video"]["vsync"].Bool() ? 1 : SDL_RENDERER_VSYNC_DISABLED);

	selectUpscalingFilter();
	selectDownscalingFilter();

	logGlobal->info("Created renderer %s", SDL_GetRendererName(GpuResources::get().renderer()));
}

EUpscalingFilter ScreenHandler::loadUpscalingFilter() const
{
	static const std::map<std::string, EUpscalingFilter> upscalingFilterTypes =
	{
		{"auto", EUpscalingFilter::AUTO },
		{"none", EUpscalingFilter::NONE },
		{"xbrz2", EUpscalingFilter::XBRZ_2 },
		{"xbrz2rcas", EUpscalingFilter::XBRZ_2_RCAS },
		{"xbrz3", EUpscalingFilter::XBRZ_3 },
		{"xbrz3rcas", EUpscalingFilter::XBRZ_3_RCAS },
		{"xbrz4", EUpscalingFilter::XBRZ_4 },
		{"xbrz4rcas", EUpscalingFilter::XBRZ_4_RCAS }
	};

	auto filterName = settings["video"]["upscalingFilter"].String();
	auto filter = upscalingFilterTypes.count(filterName) ? upscalingFilterTypes.at(filterName) : EUpscalingFilter::AUTO;

	if (filter != EUpscalingFilter::AUTO)
		return filter;

#ifdef VCMI_IOS
	// memory usage of xbrz2 may exceed the limit for iOS apps, so it must be selected explicitly
	return EUpscalingFilter::NONE;
#else
	// else - autoselect
	int systemMemoryMb = SDL_GetSystemRAM();

	if (getInterfaceScalingPercentage() <= 100)
		return EUpscalingFilter::NONE; // running at original resolution or even lower than that - no need for xbrz

	if (systemMemoryMb <= 4096)
		return EUpscalingFilter::NONE; // xbrz2 may use ~1.0 - 1.5 Gb of RAM and has notable CPU cost - avoid on low-spec hardware

	// Only using xbrz2 for autoselection.
	// Higher options may have high system requirements and should be only selected explicitly by player
	return EUpscalingFilter::XBRZ_2;
#endif
}

void ScreenHandler::selectUpscalingFilter()
{
	upscalingFilter	= loadUpscalingFilter();
	logGlobal->debug("Selected upscaling filter %d", static_cast<int>(upscalingFilter));
}

void ScreenHandler::selectDownscalingFilter()
{
	// SDL3 replaced the global SDL_HINT_RENDER_SCALE_QUALITY hint with a per-renderer default
	static const std::map<std::string, SDL_ScaleMode> scaleModes =
	{
		{"nearest", SDL_SCALEMODE_NEAREST },
		{"linear",  SDL_SCALEMODE_LINEAR },
		{"best",    SDL_SCALEMODE_LINEAR }
	};

	auto filterName = settings["video"]["downscalingFilter"].String();
	[[maybe_unused]] auto scaleMode = scaleModes.count(filterName) ? scaleModes.at(filterName) : SDL_SCALEMODE_LINEAR;

	// older versions always use linear
#if SDL_VERSION_ATLEAST(3, 4, 0)
	SDL_SetDefaultTextureScaleMode(GpuResources::get().renderer(), scaleMode);
#endif
	logGlobal->debug("Selected downscaling filter %s", filterName);
}

void ScreenHandler::initializeScreenBuffers()
{
	SDL_Renderer * renderer = GpuResources::get().renderer();

	auto logicalSize = getPreferredLogicalResolution() * getScalingFactor();
	SDL_SetRenderTarget(renderer, nullptr);
	SDL_SetRenderLogicalPresentation(renderer, logicalSize.x, logicalSize.y, SDL_LOGICAL_PRESENTATION_LETTERBOX);

	screen = SDL_CreateSurface(logicalSize.x, logicalSize.y, SDL_PIXELFORMAT_ARGB8888);
	if(nullptr == screen)
	{
		logGlobal->error("Unable to create surface %dx%d with %d bpp: %s", logicalSize.x, logicalSize.y, 32, SDL_GetError());
		throw std::runtime_error("Unable to create surface");
	}
	//No blending for screen itself. Required for proper cursor rendering.
	SDL_SetSurfaceBlendMode(screen, SDL_BLENDMODE_NONE);

	screenTexture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, logicalSize.x, logicalSize.y);

	if(nullptr == screenTexture)
	{
		logGlobal->error("Unable to create screen texture");
		logGlobal->error(SDL_GetError());
		throw std::runtime_error("Unable to create screen texture");
	}

	initializeLayerTextures(logicalSize);
	buffersRenderResolution = getRenderResolution();

	clearScreen();
}

SDL_Window * ScreenHandler::createWindowImpl(Point dimensions, uint64_t flags, bool center)
{
	SDL_DisplayID displayID = displayIndexToID(getPreferredDisplayIndex());
	int positionFlags = center ? SDL_WINDOWPOS_CENTERED_DISPLAY(displayID) : SDL_WINDOWPOS_UNDEFINED_DISPLAY(displayID);

	// unlike SDL2, SDL3 rejects a window of zero size even in fullscreen modes
	if (dimensions.x <= 0 || dimensions.y <= 0)
	{
		SDL_Rect bounds;
		if (SDL_GetDisplayBounds(displayID, &bounds))
			dimensions = Point(bounds.w, bounds.h);
		else
			dimensions = heroes3Resolution;
	}

	SDL_PropertiesID properties = SDL_CreateProperties();
	SDL_SetStringProperty(properties, SDL_PROP_WINDOW_CREATE_TITLE_STRING, GameConstants::VCMI_PROJECT_NAME_VERSIONED);
	SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, dimensions.x);
	SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, dimensions.y);
	SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_X_NUMBER, positionFlags);
	SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_Y_NUMBER, positionFlags);
	SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, flags);

	SDL_Window * result = SDL_CreateWindowWithProperties(properties);
	SDL_DestroyProperties(properties);
	return result;
}

SDL_Window * ScreenHandler::createWindow()
{
#ifndef VCMI_MOBILE
	Point dimensions = getPreferredWindowResolution();

	switch(getPreferredWindowMode())
	{
		case EDisplayMode::FULLSCREEN_EXCLUSIVE:
		{
			SDL_Window * result = createWindowImpl(dimensions, SDL_WINDOW_HIDDEN, false);
			if(result != nullptr)
			{
				SDL_DisplayID displayID = displayIndexToID(getPreferredDisplayIndex());
				SDL_DisplayMode mode;
				if(SDL_GetClosestFullscreenDisplayMode(displayID, dimensions.x, dimensions.y, 0.0f, false, &mode))
					SDL_SetWindowFullscreenMode(result, &mode);

				SDL_SetWindowPosition(result, SDL_WINDOWPOS_UNDEFINED_DISPLAY(displayID), SDL_WINDOWPOS_UNDEFINED_DISPLAY(displayID));
				SDL_SetWindowFullscreen(result, true);
			}
			return result;
		}

		case EDisplayMode::FULLSCREEN:
			// with no fullscreen mode set, SDL_WINDOW_FULLSCREEN is borderless at desktop resolution
			// fullscreen is applied asynchronously on Wayland and until then SDL uses requested size, with 0x0 turning into 1x1 window
			return createWindowImpl(dimensions, SDL_WINDOW_FULLSCREEN, false);

		case EDisplayMode::WINDOWED:
		{
			bool maximized = settings["video"]["windowMaximized"].Bool();
			SDL_Window * result = createWindowImpl(dimensions, SDL_WINDOW_RESIZABLE | (maximized ? SDL_WINDOW_MAXIMIZED : 0), true);
			if(result && !maximized)
				setWindowedGeometry(result, displayIndexToID(getPreferredDisplayIndex()), dimensions, true);
			return result;
		}

		default:
			return nullptr;
	}
#endif

#ifdef VCMI_IOS
	SDL_SetHint(SDL_HINT_IOS_HIDE_HOME_INDICATOR, "1");
	SDL_SetHint(SDL_HINT_RETURN_KEY_HIDES_IME, "1");

	uint64_t windowFlags = SDL_WINDOW_BORDERLESS | SDL_WINDOW_HIGH_PIXEL_DENSITY;
	SDL_Window * result = createWindowImpl(Point(), windowFlags | SDL_WINDOW_METAL, false);

	if(result != nullptr)
		return result;

	logGlobal->warn("Metal unavailable, using OpenGLES");
	return createWindowImpl(Point(), windowFlags, false);
#endif

#ifdef VCMI_ANDROID
	// without the fullscreen flag SDL reports the window as leaving fullscreen once it is
	// created, and its Android backend answers that by showing the system bars again
	return createWindowImpl(Point(), SDL_WINDOW_RESIZABLE | SDL_WINDOW_FULLSCREEN, false);
#endif
}

bool ScreenHandler::onScreenResize(bool keepWindowResolution)
{
	if (keepWindowResolution)
	{
		// SDL reports one window change as up to two events, so the second one asks to rebuild
		// buffers that already match the window - doing so would only flicker
		if (screen != nullptr && getRenderResolution() == buffersRenderResolution)
			return false;

		// the stored resolution is the windowed one, so a fullscreen window must not overwrite it
		if (getPreferredWindowMode() == EDisplayMode::WINDOWED && !(SDL_GetWindowFlags(mainWindow) & SDL_WINDOW_MAXIMIZED))
		{
			auto res = getRenderResolution();

			Settings video = settings.write["video"];
			video["resolution"]["width"].Integer() = res.x;
			video["resolution"]["height"].Integer() = res.y;
		}

		// Only recreate buffers (no window changes!)
		destroyScreenBuffers();
		initializeScreenBuffers();
	}
	else
	{
		// Apply settings change (may resize window / change fullscreen)
		recreateWindowAndScreenBuffers();
	}

	return true;
}

void ScreenHandler::validateSettings()
{
#ifndef VCMI_MOBILE
	{
		int displayIndex = settings["video"]["displayIndex"].Integer();
		int displaysCount = 0;
		SDL_free(SDL_GetDisplays(&displaysCount));

		if (displayIndex >= displaysCount)
		{
			Settings writer = settings.write["video"]["displayIndex"];
			writer->Float() = 0;
		}
	}

	if (getPreferredWindowMode() == EDisplayMode::WINDOWED)
	{
		//we only check that our desired window size fits on screen
		int displayIndex = getPreferredDisplayIndex();
		Point resolution = getPreferredWindowResolution();

		SDL_Rect bounds;
		if(SDL_GetDisplayUsableBounds(displayIndexToID(displayIndex), &bounds) && (resolution.x > bounds.w || resolution.y > bounds.h))
		{
			Settings writer = settings.write["video"]["resolution"];
			writer["width"].Float() = bounds.w;
			writer["height"].Float() = bounds.h;
		}
	}

	if (getPreferredWindowMode() == EDisplayMode::FULLSCREEN_EXCLUSIVE)
	{
		auto legalOptions = getSupportedResolutions();
		Point selectedResolution = getPreferredWindowResolution();

		if(!vstd::contains(legalOptions, selectedResolution))
		{
			// resolution selected for fullscreen mode is not supported by display
			// try to find current display resolution and use it instead as "reasonable default"
			const SDL_DisplayMode * mode = SDL_GetDesktopDisplayMode(displayIndexToID(getPreferredDisplayIndex()));

			if (mode != nullptr)
			{
				Settings writer = settings.write["video"]["resolution"];
				writer["width"].Float() = mode->w;
				writer["height"].Float() = mode->h;
			}
		}
	}
#endif
}

std::string ScreenHandler::getPreferredRenderingDriver() const
{
	std::string result;
	const JsonNode & video = settings["video"];

	int driversCount = SDL_GetNumRenderDrivers();
	std::string preferredDriverName = video["driver"].String();

	logGlobal->info("Found %d render drivers", driversCount);

	for(int it = 0; it < driversCount; it++)
	{
		const char * driver = SDL_GetRenderDriver(it);
		if (driver != nullptr)
		{
			std::string driverName(driver);

			if(!preferredDriverName.empty() && driverName == preferredDriverName)
			{
				result = driverName;
				logGlobal->info("\t%s (active)", driverName);
			}
			else
				logGlobal->info("\t%s", driverName);
		}
		else
			logGlobal->info("\t(error)");
	}
	return result;
}

void ScreenHandler::onRenderDeviceReset(bool texturesLost)
{
	if(texturesLost)
		GpuResources::get().invalidateTextures();
	++canvasGeneration;
	destroyScreenBuffers();
	initializeScreenBuffers();
}

void ScreenHandler::destroyScreenBuffers()
{
	if(nullptr != screen)
	{
		SDL_DestroySurface(screen);
		screen = nullptr;
	}

	if(nullptr != screenTexture)
	{
		SDL_DestroyTexture(screenTexture);
		screenTexture = nullptr;
	}

	if(nullptr != screenTarget)
	{
		SDL_DestroyTexture(screenTarget);
		screenTarget = nullptr;
	}

	for(SDL_Texture *& layer : layerTextures)
	{
		if(nullptr != layer)
		{
			SDL_DestroyTexture(layer);
			layer = nullptr;
		}
	}

	// the layers are gone, so a canvas handed out for one of them would draw nowhere
	gpuRenderingSupported = false;
}

void ScreenHandler::clearLayer(size_t index)
{
	SDL_Renderer * renderer = GpuResources::get().renderer();

	// the bottom layer is what everything else is composited onto, so it stays opaque;
	// the layers above it must start transparent to let it show through
	const bool bottom = index == 0;

	SDL_SetRenderTarget(renderer, layerTextures[index]);
	SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
	SDL_SetRenderDrawColor(renderer, 0, 0, 0, bottom ? 255 : 0);
	SDL_RenderClear(renderer);
}

void ScreenHandler::initializeLayerTextures(const Point & logicalSize)
{
	// whatever was registered referred to canvases sized for the previous resolution
	presentedCanvases = {};
	destroyPresentedTextures();

	SDL_Renderer * renderer = GpuResources::get().renderer();

	// The software driver supports render targets too, but rasterizes them on the CPU -
	// going through textures there is slower than the surface blitting it would replace.
	const std::string driver = SDL_GetRendererName(renderer);
	if(driver == "software")
	{
		logGlobal->info("Software renderer in use - keeping the surface rendering path");
		return;
	}

	// every SDL3 renderer can render to a texture, so unlike SDL2 there is nothing to probe for
	for(size_t i = 0; i < layerTextures.size(); ++i)
	{
		layerTextures[i] = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, logicalSize.x, logicalSize.y);

		if(nullptr == layerTextures[i])
		{
			logGlobal->error("Unable to create render target for GPU layer %d: %s", static_cast<int>(i), SDL_GetError());
			return;
		}

		SDL_SetTextureBlendMode(layerTextures[i], i == 0 ? SDL_BLENDMODE_NONE : SDL_BLENDMODE_BLEND);
		clearLayer(i);
	}

	SDL_SetRenderTarget(renderer, nullptr);

	// the layers are drawn first and the software screen is blended over them, so the screen
	// texture must stop being opaque for them to show through its transparent holes
	SDL_SetTextureBlendMode(screenTexture, SDL_BLENDMODE_BLEND);

	screenTarget = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, logicalSize.x, logicalSize.y);

	if(nullptr == screenTarget)
	{
		logGlobal->error("Unable to create the screen render target: %s", SDL_GetError());
		return;
	}

	// composited over the layers, so it must blend and start out fully transparent
	SDL_SetTextureBlendMode(screenTarget, SDL_BLENDMODE_BLEND);
	SDL_SetRenderTarget(renderer, screenTarget);
	SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
	SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
	SDL_RenderClear(renderer);
	SDL_SetRenderTarget(renderer, nullptr);

	gpuRenderingSupported = true;
	logGlobal->info("GPU rendering enabled, using driver '%s'", driver);
}

void ScreenHandler::destroyWindow()
{
	if(nullptr != GpuResources::get().renderer())
	{
		presentedCanvases = {};
		destroyPresentedTextures();
		if(sharedContext)
			SDL_GL_DestroyContext(sharedContext);
		sharedContext = nullptr;
		GpuResources::get().destroyRenderer();
	}

	if(nullptr != mainWindow)
	{
		SDL_DestroyWindow(mainWindow);
		mainWindow = nullptr;
	}
}

ScreenHandler::~ScreenHandler()
{
	if(settings["general"]["notifications"].Bool())
		NotificationHandler::destroy();

	destroyScreenBuffers();
	destroyWindow();
	SDL_Quit();
}

void ScreenHandler::clearScreen()
{
	SDL_Renderer * renderer = GpuResources::get().renderer();

	SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
	SDL_RenderClear(renderer);
	SDL_RenderPresent(renderer);
}

Canvas ScreenHandler::getScreenCanvas() const
{
	if(isGpuRenderingEnabled())
		return Canvas::createFromRenderTarget(screenTarget, getLogicalResolution(), CanvasScalingPolicy::AUTO);

	return Canvas::createFromSurface(screen, CanvasScalingPolicy::AUTO);
}

bool ScreenHandler::isGpuRenderingEnabled() const
{
	// no GPU path with the software driver, nor with a colour scheme - that needs a shader
	return gpuRenderingSupported && colorScheme == ColorScheme::NONE;
}

Canvas ScreenHandler::getLayerCanvas(GpuRenderLayer layer)
{
	const size_t index = static_cast<size_t>(layer);

	layerActive.at(index) = true;
	layerReleasedMask &= ~(1u << index);

	// this layer is drawn the ordinary way from now on
	if(presentedTextures.at(index).shown)
		clearLayer(index);
	presentedCanvases.at(index) = PresentedCanvas{};
	presentedTextures.at(index).shown = false;

	return Canvas::createFromRenderTarget(layerTextures.at(index), getLogicalResolution(), CanvasScalingPolicy::AUTO);
}

Canvas ScreenHandler::getCanvasOver(GpuRenderLayer layer)
{
	const size_t index = static_cast<size_t>(layer);

	layerActive.at(index) = true;
	clearLayer(index);
	return Canvas::createFromRenderTarget(layerTextures.at(index), getLogicalResolution(), CanvasScalingPolicy::AUTO);
}

void ScreenHandler::releaseLayer(GpuRenderLayer layer)
{
	layerReleasedMask |= 1u << static_cast<size_t>(layer);
}

void ScreenHandler::clearReleasedLayers()
{
	// Windows are deactivated when closed and when merely covered, so this runs before the
	// redraw and getLayerCanvas() takes the request back if the owner draws again.
	const uint32_t released = layerReleasedMask.exchange(0);

	if(released == 0)
		return;

	for(size_t i = 0; i < layerTextures.size(); ++i)
	{
		if(!layerTextures[i] || (released & (1u << i)) == 0)
			continue;

		clearLayer(i);
		layerActive[i] = false;
		presentedTextures[i].shown = false;
	}

	SDL_SetRenderTarget(GpuResources::get().renderer(), nullptr);
}

Canvas ScreenHandler::createOffscreenCanvas(const Point & size) const
{
	SDL_Renderer * renderer = GpuResources::get().renderer();

	// the software driver rasterizes a render target on the CPU, which is slower than the
	// surface blitting it would replace - the same reason the layers stay on surfaces there
	if(!isGpuRenderingEnabled())
		return Canvas(size, CanvasScalingPolicy::AUTO);

	const Point pixels = size * getScalingFactor();
	SDL_Texture * target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, pixels.x, pixels.y);

	if(!target)
	{
		logGlobal->error("Failed to create %dx%d render target: %s - falling back to software", pixels.x, pixels.y, SDL_GetError());
		return Canvas(size, CanvasScalingPolicy::AUTO);
	}

	SDL_SetTextureBlendMode(target, SDL_BLENDMODE_BLEND);

	// a fresh render target holds undefined contents - start it transparent so that
	// blending the first sprites onto it produces the same result as the surface path
	SDL_Texture * previousTarget = SDL_GetRenderTarget(renderer);
	SDL_SetRenderTarget(renderer, target);
	SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
	SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0);
	SDL_RenderClear(renderer);
	SDL_SetRenderTarget(renderer, previousTarget);

	return Canvas::createOwningRenderTarget(target, size, CanvasScalingPolicy::AUTO);
}

int ScreenHandler::maxOffscreenCanvasSize() const
{
	if(!isGpuRenderingEnabled())
		return INT_MAX;

	SDL_PropertiesID properties = SDL_GetRendererProperties(GpuResources::get().renderer());
	return static_cast<int>(SDL_GetNumberProperty(properties, SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 0));
}

void ScreenHandler::updateScreenTexture()
{
	// A window change SDL applied late leaves the buffers sized for the previous window,
	// which the renderer then letterboxes into the current one. Events alone do not catch
	// every such case, so the size is reconciled once per frame instead.
	if(screen != nullptr && getRenderResolution() != buffersRenderResolution)
	{
		ENGINE->onScreenResize(true, true);
		return;
	}

	// windows drew straight into screenTarget, so there is no surface to upload
	if(isGpuRenderingEnabled())
		return;

	if(colorScheme == ColorScheme::NONE)
	{
		SDL_UpdateTexture(screenTexture, nullptr, screen->pixels, screen->pitch);
		return;
	}

	SDL_Surface * screenScheme = SDL_DuplicateSurface(screen);
	if(colorScheme == ColorScheme::GRAYSCALE)
		CSDL_Ext::convertToGrayscale(screenScheme, Rect(0, 0, screen->w, screen->h));
	else if(colorScheme == ColorScheme::H2_SCHEME)
		CSDL_Ext::convertToH2Scheme(screenScheme, Rect(0, 0, screen->w, screen->h));
	SDL_UpdateTexture(screenTexture, nullptr, screenScheme->pixels, screenScheme->pitch);
	SDL_DestroySurface(screenScheme);
}

void ScreenHandler::flushRenderCommands()
{
	SDL_FlushRenderer(GpuResources::get().renderer());
}

void ScreenHandler::presentFromCanvas(GpuRenderLayer layer, const Canvas & source, const std::vector<PresentedRegion> & regions)
{
	const size_t index = static_cast<size_t>(layer);

	PresentedCanvas & presented = presentedCanvases.at(index);

	presentedTextures.at(index).shown = false;
	presented.source = source.getRenderTargetTexture();
	presented.regions = presented.source ? regions : std::vector<PresentedRegion>{};

	// What is registered here is drawn instead of the layer, so the layer has to stop being
	// composited - otherwise whatever it held last stays on screen on top of it. Only while it is
	// still active, so that this does not clear an already empty layer every frame.
	if(layerActive.at(index))
		releaseLayer(layer);
}

void ScreenHandler::clearPresentedCanvas(GpuRenderLayer layer)
{
	presentedCanvases.at(static_cast<size_t>(layer)) = PresentedCanvas{};
	presentedTextures.at(static_cast<size_t>(layer)).shown = false;
}

bool ScreenHandler::enterGl()
{
	SDL_Renderer * renderer = GpuResources::get().renderer();

	if(sharedContextFailed || !isGpuRenderingEnabled())
		return false;

#ifdef VCMI_APPLE
	if(void * layer = SDL_GetRenderMetalLayer(renderer))
	{
		usesMetal = hd::metal_start(layer);
		sharedContextFailed = !usesMetal;
		return usesMetal;
	}
#endif
	SDL_FlushRenderer(renderer);

	if(!sharedContext)
	{
		sharedContextFailed = true;
		const std::string driver = SDL_GetRendererName(renderer);
		rendererContext = SDL_GL_GetCurrentContext();
		if((driver != "opengl" && driver != "opengles2") || !rendererContext)
		{
			logGlobal->warn("Renderer '%s' has no OpenGL context to share", driver);
			return false;
		}

		const bool es = driver == "opengles2";
#ifdef VCMI_APPLE
		SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0); // Not possible, see copyTexture()
#else
		SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1);
#endif
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, es ? SDL_GL_CONTEXT_PROFILE_ES : SDL_GL_CONTEXT_PROFILE_CORE);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, es ? 3 : 4);
		SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, es ? 2 : 1);
		sharedContext = SDL_GL_CreateContext(mainWindow);
		if(!sharedContext)
		{
			logGlobal->warn("No OpenGL context for 3D: %s", SDL_GetError());
			SDL_GL_MakeCurrent(mainWindow, nullptr); // The failed attempt can leave none current without SDL noticing
			SDL_GL_MakeCurrent(mainWindow, rendererContext);
			return false;
		}
		sharedContextFailed = false;
	}

	if(!SDL_GL_MakeCurrent(mainWindow, sharedContext))
	{
		logGlobal->warn("Can't use the OpenGL context for 3D: %s", SDL_GetError());
		SDL_GL_MakeCurrent(mainWindow, rendererContext);
		sharedContextFailed = true;
		return false;
	}
	return true;
}

void ScreenHandler::leaveGl()
{
	// Switching the context also flushes the commands of the 3D context
	if(!usesMetal)
		SDL_GL_MakeCurrent(mainWindow, rendererContext);
}

void * ScreenHandler::glFunction(const char * name) const
{
#ifdef VCMI_APPLE
	if(usesMetal)
		return hd::metal_function(name);
#endif
	return reinterpret_cast<void *>(SDL_GL_GetProcAddress(name));
}

#ifdef VCMI_APPLE
bool ScreenHandler::copyTexture(uint32_t texture, PresentedTexture & presented)
{
	if(usesMetal)
		return hd::metal_copy(texture, presented.texture);

#ifdef VCMI_MAC
	// SDL requests OpenGL 2.1 on all platforms. Only macOS provides exactly this version, which can't share textures with newer ones
	if(!presented.surface)
		presented.surface = hd::gl_surface(presented.size.x, presented.size.y);
	if(!presented.surface || !enterGl())
		return false;
	hd::gl_surface_write(presented.surface.get(), texture);
	leaveGl();
	const auto properties = SDL_GetTextureProperties(presented.wrapper);
	hd::gl_surface_read(presented.surface.get(), SDL_GetNumberProperty(properties, SDL_PROP_TEXTURE_OPENGL_TEXTURE_NUMBER, 0));
	return true;
#else
	return false;
#endif
}
#endif

void ScreenHandler::presentTexture(GpuRenderLayer layer, uint32_t texture, const Point & size, const Rect & target)
{
	const size_t index = static_cast<size_t>(layer);
	PresentedTexture & presented = presentedTextures.at(index);

#ifdef VCMI_APPLE
	const bool changed = !presented.wrapper || presented.size != size;
#else
	const bool changed = !presented.wrapper || presented.texture != texture || presented.size != size;
#endif
	if(changed)
	{
		destroyPresentedTexture(presented);
		presented.size = size;
		SDL_PropertiesID properties = SDL_CreateProperties();
		SDL_SetNumberProperty(properties, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC);
		SDL_SetNumberProperty(properties, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, size.x);
		SDL_SetNumberProperty(properties, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, size.y);
		SDL_SetNumberProperty(properties, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, usesMetal ? SDL_PIXELFORMAT_ARGB8888 : SDL_PIXELFORMAT_ABGR8888);
#ifdef VCMI_APPLE
		if(usesMetal)
			SDL_SetPointerProperty(properties, SDL_PROP_TEXTURE_CREATE_METAL_PIXELBUFFER_POINTER, hd::metal_texture(size.x, size.y, presented.texture));
#else
		presented.texture = texture;
		SDL_SetNumberProperty(properties, SDL_PROP_TEXTURE_CREATE_OPENGL_TEXTURE_NUMBER, texture);
		SDL_SetNumberProperty(properties, SDL_PROP_TEXTURE_CREATE_OPENGLES2_TEXTURE_NUMBER, texture);
#endif
		presented.wrapper = SDL_CreateTextureWithProperties(GpuResources::get().renderer(), properties);
		SDL_DestroyProperties(properties);
		if(!presented.wrapper)
			logGlobal->error("Can't show what was drawn in 3D: %s", SDL_GetError());
		else
			SDL_SetTextureBlendMode(presented.wrapper, SDL_BLENDMODE_NONE);
	}

	presented.target = target * getScalingFactor();
	presented.shown = presented.wrapper != nullptr;
#ifdef VCMI_APPLE
	presented.shown = presented.shown && copyTexture(texture, presented);
#endif
	presentedCanvases.at(index) = PresentedCanvas{};
	layerActive.at(index) = false;
	layerReleasedMask &= ~(1u << index);
}

void ScreenHandler::destroyPresentedTexture(PresentedTexture & presented)
{
	if(presented.wrapper)
		SDL_DestroyTexture(presented.wrapper);
#ifdef VCMI_APPLE
	hd::metal_delete(presented.texture); // 0 if SDL uses OpenGL
#endif
	presented = PresentedTexture();
}

void ScreenHandler::destroyPresentedTextures()
{
	for(PresentedTexture & presented : presentedTextures)
		destroyPresentedTexture(presented);
}

void ScreenHandler::presentScreenTexture()
{
	SDL_Renderer * renderer = GpuResources::get().renderer();

	// a layer may still be bound from rendering into it
	SDL_SetRenderTarget(renderer, nullptr);

	{
		GpuResources::get().processPendingTextureDestruction();
	}

	composeFrame();
	ENGINE->cursor().render();

	SDL_RenderPresent(renderer);
}

void ScreenHandler::composeFrame() const
{
	SDL_Renderer * renderer = GpuResources::get().renderer();

	// the draw color is left over from whatever was rendered last, and this clear also
	// covers the letterbox bars around the reserved area
	SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
	SDL_RenderClear(renderer);

	for(size_t i = 0; i < layerTextures.size(); ++i)
	{
		// The canvas registered for this layer comes first, so that whatever the layer itself
		// holds still lands on top of it. This is the copy that would otherwise have been made
		// into the layer in the middle of the frame, where reading a render target makes a tiling
		// GPU resolve it and, on some drivers, stalls every process on the device.
		const PresentedCanvas & presented = presentedCanvases[i];

		if(presentedTextures[i].shown)
		{
			const SDL_FRect to = CSDL_Ext::toSDLFloat(presentedTextures[i].target);
			if(!SDL_RenderTextureRotated(renderer, presentedTextures[i].wrapper, nullptr, &to, 0, nullptr, SDL_FLIP_VERTICAL))
				logGlobal->error("Failed to compose what was drawn in 3D: %s", SDL_GetError());
		}

		// This draw carries the same downscale the layer would have been composited with, so it
		// needs that filter too - nearest drops rows of the map, shifting as the view scrolls.
		SDL_ScaleMode presentedScaleMode = SDL_SCALEMODE_LINEAR;
#if SDL_VERSION_ATLEAST(3, 4, 0)
		if(!presented.regions.empty())
			SDL_GetDefaultTextureScaleMode(renderer, &presentedScaleMode);
#endif

		for(const PresentedRegion & region : presented.regions)
		{
			SDL_SetTextureBlendMode(presented.source, SDL_BLENDMODE_NONE);
			SDL_SetTextureScaleMode(presented.source, presentedScaleMode);

			SDL_FRect from = CSDL_Ext::toSDLFloat(region.source);
			SDL_FRect to = CSDL_Ext::toSDLFloat(region.target);

			if(!SDL_RenderTexture(renderer, presented.source, &from, &to))
				logGlobal->error("Failed to compose a presented canvas region: %s", SDL_GetError());
		}

		if(layerTextures[i] && layerActive[i])
			SDL_RenderTexture(renderer, layerTextures[i], nullptr, nullptr);
	}

	SDL_RenderTexture(renderer, isGpuRenderingEnabled() ? screenTarget : screenTexture, nullptr, nullptr);
}

std::vector<Point> ScreenHandler::getSupportedResolutions() const
{
	int displayID = getPreferredDisplayIndex();
	return getSupportedResolutions(displayID);
}

std::vector<Point> ScreenHandler::getSupportedResolutions( int displayIndex) const
{
	//NOTE: this method is never called on Android/iOS, only on desktop systems

	std::vector<Point> result;

	int modesCount = 0;
	SDL_DisplayMode ** modes = SDL_GetFullscreenDisplayModes(displayIndexToID(displayIndex), &modesCount);

	for (int i = 0; modes && i < modesCount; ++i)
		result.push_back(Point(modes[i]->w, modes[i]->h));

	SDL_free(modes);

	std::ranges::sort(result, [](const auto & left, const auto & right)
	{
		return left.x * left.y < right.x * right.y;
	});

	// erase potential duplicates, e.g. resolutions with different framerate / bits per pixel
	result.erase(std::ranges::unique(result).end(), result.end());

	return result;
}

bool ScreenHandler::hasFocus()
{
	SDL_WindowFlags flags = SDL_GetWindowFlags(mainWindow);
	return flags & SDL_WINDOW_INPUT_FOCUS;
}

void ScreenHandler::flashWindowIfUnfocused()
{
	// SDL window functions are main thread only, but notifications arrive on the network thread
	if(!ENGINE->amIGuiThread())
	{
		ENGINE->dispatchMainThread([](){ ENGINE->screenHandler().flashWindowIfUnfocused(); });
		return;
	}

	if(hasFocus())
		return;

	SDL_FlashWindow(mainWindow, SDL_FLASH_UNTIL_FOCUSED);
}

void ScreenHandler::setColorScheme(ColorScheme scheme)
{
	if(colorScheme == scheme)
		return;

	colorScheme = scheme;

	// this switches the whole client between the GPU and the surface path, so anything
	// already drawn into a layer has to be dropped and repainted from scratch
	for(size_t i = 0; i < layerTextures.size(); ++i)
		releaseLayer(static_cast<GpuRenderLayer>(i));

	ENGINE->windows().totalRedraw();
}

void ScreenHandler::setTaskbarProgress(TaskbarProgress state, float value)
{
	if(!ENGINE->amIGuiThread())
	{
		ENGINE->dispatchMainThread([state, value](){ ENGINE->screenHandler().setTaskbarProgress(state, value); });
		return;
	}

#if SDL_VERSION_ATLEAST(3, 4, 0)
	switch (state)
	{
		case TaskbarProgress::HIDDEN:
			SDL_SetWindowProgressState(mainWindow, SDL_PROGRESS_STATE_NONE);
			break;
		case TaskbarProgress::INDETERMINATE:
			SDL_SetWindowProgressState(mainWindow, SDL_PROGRESS_STATE_INDETERMINATE);
			break;
		case TaskbarProgress::NORMAL:
			SDL_SetWindowProgressState(mainWindow, SDL_PROGRESS_STATE_NORMAL);
			SDL_SetWindowProgressValue(mainWindow, std::clamp(value, 0.f, 1.f));
			break;
	}
#endif
}

void ScreenHandler::screenShot() const
{
	const boost::filesystem::path outPath = VCMIDirs::get().userExtractedPath() / "screenshots";
	boost::filesystem::create_directories(outPath);
	const boost::filesystem::path filePath = outPath / ("screenshot-" + vstd::getDateTimeISO8601Basic(std::time(nullptr)) + ".png");

	if(isGpuRenderingEnabled())
	{
		// windows draw into screenTarget on this path, so the surface is empty - read back a composed frame
		SDL_Renderer * renderer = GpuResources::get().renderer();
		Canvas frame = createOffscreenCanvas(getLogicalResolution());

		SDL_SetRenderTarget(renderer, frame.getRenderTargetTexture());
		composeFrame();
		SDL_Surface * pixels = SDL_RenderReadPixels(renderer, nullptr);
		SDL_SetRenderTarget(renderer, nullptr);

		IMG_SavePNG(pixels, TextOperations::filesystemPathToUtf8(filePath).c_str());
		SDL_DestroySurface(pixels);
	}
	else
	{
		auto img = std::make_shared<SDLImageShared>(screen);
		img->exportBitmap(filePath, nullptr);
	}

	MetaString txt;
	txt.appendTextID("vcmi.client.screenShot");
	txt.replaceRawString(TextOperations::filesystemPathToUtf8(filePath));
	if(GAME->interface())
		GAME->server().getGameChat().sendMessageGameplay(txt.toString(&GAME->translator()));
}
