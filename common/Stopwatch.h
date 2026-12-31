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
		}

		[[ nodiscard ]]
		bool IsEnabled() const
		{
			return m_isEnabled;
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
				m_completedDuration = m_duration;
				m_startTime         = 0;
				m_endTime           = 0;
				m_duration          = 0;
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

	protected:
		std::string m_name;
		uint64_t    m_startTime         { 0 };
		uint64_t    m_endTime           { 0 };
		uint64_t    m_duration          { 0 };
		uint64_t    m_completedDuration { 0 };
		bool        m_isRunning         { false };
		bool        m_isEnabled         { false };
};
