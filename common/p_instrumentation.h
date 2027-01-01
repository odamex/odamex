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
//    Stopwatches for the parts of a gametic that take the most time.
//
//-----------------------------------------------------------------------------

#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "m_instrumentation.h"

//
// These overlap: the time of a stopwatch includes that of everything that is
// called while it's running, so they can't be added up.
//
enum class SimTimer : uint8_t
{
#ifdef CLIENT_APP
	CLIENT_TIC,       // The whole tic.
	GAME_TICKER,      // Network messages and the level.
	READ_PACKETS,     // Receiving and handling network messages.
	SEND_COMMAND,     // Sending the commands of the player to the server.
	SIMULATE_WORLD,   // Interpolating what the server sent.
	PREDICT_WORLD,    // Predicting the player and moving sectors.
	INPUT,            // Handling input events and building the command of the player.
	INTERPOLATION,    // Storing the previous positions for interpolation.
	START_SOUND,      // Starting sound effects.
	UPDATE_SOUNDS,    // Moving and stopping sound effects.
	UPDATE_MUSIC,     // Sending the notes of the music to a MIDI device.
#endif
	TICKER,           // Everything that happens in the level.
	RUN_THINKERS,     // Going through the list of thinkers.
	MOBJ_THINKER,     // Thinking of the actors, both moving and changing state.
	PLAYER_THINK,     // Handling the input of the players.
	SCRIPTS,          // Running ACS scripts.
	XY_MOVEMENT,      // Moving actors horizontally by their momentum.
	Z_MOVEMENT,       // Moving actors vertically by their momentum.
	SET_STATE,        // State changes and the action functions they call.
	LOOK,             // Idle monsters waiting for a target.
	CHASE,            // Active monsters, including their walking.
	LOOK_FOR_TARGETS, // Monsters searching for a target.
	NOISE_ALERT,      // Spreading noise through the sectors to wake up monsters.
	MONSTER_MOVE,     // Monsters taking a step.
	TRY_MOVE,         // Moving an actor to a position, if it fits there.
	CHECK_POSITION,   // Checking whether an actor fits at a position.
	BLOCK_THINGS,     // Searching the blockmap for actors in an area.
	BLOCK_LINES,      // Searching the blockmap for lines in an area.
	PATH_TRAVERSE,    // Tracing a line through the blockmap: aiming, hitscans, sliding.
	CHECK_SIGHT,      // Line of sight checks.
	LINK_ACTOR,       // Linking actors into the blockmap and sectors, and unlinking them.
	RADIUS_ATTACK,    // Explosions.
	CHANGE_SECTOR,    // Adjusting the actors that touch a moving sector.
	UPDATE_SPECIALS,  // Animated and scrolling surfaces, buttons.
	HORDE,            // The horde game mode.
	PARTICLES,        // Moving particles.
	EFFECTS,          // Creating particles.
	COUNT,
};

// Indexed by SimTimer.
extern const std::array<std::shared_ptr<Stopwatch>, static_cast<size_t>(SimTimer::COUNT)>
    g_SimStopwatches;

// The same without the time of other timed functions they call, which can be added up.
extern StopwatchSelfTimes g_SimSelfTimes;

//
// Splits up all of the time that makes up a gametic.
// Only one of these is timed at once, so unlike the above they
// can be added up.
// Each function counts towards the category of the innermost SimTimer
// that it was called from.
//
enum class SimCategory : uint8_t
{
#ifdef CLIENT_APP
	INPUT,      // Handling input events and building the command of the player.
#endif
	NETWORK,    // Receiving, handling and sending messages.
#ifdef CLIENT_APP
	INTERP,     // Storing the previous positions for interpolation.
	PREDICTION, // Clientside prediction, other than thinking and moving.
#endif
	PLAYERS,    // Handling the input of the players.
	THINKERS,   // Going through the thinkers, other than what is listed below.
	MOVEMENT,   // Moving actors, other than searching the blockmap.
	MONSTERS,   // Action functions, other state changes and noise alerts.
	BLOCKMAP,   // Searching the blockmap and linking actors into it.
	SIGHT,      // Line of sight checks.
	WORLD,      // Scripts, moving sectors, explosions, particles and so on.
#ifdef CLIENT_APP
	SOUND,      // Sound effects and music.
#endif
	OTHER,      // Anything not covered by another category.
	COUNT,
};

constexpr size_t NUM_SIM_CATEGORIES = static_cast<size_t>(SimCategory::COUNT);

// Returns the category that the function of a timer belongs to, or COUNT if it
// should count towards the category it was called from.
[[nodiscard]] constexpr SimCategory P_GetSimCategory(SimTimer timer)
{
	switch (timer)
	{
#ifdef CLIENT_APP
	case SimTimer::READ_PACKETS:
	case SimTimer::SEND_COMMAND:
	case SimTimer::SIMULATE_WORLD:
		return SimCategory::NETWORK;
	case SimTimer::PREDICT_WORLD:
		return SimCategory::PREDICTION;
	case SimTimer::INPUT:
		return SimCategory::INPUT;
	case SimTimer::INTERPOLATION:
		return SimCategory::INTERP;
	case SimTimer::START_SOUND:
	case SimTimer::UPDATE_SOUNDS:
	case SimTimer::UPDATE_MUSIC:
		return SimCategory::SOUND;
#endif
	case SimTimer::PLAYER_THINK:
		return SimCategory::PLAYERS;
	case SimTimer::RUN_THINKERS:
	case SimTimer::MOBJ_THINKER:
		return SimCategory::THINKERS;
	case SimTimer::XY_MOVEMENT:
	case SimTimer::Z_MOVEMENT:
	case SimTimer::TRY_MOVE:
	case SimTimer::CHECK_POSITION:
		return SimCategory::MOVEMENT;
	case SimTimer::SET_STATE:
	case SimTimer::LOOK:
	case SimTimer::CHASE:
	case SimTimer::LOOK_FOR_TARGETS:
	case SimTimer::NOISE_ALERT:
	case SimTimer::MONSTER_MOVE:
		return SimCategory::MONSTERS;
	case SimTimer::BLOCK_THINGS:
	case SimTimer::BLOCK_LINES:
	case SimTimer::PATH_TRAVERSE:
	case SimTimer::LINK_ACTOR:
		return SimCategory::BLOCKMAP;
	case SimTimer::CHECK_SIGHT:
		return SimCategory::SIGHT;
	case SimTimer::SCRIPTS:
	case SimTimer::RADIUS_ATTACK:
	case SimTimer::CHANGE_SECTOR:
	case SimTimer::UPDATE_SPECIALS:
	case SimTimer::HORDE:
	case SimTimer::PARTICLES:
	case SimTimer::EFFECTS:
		return SimCategory::WORLD;
	default:
		return SimCategory::COUNT;
	}
}

// Returns the index of the category that is timed by the given stopwatch, or
// NUM_SIM_CATEGORIES if it isn't used for one.
[[nodiscard]] int P_GetSimCategoryIndex(const Stopwatch& stopwatch);

// Returns the functions that belong to each category, without the categories that have none.
[[nodiscard]] std::vector<StopwatchGroup> P_GetSimStopwatchGroups();

//
// SimTicScope
//
// Marks the current thread as running a gametic for as long as it exists.
//
class SimTicScope
{
public:
	SimTicScope();
	~SimTicScope();

	SimTicScope(const SimTicScope&) = delete;
	SimTicScope& operator=(const SimTicScope&) = delete;

	[[nodiscard]] static bool isRunning() { return s_isRunning; }

private:
	static inline thread_local bool s_isRunning = false;
};

//
// SimCategoryScope
//
// Counts the time until it is stopped or leaves the scope towards a category,
// instead of the one that was current before.
//
class SimCategoryScope
{
public:
	SimCategoryScope() = default;

	explicit SimCategoryScope(SimCategory category)
	{
		StopwatchClock clock;
		if (SimTicScope::isRunning())
			start(category, clock);
	}

	~SimCategoryScope() { stop(); }

	SimCategoryScope(const SimCategoryScope&) = delete;
	SimCategoryScope& operator=(const SimCategoryScope&) = delete;

	// Must be called during a gametic only.
	void start(SimCategory category, StopwatchClock& clock)
	{
		if (s_isTracking and category != SimCategory::COUNT and category != s_current)
		{
			mPrevious = s_current;
			change(category, clock.Now());
		}
	}

	void stop(StopwatchClock& clock)
	{
		if (mPrevious != SimCategory::COUNT)
			change(mPrevious, clock.Now());
		mPrevious = SimCategory::COUNT;
	}

	void stop()
	{
		StopwatchClock clock;
		stop(clock);
	}

private:
	friend class SimTicScope;

	static void change(SimCategory category, uint64_t now);

	// Whether any category was enabled at the start of the tic.
	static inline bool s_isTracking = false;
	static inline SimCategory s_current = SimCategory::OTHER;

	SimCategory mPrevious = SimCategory::COUNT; // COUNT if there is nothing to restore.
};

//
// SimTimerScope
//
// Adds the time until it is stopped or leaves the scope to a stopwatch, and counts
// it towards the matching category.
// The stopwatch isn't affected if the function was called recursively, as that is
// already being timed.
// Nothing is timed if it was called from somewhere other than a gametic, such as the renderer.
//
class SimTimerScope
{
public:
	explicit SimTimerScope(SimTimer timer)
	{
		if (not SimTicScope::isRunning())
			return;

		const auto index = static_cast<size_t>(timer);
		StopwatchClock clock;
		mCategory.start(P_GetSimCategory(timer), clock);
		mStopwatch.start(*::g_SimStopwatches[index], clock);
		mSelfTime.start(::g_SimSelfTimes, index, clock);
	}

	~SimTimerScope() { stop(); }

	SimTimerScope(const SimTimerScope&) = delete;
	SimTimerScope& operator=(const SimTimerScope&) = delete;

	void stop()
	{
		StopwatchClock clock;
		mSelfTime.stop(clock);
		mStopwatch.stop(clock);
		mCategory.stop(clock);
	}

private:
	SimCategoryScope   mCategory;
	StopwatchScope     mStopwatch;
	StopwatchSelfScope mSelfTime;
};
