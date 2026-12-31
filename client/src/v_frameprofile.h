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
//
//-----------------------------------------------------------------------------

#pragma once

#include <cstddef>
#include <cstdint>

class Stopwatch;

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
	COUNT
};

constexpr size_t NUM_FRAME_PHASES = static_cast<size_t>(FramePhase::COUNT);

//
// V_SetFramePhase
//
// Stops the current phase's stopwatch and restarts that of the given phase.
// The clock isn't read if both are disabled.
// Returns the previous phase.
//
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
