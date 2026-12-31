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
//    Live graphs of instrumentation stopwatches.
//
//-----------------------------------------------------------------------------

#pragma once

#include "i_time.h"

// Adds the latest samples of the display stopwatches to their graphs, along with
// the number of gametics that were run.
// Has to be called once for every sample, with the time that the sampled frame ended.
// The simulation graphs use this to get their time per frame.
void V_SampleDisplayGraphs(int tics, dtime_t endTime);

// Adds the latest samples of the simulation stopwatches to their graphs.
// Has to be called once for every sample.
void V_SampleSimGraphs();

void V_DrawStopwatchGraphs();
