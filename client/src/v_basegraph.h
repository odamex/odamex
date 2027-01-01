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

#pragma once

#include <array>

#include "m_vectors.h"
#include "v_video.h"

//
// BaseGraph
//
// Keeps track of the position and scale of a graph and draws its plot.
//
// The samples themselves are stored by the derived graphs, which can have any
// number of them for each point in time.
//
// The values can be of any unit.
//
class BaseGraph
{
public:
	static constexpr size_t NUM_SAMPLES = 256; // Limits the width of the plot.
	using samples_t = std::array<double, NUM_SAMPLES>;

	virtual ~BaseGraph() = default;

	// Draws the plot and everything that belongs to it.
	void drawPlot(int x, int y) const;

protected:
	BaseGraph(int width, int height) : mWidth(width), mHeight(height) { }

	// Index to store the samples at before calling advance.
	[[nodiscard]] size_t getNextIndex() const { return mNext; }

	// Index of the sample taken the given number of samples ago.
	[[nodiscard]] size_t getIndex(size_t age) const;

	// Number of samples that fit in the plot.
	[[nodiscard]] size_t getNumVisible() const { return mWidth - 1; }

	// Moves on to the next index.
	void advance() { mNext = (mNext + 1) % NUM_SAMPLES; }

	// Values at the bottom and top of the plot.
	[[nodiscard]] double getMinimum() const { return mMinimum; }
	[[nodiscard]] double getMaximum() const { return mMaximum; }
	void setScale(double minimum, double maximum);

	// Height of a value above the bottom of the plot in pixels.
	[[nodiscard]] int getHeight(double value) const;

	// Connects the visible samples with a line.
	void drawSeries(const rectInt_t& box, const samples_t& samples, argb_t color) const;

	// Called by drawPlot in this order.
	//
	// The frame is anything that goes on top of
	// the samples but isn't text, like a border.
	virtual void drawSamples(const rectInt_t& box) const = 0;
	virtual void drawFrame(const rectInt_t& /*box*/) const { }
	virtual void drawLabels(const rectInt_t& box) const = 0;

private:
	int    mWidth;
	int    mHeight;
	size_t mNext = 0;

	double mMinimum = 0.0;
	double mMaximum = 1.0;
};
