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
//    Base for the graphs that show how long something took over time.
//
//-----------------------------------------------------------------------------

#pragma once

#include "i_time.h"
#include "v_basegraph.h"

//
// TimeGraph
//
// Adds a refresh interval, a scale suited to frame times, and lines for the time
// available at 60fps and 35fps.
//
// All values are in milliseconds.
//
class TimeGraph : public BaseGraph
{
public:
	// The time available for a frame at 60fps, and for one at 35fps/a full gametic.
	static constexpr double BASELINE_60FPS = 1000 / 60.0;
	static constexpr double BASELINE_35FPS = 1000 / 35.0;

protected:
	TimeGraph(int width, int height) : BaseGraph(width, height)
	{
		setScale(0.0, BASELINE_60FPS);
	}

	// Moves on to the next index, and refreshes the graph if it has been a second
	// since that was last done.
	void advance(dtime_t now);

	// Starts counting the time and samples until the next refresh from zero.
	void restartInterval(dtime_t now);

	// Doubles or halves the time of a 60fps frame until the value just barely fits.
	static double roundUp(double ms, double smallest);
	static double roundDown(double ms);

	// Called once per second to update the scale and any displayed statistics,
	// with the number of samples and the time since this was last done.
	virtual void refresh(int numSamples, dtime_t elapsed) = 0;

	// Draws the lines for 60fps and 35fps, and the border.
	void drawFrame(const rectInt_t& box) const override;

private:
	// Since the last refresh.
	int     mNumSamples = 0;
	dtime_t mLastRefresh = 0;
};
