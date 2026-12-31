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
//    Live graphs of instrumentation stopwatches.
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

#include "c_dispatch.h"
#include "i_video.h"
#include "m_instrumentation.h"
#include "p_instrumentation.h"
#include "st_stuff.h"
#include "v_frameprofile.h"
#include "v_instgraph.h"
#include "v_timegraph.h"
#include "v_video.h"

namespace
{

using stopwatchPtr_t = std::shared_ptr<Stopwatch>;

constexpr int CHAR_SIZE = 8;
constexpr int SCALE_WIDTH = 5 * CHAR_SIZE;  // Room for the scale's labels.
constexpr int PLOT_WIDTH = 183;
constexpr int PLOT_HEIGHT = 80;
constexpr int PANEL_WIDTH = PLOT_WIDTH + 1 + SCALE_WIDTH;
constexpr int PANEL_MARGIN = 8;
constexpr int SWATCH_SIZE = 6;

static_assert((PLOT_WIDTH + 1) % CHAR_SIZE == 0);
static_assert((PANEL_WIDTH + PANEL_MARGIN) % CHAR_SIZE == 0);

constexpr double SMALLEST_SCALE = TimeGraph::BASELINE_60FPS / 4096; // About 4 microseconds.

struct graphColor_t
{
	uint8_t r, g, b;

	[[nodiscard]] argb_t get() const { return {r, g, b}; }
};

// Frame phase colors
// NOLINTBEGIN(readability-magic-numbers) - RGB values
constexpr std::array<graphColor_t, 18> GRAPH_COLORS = {{
	{.r = 0xe6, .g = 0x9f, .b = 0x00},
	{.r = 0xf0, .g = 0xe4, .b = 0x42},
	{.r = 0x00, .g = 0x72, .b = 0xb2},
	{.r = 0x56, .g = 0xb4, .b = 0xe9},
	{.r = 0xb3, .g = 0xe0, .b = 0xf7},
	{.r = 0xcc, .g = 0x79, .b = 0xa7},
	{.r = 0x00, .g = 0x9e, .b = 0x73},
	{.r = 0x90, .g = 0x90, .b = 0x90},
	{.r = 0x58, .g = 0x58, .b = 0x58},
	{.r = 0xd5, .g = 0x5e, .b = 0x00},
	{.r = 0x9a, .g = 0xcd, .b = 0x32},
	{.r = 0x8a, .g = 0x5f, .b = 0xc8},
	{.r = 0xff, .g = 0xff, .b = 0xff},
	{.r = 0xff, .g = 0x40, .b = 0x40},
	{.r = 0x40, .g = 0xff, .b = 0xd0},
	{.r = 0x9c, .g = 0x6b, .b = 0x3c},
	{.r = 0xff, .g = 0xc8, .b = 0xa0},
	{.r = 0x50, .g = 0x50, .b = 0xff},
}};
// NOLINTEND(readability-magic-numbers)

// What to show in a graph.
struct graphOptions_t
{
	bool isSim    = false; // Has a sample for every tic, rather than for every frame.
	bool stacked  = false;
	bool selfTime = false; // Without the time of other functions that are called.
	stopwatchPtr_t category; // If set, the part of it that isn't covered is shown as well.
};

// The average and highest value over an interval.
struct legendStat_t
{
	double sum = 0.0;
	double highest = 0.0;

	// From the last completed interval.
	double shownAverage = 0.0;
	double shownHighest = 0.0;

	void add(const double value)
	{
		sum += value;
		highest = std::max(highest, value);
	}

	void update(const int count)
	{
		shownAverage = sum / count;
		shownHighest = highest;
		sum = 0.0;
		highest = 0.0;
	}
};

struct graphSeries_t
{
	stopwatchPtr_t stopwatch; // Null for the time of a category that isn't covered by its functions.
	size_t color = 0;
	TimeGraph::samples_t samples{};
	legendStat_t stat;

	// When the stopwatch runs during a frame: the phase, followed by the time.
	// The stopwatch of the phase itself comes before those started during it.
	// For a tic this is the category instead, with all other stopwatches after them.
	int phase = 0;
	bool isPhase = false;
	dtime_t startOffset = 0;

	bool operator<(const graphSeries_t& other) const
	{
		return std::tuple(phase, not isPhase, startOffset) <
		       std::tuple(other.phase, not other.isPhase, other.startOffset);
	}
};

class StopwatchGraph final : public TimeGraph
{
public:
	StopwatchGraph(std::string title, graphOptions_t options,
	               const std::vector<stopwatchPtr_t>& stopwatches);

	[[nodiscard]] const std::string& getTitle() const { return mTitle; }

	[[nodiscard]] const graphOptions_t& getOptions() const { return mOptions; }

	[[nodiscard]] bool hasStopwatch(const stopwatchPtr_t& stopwatch) const;

	[[nodiscard]] int getPanelHeight() const
	{
		int lines = static_cast<int>(mSeries.size());
		if (mOptions.stacked)
			lines += mOptions.isSim ? 2 : 1;
		if (not mOptions.isSim)
			lines++;
		return CHAR_SIZE + 2 + PLOT_HEIGHT + 3 + (lines * CHAR_SIZE);
	}

	void sample(int newTics, dtime_t frameStart);

	// Adds up the tics that were sampled since the last frame.
	void countFrame();

	void draw(int x, int y) const;

protected:
	void refresh(int numSamples, dtime_t elapsed) override;
	void drawSamples(const rectInt_t& box) const override;
	void drawLabels(const rectInt_t& box) const override;

private:
	void sortSeries();
	void addSample(graphSeries_t& series, double ms);

	std::string mTitle;
	graphOptions_t mOptions;
	std::vector<graphSeries_t> mSeries;
	std::array<int, NUM_SAMPLES> mTics{}; // Number of gametics run.
	legendStat_t mTicStat;
	legendStat_t mTotalStat;

	// The total of all tics in a frame, which is 0 for frames without any.
	legendStat_t mFrameStat;
	double mFrameTotal = 0.0;
	int mFrameCount = 0;

	bool mOrdered = false; // Set once all stopwatches had a chance to run.
};

std::vector<StopwatchGraph> g_Graphs;

// Stopwatches that were only enabled because they are shown in a graph.
// NOLINTNEXTLINE(bugprone-throwing-static-initialization) - only allocates
std::set<stopwatchPtr_t> g_GraphEnabled;

StopwatchGraph::StopwatchGraph(std::string title, graphOptions_t options,
                               const std::vector<stopwatchPtr_t>& stopwatches) :
	TimeGraph(PLOT_WIDTH, PLOT_HEIGHT), mTitle(std::move(title)), mOptions(std::move(options))
{
	const bool isSim = mOptions.isSim;
	for (const stopwatchPtr_t& stopwatch : stopwatches)
	{
		// Anything that isn't a phase is sorted properly after it was run.
		const int phase =
		    isSim ? P_GetSimCategoryIndex(*stopwatch) : V_GetFramePhaseIndex(*stopwatch);
		mSeries.push_back({.stopwatch = stopwatch,
		                   .phase = phase,
		                   .isPhase = std::cmp_less(phase, isSim ? NUM_SIM_CATEGORIES : NUM_FRAME_PHASES)});
	}
	if (mOptions.category != nullptr)
		mSeries.push_back({.phase = std::numeric_limits<int>::max()}); // Always the last.

	sortSeries();
	restartInterval(I_GetTime());
}

bool StopwatchGraph::hasStopwatch(const stopwatchPtr_t& stopwatch) const
{
	return stopwatch == mOptions.category or
	       std::ranges::find(mSeries, stopwatch, &graphSeries_t::stopwatch) != mSeries.end();
}

//
// StopwatchGraph::sortSeries
//
// Arranges the stopwatches by when they run during a frame. The colors are
// assigned in the same order, but don't change once the graph was in use.
//
void StopwatchGraph::sortSeries()
{
	std::ranges::stable_sort(mSeries, std::less<>());

	if (not mOrdered)
	{
		for (size_t i = 0; i < mSeries.size(); i++)
			mSeries[i].color = i;
	}
}

double V_GetMs(const Stopwatch& stopwatch)
{
	return static_cast<double>(stopwatch.Duration()) / static_cast<double>(I_ConvertTimeFromMs(1));
}

void StopwatchGraph::addSample(graphSeries_t& series, const double ms)
{
	series.samples[getNextIndex()] = ms;
	series.stat.add(ms);
}

void StopwatchGraph::sample(const int newTics, const dtime_t frameStart)
{
	double total = 0.0;
	graphSeries_t* untimed = nullptr;
	for (graphSeries_t& s : mSeries)
	{
		if (s.stopwatch == nullptr)
		{
			untimed = &s;
			continue;
		}

		const double ms = V_GetMs(*s.stopwatch);
		addSample(s, ms);
		total += ms;

		if (not s.isPhase and s.stopwatch->FirstStartTime() >= frameStart)
		{
			if (not mOptions.isSim)
				s.phase = s.stopwatch->Section();
			s.startOffset = s.stopwatch->FirstStartTime() - frameStart;
		}
	}

	if (untimed != nullptr)
	{
		const double ms = std::max(V_GetMs(*mOptions.category) - total, 0.0);
		addSample(*untimed, ms);
		total += ms;
	}

	mTotalStat.add(total);
	mFrameTotal += total;
	mTicStat.add(newTics);
	mTics[getNextIndex()] = newTics;
	advance(I_GetTime());
}

void StopwatchGraph::countFrame()
{
	mFrameStat.add(mFrameTotal);
	mFrameTotal = 0.0;
	mFrameCount++;
}

void StopwatchGraph::refresh(const int numSamples, dtime_t)
{
	for (graphSeries_t& s : mSeries)
		s.stat.update(numSamples);
	mTotalStat.update(numSamples);
	mTicStat.update(numSamples);
	mFrameStat.update(std::max(mFrameCount, 1));
	mFrameCount = 0;

	sortSeries();
	mOrdered = true;

	double highest = 0.0;
	for (size_t age = 0; age < getNumVisible(); age++)
	{
		const size_t idx = getIndex(age);
		double total = 0.0;
		for (const graphSeries_t& s : mSeries)
			total = mOptions.stacked ? total + s.samples[idx] : std::max(total, s.samples[idx]);
		highest = std::max(highest, total);
	}
	setScale(0.0, roundUp(highest, SMALLEST_SCALE));
}

// Formats a time to fit in five characters.
std::string V_FormatMs(const double ms)
{
	// NOLINTNEXTLINE(readability-magic-numbers) - number of digits
	if (ms < 10.0)
		return fmt::format("{:5.3f}", ms);
	if (ms < 100.0)
		return fmt::format("{:5.2f}", ms);
	return fmt::format("{:5.0f}", ms);
}

void StopwatchGraph::draw(const int x, const int y) const
{
	screen->Dim(x, y, PANEL_WIDTH, getPanelHeight(), "00 00 00", 0.5f);
	screen->PrintStr(x, y, mTitle.substr(0, PANEL_WIDTH / CHAR_SIZE).c_str(), -1, false);

	drawPlot(x, y + CHAR_SIZE + 2);
}

void StopwatchGraph::drawSamples(const rectInt_t& box) const
{
	if (not mOptions.stacked)
	{
		for (const graphSeries_t& s : mSeries)
			drawSeries(box, s.samples, GRAPH_COLORS[s.color].get());
	}

	// The newest sample is on the right.
	for (size_t age = 0; age < getNumVisible(); age++)
	{
		const size_t idx = getIndex(age);
		const int sx = box.max.x - 1 - static_cast<int>(age);

		if (mOptions.stacked)
		{
			int bottom = 0;
			double total = 0.0;
			for (const graphSeries_t& s : mSeries)
			{
				total += s.samples[idx];
				const int top = getHeight(total);
				if (top > bottom)
				{
					screen->Clear(sx, box.max.y - top, sx + 1, box.max.y - bottom,
					              GRAPH_COLORS[s.color].get());
				}
				bottom = top;
			}
		}

		// Mark the frames that ran gametics, with a longer mark for more of them.
		if (mTics[idx] > 0)
		{
			const int length = 2 * std::min(mTics[idx], 4);
			screen->Clear(sx, box.min.y + 1, sx + 1, box.min.y + 1 + length,
			              argb_t(0xff, 0xff, 0xff));
		}
	}
}

void StopwatchGraph::drawLabels(const rectInt_t& box) const
{
	screen->PrintStr(box.max.x + 1, box.min.y, V_FormatMs(getMaximum()).c_str());
	screen->PrintStr(box.max.x + 1, box.max.y - CHAR_SIZE + 1, "0 ms");

	const int x = box.min.x;
	int liney = box.max.y + 3;
	const auto draw_line = [&](const std::string_view name, const std::string& average,
	                           const std::string& highest) {
		screen->PrintStr(x + CHAR_SIZE, liney,
		                 fmt::format("{:<15.15} {} {}", name, average, highest).c_str(), -1, false);
		liney += CHAR_SIZE;
	};

	// Stacked series are listed in the order they appear in the plot, which has
	// the first one at the bottom.
	for (size_t i = 0; i < mSeries.size(); i++)
	{
		const graphSeries_t& s = mSeries[mOptions.stacked ? mSeries.size() - 1 - i : i];
		// The characters start one pixel below the top of the line.
		screen->Clear(x, liney + 1, x + SWATCH_SIZE, liney + 1 + SWATCH_SIZE,
		              GRAPH_COLORS[s.color].get());
		draw_line(s.stopwatch != nullptr ? s.stopwatch->GetName() : "Untimed", V_FormatMs(s.stat.shownAverage),
		          V_FormatMs(s.stat.shownHighest));
	}

	// Stopwatches that aren't stacked might overlap, so their sum has no meaning.
	if (mOptions.stacked)
	{
		draw_line("Total", V_FormatMs(mTotalStat.shownAverage),
		          V_FormatMs(mTotalStat.shownHighest));

		// Comparable to Disp_Simulation, which is timed for each frame.
		if (mOptions.isSim)
		{
			draw_line("Total/frame", V_FormatMs(mFrameStat.shownAverage),
			          V_FormatMs(mFrameStat.shownHighest));
		}
	}

	if (not mOptions.isSim)
	{
		draw_line("Tics/frame", fmt::format("{:5.2f}", mTicStat.shownAverage),
		          fmt::format("{:5.0f}", mTicStat.shownHighest));
	}
}

} // namespace

void V_SampleDisplayGraphs(const int tics, const dtime_t endTime)
{
	static dtime_t frame_start = 0;

	::g_FrameSelfTimes.Sample();
	for (StopwatchGraph& graph : ::g_Graphs)
	{
		if (graph.getOptions().isSim)
			graph.countFrame();
		else
			graph.sample(tics, frame_start);
	}

	frame_start = endTime;
}

void V_SampleSimGraphs()
{
	static dtime_t tic_start = 0;

	::g_SimSelfTimes.Sample();
	for (StopwatchGraph& graph : ::g_Graphs)
	{
		if (graph.getOptions().isSim)
			graph.sample(0, tic_start);
	}

	tic_start = I_GetTime();
}

//
// V_DrawStopwatchGraphs
//
// Fills columns from top to bottom, starting at the right edge of the screen.
// Graphs that don't fit on the screen aren't drawn.
//
void V_DrawStopwatchGraphs()
{
	if (::g_Graphs.empty())
		return;

	const int surface_width = I_GetSurfaceWidth();
	const int surface_height = I_GetSurfaceHeight();
	const int bottom = ST_StatusBarY(surface_width, surface_height);

	int x = (surface_width - PANEL_WIDTH - PANEL_MARGIN) / CHAR_SIZE * CHAR_SIZE;
	int y = PANEL_MARGIN;

	for (const StopwatchGraph& graph : ::g_Graphs)
	{
		const int height = graph.getPanelHeight();
		if (y > PANEL_MARGIN and y + height > bottom)
		{
			x -= PANEL_WIDTH + PANEL_MARGIN;
			y = PANEL_MARGIN;
		}
		if (x < 0)
			break;

		if (y + height <= surface_height)
			graph.draw(x, y);
		y += height + PANEL_MARGIN;
	}
}

namespace
{

// Disables the stopwatches that were enabled for a graph which is now gone.
void V_ReleaseGraphStopwatches()
{
	const auto uses_self_times = [](const bool isSim) {
		return std::ranges::any_of(::g_Graphs, [&](const StopwatchGraph& graph) {
			return graph.getOptions().selfTime and graph.getOptions().isSim == isSim;
		});
	};

	// These are never recorded.
	if (not uses_self_times(true))
		::g_SimSelfTimes.Disable();
	if (not uses_self_times(false))
		::g_FrameSelfTimes.Disable();

	// Disabling them would leave gaps in the recording.
	if (SimInstr().IsRecording() or DisplayInstr().IsRecording())
		return;

	for (auto it = ::g_GraphEnabled.begin(); it != ::g_GraphEnabled.end();)
	{
		const bool used = std::ranges::any_of(::g_Graphs, [&](const StopwatchGraph& graph) {
			return graph.hasStopwatch(*it);
		});

		if (used)
		{
			++it;
		}
		else
		{
			(*it)->Disable();
			it = ::g_GraphEnabled.erase(it);
		}
	}
}

std::vector<stopwatchPtr_t> V_FindStopwatches(const std::string& regex, const bool isSim)
{
	std::vector<stopwatchPtr_t> stopwatches;
	for (const auto& [name, stopwatch] : (isSim ? SimInstr() : DisplayInstr()).Find(regex))
		stopwatches.push_back(stopwatch);
	return stopwatches;
}

void V_EnableForGraph(const stopwatchPtr_t& stopwatch)
{
	if (not stopwatch->IsEnabled())
	{
		stopwatch->Enable();
		::g_GraphEnabled.insert(stopwatch);
	}
}

// Graphs the stopwatches, enabling those that aren't already.
void V_AddStopwatchGraph(const std::string& title, std::vector<stopwatchPtr_t> stopwatches,
                         const graphOptions_t& options)
{
	if (stopwatches.size() > GRAPH_COLORS.size())
	{
		PrintFmt(PRINT_WARNING, "{} stopwatches match, only graphing the first {}\n",
		         stopwatches.size(), GRAPH_COLORS.size());
		stopwatches.resize(GRAPH_COLORS.size());
	}

	if (options.selfTime)
	{
		// Categories and phases aren't functions, but never overlap to begin with.
		StopwatchSelfTimes& self_times = options.isSim ? ::g_SimSelfTimes : ::g_FrameSelfTimes;
		self_times.Enable();
		for (stopwatchPtr_t& stopwatch : stopwatches)
		{
			if (const stopwatchPtr_t self_time = self_times.Find(*stopwatch))
				stopwatch = self_time;
		}
	}

	for (const stopwatchPtr_t& stopwatch : stopwatches)
		V_EnableForGraph(stopwatch);
	if (options.category != nullptr)
		V_EnableForGraph(options.category);

	::g_Graphs.emplace_back(title, options, stopwatches);
	PrintFmt(PRINT_HIGH, "Added graph {} with {} stopwatch{}\n", ::g_Graphs.size(),
	         stopwatches.size(), stopwatches.size() == 1 ? "" : "es");
}

} // namespace

BEGIN_COMMAND(instgraph)
{
	const bool is_sim = argc > 1 and iequals(argv[1], "sim");
	const bool is_disp = argc > 1 and iequals(argv[1], "disp");

	graphOptions_t options = {.isSim = is_sim};
	bool valid = (is_sim or is_disp) and argc > 2;
	for (size_t i = 3; i < argc; i++)
	{
		if (iequals(argv[i], "stack"))
			options.stacked = true;
		else if (iequals(argv[i], "self"))
			options.selfTime = true;
		else
			valid = false;
	}

	if (not valid)
	{
		PrintFmt(PRINT_HIGH, "Usage: instgraph (sim | disp) <regex> [stack] [self]\n"
		                     "Graphs the matching stopwatches as lines, or stacked on top of each other.\n"
		                     "The time of a function includes the functions it calls, unless self is used.\n"
		                     "Use instlist to list the stopwatches and instgraphclear to remove graphs.\n");
		for (size_t i = 0; i < ::g_Graphs.size(); i++)
			PrintFmt(PRINT_HIGH, "{}: {}\n", i + 1, ::g_Graphs[i].getTitle());
		return;
	}

	const auto stopwatches = V_FindStopwatches(argv[2], is_sim);
	if (stopwatches.empty())
	{
		PrintFmt(PRINT_WARNING, "No {} stopwatches match {}\n", argv[1], argv[2]);
		return;
	}

	std::string title = stopwatches.size() == 1 ? stopwatches[0]->GetName() : argv[2];
	if (options.selfTime)
		title += " (self)";
	V_AddStopwatchGraph(title, stopwatches, options);
}
END_COMMAND(instgraph)

BEGIN_COMMAND(instpreset)
{
	const bool is_sim = argc > 1 and iequals(argv[1], "sim");
	const bool is_disp = argc > 1 and iequals(argv[1], "disp");
	const bool inclusive = argc == 4 and iequals(argv[3], "inclusive");

	const auto sim_groups = P_GetSimStopwatchGroups();
	const auto disp_groups = V_GetFrameStopwatchGroups();
	const StopwatchGroup* group = nullptr;
	if ((argc == 3 or inclusive) and (is_sim or is_disp))
		group = FindStopwatchGroup(is_sim ? sim_groups : disp_groups, argv[2]);

	if ((not is_sim and not is_disp) or (argc != 2 and group == nullptr))
	{
		PrintFmt(PRINT_HIGH, "Usage: instpreset (sim | disp) [category [inclusive]]\n"
		                     "Graphs the stopwatches that add up to the time of a whole tic or frame,\n"
		                     "or those of the functions that add up to the time of a category.\n\n"
		                     "With inclusive, the time of a function includes the functions it calls.\n"
		                     "These overlap, so they are graphed as lines and don't add up.\n"
		                     "Use instgraphclear to remove graphs.\n");
		PrintStopwatchGroups(sim_groups, "sim");
		PrintStopwatchGroups(disp_groups, "disp");
		return;
	}

	std::string title = is_sim ? "Tic" : "Frame";
	if (group != nullptr)
		title = group->name + (inclusive ? " inclusive" : " functions");

	if (std::ranges::find(::g_Graphs, title, &StopwatchGraph::getTitle) != ::g_Graphs.end())
	{
		PrintFmt(PRINT_HIGH, "The {} preset is already shown\n", title);
		return;
	}

	if (group != nullptr)
	{
		// The functions call each other, so only their self times can be stacked.
		V_AddStopwatchGraph(title, group->stopwatches,
		                    {.isSim = is_sim,
		                     .stacked = not inclusive,
		                     .selfTime = not inclusive,
		                     .category = inclusive ? nullptr : group->category});
		return;
	}

	V_AddStopwatchGraph(title, V_FindStopwatches(is_sim ? SIM_PRESET_REGEX : DISPLAY_PRESET_REGEX, is_sim),
	                    {.isSim = is_sim, .stacked = true, .category = nullptr});
}
END_COMMAND(instpreset)

BEGIN_COMMAND(instgraphclear)
{
	if (argc <= 1)
	{
		::g_Graphs.clear();
	}
	else
	{
		const auto number = std::strtol(argv[1], nullptr, 10);
		if (number < 1 or std::cmp_greater(number, ::g_Graphs.size()))
		{
			PrintFmt(PRINT_WARNING, "There is no graph {}\n", argv[1]);
			return;
		}
		::g_Graphs.erase(::g_Graphs.begin() + (number - 1));
	}

	V_ReleaseGraphStopwatches();
}
END_COMMAND(instgraphclear)
