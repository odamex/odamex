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


#include "odamex.h"

#include <algorithm>
#include <cmath>

#include "cl_netgraph.h"

#include "i_video.h"
#include "SequenceQueueEntryType.h"
#include "st_stuff.h"
#include "v_text.h"
#include "v_video.h"

namespace
{

constexpr int FONT_HEIGHT = 8;

// Palette indices.
constexpr uint8_t NET_ZERO_LINE = 0;
constexpr uint8_t NET_INTERPOLATION = 1;
constexpr uint8_t NET_PINK = 16;
constexpr uint8_t NET_BEHIND = 152;
constexpr uint8_t NET_YELLOW = 160;
constexpr uint8_t NET_RED = 176;

constexpr int MAX_WORLD_INDEX = 6;
constexpr int MAX_QUEUE_DEPTH = static_cast<int>(DEFAULT_RELIABILITY_QUEUE_SIZE);
constexpr int MAX_THROTTLE = 100; // Simply made up. We don't really have a limit here other than visual.

using label_t = NetBarPlot::label_t;

constexpr NetBarPlot::style_t MISPREDICTION_STYLE = {
	.unitHeight = 2,
	.maximum = 1,
	.color = NET_RED,
	.unitLine = true,
	.label = label_t::TITLE,
};
constexpr NetBarPlot::style_t SEND_DEPTH_STYLE = {
	.unitHeight = 4,
	.maximum = 28,
	.color = NET_YELLOW,
	.unitLine = true,
	.label = label_t::LATEST,
};
constexpr NetBarPlot::style_t RETRANSMIT_STYLE = {
	.unitHeight = 4,
	.maximum = 28,
	.color = NET_RED,
	.unitLine = true,
	.label = label_t::TITLE,
};
constexpr NetBarPlot::style_t SERVER_DEPTH_STYLE = {
	.unitHeight = 4,
	.maximum = 28,
	.color = NET_PINK,
	.unitLine = true,
	.label = label_t::LATEST,
};
constexpr NetBarPlot::style_t PACKET_STYLE = {
	.unitHeight = 1,
	.maximum = 96,
	.color = NET_RED,
	.unitLine = false,
	.label = label_t::HIGHEST,
};
constexpr NetBarPlot::style_t THROTTLE_STYLE = {
	.unitHeight = 4,
	.maximum = MAX_THROTTLE,
	.color = NET_PINK,
	.unitLine = true,
	.label = label_t::LATEST,
};

// Fills an area with a palette color, leaving out what isn't on the screen or
// would cover the status bar.
void CL_FillNetGraphArea(const int left, const int top, const int right, const int bottom,
                         const uint8_t color)
{
	const int surface_width = I_GetSurfaceWidth();
	const int clipped_right = std::min(surface_width, right);
	const int clipped_bottom = std::min(bottom, ST_StatusBarY(surface_width, I_GetSurfaceHeight()));

	if (left < clipped_right and top < clipped_bottom)
		screen->Clear(left, top, clipped_right, clipped_bottom, V_GetDefaultPalette()->basecolors[color]);
}

} // namespace

NetPlot::NetPlot(const char* title, const int unitHeight, const int minimum, const int maximum) noexcept :
	BaseGraph(NUM_TICS * BAR_WIDTH, (maximum - minimum) * unitHeight), mTitle(title),
	mUnitHeight(unitHeight)
{
	setScale(minimum, maximum);
}

void NetPlot::startTic(const int value)
{
	mSamples[getNextIndex()] = value;
	advance();
}

void NetPlot::set(const int value)
{
	mSamples[getIndex(0)] = value;
}

void NetPlot::add(const int value)
{
	mSamples[getIndex(0)] += value;
}

int NetPlot::getValue(const int age) const
{
	return static_cast<int>(mSamples[getIndex(age)]);
}

int NetPlot::getHighest() const
{
	int highest = 0;
	for (int age = 0; age < NUM_TICS; age++)
		highest = std::max(highest, getValue(age));
	return highest;
}

int NetPlot::getBarHeight(const int value) const
{
	return static_cast<int>(std::clamp<double>(value, getMinimum(), getMaximum())) * mUnitHeight;
}

void NetPlot::drawBar(const rectInt_t& box, const int age, const int top, const int bottom,
                      const uint8_t color)
{
	// The newest tic is on the right.
	const int left = box.min.x + ((NUM_TICS - 1 - age) * BAR_WIDTH);
	CL_FillNetGraphArea(left, top, left + BAR_WIDTH, bottom, color);
}

void NetPlot::drawLine(const rectInt_t& box, const int y, const uint8_t color)
{
	CL_FillNetGraphArea(box.min.x, y, box.min.x + (NUM_TICS * BAR_WIDTH), y + 1, color);
}

void NetPlot::drawLabels(const rectInt_t& box) const
{
	screen->DrawText(CR_GREY, box.min.x, box.min.y - FONT_HEIGHT, (mTitle + getLabelValue()).c_str());
}

void NetSyncPlot::drawSamples(const rectInt_t& box) const
{
	const int centery = box.min.y + getBarHeight(MAX_WORLD_INDEX);

	drawLine(box, centery, NET_ZERO_LINE);

	for (int age = 0; age < NUM_TICS; age++)
	{
		const int y = centery - getBarHeight(getValue(age));
		drawBar(box, age, std::min(y, centery), std::max(y, centery),
		        y < centery ? NET_YELLOW : NET_BEHIND);
	}

	if (mInterpolation > 0)
		drawLine(box, centery - getBarHeight(mInterpolation), NET_INTERPOLATION);
}

void NetBarPlot::drawSamples(const rectInt_t& box) const
{
	if (mStyle.unitLine)
		drawLine(box, box.min.y + getBarHeight(1), NET_ZERO_LINE);

	for (int age = 0; age < NUM_TICS; age++)
	{
		const int value = getValue(age);
		const bool missing = value == MISSING;
		drawBar(box, age, box.min.y, box.min.y + getBarHeight(missing ? 1 : value),
		        missing ? NET_RED : mStyle.color);
	}
}

std::string NetBarPlot::getLabelValue() const
{
	if (mStyle.label == label_t::HIGHEST)
		return fmt::format(": {:5}", getHighest());
	if (mStyle.label == label_t::LATEST)
		return getValue(0) == MISSING ? ": " : fmt::format(": {}", getValue(0));
	return {};
}

NetGraph::NetGraph(const int x, const int y) noexcept :
	mX(x), mY(y),
	mWorldIndexSync("World Index Sync", 4, MAX_WORLD_INDEX),
	mMispredictions("Mispredictions", MISPREDICTION_STYLE),
	mReliableSendDepth("Reliable Send PIF", SEND_DEPTH_STYLE),
	mReliableNonContiguousRetransmits("", RETRANSMIT_STYLE),
	mServerQueueDepth("Server Reliable PIF", SERVER_DEPTH_STYLE),
	mPacketsIn("Packets In", PACKET_STYLE),
	mServerThrottle("Server Throttle", THROTTLE_STYLE)
{
}

void NetGraph::setMisprediction(const bool val)
{
	mMispredictions.set(val ? 1 : 0);
}

void NetGraph::setWorldIndexSync(const int val)
{
	mWorldIndexSync.set(val);
}

void NetGraph::setInterpolation(const int val)
{
	mWorldIndexSync.setInterpolation(val);
}

void NetGraph::setReliableSendDepth(const int val)
{
	mReliableSendDepth.set(std::clamp(val, 0, MAX_QUEUE_DEPTH));
}

void NetGraph::setReliableNonContiguousRetransmits(const int val)
{
	mReliableNonContiguousRetransmits.set(std::clamp(val, 0, MAX_QUEUE_DEPTH));
}

void NetGraph::addServerSideMetrics(const int reliablePacketsInFlightCount, const int throttle)
{
	mServerQueueDepth.set(std::clamp(reliablePacketsInFlightCount, 0, MAX_QUEUE_DEPTH));
	mServerThrottle.set(std::clamp(throttle, 0, MAX_THROTTLE));
}

void NetGraph::addTrafficIn(const int val)
{
	mTraffic[mTrafficIndex].in += val;
}

void NetGraph::addTrafficOut(const int val)
{
	mTraffic[mTrafficIndex].out += val;
}

void NetGraph::addPacketIn()
{
	mPacketsIn.add(1);
}

void NetGraph::start(const dtime_t now)
{
	mWorldIndexSync.startTic(0);
	mMispredictions.startTic(0);
	mReliableSendDepth.startTic(0);
	mReliableNonContiguousRetransmits.startTic(0);
	mPacketsIn.startTic(0);

	// These stay missing unless the server sends an update.
	mServerQueueDepth.startTic(NetBarPlot::MISSING);
	mServerThrottle.startTic(NetBarPlot::MISSING);

	mTrafficIndex = (mTrafficIndex + 1) % mTraffic.size();
	mTraffic[mTrafficIndex] = {.time = now};
}

void NetGraph::drawTraffic(const int x, const int y, const char* title,
                           int traffic_t::*direction, const char* unit) const
{
	static const dtime_t ONE_SECOND = I_ConvertTimeFromMs(1000);
	static constexpr double BYTES_PER_KB = 1024.0;

	const dtime_t now = mTraffic[mTrafficIndex].time;
	int total = 0;
	for (const traffic_t& traffic : mTraffic)
	{
		if (now - traffic.time < ONE_SECOND)
			total += traffic.*direction;
	}

	screen->DrawText(CR_GREY, x, y, fmt::format("{}: {:.2f} {}", title, total / BYTES_PER_KB, unit).c_str());
}

void NetGraph::draw() const
{
	// Offsets of the plots, which have their labels above them.
	static constexpr int SEND_X = 128;
	static constexpr int SERVER_X = 290;
	static constexpr int TOP_Y = 8;
	static constexpr int MISPREDICTION_Y = 72;
	static constexpr int TRAFFIC_IN_Y = 136;
	static constexpr int TRAFFIC_OUT_Y = 152;
	static constexpr int PACKETS_Y = 184;
	static constexpr int THROTTLE_Y = 288;

	mWorldIndexSync.drawPlot(mX, mY + TOP_Y);
	mMispredictions.drawPlot(mX, mY + MISPREDICTION_Y);

	mReliableSendDepth.drawPlot(mX + SEND_X, mY + TOP_Y);
	mReliableNonContiguousRetransmits.drawPlot(mX + SEND_X, mY + TOP_Y);
	mServerQueueDepth.drawPlot(mX + SERVER_X, mY + TOP_Y);

	drawTraffic(mX, mY + TRAFFIC_IN_Y, "Traffic In", &traffic_t::in, "KB/sec");
	drawTraffic(mX, mY + TRAFFIC_OUT_Y, "Traffic Out", &traffic_t::out, "KB/s");

	mPacketsIn.drawPlot(mX, mY + PACKETS_Y);
	mServerThrottle.drawPlot(mX, mY + THROTTLE_Y);
}
