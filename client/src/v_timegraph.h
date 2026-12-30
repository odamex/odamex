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

#include <array>

#include "i_time.h"
#include "m_vectors.h"
#include "v_video.h"

//
// TimeGraph
//
// Keeps track of the position, scale and refresh interval of a graph and draws
// its plot.
//
// The samples themselves are stored by the derived graphs, which can
// have any number of them for each point in time.
// 
// All values are in milliseconds.
//
class TimeGraph
{
public:
	// The time available for a frame at 60fps, and for one at 35fps/a full gametic.
	static constexpr double BASELINE_60FPS = 1000 / 60.0;
	static constexpr double BASELINE_35FPS = 1000 / 35.0;

	static constexpr size_t NUM_SAMPLES = 256; // Limits the width of the plot.
	using samples_t = std::array<double, NUM_SAMPLES>;

	virtual ~TimeGraph() = default;

	// Draws the plot and everything that belongs to it.
	void drawPlot(int x, int y) const;

protected:
	TimeGraph(int width, int height) : mWidth(width), mHeight(height) { }

	// Index to store the samples at before calling advance.
	[[nodiscard]] size_t getNextIndex() const { return mNext; }

	// Index of the sample taken the given number of samples ago.
	[[nodiscard]] size_t getIndex(size_t age) const;

	// Number of samples that fit in the plot.
	[[nodiscard]] size_t getNumVisible() const { return mWidth - 1; }

	// Moves on to the next index, and refreshes the graph if it has been a second
	// since that was last done.
	void advance(dtime_t now);

	// Starts counting the time and samples until the next refresh from zero.
	void restartInterval(dtime_t now);

	// Values at the bottom and top of the plot.
	[[nodiscard]] double getMinimum() const { return mMinimum; }
	[[nodiscard]] double getMaximum() const { return mMaximum; }
	void setScale(double minimum, double maximum);

	// Doubles or halves the time of a 60fps frame until the value just barely fits.
	static double roundUp(double ms, double smallest);
	static double roundDown(double ms);

	// Height of a value above the bottom of the plot in pixels.
	[[nodiscard]] int getHeight(double ms) const;

	// Connects the visible samples with a line.
	void drawSeries(const rectInt_t& box, const samples_t& samples, argb_t color) const;

	// Called once per second to update the scale and any displayed statistics,
	// with the number of samples and the time since this was last done.
	virtual void refresh(int numSamples, dtime_t elapsed) = 0;

	virtual void drawSamples(const rectInt_t& box) const = 0;
	virtual void drawLabels(const rectInt_t& box) const = 0;

private:
	int    mWidth;
	int    mHeight;
	size_t mNext = 0;

	double mMinimum = 0.0;
	double mMaximum = BASELINE_60FPS;

	// Since the last refresh.
	int     mNumSamples = 0;
	dtime_t mLastRefresh = 0;
};
