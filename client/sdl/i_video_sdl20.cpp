// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// Copyright (C) 2006-2026 by The Odamex Team.
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// DESCRIPTION:
//	SDL 2.0 implementation of the IVideo class.
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include "i_video_sdl20.h"

#include "i_sdl.h"
#include <stdlib.h>
#include <cassert>
#include <cmath>

#include <algorithm>
#include <functional>
#include <array>

#include "i_video.h"
#include "v_video.h"

#include "v_palette.h"
#include "i_system.h"
#include "i_time.h"
#include "i_input.h"
#include "i_icon.h"

#include "c_dispatch.h"
#include "r_context.h"

// [Russell] - Just for windows, display the icon in the system menu and alt-tab display
#include "win32inc.h"
#if defined(_WIN32)
    #include <SDL_syswm.h>
    #include "resource.h"
#endif // WIN32

EXTERN_CVAR (vid_fullscreen)
EXTERN_CVAR (vid_widescreen)

#ifdef SDL20
// ============================================================================
//
// ISDL20VideoCapabilities class implementation
//
// ============================================================================

//
// I_AddSDL20VideoModes
//
// Queries SDL to find the supported video modes at the given bit depth
// and then adds them to modelist.
//
static void I_AddSDL20VideoModes(IVideoModeList* modelist, int bpp)
{
	int display_index = 0;
	SDL_DisplayMode mode = { .format = SDL_PIXELFORMAT_UNKNOWN, .w = 0, .h = 0, .refresh_rate = 0, .driverdata = nullptr };

	int display_mode_count = SDL_GetNumDisplayModes(display_index);
	if (display_mode_count < 1)
	{
		I_FatalError("SDL_GetNumDisplayModes failed: {}", SDL_GetError());
		return;
	}

	for (int i = 0; i < display_mode_count; i++)
	{
		if (SDL_GetDisplayMode(display_index, i, &mode) != 0)
		{
			I_FatalError("SDL_GetDisplayMode failed: {}", SDL_GetError());
			return;
		}

		int width = mode.w, height = mode.h;
		// add this video mode to the list (both fullscreen & windowed)
		modelist->push_back(IVideoMode(width, height, bpp, WINDOW_Windowed));
		modelist->push_back(IVideoMode(width, height, bpp, WINDOW_DesktopFullscreen));
		modelist->push_back(IVideoMode(width, height, bpp, WINDOW_Fullscreen));
	}
}

#ifdef _WIN32
static bool Is8bppFullScreen(const IVideoMode& mode)
{	return mode.bpp == 8 && mode.isFullScreen();	}
#endif


//
// ISDL20VideoCapabilities::ISDL20VideoCapabilities
//
// Discovers the native desktop resolution and queries SDL for a list of
// supported fullscreen video modes.
//
// NOTE: discovering the native desktop resolution only works if this is called
// prior to the first SDL_SetVideoMode call!
//
// NOTE: SDL has palette issues in 8bpp fullscreen mode on Windows platforms. As
// a workaround, we force a 32bpp resolution in this case by removing all
// fullscreen 8bpp video modes on Windows platforms.
//
ISDL20VideoCapabilities::ISDL20VideoCapabilities() :
	IVideoCapabilities(),
	mNativeMode(0, 0, 0, WINDOW_Windowed)
{
	const int display_index = 0;
	int bpp;
	Uint32 Rmask,Gmask,Bmask,Amask;

	SDL_DisplayMode sdl_display_mode;
	if (SDL_GetDesktopDisplayMode(display_index, &sdl_display_mode) != 0)
	{
		I_FatalError("SDL_GetDesktopDisplayMode failed: {}", SDL_GetError());
		return;
	}

    // SDL_BITSPERPIXEL appears to not translate the mode properly, sometimes it reports
	// a 24bpp mode when it is actually 32bpp, this function clears that up
	SDL_PixelFormatEnumToMasks(sdl_display_mode.format,&bpp,&Rmask,&Gmask,&Bmask,&Amask);

	mNativeMode = IVideoMode(sdl_display_mode.w, sdl_display_mode.h, bpp, WINDOW_Fullscreen);

	I_AddSDL20VideoModes(&mModeList, 8);
	I_AddSDL20VideoModes(&mModeList, 32);

#ifdef __SWITCH__
	// add some lower res fullscreen modes for scaling
	mModeList.push_back(IVideoMode(640, 360, 32, WINDOW_Fullscreen));
	mModeList.push_back(IVideoMode(640, 400, 32, WINDOW_Fullscreen));
	mModeList.push_back(IVideoMode(640, 480, 32, WINDOW_Fullscreen));
	mModeList.push_back(IVideoMode(960, 540, 32, WINDOW_Fullscreen));

	mModeList.push_back(IVideoMode(640, 360, 8, WINDOW_Fullscreen));
	mModeList.push_back(IVideoMode(640, 400, 8, WINDOW_Fullscreen));
	mModeList.push_back(IVideoMode(640, 480, 8, WINDOW_Fullscreen));
	mModeList.push_back(IVideoMode(960, 540, 8, WINDOW_Fullscreen));
#endif

	// always add the following windowed modes (if windowed modes are supported)
	if (supportsWindowed())
	{
		if (supports8bpp())
		{
			mModeList.push_back(IVideoMode(320, 200, 8, WINDOW_Windowed));
			mModeList.push_back(IVideoMode(320, 240, 8, WINDOW_Windowed));
			mModeList.push_back(IVideoMode(640, 400, 8, WINDOW_Windowed));
			mModeList.push_back(IVideoMode(640, 480, 8, WINDOW_Windowed));
		}
		if (supports32bpp())
		{
			mModeList.push_back(IVideoMode(320, 200, 32, WINDOW_Windowed));
			mModeList.push_back(IVideoMode(320, 240, 32, WINDOW_Windowed));
			mModeList.push_back(IVideoMode(640, 400, 32, WINDOW_Windowed));
			mModeList.push_back(IVideoMode(640, 480, 32, WINDOW_Windowed));
		}
	}

	// reverse sort the modes
	std::sort(mModeList.begin(), mModeList.end(), std::greater<IVideoMode>());

	// get rid of any duplicates (SDL sometimes reports duplicates)
	mModeList.erase(std::unique(mModeList.begin(), mModeList.end()), mModeList.end());

	#ifdef _WIN32
	// fullscreen directx requires a 32-bit mode to fix broken palette
	// [Russell] - Use for gdi as well, fixes d2 map02 water
	// [SL] remove all fullscreen 8bpp modes
	mModeList.erase(std::remove_if(mModeList.begin(), mModeList.end(), Is8bppFullScreen), mModeList.end());
	#endif

	assert(supportsWindowed() || supportsFullScreen());
	assert(supports8bpp() || supports32bpp());
}



// ****************************************************************************

// ============================================================================
//
// ISDL20TextureWindowSurfaceManager implementation
//
// Helper class for IWindow to encapsulate the creation of a IWindowSurface
// primary surface and to assist in using it to refresh the window.
//
// ============================================================================

//
// ISDL20TextureWindowSurfaceManager::ISDL20TextureWindowSurfaceManager
//
ISDL20TextureWindowSurfaceManager::ISDL20TextureWindowSurfaceManager(
	uint16_t width, uint16_t height, const PixelFormat* format, ISDL20Window* window,
	bool vsync, const char *render_scale_quality
) :
		mWindow(window),
		mSDLRenderer(nullptr), mSDLTexture(nullptr),
        mWidth(width), mHeight(height),
		mVSync(vsync), mPresentVSync(vsync),
		mRendererResetPending(false), mNextRendererResetTime(0), mRendererResetAttempts(0),
		mRenderFailing(false), mRenderFailingSince(0)
{
	assert(mWindow != nullptr);
    assert(mWindow->mSDLWindow != nullptr);

	memcpy(&mFormat, format, sizeof(mFormat));

	applyScaleQuality(render_scale_quality);

	if (not createRendererAndTexture())
		I_FatalError("I_InitVideo: {}\n", SDL_GetError());

	createSurfaces();
}


//
// ISDL20TextureWindowSurfaceManager::reconfigure
//
// Switches to a new video mode while keeping the existing SDL renderer -- only
// the texture and the surfaces are rebuilt.
//
// Destroying the renderer and creating a new one on the same window breaks
// SDL's Direct3D 9 renderer: the new device reports success for every frame
// but nothing it presents reaches the window, which stays frozen on the last
// frame.
//
// SDL already resizes an existing renderer's back buffer and handles
// fullscreen changes when the window changes, so reuse it whenever possible.
//
// Returns false if the renderer can't be reused, which should prompt a rebuild
// of the new manager (not handled here).
//
bool ISDL20TextureWindowSurfaceManager::reconfigure(
	uint16_t width, uint16_t height, const PixelFormat* format, bool vsync, const char* render_scale_quality)
{
	if (mSDLRenderer == nullptr or mRendererResetPending)
		return false;

	if (vsync != mVSync)
	{
	#if SDL_VERSION_ATLEAST(2, 0, 18)
		if (SDL_RenderSetVSync(mSDLRenderer, vsync ? 1 : 0) != 0)
		{
			DPrintFmt("SDL_RenderSetVSync failed: {}\n", SDL_GetError());
			return false;
		}
	#else
		return false;
	#endif
		mVSync = vsync;
		updatePresentVSync();
	}

	destroySurfaces();
	if (mSDLTexture)
		SDL_DestroyTexture(mSDLTexture);
	mSDLTexture = nullptr;

	mWidth = width;
	mHeight = height;
	memcpy(&mFormat, format, sizeof(mFormat));

	// The scale quality hint is read when a texture is created.
	applyScaleQuality(render_scale_quality);

	SDL_RenderSetLogicalSize(mSDLRenderer, mWidth, mHeight);
	SDL_SetRenderDrawColor(mSDLRenderer, 0, 0, 0, 255);
	SDL_RenderClear(mSDLRenderer);
	SDL_RenderPresent(mSDLRenderer);

	if (not createTexture())
	{
		DPrintFmt("Unable to reuse SDL renderer: {}\n", SDL_GetError());
		return false;
	}

	createSurfaces();
	mRenderFailing = false;
	return true;
}


//
// ISDL20TextureWindowSurfaceManager::applyScaleQuality
//
void ISDL20TextureWindowSurfaceManager::applyScaleQuality(const char* render_scale_quality)
{
	// [jsd] set the user's preferred render scaling hint if non-empty:
	// acceptable values are [("0" or "nearest"), ("1" or "linear"), ("2" or "best")].
	bool quality_set = false;
	if (render_scale_quality != nullptr && render_scale_quality[0] != '\0') {
		if (SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, render_scale_quality) == SDL_TRUE) {
			quality_set = true;
		}
	}

	if (!quality_set) {
		// Select the best RENDER_SCALE_QUALITY that is supported
		static constexpr std::array scale_hints = {"best", "linear", "nearest"};
		for (auto hint : scale_hints) {
			if (SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, hint))
				break;
		}
	}
}


//
// ISDL20TextureWindowSurfaceManager::createSurfaces
//
void ISDL20TextureWindowSurfaceManager::createSurfaces()
{
	assert(mSurface == nullptr and m8bppTo32BppSurface == nullptr);

	// Column-major, like every surface in the program.
	mSurface = std::make_unique<IWindowSurface>(mWidth, mHeight, &mFormat);
	if (mSurface->getBitsPerPixel() == 8)
		m8bppTo32BppSurface = std::make_unique<IWindowSurface>(mWidth, mHeight, mWindow->getPixelFormat());
}


//
// ISDL20TextureWindowSurfaceManager::destroySurfaces
//
void ISDL20TextureWindowSurfaceManager::destroySurfaces()
{
	m8bppTo32BppSurface.reset();
	mSurface.reset();
}


//
// ISDL20TextureWindowSurfaceManager::~ISDL20TextureWindowSurfaceManager
//
ISDL20TextureWindowSurfaceManager::~ISDL20TextureWindowSurfaceManager()
{
	destroySurfaces();
	destroyRendererAndTexture();
}


//
// ISDL20TextureWindowSurfaceManager::createRendererAndTexture
//
// Creates the SDL renderer and the streaming texture the primary surface is
// uploaded to each frame.
//
// Returns false (with SDL_GetError() describing why) and leaves both null
// if either can't be created.
//
bool ISDL20TextureWindowSurfaceManager::createRendererAndTexture()
{
	assert(mSDLRenderer == nullptr and mSDLTexture == nullptr);

	mSDLRenderer = createRenderer(mVSync);
	// SDL2's SDL_SetError writes into the buffer SDL_GetError() returns, so the
	// message is copied before being reformatted.
	// TODO: SDL3 allows SDL_GetError() to be passed directly to SDL_SetError().
	if (mSDLRenderer == nullptr)
	{
		const std::string error = SDL_GetError();
		SDL_SetError("unable to create SDL2 renderer: %s", error.c_str());
		return false;
	}

	SDL_RenderSetLogicalSize(mSDLRenderer, mWidth, mHeight);

	// Ensure the game window is clear, even if using -noblit
	SDL_SetRenderDrawColor(mSDLRenderer, 0, 0, 0, 255);
	SDL_RenderClear(mSDLRenderer);
	SDL_RenderPresent(mSDLRenderer);

	if (not createTexture())
	{
		const std::string error = SDL_GetError();
		destroyRendererAndTexture();
		SDL_SetError("%s", error.c_str());
		return false;
	}

	SDL_RendererInfo info;
	if (SDL_GetRendererInfo(mSDLRenderer, &info) == 0)
		DPrintFmt("SDL renderer: {}\n", info.name);

	updatePresentVSync();

	return true;
}


//
// ISDL20TextureWindowSurfaceManager::updatePresentVSync
//
// Records whether the renderer really waits for the display when presenting.
// mVSync is what was asked for, and a renderer can turn that down.
//
void ISDL20TextureWindowSurfaceManager::updatePresentVSync()
{
	mPresentVSync = mVSync;

	SDL_RendererInfo info;
	if (mSDLRenderer != nullptr and SDL_GetRendererInfo(mSDLRenderer, &info) == 0)
		mPresentVSync = (info.flags & SDL_RENDERER_PRESENTVSYNC) != 0;
}


//
// ISDL20TextureWindowSurfaceManager::createTexture
//
// Creates the streaming texture the primary surface is uploaded to each
// frame.
//
// Returns false (with SDL_GetError() describing why) on failure.
//
bool ISDL20TextureWindowSurfaceManager::createTexture()
{
	assert(mSDLRenderer != nullptr and mSDLTexture == nullptr);

	SDL_DisplayMode sdl_mode;
	SDL_GetWindowDisplayMode(mWindow->mSDLWindow, &sdl_mode);

	// The surface stores screen columns, so its buffer is the image with both axes
	// swapped.
	mSDLTexture = SDL_CreateTexture(
				mSDLRenderer,
				sdl_mode.format,
				SDL_TEXTUREACCESS_STREAMING,
				mHeight, mWidth);

	if (mSDLTexture == nullptr)
	{
		const std::string error = SDL_GetError();
		SDL_SetError("unable to create SDL2 texture: %s", error.c_str());
		return false;
	}
	return true;
}


//
// ISDL20TextureWindowSurfaceManager::destroyRendererAndTexture
//
void ISDL20TextureWindowSurfaceManager::destroyRendererAndTexture()
{
	if (mSDLTexture)
		SDL_DestroyTexture(mSDLTexture);
	mSDLTexture = nullptr;

	if (mSDLRenderer)
		SDL_DestroyRenderer(mSDLRenderer);
	mSDLRenderer = nullptr;
}


//
// ISDL20TextureWindowSurfaceManager::recordRenderResult
//
// Tracks whether drawing the frame is failing.
// 
// The renderer can get stuck after the graphics device
// is lost (mode changes, focus changes, driver resets,
// etc. especially in DirectX 9).
// 
// Every frame after the event fails and the window
// keeps showing the last frame that made it through.
// 
// If frames keep failing, rebuild the renderer.
//
void ISDL20TextureWindowSurfaceManager::recordRenderResult(int result)
{
	static constexpr dtime_t RENDER_FAILURE_TIMEOUT_MS = 1000;

	if (result >= 0)
	{
		if (mRenderFailing or mRendererResetAttempts > 0)
			DPrintFmt("SDL renderer recovered\n");
		mRenderFailing = false;
		mRendererResetAttempts = 0;
		return;
	}

	const dtime_t now = I_MSTime();
	mLastRendererError = SDL_GetError();
	if (not mRenderFailing)
	{
		DPrintFmt("SDL renderer failed to draw: {}\n", mLastRendererError);
		mRenderFailing = true;
		mRenderFailingSince = now;
	}
	else if (now - mRenderFailingSince >= RENDER_FAILURE_TIMEOUT_MS)
	{
		mRenderFailing = false;
		requestRendererReset();
	}
}


//
// ISDL20TextureWindowSurfaceManager::createRenderer
//
SDL_Renderer* ISDL20TextureWindowSurfaceManager::createRenderer(bool vsync) const
{
	uint32_t renderer_flags = 0;
	if (vsync)
		renderer_flags |= SDL_RENDERER_PRESENTVSYNC;

	return SDL_CreateRenderer(mWindow->mSDLWindow, -1, renderer_flags);
}


//
// ISDL20TextureWindowSurfaceManager::lockSurface
//
void ISDL20TextureWindowSurfaceManager::lockSurface()
{ }


//
// ISDL20TextureWindowSurfaceManager::unlockSurface
//
void ISDL20TextureWindowSurfaceManager::unlockSurface()
{ }


//
// ISDL20TextureWindowSurfaceManager::startRefresh
//
void ISDL20TextureWindowSurfaceManager::startRefresh()
{ }


//
// ISDL20TextureWindowSurfaceManager::presentDue
//
// This function throttles GPU frame uploads to only what the display can
// actually handle. This way, we don't max out the PCIe bus and stall the GPU
// for frames we can't actually display.
// 
// Without vsync, SDL presents a frame with DXGI_PRESENT_DO_NOT_WAIT and tearing
// is disallowed.
//
// The display takes at most one frame per refresh -- every other
// present fails with DXGI_ERROR_WAS_STILL_DRAWING and SDL drops the frame
// without a word.
//
// Its texture upload and draw have already been queued, though, so an uncapped
// framerate makes the GPU upload hundreds of frames a second that are never seen
// -- each frame takes about 11 MB of PCIe traffic each at 1080p, enough to fill
// a PCIe 3.0 x16 link. That starves everything else using the GPU, and present
// stalls for tens of milliseconds when the queue backs up, causing framerate issues
// as well as issues with other background windows that use the GPU.
//
// So frames are handed over only as fast as the display can use them. A few
// per refresh keep the newest frame close to the vblank; the rest are rendered
// but never uploaded.
//
// How this interacts with the mouse, which gets input every display frame,
// is unknown and needs more testing with all types of maps, slow and fast.
//
// TODO: When we implement SDL3, create the swap chain with DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING
// and present with DXGI_PRESENT_ALLOW_TEARING when vsync is off. Every present then
// reaches the screen, so none are wasted, and this throttle can be removed.
//
bool ISDL20TextureWindowSurfaceManager::presentDue()
{
	static constexpr int PRESENTS_PER_REFRESH = 2;

	if (mPresentVSync)
		return true;

	constexpr int FALLBACK_REFRESH_RATE = 60; // Hz, when the display doesn't report one
	int refresh = 0;
	SDL_DisplayMode mode;
	const int display = SDL_GetWindowDisplayIndex(mWindow->mSDLWindow);
	if (display >= 0 and SDL_GetCurrentDisplayMode(display, &mode) == 0)
		refresh = mode.refresh_rate;
	if (refresh <= 0)
		refresh = FALLBACK_REFRESH_RATE;

	const auto interval = std::chrono::nanoseconds(1000000000LL / (static_cast<int64_t>(refresh) * PRESENTS_PER_REFRESH));
	const auto now = std::chrono::steady_clock::now();

	if (now < mNextPresent)
		return false;

	// Keep the cadence through slightly late frames, but start over after a stall
	// rather than catching up with a burst.
	mNextPresent += interval;
	if (mNextPresent < now)
		mNextPresent = now + interval;

	return true;
}


//
// ISDL20TextureWindowSurfaceManager::finishRefresh
//

void ISDL20TextureWindowSurfaceManager::finishRefresh()
{
	if (mRendererResetPending or mSDLRenderer == nullptr)
	{
		// Nothing can be drawn while the window is minimized or hidden.
		// SDL_WindowFlags values are signed enum constants.
		// Combine them as unsigned so the mask matches SDL_GetWindowFlags() return type.
		static constexpr uint32_t UNDRAWABLE_WINDOW_FLAGS =
			static_cast<uint32_t>(SDL_WINDOW_MINIMIZED) | static_cast<uint32_t>(SDL_WINDOW_HIDDEN);
		const uint32_t window_flags = SDL_GetWindowFlags(mWindow->mSDLWindow);
		const dtime_t now = I_MSTime();
		if ((window_flags & UNDRAWABLE_WINDOW_FLAGS) == 0 and
			now >= mNextRendererResetTime)
		{
			// Rate-limit attempts so a device that stays unavailable doesn't
			// get hammered with renderer creation every frame.
			static constexpr dtime_t RENDERER_RESET_INTERVAL_MS = 1000;
			mNextRendererResetTime = now + RENDERER_RESET_INTERVAL_MS;

			// Give up if rebuilding hasn't produced a single drawn frame after
			// several tries (a driver reset can take a few seconds).
			// Without a renderer the window would stay frozen while the game runs on.
			static constexpr int MAX_RENDERER_RESET_ATTEMPTS = 5;
			if (mRendererResetAttempts >= MAX_RENDERER_RESET_ATTEMPTS)
			{
				I_FatalError("Unable to recover the SDL renderer after {} attempts: {}\n",
					mRendererResetAttempts, mLastRendererError);
			}
			mRendererResetAttempts++;

			DPrintFmt("Recreating SDL renderer (attempt {})\n", mRendererResetAttempts);
			destroyRendererAndTexture();
			if (createRendererAndTexture())
			{
				mRendererResetPending = false;
				mRenderFailing = false;
			}
			else
			{
				mLastRendererError = SDL_GetError();
				DPrintFmt("Failed to recreate SDL renderer: {}\n", mLastRendererError);
			}
		}

		if (mSDLRenderer == nullptr)
			return;
	}

	if (not presentDue())
		return;

	// Write the frame straight into the texture, converting 8bpp on the way.
	// One thread can only fill the mapped texture at a fraction of memory
	// bandwidth, so the render workers -- idle until the next frame -- split it
	// a range of stored lines each.
	//
	// Only a few of them, though: the copy saturates memory bandwidth at four
	// to six threads (at least on this machine), and more just stall on it.
	// The copy is cut into one range per thread used, not per slice.
	static constexpr int MAX_COPY_THREADS = 6;

	int result;
	void* pixels;
	int pitch;
	if (SDL_LockTexture(mSDLTexture, nullptr, &pixels, &pitch) == 0)
	{
		const int lines = mSurface->getWidth();
		const int ncopy = std::min(R_ActiveThreads(), MAX_COPY_THREADS);

		R_RunSlices(ncopy, [&](int i)
		{
			const int first = lines * i / ncopy;
			const int last = lines * (i + 1) / ncopy;
			mSurface->copyLinesTo32(static_cast<uint8_t*>(pixels) + (static_cast<size_t>(first) * pitch),
			                        pitch, first, last - first);
		});

		SDL_UnlockTexture(mSDLTexture);
		result = 0;
	}
	else if (mSurface->getBitsPerPixel() == 8)
	{
		m8bppTo32BppSurface->blit(mSurface.get(), 0, 0, mSurface->getWidth(), mSurface->getHeight(),
				0, 0, m8bppTo32BppSurface->getWidth(), m8bppTo32BppSurface->getHeight());
		result = SDL_UpdateTexture(mSDLTexture, nullptr, m8bppTo32BppSurface->getBuffer(), m8bppTo32BppSurface->getPitch());
	}
	else
	{
		result = SDL_UpdateTexture(mSDLTexture, nullptr, mSurface->getBuffer(), mSurface->getPitch());
	}

	if (result == 0)
	{
		// Use GPU to rotate the texture 90 degrees and flip it vertically.
		const SDL_Rect dest = {
			.x = (mWidth - mHeight) / 2,
			.y = (mHeight - mWidth) / 2,
			.w = mHeight,
			.h = mWidth,
		};

		const double angle = 90.0; // degrees clockwise
		result = SDL_RenderCopyEx(mSDLRenderer, mSDLTexture, nullptr, &dest,
						angle, nullptr, SDL_FLIP_VERTICAL);
	}

	// SDL_RenderPresent returns nothing, so the only sign that presenting
	// failed is an error SDL recorded while doing it.
	SDL_ClearError();
	SDL_RenderPresent(mSDLRenderer);
	if (result == 0)
	{
		const char* present_error = SDL_GetError();
		if (present_error != nullptr and present_error[0] != '\0')
			result = -1;
	}

	recordRenderResult(result);
}


//
// ISDL20TextureWindowSurfaceManager::windowToSurfaceCoords
//
// Inverts the transformation the finishRefresh() function applies when
// presenting the texture:
//
// window pixels -> renderer logical coordinates -> surface pixels.
//
bool ISDL20TextureWindowSurfaceManager::windowToSurfaceCoords(
		int window_x, int window_y, int& surface_x, int& surface_y) const
{
	if (mSDLRenderer == nullptr)
		return false;

	// Undo the letterboxing/scaling applied by SDL_RenderSetLogicalSize.
	float logical_x, logical_y;

	// Do people even sub in old SDL.dlls anymore?
	#if SDL_VERSION_ATLEAST(2, 0, 18)
		SDL_RenderWindowToLogical(mSDLRenderer, window_x, window_y, &logical_x, &logical_y);
	#else
		SDL_Rect viewport;
		float scale_x, scale_y;
		SDL_RenderGetViewport(mSDLRenderer, &viewport);
		SDL_RenderGetScale(mSDLRenderer, &scale_x, &scale_y);
		if (scale_x <= 0.0f || scale_y <= 0.0f)
			return false;
		logical_x = window_x / scale_x - viewport.x;
		logical_y = window_y / scale_y - viewport.y;
	#endif

	surface_x = static_cast<int>(std::floor(logical_x));
	surface_y = static_cast<int>(std::floor(logical_y));

	return surface_x >= 0 && surface_x < mWidth && surface_y >= 0 && surface_y < mHeight;
}




// ============================================================================
//
// ISDL20Window class implementation
//
// ============================================================================


//
// ISDL20Window::ISDL20Window (if windowed modes are supported)
//
// Constructs a new application window using SDL2.
// A ISDL20WindowSurface object is instantiated for frame rendering.
//
ISDL20Window::ISDL20Window(uint16_t width, uint16_t height, uint8_t bpp, EWindowMode window_mode, bool vsync) :
	IWindow(),
	mSDLWindow(nullptr),
	mVideoMode(0, 0, 0, WINDOW_Windowed),
	mNeedPaletteRefresh(true), mBlit(true),
	mMouseFocus(false), mKeyboardFocus(false),
	mAcceptResizeEventsTime(0), mLocks(0)
{
	if (auto driver = SDL_GetHint(SDL_HINT_RENDER_DRIVER))
	{
		PrintFmt(PRINT_HIGH, "V_Init: user requested rendering mode \"{}\"\n", driver);
	}

#ifdef _WIN32
	// SDL2 tries Direct3D 9 first on Windows, so ask for Direct3D 11 instead.
	//
	// TODO: REMOVE ME WHEN SDL3 IS IMPLEMENTED.
	// SDL3 uses Direct3D 11 by default on Windows.
	SDL_SetHint(SDL_HINT_RENDER_DRIVER, "direct3d11");
#endif

	SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");

	uint32_t window_flags = SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE;

	if (window_mode == WINDOW_Fullscreen)
		window_flags |= SDL_WINDOW_FULLSCREEN;
	else if (window_mode == WINDOW_DesktopFullscreen)
		window_flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;

	mSDLWindow = SDL_CreateWindow(
			"",			// Empty title for now - it will be set later
			SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
			width, height,
			window_flags);

	if (mSDLWindow == NULL)
		I_FatalError("I_InitVideo: unable to create window: {}\n", SDL_GetError());

	SDL_SetWindowMinimumSize(mSDLWindow, 320, 200);

    discoverNativePixelFormat();

	mMouseFocus = mKeyboardFocus = true;
}


//
// ISDL20Window::~ISDL20Window
//
ISDL20Window::~ISDL20Window()
{
	if (mSDLWindow)
		SDL_DestroyWindow(mSDLWindow);
}


//
// ISDL20Window::lockSurface
//
// Locks the surface for direct pixel access. This must be called prior to
// accessing the primary surface's buffer.
//
void ISDL20Window::lockSurface()
{
	if (++mLocks == 1)
		mSurfaceManager->lockSurface();

	assert(mLocks >= 1 && mLocks < 100);
}


//
// ISDL20Window::unlockSurface
//
// Unlocks the surface after direct pixel access. This must be called after
// accessing the primary surface's buffer.
//
void ISDL20Window::unlockSurface()
{
	if (--mLocks == 0)
		mSurfaceManager->unlockSurface();

	assert(mLocks >= 0 && mLocks < 100);
}


//
// ISDL20Window::getEvents
//
// Retrieves events for the application window and processes them.
//
void ISDL20Window::getEvents()
{
	// Force SDL to gather events from input devices. This is called
	// implicitly from SDL_PollEvent but since we're using SDL_PeepEvents to
	// process only mouse events, SDL_PumpEvents is necessary.
	SDL_PumpEvents();

	// Retrieve chunks of up to 1024 events from SDL
	int num_events = 0;
	const int max_events = 1024;
	SDL_Event sdl_events[max_events];

	// The system events and the renderer events each need to be peeped separately, as there is no overlap
	// in their loop ranges without also peeping the keyboard/mouse events.
	while ((num_events = SDL_PeepEvents(sdl_events, max_events, SDL_GETEVENT, SDL_QUIT, SDL_SYSWMEVENT)))
	{
		for (int i = 0; i < num_events; i++)
		{
			const SDL_Event& sdl_ev = sdl_events[i];

			if (sdl_ev.type == SDL_QUIT ||
				(sdl_ev.type == SDL_WINDOWEVENT && sdl_ev.window.event == SDL_WINDOWEVENT_CLOSE))
			{
				AddCommandString("quit");
			}
			else if (sdl_ev.type == SDL_WINDOWEVENT)
			{
				if (sdl_ev.window.event == SDL_WINDOWEVENT_SHOWN)
				{
					DPrintFmt("SDL_WINDOWEVENT_SHOWN\n");
				}
				else if (sdl_ev.window.event == SDL_WINDOWEVENT_HIDDEN)
				{
					DPrintFmt("SDL_WINDOWEVENT_HIDDEN\n");
					mMouseFocus = mKeyboardFocus = false;
				}
				else if (sdl_ev.window.event == SDL_WINDOWEVENT_EXPOSED)
				{
					DPrintFmt("SDL_WINDOWEVENT_EXPOSED\n");
					mMouseFocus = mKeyboardFocus = true;
				}
				else if (sdl_ev.window.event == SDL_WINDOWEVENT_MINIMIZED)
				{
					DPrintFmt("SDL_WINDOWEVENT_MINIMIZED\n");
					mMouseFocus = mKeyboardFocus = false;
				}
				else if (sdl_ev.window.event == SDL_WINDOWEVENT_MAXIMIZED)
				{
					DPrintFmt("SDL_WINDOWEVENT_MAXIMIZED\n");
				}
				else if (sdl_ev.window.event == SDL_WINDOWEVENT_RESTORED)
				{
					DPrintFmt("SDL_WINDOWEVENT_RESTORED\n");
				}
				else if (sdl_ev.window.event == SDL_WINDOWEVENT_ENTER)
				{
					DPrintFmt("SDL_WINDOWEVENT_ENTER\n");
					mMouseFocus = true;
				}
				else if (sdl_ev.window.event == SDL_WINDOWEVENT_LEAVE)
				{
					DPrintFmt("SDL_WINDOWEVENT_LEAVE\n");
					mMouseFocus = false;
				}
				else if (sdl_ev.window.event == SDL_WINDOWEVENT_FOCUS_GAINED)
				{
					DPrintFmt("SDL_WINDOWEVENT_FOCUS_GAINED\n");
					mKeyboardFocus = true;
				}
				else if (sdl_ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST)
				{
					DPrintFmt("SDL_WINDOWEVENT_FOCUS_LOST\n");
					mKeyboardFocus = false;
				}
				else if (sdl_ev.window.event == SDL_WINDOWEVENT_RESIZED)
				{
					// Resizable window mode resolutions
					uint16_t width = sdl_ev.window.data1;
					uint16_t height = sdl_ev.window.data2;
					DPrintFmt("SDL_WINDOWEVENT_RESIZED ({}x{})\n", width, height);

					int current_time = I_MSTime();
					if (vid_fullscreen.asEnum<EWindowMode>() == WINDOW_Windowed && current_time > mAcceptResizeEventsTime)
					{
						AddCommandString(fmt::format("vid_setmode {} {}", width, height));
					}
				}
			}
		}
	}

	// Now peep the renderer events.
	while ((num_events = SDL_PeepEvents(sdl_events, max_events, SDL_GETEVENT, SDL_RENDER_TARGETS_RESET, SDL_RENDER_DEVICE_RESET)))
	{
		for (int i = 0; i < num_events; i++)
		{
			if (sdl_events[i].type == SDL_RENDER_DEVICE_RESET)
			{
				DPrintFmt("SDL_RENDER_DEVICE_RESET\n");
				if (mSurfaceManager)
					mSurfaceManager->requestRendererReset();
			}
			else
			{
				DPrintFmt("SDL_RENDER_TARGETS_RESET\n");
			}
		}
	}
}


//
// ISDL20Window::startRefresh
//
void ISDL20Window::startRefresh()
{
	getEvents();
}


//
// ISDL20Window::finishRefresh
//
void ISDL20Window::finishRefresh()
{
	assert(mLocks == 0);		// window surface shouldn't be locked when blitting

	if (mNeedPaletteRefresh)
	{
//		if (sdlsurface->format->BitsPerPixel == 8)
//			SDL_SetSurfacePalette(sdlsurface, sdlsurface->format->palette);
	}

	mNeedPaletteRefresh = false;

	if (mBlit)
		mSurfaceManager->finishRefresh();
}


//
// ISDL20Window::setWindowTitle
//
// Sets the title caption of the window.
//
void ISDL20Window::setWindowTitle(const std::string& str)
{
	SDL_SetWindowTitle(mSDLWindow, str.c_str());
}


//
// ISDL20Window::setWindowIcon
//
// Sets the icon for the application window, which will appear in the
// window manager's task list.
//
void ISDL20Window::setWindowIcon()
{
	#if defined(_WIN32)
	// [SL] Use Win32-specific code to make use of multiple-icon sizes
	// stored in the executable resources.
	//
	// [Russell] - Just for windows, display the icon in the system menu and
	// alt-tab display

	HICON hIcon = LoadIcon(GetModuleHandle(NULL), MAKEINTRESOURCE(IDI_ICON1));

	if (hIcon)
	{
		SDL_SysWMinfo wminfo;
		SDL_VERSION(&wminfo.version)
		SDL_GetWindowWMInfo(mSDLWindow, &wminfo);
		HWND WindowHandle = wminfo.info.win.window;

		if (WindowHandle)
		{
			SendMessage(WindowHandle, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(hIcon));
			SendMessage(WindowHandle, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(hIcon));
		}
	}
	#endif	// _WIN32

	#if !defined(_WIN32)
	SDL_Surface* icon_surface = SDL_CreateRGBSurfaceFrom(
											const_cast<byte*>(app_icon.pixel_data), app_icon.width, app_icon.height,
											app_icon.bytes_per_pixel * 8, app_icon.width * app_icon.bytes_per_pixel,
											0xff << 0, 0xff << 8, 0xff << 16, 0xff << 24);

	SDL_SetWindowIcon(mSDLWindow, icon_surface);
	SDL_FreeSurface(icon_surface);
	#endif	// !_WIN32
}


//
// ISDL20Window::isFocused
//
// Returns true if this window has input focus.
//
bool ISDL20Window::isFocused() const
{
	return mMouseFocus && mKeyboardFocus;
}

//
// ISDL20Window:flashWindow
//
// Flashes the taskbar icon if the window is not focused
//
void ISDL20Window::flashWindow() const {
	#if defined(SDL2016)
	if (!this->isFocused())
		SDL_FlashWindow(mSDLWindow, SDL_FLASH_UNTIL_FOCUSED);
	#endif
}

//
// ISDL20Window::getVideoDriverName
//
// Returns the name of the video driver that SDL is currently
// configured to use.
//
std::string ISDL20Window::getVideoDriverName() const
{
	const char* driver_name = SDL_GetCurrentVideoDriver();
	if (driver_name)
		return std::string(driver_name);
	return "";
}


//
// ISDL20Window::setPalette
//
// Saves the given palette and updates it during refresh.
//
void ISDL20Window::setPalette(const argb_t* palette_colors)
{
	lockSurface();

	getPrimarySurface()->setPalette(palette_colors);

	mNeedPaletteRefresh = true;

	unlockSurface();
}


//
// I_BuildPixelFormatFromSDLPixelFormatEnum
//
// Helper function that extracts information about the pixel format
// from an SDL_PixelFormatEnum value and uses it to initialize a PixelFormat
// object.
//
static void I_BuildPixelFormatFromSDLPixelFormatEnum(uint32_t sdl_fmt, PixelFormat* format)
{
	uint32_t amask, rmask, gmask, bmask;
	int bpp;
	SDL_PixelFormatEnumToMasks(sdl_fmt, &bpp, &rmask, &gmask, &bmask, &amask);

	uint32_t rshift = 0, rloss = 8;
	for (uint32_t n = rmask; (n & 1) == 0; n >>= 1, rshift++) { }
	for (uint32_t n = rmask >> rshift; (n & 1) == 1; n >>= 1, rloss--) { }

	uint32_t gshift = 0, gloss = 8;
	for (uint32_t n = gmask; (n & 1) == 0; n >>= 1, gshift++) { }
	for (uint32_t n = gmask >> gshift; (n & 1) == 1; n >>= 1, gloss--) { }

	uint32_t bshift = 0, bloss = 8;
	for (uint32_t n = bmask; (n & 1) == 0; n >>= 1, bshift++) { }
	for (uint32_t n = bmask >> bshift; (n & 1) == 1; n >>= 1, bloss--) { }

	// handle SDL not reporting correct value for amask
	uint8_t ashift = bpp == 32 ?  48 - rshift - gshift - bshift : 0;
	uint8_t aloss = bpp == 32 ? 0 : 8;

	// Create the PixelFormat specification
	*format = PixelFormat(bpp, 8 - aloss, 8 - rloss, 8 - gloss, 8 - bloss, ashift, rshift, gshift, bshift);
}


//
// ISDL20Window::discoverNativePixelFormat
//
void ISDL20Window::discoverNativePixelFormat()
{
    SDL_DisplayMode sdl_mode;
    SDL_GetWindowDisplayMode(mSDLWindow, &sdl_mode);
    I_BuildPixelFormatFromSDLPixelFormatEnum(sdl_mode.format, &mPixelFormat);
}


//
// ISDL20Window::buildSurfacePixelFormat
//
// Creates a PixelFormat instance based on the user's requested BPP
// and the native desktop video mode.
//
PixelFormat ISDL20Window::buildSurfacePixelFormat(uint8_t bpp)
{
    uint8_t native_bpp = getPixelFormat()->getBitsPerPixel();
    if (bpp == 8)
        return PixelFormat(8, 0, 0, 0, 0, 0, 0, 0, 0);
    else if (bpp == 32 && native_bpp == 32)
        return *getPixelFormat();
    else
        I_Error("Invalid video surface conversion from {}-bit to {}-bit", bpp, native_bpp);
    return PixelFormat();   // shush warnings regarding no return value
}


//
// ISDL20Window::setMode
//
// Sets the window size to the specified size and frees the existing primary
// surface before instantiating a new primary surface. This function performs
// no sanity checks on the desired video mode.
//
bool ISDL20Window::setMode(const IVideoMode& video_mode)
{
	bool change_dimensions = (video_mode.width != mVideoMode.width || video_mode.height != mVideoMode.height);
	bool change_window_mode = (video_mode.window_mode != mVideoMode.window_mode);

	if (change_dimensions)
	{
		// SDL has a bug where the window size cannot be changed in full screen modes.
		// If changing resolution in fullscreen, we need to change the window mode
		// to windowed and then back to fullscreen.
		if (mVideoMode.window_mode != WINDOW_Windowed)
		{
			SDL_SetWindowFullscreen(mSDLWindow, 0);
			change_window_mode = true;		// need to change the window mode back
		}

		// Set the window size
		SDL_SetWindowSize(mSDLWindow, video_mode.width, video_mode.height);

		mVideoMode.width = video_mode.width;
		mVideoMode.height = video_mode.height;

		// SDL will publish various window resizing events in response to changing the
		// window dimensions or toggling window modes. We need to ignore these.
		mAcceptResizeEventsTime = I_MSTime() + 60;
	}

	// Set the winodow mode (window / full screen)
	if (change_window_mode)
	{
		uint32_t fullscreen_flags = 0;
		if (video_mode.window_mode == WINDOW_DesktopFullscreen)
			fullscreen_flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
		else if (video_mode.window_mode == WINDOW_Fullscreen)
			fullscreen_flags |= SDL_WINDOW_FULLSCREEN;
		SDL_SetWindowFullscreen(mSDLWindow, fullscreen_flags);

		// SDL has a bug where it sets the total window size (including window decorations & title bar)
		// to the requested window size when transitioning from fullscreen to windowed.
		// So we need to reset the window size again.
		if (video_mode.window_mode == WINDOW_Windowed)
			SDL_SetWindowSize(mSDLWindow, video_mode.width, video_mode.height);

		mVideoMode.window_mode = video_mode.window_mode;

		// SDL will publish various window resizing events in response to changing the
		// window dimensions or toggling window modes. We need to ignore these.
		mAcceptResizeEventsTime = I_MSTime() + 1000;
	}

	// Set the window position on the screen
	if (!isFullScreen())
		SDL_SetWindowPosition(mSDLWindow, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);

	// Set the surface pixel format
	PixelFormat format = buildSurfacePixelFormat(video_mode.bpp);
	// Discover the argb_t pixel format
	if (format.getBitsPerPixel() == 32)
		argb_t::setChannels(format.getAPos(), format.getRPos(), format.getGPos(), format.getBPos());
	else
	{
#if defined(__SWITCH__)
		argb_t::setChannels(0, 3, 2, 1);
#else
		argb_t::setChannels(3, 2, 1, 0);
#endif
	}
	mVideoMode.bpp = format.getBitsPerPixel();

	mVideoMode.vsync = video_mode.vsync;
	mVideoMode.stretch_mode = video_mode.stretch_mode;

	// Keep the existing renderer when possible.
	if (mSurfaceManager and
		mSurfaceManager->reconfigure(mVideoMode.width, mVideoMode.height, &format,
			mVideoMode.vsync, mVideoMode.stretch_mode.c_str()))
		return true;

	mSurfaceManager.reset();
	mSurfaceManager = std::make_unique<ISDL20TextureWindowSurfaceManager>(
			mVideoMode.width, mVideoMode.height,
			&format,
			this,
			mVideoMode.vsync,
			mVideoMode.stretch_mode.c_str());

	return true;
}


//
// ISDL20Window::getCurrentWidth
//
uint16_t ISDL20Window::getCurrentWidth() const
{
	int width;
	SDL_GetWindowSize(mSDLWindow, &width, NULL);
	return width;
}


//
// ISDL20Window::getCurrentHeight
//
uint16_t ISDL20Window::getCurrentHeight() const
{
	int height;
	SDL_GetWindowSize(mSDLWindow, NULL, &height);
	return height;
}


//
// ISDL20Window::getCurrentWindowMode
//
EWindowMode ISDL20Window::getCurrentWindowMode() const
{
	uint32_t window_flags = SDL_GetWindowFlags(mSDLWindow);
	if ((window_flags & SDL_WINDOW_FULLSCREEN_DESKTOP) == SDL_WINDOW_FULLSCREEN_DESKTOP)
		return WINDOW_DesktopFullscreen;
	else if ((window_flags & SDL_WINDOW_FULLSCREEN) == SDL_WINDOW_FULLSCREEN)
		return WINDOW_Fullscreen;
	else
		return WINDOW_Windowed;
}


// ****************************************************************************

// ============================================================================
//
// ISDL20VideoSubsystem class implementation
//
// ============================================================================


//
// ISDL20VideoSubsystem::ISDL20VideoSubsystem
//
// Initializes SDL video and sets a few SDL configuration options.
//
ISDL20VideoSubsystem::ISDL20VideoSubsystem() : IVideoSubsystem()
{
	SDL_version linked, compiled;
	SDL_GetVersion(&linked);
	SDL_VERSION(&compiled);

	if (linked.major != compiled.major || linked.minor < compiled.minor)
	{
		I_FatalError("SDL version conflict ({}.{}.{} vs {}.{}.{} dll)\n",
			compiled.major, compiled.minor, compiled.patch,
			linked.major, linked.minor, linked.patch);
		return;
	}

	if (linked.minor != linked.patch || linked.patch != compiled.patch)
	{
		DPrintFmt("SDL version warning ({}.{}.{} vs {}.{}.{} dll)\n",
			compiled.major, compiled.minor, compiled.patch,
			linked.major, linked.minor, linked.patch);
	}

	if (SDL_InitSubSystem(SDL_INIT_VIDEO) == -1)
	{
		I_FatalError("Could not initialize SDL video.\n");
		return;
	}

	mVideoCapabilities = new ISDL20VideoCapabilities();

	mWindow = new ISDL20Window(320, 200, 8, WINDOW_Windowed, false);
}


//
// ISDL20VideoSubsystem::~ISDL20VideoSubsystem
//
ISDL20VideoSubsystem::~ISDL20VideoSubsystem()
{
	delete mWindow;
	delete mVideoCapabilities;

    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}


//
// ISDL20VideoSubsystem::getMonitorCount
//
int ISDL20VideoSubsystem::getMonitorCount() const
{
	return SDL_GetNumVideoDisplays();
}
#endif	// SDL20
