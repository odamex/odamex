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
//    Stopwatches for the parts of a gametic that take the most time.
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include <algorithm>

#include "m_instrumentation.h"
#include "p_instrumentation.h"

const std::array<std::shared_ptr<Stopwatch>, static_cast<size_t>(SimTimer::COUNT)>
    // NOLINTNEXTLINE(bugprone-throwing-static-initialization) - only allocates
    g_SimStopwatches = {
#ifdef CLIENT_APP
	SimInstr().CreateStopwatch("CL_RunTics"),
	SimInstr().CreateStopwatch("G_Ticker"),
	SimInstr().CreateStopwatch("CL_ReadPackets"),
	SimInstr().CreateStopwatch("CL_SendCmd"),
	SimInstr().CreateStopwatch("CL_SimulateWorld"),
	SimInstr().CreateStopwatch("CL_PredictWorld"),
	SimInstr().CreateStopwatch("NetUpdate"),
	SimInstr().CreateStopwatch("CL_TicInterpolation"),
	SimInstr().CreateStopwatch("S_StartSound"),
	SimInstr().CreateStopwatch("S_UpdateSounds"),
	SimInstr().CreateStopwatch("S_UpdateMusic"),
#endif
	SimInstr().CreateStopwatch("P_Ticker"),
	SimInstr().CreateStopwatch("P_RunThinkers"),
	SimInstr().CreateStopwatch("P_MobjThinker"),
	SimInstr().CreateStopwatch("P_PlayerThink"),
	SimInstr().CreateStopwatch("P_RunScripts"),
	SimInstr().CreateStopwatch("P_XYMovement"),
	SimInstr().CreateStopwatch("P_ZMovement"),
	SimInstr().CreateStopwatch("P_SetMobjState"),
	SimInstr().CreateStopwatch("A_Look"),
	SimInstr().CreateStopwatch("A_Chase"),
	SimInstr().CreateStopwatch("P_LookForTargets"),
	SimInstr().CreateStopwatch("P_NoiseAlert"),
	SimInstr().CreateStopwatch("P_Move"),
	SimInstr().CreateStopwatch("P_TryMove"),
	SimInstr().CreateStopwatch("P_CheckPosition"),
	SimInstr().CreateStopwatch("P_BlockThings"),
	SimInstr().CreateStopwatch("P_BlockLines"),
	SimInstr().CreateStopwatch("P_PathTraverse"),
	SimInstr().CreateStopwatch("P_CheckSight"),
	SimInstr().CreateStopwatch("P_LinkActor"),
	SimInstr().CreateStopwatch("P_RadiusAttack"),
	SimInstr().CreateStopwatch("P_ChangeSector"),
	SimInstr().CreateStopwatch("P_UpdateSpecials"),
	SimInstr().CreateStopwatch("P_RunHordeTics"),
	SimInstr().CreateStopwatch("P_ThinkParticles"),
	SimInstr().CreateStopwatch("P_RunEffects"),
};

// NOLINTNEXTLINE(bugprone-throwing-static-initialization) - only allocates
StopwatchSelfTimes g_SimSelfTimes(::g_SimStopwatches);

namespace
{

// Indexed by SimCategory.
// NOLINTNEXTLINE(bugprone-throwing-static-initialization) - only allocates
const std::array<std::shared_ptr<Stopwatch>, NUM_SIM_CATEGORIES> g_CategoryStopwatches = {
#ifdef CLIENT_APP
	SimInstr().CreateStopwatch("Tic_Input"),
#endif
	SimInstr().CreateStopwatch("Tic_Network"),
#ifdef CLIENT_APP
	SimInstr().CreateStopwatch("Tic_Interp"),
	SimInstr().CreateStopwatch("Tic_Prediction"),
#endif
	SimInstr().CreateStopwatch("Tic_Players"),
	SimInstr().CreateStopwatch("Tic_Thinkers"),
	SimInstr().CreateStopwatch("Tic_Movement"),
	SimInstr().CreateStopwatch("Tic_Monsters"),
	SimInstr().CreateStopwatch("Tic_Blockmap"),
	SimInstr().CreateStopwatch("Tic_Sight"),
	SimInstr().CreateStopwatch("Tic_World"),
#ifdef CLIENT_APP
	SimInstr().CreateStopwatch("Tic_Sound"),
#endif
	SimInstr().CreateStopwatch("Tic_Other"),
};

Stopwatch& P_GetCategoryStopwatch(SimCategory category)
{
	return *::g_CategoryStopwatches[static_cast<size_t>(category)];
}

} // namespace

int P_GetSimCategoryIndex(const Stopwatch& stopwatch)
{
	const auto it = std::ranges::find(::g_CategoryStopwatches, &stopwatch,
	                                  &std::shared_ptr<Stopwatch>::get);
	return static_cast<int>(it - ::g_CategoryStopwatches.begin());
}

std::vector<StopwatchGroup> P_GetSimStopwatchGroups()
{
	std::vector<StopwatchGroup> groups;
	groups.reserve(NUM_SIM_CATEGORIES);
	for (const auto& stopwatch : ::g_CategoryStopwatches)
		groups.push_back({.name = stopwatch->GetName(), .category = stopwatch, .stopwatches = {}});

	for (size_t i = 0; i < ::g_SimStopwatches.size(); i++)
	{
		const SimCategory category = P_GetSimCategory(static_cast<SimTimer>(i));
		if (category != SimCategory::COUNT)
			groups[static_cast<size_t>(category)].stopwatches.push_back(::g_SimStopwatches[i]);
	}

#ifdef SERVER_APP
	// The server has its own stopwatches for these.
	for (const auto& [name, stopwatch] : SimInstr().Find("SV_(GetPackets|WriteCommands|SendPackets)"))
		groups[static_cast<size_t>(SimCategory::NETWORK)].stopwatches.push_back(stopwatch);
#endif

	std::erase_if(groups, [](const StopwatchGroup& group) { return group.stopwatches.empty(); });
	return groups;
}

SimTicScope::SimTicScope()
{
	s_isRunning = true;
	SimCategoryScope::s_isTracking =
	    std::ranges::any_of(::g_CategoryStopwatches, &Stopwatch::IsEnabled,
	                        [](const auto& stopwatch) -> const Stopwatch& { return *stopwatch; });
	SimCategoryScope::s_current = SimCategory::OTHER;
	P_GetCategoryStopwatch(SimCategory::OTHER).Restart();
}

SimTicScope::~SimTicScope()
{
	P_GetCategoryStopwatch(SimCategoryScope::s_current).Stop();
	SimCategoryScope::s_isTracking = false;
	s_isRunning = false;
}

void SimCategoryScope::change(SimCategory category, uint64_t now)
{
	P_GetCategoryStopwatch(s_current).Stop(now);
	P_GetCategoryStopwatch(category).Restart(now);
	s_current = category;
}
