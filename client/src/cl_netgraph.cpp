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

#include "r_context.h"

#include <sstream>
#include <iomanip>

#include "math.h"
#include "g_game.h"
#include "v_video.h"
#include "v_text.h"
#include "cl_netgraph.h"
#include "r_draw.h"
#include "i_time.h"

#include "SequenceQueueEntryType.h"

namespace
{
    const dtime_t ONE_SECOND = I_ConvertTimeFromMs(1000);
}

// Palette indices of the graph colors.
constexpr int GRAPH_PINK = 0x10;
constexpr int GRAPH_YELLOW = 0xA0;
constexpr int GRAPH_RED = 0xB0;

constexpr double BYTES_PER_KB = 1024.0;

NetGraph::NetGraph(int x, int y) :
	mX(x), mY(y), mNow(0), mInterpolation(0)
{
	mMisprediction.fill(false);
	mWorldIndexSync.fill(0);
	mTrafficIn.fill(0);
	mTrafficOut.fill(0);
	mPacketsIn.fill(0);
	mServerQueueDepth.fill(0);
	mServerMetricsLastUpdate.fill(0);
	mReliableSendDepth.fill(0);
	mReliableNonContiguousRetransmits.fill(0);
	mThrottle.fill(0);
	mTimeAtTic.fill(0);
}

template <typename ElementType, size_t N>
static void SetClamped(std::array<ElementType, N>& io_array, const ElementType& i_value, const ElementType& i_min, const ElementType& i_max)
{
	io_array[gametic % N] = std::max(i_min, std::min(i_value, i_max));
}

void NetGraph::setMisprediction(bool val)
{
	mMisprediction[gametic % NetGraph::MAX_HISTORY_TICS] = val;
}

void NetGraph::setWorldIndexSync(int val)
{
	SetClamped(mWorldIndexSync, val, NetGraph::MIN_WORLD_INDEX, NetGraph::MAX_WORLD_INDEX);
}

void NetGraph::setReliableSendDepth(int val)
{
	SetClamped(mReliableSendDepth, val, 0, static_cast<int>(DEFAULT_RELIABILITY_QUEUE_SIZE));
}

void NetGraph::setReliableNonContiguousRetransmits(int val)
{
	SetClamped(mReliableNonContiguousRetransmits, val, 0, static_cast<int>(DEFAULT_RELIABILITY_QUEUE_SIZE));
}

void NetGraph::addServerSideMetrics(int reliablePacketsInFlightCount, int throttle)
{
	mServerMetricsLastUpdate[gametic % MAX_HISTORY_TICS] = gametic;

	SetClamped(mServerQueueDepth, reliablePacketsInFlightCount, 0, static_cast<int>(DEFAULT_RELIABILITY_QUEUE_SIZE));
	// Simply made up.  We don't really have a limit here other than visual.
	constexpr int THROTTLE_MAX = 100;
	SetClamped(mThrottle, throttle, 0, THROTTLE_MAX);
}

void NetGraph::addTrafficIn(int val)
{
	static int lastgametic = -1;
	if (gametic == lastgametic)
		mTrafficIn[gametic % NetGraph::MAX_HISTORY_TICS] += val;
	else
		mTrafficIn[gametic % NetGraph::MAX_HISTORY_TICS] = val;

	lastgametic = gametic;
}

void NetGraph::addTrafficOut(int val)
{
	static int lastgametic = -1;
	if (gametic == lastgametic)
		mTrafficOut[gametic % NetGraph::MAX_HISTORY_TICS] += val;
	else
		mTrafficOut[gametic % NetGraph::MAX_HISTORY_TICS] = val;

	lastgametic = gametic;
}

void NetGraph::addPacketIn()
{
	static int lastgametic = -1;
	if (gametic == lastgametic)
		mPacketsIn[gametic % NetGraph::MAX_HISTORY_TICS] += 1;
	else
		mPacketsIn[gametic % NetGraph::MAX_HISTORY_TICS] = 1;

	lastgametic = gametic;
}

void NetGraph::setInterpolation(int val)
{
	mInterpolation = val;
}

static void NetGraphDrawBar(int startx, int starty, int width, int height, int color)
{
	if (starty + height >= viewheight)
		height = viewheight - starty - 1;

	// the netgraph is HUD drawing on the main thread, so it borrows that
	// context's span block
	drawspan_t& dspan = ::rctx.draw.dspan;

	dspan.color = color;
	dspan.x1 = startx;
	dspan.x2 = startx + width - 1;

	for (dspan.y = starty; dspan.y < starty + height; dspan.y++)
		R_FillSpan(rctx);
}

void NetGraph::drawWorldIndexSync(int x, int y)
{
	static constexpr int graphwidth = NetGraph::BAR_WIDTH_WORLD_INDEX * NetGraph::MAX_HISTORY_TICS;
	const int centery = y + NetGraph::MAX_WORLD_INDEX * NetGraph::BAR_HEIGHT_WORLD_INDEX;

	// draw the center line
	for (size_t i = 0; i < NetGraph::MAX_HISTORY_TICS; i++)
		NetGraphDrawBar(x, centery, graphwidth, 1, 0);

	for (size_t i = 0; i < NetGraph::MAX_HISTORY_TICS; i++)
	{
		const int index = (gametic - (NetGraph::MAX_HISTORY_TICS - i)) % MAX_HISTORY_TICS;
		static constexpr int width = NetGraph::BAR_WIDTH_WORLD_INDEX;
		const int height = abs(mWorldIndexSync[index] * NetGraph::BAR_HEIGHT_WORLD_INDEX);
		const int startx = x + i * NetGraph::BAR_WIDTH_WORLD_INDEX;
		int starty, color;
		if (mWorldIndexSync[index] >= 0)
		{
			color = 160;
			starty = centery - mWorldIndexSync[index] * NetGraph::BAR_HEIGHT_WORLD_INDEX;
		}
		else
		{
			color = 152;
			starty = centery - (mWorldIndexSync[index] + 1) * NetGraph::BAR_HEIGHT_WORLD_INDEX;
		}

		if (height != 0)
			NetGraphDrawBar(startx, starty, width, height, color);
	}

	// draw the interpolation line
	if (mInterpolation > 0)
	{
		const int liney = centery - NetGraph::BAR_HEIGHT_WORLD_INDEX * mInterpolation;
		for (size_t i = 0; i < NetGraph::MAX_HISTORY_TICS; i++)
			NetGraphDrawBar(x, liney, graphwidth, 1, 1);
	}
}

template <int BAR_WIDTH, int BAR_UNIT_HEIGHT, typename ElementType, size_t N >
static void DrawSimpleBarGraph(int x, int y, const std::array<ElementType, N>& i_data, int color)
{
	static constexpr int graphwidth = BAR_WIDTH * static_cast<int>(N);
	const int centery = y + BAR_UNIT_HEIGHT;

	// draw the center line
	for (size_t i = 0; i < N; i++)
		NetGraphDrawBar(x, centery, graphwidth, 1, 0);

	for (size_t i = 0; i < N; i++)
	{
		const int index = (gametic - (N - i)) % N;
		constexpr int width = BAR_WIDTH;
		const int value  = static_cast<int>(i_data[index]);
		const int height = (value >= 0 ? value : -value) * BAR_UNIT_HEIGHT;
		const int startx = x + i * BAR_WIDTH;
		const int starty = y;

		if (i_data[index])
			NetGraphDrawBar(startx, starty, width, height, (value >= 0 ? color : GRAPH_RED));
	}
}

void NetGraph::drawQueueDepth(int x, int y, const std::array<int, NetGraph::MAX_HISTORY_TICS>& data, int color)
{
    DrawSimpleBarGraph<2, 4>(x, y, data, color);
}

void NetGraph::drawReliableSendDepth(int x, int y)
{
    drawQueueDepth(x, y, mReliableSendDepth,                GRAPH_YELLOW);
    drawQueueDepth(x, y, mReliableNonContiguousRetransmits, GRAPH_RED);
}

void NetGraph::InvalidateLatestSampleIfMissedPacket(std::array<int, NetGraph::MAX_HISTORY_TICS>& data)
{
    const int index = (gametic - 1) % MAX_HISTORY_TICS;
    if (mServerMetricsLastUpdate[index] != gametic - 1)
    {
        data[index] = -1;
    }
}

void NetGraph::drawServerQueueDepth(int x, int y)
{
    InvalidateLatestSampleIfMissedPacket(mServerQueueDepth);
    drawQueueDepth(x, y, mServerQueueDepth, GRAPH_PINK);
}

void NetGraph::drawServerThrottle(int x, int y)
{
    InvalidateLatestSampleIfMissedPacket(mThrottle);
    drawQueueDepth(x, y, mThrottle, GRAPH_PINK);
}

void NetGraph::drawMispredictions(int x, int y)
{
	static constexpr int graphwidth = NetGraph::BAR_WIDTH_MISPREDICTION * NetGraph::MAX_HISTORY_TICS;
	const int centery = y + NetGraph::BAR_HEIGHT_MISPREDICTION;

	// draw the center line
	for (size_t i = 0; i < NetGraph::MAX_HISTORY_TICS; i++)
		NetGraphDrawBar(x, centery, graphwidth, 1, 0);

	for (size_t i = 0; i < NetGraph::MAX_HISTORY_TICS; i++)
	{
		const int index = (gametic - (NetGraph::MAX_HISTORY_TICS - i)) % MAX_HISTORY_TICS;
		static constexpr int width = NetGraph::BAR_WIDTH_MISPREDICTION;
		static constexpr int height = NetGraph::BAR_HEIGHT_MISPREDICTION;
		const int startx = x + i * NetGraph::BAR_WIDTH_MISPREDICTION;
		const int starty = y;

		if (mMisprediction[index])
			NetGraphDrawBar(startx, starty, width, height, GRAPH_RED);
	}
}

int NetGraph::accumulateSamplesOverDuration(const std::array<int, NetGraph::MAX_HISTORY_TICS>& data, dtime_t duration)
{
	const dtime_t lowerBoundTime = mNow - duration;

	int totalTraffic = 0;
	for (int i = 1; i <= TICRATE; ++i)
	{
		const int backtic = gametic - i;
		if (backtic < 0)
		{
			break;
		}

		const int backIndex = backtic % NetGraph::MAX_HISTORY_TICS;
		if (mTimeAtTic[backIndex] <= lowerBoundTime)
		{
			break;
		}
		totalTraffic += data[backIndex];
	}
	return totalTraffic;
}

void NetGraph::drawTrafficIn(int x, int y)
{
	static constexpr int textcolor = CR_GREY;

	const int totalTraffic = accumulateSamplesOverDuration(mTrafficIn, ONE_SECOND);

	std::ostringstream buf;
	buf.precision(2);
	buf << "Traffic In: " << std::fixed << totalTraffic / BYTES_PER_KB << " KB/sec";
	if (V_FontsReady())
		screen->DrawFontText(V_GetHudFontSized(8), textcolor, x, y, buf.str().c_str());
}

void NetGraph::drawTrafficOut(int x, int y)
{
	static constexpr int textcolor = CR_GREY;

	const int totalTraffic = accumulateSamplesOverDuration(mTrafficOut, ONE_SECOND);

	std::ostringstream buf;
	buf.precision(2);
	buf << "Traffic Out: " << std::fixed << totalTraffic / BYTES_PER_KB << " KB/s";
	if (V_FontsReady())
		screen->DrawFontText(V_GetHudFontSized(8), textcolor, x, y, buf.str().c_str());
}

void NetGraph::drawPackets(int x, int y)
{
	static constexpr int textcolor = CR_GREY;

	int maxPackets = 0;

	for (size_t i = 0; i < NetGraph::MAX_HISTORY_TICS; i++)
	{
		const int index = (gametic - (NetGraph::MAX_HISTORY_TICS - i)) % MAX_HISTORY_TICS;
		const int packets = mPacketsIn[index];
		if (packets > maxPackets) {
			maxPackets = packets;
		}

		int height = packets;
		if (height > 200) height = 200;
		NetGraphDrawBar(x + (i * 2), y + 8, 2, height, GRAPH_RED);
	}

	std::ostringstream buf;
	buf << "Packets In: " << std::setw(5) << maxPackets;
	if (V_FontsReady())
		screen->DrawFontText(V_GetHudFontSized(8), textcolor, x, y, buf.str().c_str());
}

std::string NetGraph::BlankIfNegative(int value)
{
	if (value >= 0)
	{
		return std::to_string(value);
	}
	return {};
}

void NetGraph::start(dtime_t now)
{
	const int nowIndex  = gametic % NetGraph::MAX_HISTORY_TICS;

	mNow                 = now;
	mTimeAtTic[nowIndex] = now;

	// Fields that are incrementally built over the course of a tic need to be defaulted
	// so that we don't accidentally integrate old stale samples.
	mTrafficIn[nowIndex]  = 0;
	mTrafficOut[nowIndex] = 0;
	mPacketsIn[nowIndex]  = 0;
}

void NetGraph::draw()
{
	static constexpr int textcolor = CR_GREY;
	static constexpr int fontheight = 8;
	static constexpr int SERVER_QUEUE_X = 290; // x of the server queue depth graph
	// Text rows of the graphs below the first 128 pixels.
	static constexpr int TRAFFIC_OUT_ROW = 3;
	static constexpr int PACKETS_ROW = 6;
	static constexpr int THROTTLE_ROW = 20;

	if (not V_FontsReady())
		return;

	const OFont* font = V_GetHudFontSized(8);

	screen->DrawFontText(font, textcolor, mX, mY, "World Index Sync");
	drawWorldIndexSync(mX, mY + fontheight);

	screen->DrawFontText(font, textcolor, mX, mY + 64, "Mispredictions");
	drawMispredictions(mX, mY + 64 + fontheight);

	const int nowIndex = (gametic - 1) % MAX_HISTORY_TICS;

	screen->DrawFontText(font, textcolor, mX + 128, mY, ("Reliable Send PIF: " + std::to_string(mReliableSendDepth[nowIndex])).c_str());
	drawReliableSendDepth(mX + 128, mY + fontheight);

	screen->DrawFontText(font, textcolor, mX + SERVER_QUEUE_X, mY, ("Server Reliable PIF: " + BlankIfNegative(mServerQueueDepth[nowIndex])).c_str());
	drawServerQueueDepth(mX + SERVER_QUEUE_X, mY + fontheight);

	drawTrafficIn       (mX, mY + 128 + fontheight);
	drawTrafficOut      (mX, mY + 128 + (fontheight * TRAFFIC_OUT_ROW));
	drawPackets         (mX, mY + 128 + (fontheight * PACKETS_ROW));
	drawServerThrottle  (mX, mY + 128 + (fontheight * THROTTLE_ROW));

	screen->DrawFontText(font, textcolor, mX, mY + 128 + (fontheight * (THROTTLE_ROW - 1)), ("Server Throttle: " + BlankIfNegative(mThrottle[nowIndex])).c_str());

}
