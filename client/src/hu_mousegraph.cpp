// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// Copyright (C) 1993-1996 by id Software, Inc.
// Copyright (C) 1998-2006 by Randy Heit (ZDoom).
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
//	Draw statistics about mouse input.
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include <algorithm>
#include <cmath>

#include "hu_mousegraph.h"

#include "v_text.h"
#include "v_video.h"
#include "i_video.h"

// Width and height of the graph, and the number of samples it shows.
static constexpr int GRAPH_SIZE = 64;
static constexpr int GRAPH_CENTER = GRAPH_SIZE / 2;

// The scale doesn't zoom in any further than this.
static constexpr double SMALLEST_LIMIT = 128.0;

MouseGraph mousegraph;

MouseGraph::MouseGraph() noexcept : BaseGraph(::GRAPH_SIZE, ::GRAPH_SIZE)
{
	setScale(-::SMALLEST_LIMIT, ::SMALLEST_LIMIT);
}

void MouseGraph::append(const int x, const int y)
{
	mSamplesX[getNextIndex()] = x;
	mSamplesY[getNextIndex()] = y;
	advance();

	double limit = ::SMALLEST_LIMIT;
	for (int age = 0; age < ::GRAPH_SIZE; age++)
	{
		const size_t index = getIndex(age);
		limit = std::max({limit, std::abs(mSamplesX[index]), std::abs(mSamplesY[index])});
	}
	setScale(-limit, limit);
}

void MouseGraph::draw(const int type)
{
	static constexpr int MARGIN_RIGHT = 10;
	static constexpr int TOP = 108;

	mType = type;
	drawPlot(I_GetSurfaceWidth() - ::GRAPH_SIZE - MARGIN_RIGHT, TOP);
}

int MouseGraph::getOffset(const double value) const
{
	return static_cast<int>(value * ::GRAPH_CENTER / getMaximum());
}

void MouseGraph::drawLabels(const rectInt_t& box) const
{
	static constexpr const char* TITLE = "Mouse X/Y";

	// It's wider than the graph, so line it up with the side nearest to the edge
	// of the screen.
	screen->DrawText(CR_GREY, box.max.x - V_StringWidth(TITLE), box.min.y - 8, TITLE);
}

void MouseGraph::drawSamples(const rectInt_t& box) const
{
	// Palette indices.
	static constexpr size_t COLOR_AXIS_X = 207;
	static constexpr size_t COLOR_AXIS_Y = 187;
	static constexpr size_t COLOR_LINE_X = 176;
	static constexpr size_t COLOR_LINE_Y = 200;
	static constexpr size_t COLOR_NEWEST = 160;
	static constexpr size_t COLOR_FADE = 80; // Gets darker with age.

	if (mType != TYPE_LINE and mType != TYPE_PLOT)
		return;

	const argb_t* colors = V_GetDefaultPalette()->basecolors;
	const v2int_t center(box.min.x + ::GRAPH_CENTER, box.min.y + ::GRAPH_CENTER);

	// Draws the pixel up and to the left of the given position.
	const auto draw_pixel = [](const int x, const int y, const argb_t color) {
		screen->Clear(x - 1, y - 1, x, y, color);
	};

	screen->Clear(center.x - 1, box.min.y, center.x, box.max.y, colors[COLOR_AXIS_Y]);
	screen->Clear(box.min.x, center.y - 1, box.max.x, center.y, colors[COLOR_AXIS_X]);

	// The newest sample is drawn last, on top of the others.
	for (int age = ::GRAPH_SIZE - 1; age >= 0; age--)
	{
		const size_t index = getIndex(age);
		const int x = center.x + getOffset(mSamplesX[index]);
		const int y = center.y - getOffset(mSamplesY[index]);

		if (mType == TYPE_PLOT)
		{
			draw_pixel(x, y, colors[age == 0 ? COLOR_NEWEST : COLOR_FADE + (age / 2)]);
		}
		else
		{
			// Y goes from left to right and X from bottom to top, newest first.
			draw_pixel(box.min.x + age, y, colors[COLOR_LINE_Y]);
			draw_pixel(x, box.max.y - age, colors[COLOR_LINE_X]);
		}
	}
}
