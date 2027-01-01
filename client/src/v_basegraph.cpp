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
//    Base class for the graphs that show how values change from sample to sample.
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include <algorithm>

#include "v_basegraph.h"

size_t BaseGraph::getIndex(const size_t age) const
{
	return (mNext + NUM_SAMPLES - 1 - age) % NUM_SAMPLES;
}

int BaseGraph::getHeight(const double value) const
{
	if (mMaximum <= mMinimum)
		return 0;

	const double highest = mHeight - 2;
	const double height = (value - mMinimum) / (mMaximum - mMinimum) * highest;
	return static_cast<int>(std::clamp(height, 0.0, highest));
}

void BaseGraph::setScale(const double minimum, const double maximum)
{
	mMinimum = minimum;
	mMaximum = maximum;
}

void BaseGraph::drawPlot(const int x, const int y) const
{
	const rectInt_t box = M_RectFromDimensions(v2int_t(x, y), v2int_t(mWidth, mHeight));

	drawSamples(box);
	drawFrame(box);
	drawLabels(box);
}

void BaseGraph::drawSeries(const rectInt_t& box, const samples_t& samples,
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
