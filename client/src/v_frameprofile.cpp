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


#include "odamex.h"

#include <algorithm>
#include <array>

#include "m_instrumentation.h"
#include "v_frameprofile.h"
#include "v_instgraph.h"

namespace
{

using stopwatchPtr_t = std::shared_ptr<Stopwatch>;

// Indexed by FramePhase.
// NOLINTNEXTLINE(bugprone-throwing-static-initialization) - only allocates
const std::array<stopwatchPtr_t, NUM_FRAME_PHASES> g_PhaseStopwatches = {
	DisplayInstr().CreateStopwatch("Disp_Simulation"),
	DisplayInstr().CreateStopwatch("Disp_Setup"),
	DisplayInstr().CreateStopwatch("Disp_BSP"),
	DisplayInstr().CreateStopwatch("Disp_WorldPrep"),
	DisplayInstr().CreateStopwatch("Disp_WorldDraw"),
	DisplayInstr().CreateStopwatch("Disp_HUD"),
	DisplayInstr().CreateStopwatch("Disp_Present"),
	DisplayInstr().CreateStopwatch("Disp_Other"),
	DisplayInstr().CreateStopwatch("Disp_Idle"),
};

// Everything from one frame to the next, including idle time.
// NOLINTNEXTLINE(bugprone-throwing-static-initialization) - only allocates
const stopwatchPtr_t g_FrameStopwatch =
    DisplayInstr().CreateStopwatch("Disp_Frame");

FramePhase g_CurrentPhase = FramePhase::OTHER;
int g_TicCount = 0; // Number of gametics run during the current frame.
dtime_t g_FrameEndTime = 0; // 0 while a frame is being timed.

Stopwatch& V_GetPhaseStopwatch(FramePhase phase)
{
	return *::g_PhaseStopwatches[static_cast<size_t>(phase)];
}

} // namespace

FramePhase V_SetFramePhase(FramePhase phase)
{
	const FramePhase previous = ::g_CurrentPhase;
	Stopwatch& previous_stopwatch = V_GetPhaseStopwatch(previous);
	Stopwatch& stopwatch = V_GetPhaseStopwatch(phase);

	// The renderer changes phase often enough for reading the clock to matter.
	if (previous_stopwatch.IsEnabled() or stopwatch.IsEnabled())
	{
		const dtime_t now = I_GetTime();
		previous_stopwatch.Stop(now);
		stopwatch.Restart(now);
	}

	::g_CurrentPhase = phase;
	Stopwatch::SetCurrentSection(static_cast<int>(phase));
	return previous;
}

void V_CountTic()
{
	::g_TicCount++;
}

int V_GetFramePhaseIndex(const Stopwatch& stopwatch)
{
	if (&stopwatch == ::g_FrameStopwatch.get())
		return -1;

	const auto it = std::ranges::find(::g_PhaseStopwatches, &stopwatch, &stopwatchPtr_t::get);
	return static_cast<int>(it - ::g_PhaseStopwatches.begin());
}

void V_EndFrameProfile()
{
	::g_FrameEndTime = I_GetTime();

	V_GetPhaseStopwatch(::g_CurrentPhase).Stop(::g_FrameEndTime);
	::g_FrameStopwatch->Stop(::g_FrameEndTime);
}

void V_BeginFrameProfile()
{
	if (::g_FrameEndTime == 0)
		return;

	// Taking the samples and writing the recording is part of the new frame.
	::g_FrameStopwatch->Restart(::g_FrameEndTime);
	V_GetPhaseStopwatch(::g_CurrentPhase).Restart(::g_FrameEndTime);

	V_SampleDisplayGraphs(::g_TicCount, ::g_FrameEndTime);
	::g_TicCount = 0;
	::g_FrameEndTime = 0;
}
