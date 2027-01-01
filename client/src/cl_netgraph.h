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
//	Draw statistics about the network connection
//
//-----------------------------------------------------------------------------

#pragma once

#include <array>
#include <cstdint>
#include <string>

#include "doomdef.h"
#include "doomtype.h"
#include "i_time.h"
#include "v_basegraph.h"

//
// NetPlot
//
// Base for the plots of the netgraph, which show a value for each of the last tics
// as a bar. Every unit of the value has the same height, and anything that doesn't
// fit in the plot is cut off.
//
class NetPlot : public BaseGraph
{
public:
	static constexpr int NUM_TICS = 64;

	// Begins the next tic with the given value.
	void startTic(int value);

	// These change the value of the current tic.
	void set(int value);
	void add(int value);

protected:
	static constexpr int BAR_WIDTH = 2;

	NetPlot(const char* title, int unitHeight, int minimum, int maximum) noexcept;

	// The value of the given number of tics ago.
	[[nodiscard]] int getValue(int age) const;
	[[nodiscard]] int getHighest() const;

	// Height of the part of a value that fits in the plot in pixels, which is
	// negative for negative values.
	[[nodiscard]] int getBarHeight(int value) const;

	// Draws the bar of the given number of tics ago between two heights.
	static void drawBar(const rectInt_t& box, int age, int top, int bottom, uint8_t color);

	// Draws a horizontal line across the plot.
	static void drawLine(const rectInt_t& box, int y, uint8_t color);

	void drawLabels(const rectInt_t& box) const override;

	// Shown after the title.
	[[nodiscard]] virtual std::string getLabelValue() const { return {}; }

private:
	const char* mTitle;
	int         mUnitHeight;
	samples_t   mSamples{};
};

//
// NetSyncPlot
//
// Values above and below zero, with a line for the amount of interpolation.
//
class NetSyncPlot final : public NetPlot
{
public:
	NetSyncPlot(const char* title, int unitHeight, int limit) noexcept :
		NetPlot(title, unitHeight, -limit, limit) { }

	void setInterpolation(int value) { mInterpolation = value; }

protected:
	void drawSamples(const rectInt_t& box) const override;

private:
	int mInterpolation = 0;
};

//
// NetBarPlot
//
// Values that hang down from the top of the plot.
//
class NetBarPlot final : public NetPlot
{
public:
	// For tics without a value, which are marked in red.
	static constexpr int MISSING = -1;

	enum class label_t : uint8_t
	{
		TITLE,   // Only the title.
		LATEST,  // The latest value, or nothing if it's missing.
		HIGHEST, // The highest value that is shown.
	};

	struct style_t
	{
		int     unitHeight;
		int     maximum;
		uint8_t color;
		bool    unitLine; // Whether there is a line at the height of a single unit.
		label_t label;
	};

	NetBarPlot(const char* title, const style_t& style) noexcept :
		NetPlot(title, style.unitHeight, 0, style.maximum), mStyle(style) { }

protected:
	void drawSamples(const rectInt_t& box) const override;
	[[nodiscard]] std::string getLabelValue() const override;

private:
	style_t mStyle;
};

class NetGraph
{
public:
	NetGraph(int x, int y) noexcept;

	void setMisprediction(bool val);
	void setWorldIndexSync(int val);
	void setInterpolation(int val);
	void addTrafficIn(int val);
	void addTrafficOut(int val);
	void addPacketIn();
	void setReliableSendDepth(int val);
	void setReliableNonContiguousRetransmits(int val);
	void addServerSideMetrics(int reliablePacketsInFlightCount, int throttle);

	// Must be called at the start of a tic, before any of the above.
	void start(dtime_t now);
	void draw() const;

private:
	// The number of bytes that were sent and received during a tic.
	struct traffic_t
	{
		dtime_t time = 0; // When the tic started.
		int     in   = 0;
		int     out  = 0;
	};

	void drawTraffic(int x, int y, const char* title, int traffic_t::*direction,
	                 const char* unit) const;

	int mX;
	int mY;

	NetSyncPlot mWorldIndexSync;
	NetBarPlot  mMispredictions;
	NetBarPlot  mReliableSendDepth;
	NetBarPlot  mReliableNonContiguousRetransmits; // Drawn on top of the above.
	NetBarPlot  mServerQueueDepth;
	NetBarPlot  mPacketsIn;
	NetBarPlot  mServerThrottle;

	std::array<traffic_t, TICRATE> mTraffic{};
	size_t                         mTrafficIndex = 0; // Of the current tic.
};
