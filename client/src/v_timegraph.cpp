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

#include <algorithm>

#include "v_timegraph.h"

size_t TimeGraph::getIndex(const size_t age) const
{
	return (mNext + NUM_SAMPLES - 1 - age) % NUM_SAMPLES;
}

int TimeGraph::getHeight(const double ms) const
{
	if (mMaximum <= mMinimum)
		return 0;

	const double highest = mHeight - 2;
	const double height = (ms - mMinimum) / (mMaximum - mMinimum) * highest;
	return static_cast<int>(std::clamp(height, 0.0, highest));
}

void TimeGraph::advance(const dtime_t now)
{
	static const dtime_t REFRESH_INTERVAL = I_ConvertTimeFromMs(1000);

	mNext = (mNext + 1) % NUM_SAMPLES;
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

void TimeGraph::setScale(const double minimum, const double maximum)
{
	mMinimum = minimum;
	mMaximum = maximum;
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

void TimeGraph::drawPlot(const int x, const int y) const
{
	static constexpr uint8_t BORDER_GREY = 0xcb;

	const rectInt_t box = M_RectFromDimensions(v2int_t(x, y), v2int_t(mWidth, mHeight));

	drawSamples(box);

	// The time available for both a tic and a frame at 60fps.
	const auto draw_baseline = [&](const double ms, const argb_t color) {
		if (ms > mMinimum and ms <= mMaximum)
		{
			const int liney = box.max.y - getHeight(ms);
			screen->Line(v2int_t(box.min.x, liney), v2int_t(box.max.x, liney), color);
		}
	};
	draw_baseline(BASELINE_35FPS, argb_t(0x00, 0x00, 0xff));
	draw_baseline(BASELINE_60FPS, argb_t(0x00, 0xff, 0x00));

	screen->Box(box, argb_t(BORDER_GREY, BORDER_GREY, BORDER_GREY));

	drawLabels(box);
}

void TimeGraph::drawSeries(const rectInt_t& box, const samples_t& samples,
                           const argb_t color) const
{
	// The bottom row is covered by the box.
	const auto get_y = [&](const size_t age) {
		return box.max.y - std::max(getHeight(samples[getIndex(age)]), 1);
	};

	// The newest sample is on the right.
	for (size_t age = 1; age < getNumVisible(); age++)
	{
		const int linex = box.max.x - static_cast<int>(age);
		screen->Line(v2int_t(linex, get_y(age - 1)), v2int_t(linex - 1, get_y(age)), color);
	}
}
