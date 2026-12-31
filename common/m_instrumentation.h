// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// Copyright (C) 2026 by Jim Thoenen.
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
//  Singletons for coordinating the enablement and recording of multiple timing
//  instrumentation Stopwatches.
//
//-----------------------------------------------------------------------------

#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "StopwatchManager.h"
#include "Stopwatch.h"

// The stopwatches that can be added up to get the time of a whole tic or frame.
constexpr const char* SIM_PRESET_REGEX     = "Tic_.*";
constexpr const char* DISPLAY_PRESET_REGEX = "Disp_(?!Frame).*";

inline StopwatchManager& SimInstr()     { static StopwatchManager simInstance;     return simInstance; }
inline StopwatchManager& DisplayInstr() { static StopwatchManager displayInstance; return displayInstance; }

// The stopwatches of the functions that belong to a category.
struct StopwatchGroup
{
	std::string                             name;
	std::shared_ptr<Stopwatch>              category; // Times the category itself.
	std::vector<std::shared_ptr<Stopwatch>> stopwatches;
};

// Finds a group by name, in which the prefix is optional: both 'Tic_Sight' and 'sight' work.
// Returns nullptr if there is none.
[[nodiscard]] const StopwatchGroup* FindStopwatchGroup(const std::vector<StopwatchGroup>& groups,
                                                       std::string_view i_name);

// Prints the names that FindStopwatchGroup accepts, without their prefix.
void PrintStopwatchGroups(const std::vector<StopwatchGroup>& groups, std::string_view i_managerName);
