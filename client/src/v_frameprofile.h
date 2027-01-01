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
//    Splits the time between displayed frames into phases,
//    to be stacked correctly.
//    These are timed with instrumentation stopwatches named
//    Disp_*, so instrecord can export them.
//    The functions that take the most time during each phase have
//    their own stopwatches, named after the function.
//
//-----------------------------------------------------------------------------

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "m_instrumentation.h"

enum class FramePhase : uint8_t
{
	// In the order a frame is produced.
	SIMULATION, // Running gametics, including network and sound updates.
	SETUP,      // Input, video mode changes and preparing the view.
	BSP,        // Walking the BSP tree and culling the parts that can't be seen.
	WORLD_PREP, // Clipping and projecting the walls, planes and sprites to draw.
	WORLD_DRAW, // Drawing the pixels of the 3D view.
	HUD,        // Drawing the 2D elements: HUD, automap, menus and console.
	PRESENT,    // Copying the frame to the window, including waiting for vsync.
	OTHER,      // Anything not covered by another phase.
	IDLE,       // Sleeping until the next tic or frame is due (vsync/fps limit).
	COUNT,
};

constexpr size_t NUM_FRAME_PHASES = static_cast<size_t>(FramePhase::COUNT);

//
// V_SetFramePhase
//
// Stops the current phase's stopwatch and restarts that of the given phase.
// The clock isn't read if both are disabled.
// Returns the previous phase.
//
FramePhase V_SetFramePhase(FramePhase phase, StopwatchClock& clock);
FramePhase V_SetFramePhase(FramePhase phase);

//
// V_EndFrameProfile
//
// Marks the end of a frame by stopping the frame's stopwatches, ready for the
// display scheduler to sample them.
//
void V_EndFrameProfile();

//
// V_BeginFrameProfile
//
// Passes the samples of the frame that just ended on to the stopwatch graphs,
// and begins timing the next frame with the time the last one ended.
// Does nothing if no frame has ended since the last call.
//
void V_BeginFrameProfile();

// Records that a gametic was run during the current frame.
void V_CountTic();

//
// V_GetFramePhaseIndex
//
// Returns the position within the frame of the phase that is timed by the given
// stopwatch, -1 for the stopwatch of the whole frame, or NUM_FRAME_PHASES if it
// isn't used for a phase.
//
int V_GetFramePhaseIndex(const Stopwatch& stopwatch);

//
// FramePhaseScope
//
// Sets the current phase and restores the previous one when leaving the scope.
// Time spent in a nested scope only counts towards the nested phase.
//
class FramePhaseScope
{
public:
	explicit FramePhaseScope(FramePhase phase) : mPrevious(V_SetFramePhase(phase)) { }
	~FramePhaseScope() { V_SetFramePhase(mPrevious); }

	FramePhaseScope(const FramePhaseScope&) = delete;
	FramePhaseScope& operator=(const FramePhaseScope&) = delete;

	// Moves on to another phase without leaving the scope.
	// NOLINTNEXTLINE(readability-convert-member-functions-to-static) - needs a scope to restore
	void change(FramePhase phase) { V_SetFramePhase(phase); }

private:
	const FramePhase mPrevious;
};

//
// FrameTimer
//
// Stopwatches for the functions that take the most time, listed by the phase that
// they start in.
//
// NOTE: These overlap -- the time of a stopwatch includes that of everything
// that is called while it's running, so they can't be added up without accounting
// for the overlap.
//
enum class FrameTimer : uint8_t
{
	// Setup.
	GET_EVENTS,          // Reading the mouse and window events.
	ADJUST_VIDEO_MODE,   // Changing the video mode.
	RENDER_VIEW,         // The whole 3D view, up to and including the world drawing below.
	SETUP_FRAME,         // Setting up the camera and its lighting.
	INTERPOLATION,       // Moving sectors and scrollers to and from their positions between tics.
	PARTICLE_SUBSECTORS, // Sorting the particles into subsectors.

	// BSP.
	BSP_NODES,           // Walking the BSP tree, including everything done for each subsector.

	// World preparation, which includes the drawing that is started from it.
	SUBSECTOR,           // Adding the planes, things and lines of a subsector.
	FIND_PLANE,          // Searching for a matching visplane, or adding one.
	ADD_SPRITES,         // Projecting the things of a sector.
	PROJECT_PARTICLES,   // Projecting the particles of a subsector.
	ADD_LINE,            // Clipping the lines that face the camera.
	PREP_WALL,           // Calculating the heights and texture columns of a wall.
	STORE_WALL_RANGE,    // Setting up the visible part of a wall and drawing it.
	SOLID_SEGS,          // Clipping and drawing solid walls.
	NEARBY_VOXELS,       // Adding voxels that may poke out of a hidden subsector.
	DRAW_PLANES,         // Floors, ceilings and skies.
	SKY,                 // Skies.
	PORTALS,             // Skyboxes and stacked sectors, including the views inside of them.
	MASKED,              // Sprites, midtex with transparency and weapons.
	SORT_SPRITES,        // Sorting the sprites by distance.
	DRAW_SPRITE,         // Clipping and drawing sprites, voxels and particles.
	MASKED_SEGS,         // Midtex with transparency.
	PLAYER_SPRITES,      // Weapons.

	// World drawing, which is where the pixels are drawn.
	COLUMNS,             // Columns: walls, skies and sprites.
	SPANS,               // Spans: floors and ceilings.
	VOXELS,              // Voxels.
	PARTICLES,           // Particles.
	VIEW_BLEND,          // Tinting the whole view (item pickups, pain etc).

	// HUD.
	PALETTE,             // Damage, pickup and powerup tints.
	VIEW_BORDER,         // The border around a smaller view.
	STATUS_BAR,          // The status bar.
	EMULATED_SURFACE,    // Stretching an emulated low resolution to the screen.
	AUTOMAP,             // The automap.
	CTF_HUD,             // The flags of the CTF game mode.
	HUD,                 // The HUD, scoreboard and chat.
	INTERMISSION,        // The intermission between levels.
	FINALE,              // The end of an episode.
	WIPE,                // The screen wipe.
	TIMING_WIDGETS,      // The frame rate and stopwatch graphs.
	CONSOLE,             // The console and its notifications.
	MENU,                // The menu.

	// Presenting.
	FINISH_UPDATE,       // Everything needed to show the frame.
	UPDATE_TEXTURE,      // Uploading the frame to the graphics card.
	RENDER_PRESENT,      // Showing the frame, including waiting for vsync.
	COUNT,
};

// Indexed by FrameTimer.
extern const std::array<std::shared_ptr<Stopwatch>, static_cast<size_t>(FrameTimer::COUNT)>
    g_FrameTimerStopwatches;

// The same without the time of other timed functions they call, which can be added up.
extern StopwatchSelfTimes g_FrameSelfTimes;

// Returns the phase that the function of a timer belongs to.
[[nodiscard]] constexpr FramePhase V_GetFramePhase(FrameTimer timer)
{
	switch (timer)
	{
	case FrameTimer::GET_EVENTS:
	case FrameTimer::ADJUST_VIDEO_MODE:
	case FrameTimer::RENDER_VIEW:
	case FrameTimer::SETUP_FRAME:
	case FrameTimer::INTERPOLATION:
	case FrameTimer::PARTICLE_SUBSECTORS:
		return FramePhase::SETUP;
	case FrameTimer::BSP_NODES:
		return FramePhase::BSP;
	case FrameTimer::SUBSECTOR:
	case FrameTimer::FIND_PLANE:
	case FrameTimer::ADD_SPRITES:
	case FrameTimer::PROJECT_PARTICLES:
	case FrameTimer::ADD_LINE:
	case FrameTimer::PREP_WALL:
	case FrameTimer::STORE_WALL_RANGE:
	case FrameTimer::SOLID_SEGS:
	case FrameTimer::NEARBY_VOXELS:
	case FrameTimer::DRAW_PLANES:
	case FrameTimer::SKY:
	case FrameTimer::PORTALS:
	case FrameTimer::MASKED:
	case FrameTimer::SORT_SPRITES:
	case FrameTimer::DRAW_SPRITE:
	case FrameTimer::MASKED_SEGS:
	case FrameTimer::PLAYER_SPRITES:
		return FramePhase::WORLD_PREP;
	case FrameTimer::COLUMNS:
	case FrameTimer::SPANS:
	case FrameTimer::VOXELS:
	case FrameTimer::PARTICLES:
	case FrameTimer::VIEW_BLEND:
		return FramePhase::WORLD_DRAW;
	case FrameTimer::PALETTE:
	case FrameTimer::VIEW_BORDER:
	case FrameTimer::STATUS_BAR:
	case FrameTimer::EMULATED_SURFACE:
	case FrameTimer::AUTOMAP:
	case FrameTimer::CTF_HUD:
	case FrameTimer::HUD:
	case FrameTimer::INTERMISSION:
	case FrameTimer::FINALE:
	case FrameTimer::WIPE:
	case FrameTimer::TIMING_WIDGETS:
	case FrameTimer::CONSOLE:
	case FrameTimer::MENU:
		return FramePhase::HUD;
	case FrameTimer::FINISH_UPDATE:
	case FrameTimer::UPDATE_TEXTURE:
	case FrameTimer::RENDER_PRESENT:
		return FramePhase::PRESENT;
	default:
		return FramePhase::OTHER;
	}
}

// Returns the functions that belong to each phase, without the phases that have none.
[[nodiscard]] std::vector<StopwatchGroup> V_GetFrameStopwatchGroups();

//
// FrameTimerScope
//
// Adds time until it leaves the scope to the stopwatch of a function, and counts
// it towards the matching phase.
//
class FrameTimerScope
{
public:
	explicit FrameTimerScope(FrameTimer timer)
	{
		const auto index = static_cast<size_t>(timer);
		StopwatchClock clock;
		mPrevious = V_SetFramePhase(V_GetFramePhase(timer), clock);
		mStopwatch.start(*::g_FrameTimerStopwatches[index], clock);
		mSelfTime.start(::g_FrameSelfTimes, index, clock);
	}

	~FrameTimerScope()
	{
		StopwatchClock clock;
		mSelfTime.stop(clock);
		mStopwatch.stop(clock);
		V_SetFramePhase(mPrevious, clock);
	}

	FrameTimerScope(const FrameTimerScope&) = delete;
	FrameTimerScope& operator=(const FrameTimerScope&) = delete;

private:
	FramePhase         mPrevious;
	StopwatchScope     mStopwatch;
	StopwatchSelfScope mSelfTime;
};
