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

// NOLINTNEXTLINE(bugprone-throwing-static-initialization) - only allocates
const decltype(::g_FrameTimerStopwatches) g_FrameTimerStopwatches = std::to_array<std::shared_ptr<Stopwatch>>({
	// Setup
	DisplayInstr().CreateStopwatch("I_GetEvents"),
	DisplayInstr().CreateStopwatch("V_AdjustVideoMode"),
	DisplayInstr().CreateStopwatch("R_RenderView"),
	DisplayInstr().CreateStopwatch("R_SetupFrame"),
	DisplayInstr().CreateStopwatch("R_Interpolation"),
	DisplayInstr().CreateStopwatch("R_FindParticleSubsectors"),
	// BSP
	DisplayInstr().CreateStopwatch("R_RenderBSPNode"),
	// World preparation
	DisplayInstr().CreateStopwatch("R_Subsector"),
	DisplayInstr().CreateStopwatch("R_FindPlane"),
	DisplayInstr().CreateStopwatch("R_AddSprites"),
	DisplayInstr().CreateStopwatch("R_ProjectParticle"),
	DisplayInstr().CreateStopwatch("R_AddLine"),
	DisplayInstr().CreateStopwatch("R_PrepWall"),
	DisplayInstr().CreateStopwatch("R_StoreWallRange"),
	DisplayInstr().CreateStopwatch("R_RenderSolidSegRange"),
	DisplayInstr().CreateStopwatch("VX_NearbySprites"),
	DisplayInstr().CreateStopwatch("R_DrawPlanes"),
	DisplayInstr().CreateStopwatch("R_RenderSkyRange"),
	DisplayInstr().CreateStopwatch("R_DrawPortals"),
	DisplayInstr().CreateStopwatch("R_DrawMasked"),
	DisplayInstr().CreateStopwatch("R_SortVisSprites"),
	DisplayInstr().CreateStopwatch("R_DrawSprite"),
	DisplayInstr().CreateStopwatch("R_RenderMaskedSegRange"),
	DisplayInstr().CreateStopwatch("R_DrawPlayerSprites"),
	// World drawing
	DisplayInstr().CreateStopwatch("R_RenderColumnRange"),
	DisplayInstr().CreateStopwatch("R_MakeSpans"),
	DisplayInstr().CreateStopwatch("VX_DrawVoxel"),
	DisplayInstr().CreateStopwatch("R_DrawParticle"),
	DisplayInstr().CreateStopwatch("R_ViewBlend"),
	// HUD
	DisplayInstr().CreateStopwatch("V_DoPaletteEffects"),
	DisplayInstr().CreateStopwatch("R_DrawViewBorder"),
	DisplayInstr().CreateStopwatch("ST_Drawer"),
	DisplayInstr().CreateStopwatch("I_BlitEmulatedSurface"),
	DisplayInstr().CreateStopwatch("AM_Drawer"),
	DisplayInstr().CreateStopwatch("CTF_DrawHud"),
	DisplayInstr().CreateStopwatch("HU_Drawer"),
	DisplayInstr().CreateStopwatch("WI_Drawer"),
	DisplayInstr().CreateStopwatch("F_Drawer"),
	DisplayInstr().CreateStopwatch("Wipe_Drawer"),
	DisplayInstr().CreateStopwatch("D_DrawTimingWidgets"),
	DisplayInstr().CreateStopwatch("C_DrawConsole"),
	DisplayInstr().CreateStopwatch("M_Drawer"),
	// Presenting
	DisplayInstr().CreateStopwatch("I_FinishUpdate"),
	DisplayInstr().CreateStopwatch("SDL_UpdateTexture"),
	DisplayInstr().CreateStopwatch("SDL_RenderPresent"),
});

// NOLINTNEXTLINE(bugprone-throwing-static-initialization) - only allocates
StopwatchSelfTimes g_FrameSelfTimes(::g_FrameTimerStopwatches);

FramePhase V_SetFramePhase(FramePhase phase, StopwatchClock& clock)
{
	const FramePhase previous = ::g_CurrentPhase;
	if (phase == previous)
		return previous;

	Stopwatch& previous_stopwatch = V_GetPhaseStopwatch(previous);
	Stopwatch& stopwatch = V_GetPhaseStopwatch(phase);

	// The renderer changes phase often enough for reading the clock to matter.
	if (previous_stopwatch.IsEnabled() or stopwatch.IsEnabled())
	{
		previous_stopwatch.Stop(clock.Now());
		stopwatch.Restart(clock.Now());
	}

	::g_CurrentPhase = phase;
	Stopwatch::SetCurrentSection(static_cast<int>(phase));
	return previous;
}

FramePhase V_SetFramePhase(FramePhase phase)
{
	StopwatchClock clock;
	return V_SetFramePhase(phase, clock);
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

std::vector<StopwatchGroup> V_GetFrameStopwatchGroups()
{
	std::vector<StopwatchGroup> groups;
	groups.reserve(NUM_FRAME_PHASES);
	for (const stopwatchPtr_t& stopwatch : ::g_PhaseStopwatches)
		groups.push_back({.name = stopwatch->GetName(), .category = stopwatch, .stopwatches = {}});

	for (size_t i = 0; i < ::g_FrameTimerStopwatches.size(); i++)
	{
		const FramePhase phase = V_GetFramePhase(static_cast<FrameTimer>(i));
		groups[static_cast<size_t>(phase)].stopwatches.push_back(::g_FrameTimerStopwatches[i]);
	}

	std::erase_if(groups, [](const StopwatchGroup& group) { return group.stopwatches.empty(); });
	return groups;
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
