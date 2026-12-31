// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// Copyright (C) 2026 by Jim Thoenen.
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
//  Instrumentation stopwatch
//
//-----------------------------------------------------------------------------
#pragma once

#include <cstdint>
#include <iso646.h>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "i_time.h"

/// This class represents a stopwatch that can be used for measuring the amount of
/// real-time that a region of code takes to execute.
class Stopwatch
{
	public:

		explicit Stopwatch(std::string i_name) :
			m_name  { std::move(i_name) }
		{
		}

		/// Fetch the stopwatch's name.
		[[ nodiscard ]]
		const std::string& GetName() const
		{
			return m_name;
		}

		/// Enables time measurement using this stopwatch.
		void Enable()
		{
			m_isEnabled = true;
		}

		/// Disables time measurement using this stopwatch.
		/// Any interval in progress is abandoned, so that it isn't still counting
		/// when the stopwatch is enabled again.
		void Disable()
		{
			m_isEnabled         = false;
			m_isRunning         = false;
			m_duration          = 0;
			m_completedDuration = 0;
			m_firstStartTime    = 0;
		}

		[[ nodiscard ]]
		bool IsEnabled() const
		{
			return m_isEnabled;
		}

		[[ nodiscard ]]
		bool IsRunning() const
		{
			return m_isRunning;
		}

		/// Begin a new time interval.
		/// Has no effect if the stopwatch is already running.
		void Start()
		{
			if (m_isEnabled and not m_isRunning)
			{
				m_duration = 0;
				Restart();
			}
		}

		/// Resume a stopped time interval.
		/// Has no effect if the stopwatch is already running.
		void Restart()
		{
			if (m_isEnabled and not m_isRunning)
			{
				Restart(I_GetTime());
			}
		}

		/// Resume a stopped time interval as of the given time.
		///
		/// Passing the same time to one stopwatch's Stop and
		/// another's Restart leaves no gap between them.
		void Restart(uint64_t i_now)
		{
			if (m_isEnabled and not m_isRunning)
			{
				// We leave m_duration unmodified here so that the new interval adds to it.
				m_startTime = i_now;
				m_endTime   = 0;
				m_isRunning = true;

				if (m_firstStartTime == 0)
				{
					m_firstStartTime = i_now;
					m_section        = s_currentSection;
				}
			}
		}

		/// End the current time interval.
		void Stop()
		{
			if (m_isEnabled and m_isRunning)
			{
				Stop(I_GetTime());
			}
		}

		/// End the current time interval as of the given time.
		void Stop(uint64_t i_now)
		{
			if (m_isEnabled and m_isRunning)
			{
				m_endTime   = i_now;
				m_duration += m_endTime - m_startTime;  // += so that restarted intervals work.
				m_isRunning = false;
			}
		}

		/// Returns the time interval length, stopping the timer if needed, and leaving the timer in a state
		/// ready to begin a new sampling interval.
		uint64_t Sample()
		{
			if (m_isEnabled)
			{
				if (m_isRunning)
				{
					// Someone forgot to stop their timer!
					Stop();
				}
				m_completedDuration       = m_duration;
				m_completedFirstStartTime = m_firstStartTime;
				m_completedSection        = m_section;
				m_startTime               = 0;
				m_endTime                 = 0;
				m_duration                = 0;
				m_firstStartTime          = 0;
				return m_completedDuration;
			}
			return 0;
		}

		/// Returns the duration of the most recently completed sample.
		/// Updated and valid only after a call to Stop().
		[[ nodiscard ]]
		uint64_t Duration() const
		{
			return m_completedDuration;
		}

		/// Returns when the stopwatch was first started during the most recently
		/// completed sample, or 0 if it wasn't started.
		[[ nodiscard ]]
		uint64_t FirstStartTime() const
		{
			return m_completedFirstStartTime;
		}

		/// Returns the section of the program that was current at FirstStartTime.
		[[ nodiscard ]]
		int Section() const
		{
			return m_completedSection;
		}

		/// Sets the section of the program that is currently running.
		/// The meaning of the number is up to the program.
		static void SetCurrentSection(int i_section)
		{
			s_currentSection = i_section;
		}

	protected:
		static inline int s_currentSection { 0 };

		std::string m_name;
		uint64_t    m_startTime         { 0 };
		uint64_t    m_endTime           { 0 };
		uint64_t    m_duration          { 0 };
		uint64_t    m_completedDuration { 0 };
		uint64_t    m_firstStartTime    { 0 };
		uint64_t    m_completedFirstStartTime { 0 };
		int         m_section           { 0 };
		int         m_completedSection  { 0 };
		bool        m_isRunning         { false };
		bool        m_isEnabled         { false };
};

/// Reads the clock once at most, and only if needed.
/// Stopwatches that are stopped and started with the
/// same clock have no gap between them.
class StopwatchClock
{
	public:

		StopwatchClock() = default;
		explicit StopwatchClock(uint64_t i_now) : m_now(i_now) { }

		[[ nodiscard ]]
		uint64_t Now()
		{
			if (m_now == 0)
			{
				m_now = I_GetTime();
			}
			return m_now;
		}

	private:

		uint64_t m_now { 0 };
};

/// Runs a stopwatch until it is stopped or leaves the scope.
/// Has no effect if the stopwatch is disabled, or already running: a function that is called
/// recursively is already being timed.
class StopwatchScope
{
	public:

		StopwatchScope() = default;

		explicit StopwatchScope(Stopwatch& i_stopwatch)
		{
			StopwatchClock clock;
			start(i_stopwatch, clock);
		}

		~StopwatchScope() { stop(); }

		StopwatchScope(const StopwatchScope&) = delete;
		StopwatchScope& operator=(const StopwatchScope&) = delete;

		void start(Stopwatch& i_stopwatch, StopwatchClock& clock)
		{
			if (i_stopwatch.IsEnabled() and not i_stopwatch.IsRunning())
			{
				m_stopwatch = &i_stopwatch;
				m_stopwatch->Restart(clock.Now());
			}
		}

		void stop(StopwatchClock& clock)
		{
			if (m_stopwatch)
			{
				m_stopwatch->Stop(clock.Now());
			}
			m_stopwatch = nullptr;
		}

		void stop()
		{
			StopwatchClock clock;
			stop(clock);
		}

	private:

		Stopwatch* m_stopwatch { nullptr };
};

/// Measures the time that each of a set of functions spends by itself, without the other
/// functions of the set that it calls.
///
/// Only one of them is timed at once, so unlike the time measured by their own stopwatches
/// these can be added up.
///
/// This only works if all of them are timed, so they are enabled together.
class StopwatchSelfTimes
{
	public:

		explicit StopwatchSelfTimes(std::span<const std::shared_ptr<Stopwatch>> i_functions) :
			m_functions(i_functions.begin(), i_functions.end())
		{
			m_selfTimes.reserve(m_functions.size());
			for (const auto& function : m_functions)
			{
				m_selfTimes.push_back(std::make_shared<Stopwatch>(function->GetName()));
			}
		}

		void Enable()
		{
			m_isEnabled = true;
			for (const auto& selfTime : m_selfTimes)
			{
				selfTime->Enable();
			}
		}

		void Disable()
		{
			m_isEnabled = false;
			for (const auto& selfTime : m_selfTimes)
			{
				selfTime->Disable();
			}
		}

		[[ nodiscard ]]
		bool IsEnabled() const
		{
			return m_isEnabled;
		}

		/// These aren't sampled by a StopwatchManager, so this has to be called just as often.
		void Sample()
		{
			for (const auto& selfTime : m_selfTimes)
			{
				selfTime->Sample();
			}
		}

		/// Returns the stopwatch with the self time of the function that is timed by the
		/// given stopwatch, or null if it isn't part of the set.
		[[ nodiscard ]]
		std::shared_ptr<Stopwatch> Find(const Stopwatch& i_function) const
		{
			for (size_t i = 0; i < m_functions.size(); i++)
			{
				if (m_functions[i].get() == &i_function)
				{
					return m_selfTimes[i];
				}
			}
			return nullptr;
		}

	private:

		friend class StopwatchSelfScope;

		std::vector<std::shared_ptr<Stopwatch>> m_functions;
		std::vector<std::shared_ptr<Stopwatch>> m_selfTimes;
		Stopwatch*                              m_current   { nullptr };
		bool                                    m_isEnabled { false };
};

/// Counts the time until it is stopped or leaves the scope towards the self time of a function,
/// instead of that of the function it was called from.
class StopwatchSelfScope
{
	public:

		StopwatchSelfScope() = default;
		~StopwatchSelfScope()
		{
			StopwatchClock clock;
			stop(clock);
		}

		StopwatchSelfScope(const StopwatchSelfScope&) = delete;
		StopwatchSelfScope& operator=(const StopwatchSelfScope&) = delete;

		void start(StopwatchSelfTimes& selfTimes, size_t i_index, StopwatchClock& clock)
		{
			if (selfTimes.IsEnabled())
			{
				m_selfTimes = &selfTimes;
				m_previous  = selfTimes.m_current;
				change(selfTimes.m_selfTimes[i_index].get(), clock.Now());
			}
		}

		void stop(StopwatchClock& clock)
		{
			if (m_selfTimes)
			{
				change(m_previous, clock.Now());
			}
			m_selfTimes = nullptr;
		}

	private:

		void change(Stopwatch* i_stopwatch, uint64_t i_now)
		{
			if (m_selfTimes->m_current)
			{
				m_selfTimes->m_current->Stop(i_now);
			}
			if (i_stopwatch)
			{
				i_stopwatch->Restart(i_now);
			}
			m_selfTimes->m_current = i_stopwatch;
		}

		StopwatchSelfTimes* m_selfTimes { nullptr };
		Stopwatch*          m_previous  { nullptr };
};
