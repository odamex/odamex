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


#include "odamex.h"

#include "v_timegraph.h"

void TimeGraph::advance(const dtime_t now)
{
	static const dtime_t REFRESH_INTERVAL = I_ConvertTimeFromMs(1000);

	BaseGraph::advance();
	mNumSamples++;

	const dtime_t elapsed = now - mLastRefresh;
	if (elapsed >= REFRESH_INTERVAL)
	{
		refresh(mNumSamples, elapsed);
		restartInterval(now);
	}
}

void TimeGraph::restartInterval(const dtime_t now)
{
	mNumSamples = 0;
	mLastRefresh = now;
}

double TimeGraph::roundUp(const double ms, const double smallest)
{
	double rounded = BASELINE_60FPS;
	while (rounded < ms)
		rounded *= 2;
	while (rounded / 2 >= ms and rounded > smallest)
		rounded /= 2;
	return rounded;
}

double TimeGraph::roundDown(const double ms)
{
	if (ms <= 0.0)
		return 0.0;

	double rounded = BASELINE_60FPS;
	while (rounded > ms)
		rounded /= 2;
	return rounded;
}

void TimeGraph::drawFrame(const rectInt_t& box) const
{
	static constexpr uint8_t BORDER_GREY = 0xcb;

	// The time available for both a tic and a frame at 60fps.
	const auto draw_baseline = [&](const double ms, const argb_t color) {
		if (ms > getMinimum() and ms <= getMaximum())
		{
			const int liney = box.max.y - getHeight(ms);
			screen->Line(v2int_t(box.min.x, liney), v2int_t(box.max.x, liney), color);
		}
	};
	draw_baseline(BASELINE_35FPS, argb_t(0x00, 0x00, 0xff));
	draw_baseline(BASELINE_60FPS, argb_t(0x00, 0xff, 0x00));

	screen->Box(box, argb_t(BORDER_GREY, BORDER_GREY, BORDER_GREY));
}
