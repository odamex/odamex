// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// $Id$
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
//
// A singleton class containing the IPC functionality with the
// main shim process that handles all functionality with commercial libraries.
//
// e.g. steamworks, epic online services, discord sdk
//
// This is so Odamex doesn't have to link against any non-GPL libraries.
// Instead, the libraries are linked against the shim process, which is licensed as MIT
//
// Odamex opens a loopback TCP listener on an ephemeral port, runs the shim
// executable as a child process and hands it the port and a one-time token
// through the a process-scoped environment variable.
//
// The shim connects back, authenticates with the token, and from then on
// both sides exchange simple messages in the shape of:
//
//  - [uint16 length]
//  - [uint8 command/event]
//  - [payload...]
//
// All networking is done with asio, polled from the game loop, so
// nothing here ever blocks a frame.
//
// If the shim stops talking for 45 seconds, Odamex restarts it.
// 
// If the shim can't be launched at all, Odamex backs off and warns to console.
//
//-----------------------------------------------------------------------------

#pragma once

#include <array>
#include <cstdint>
#include <ctime>
#include <memory>

#include "g_status.h"

using ShimCmd = enum ShimCmd
{
	SHIMCMD_BYE,
	SHIMCMD_HELLO,
	SHIMCMD_PUMP,
	SHIMCMD_SETSTATUS,
};

using ShimEventType = enum ShimEventType
{
	SHIMEVENT_BYE,
	SHIMEVENT_HELLO,
};

struct ShimEvent
{
	ShimEventType type;
	int okay;
	int ivalue;
	float fvalue;
	uint64_t epochsecs;
	std::array<char, 256> name;
};

class OShim
{
  public:
	static OShim& getInstance(); // returns the instantiated OShim object

	void Shim_initialize();
	void Shim_deinitialize();
	void Shim_sendStatusUpdate(const StatusUpdate& update);
	void Shim_tick();
	const ShimEvent* Shim_pump();
	const StatusUpdate& GetLastStatus();
	[[nodiscard]] time_t GetLastStatusTime() const;

	~OShim();
	OShim(const OShim&) = delete;
	OShim& operator=(const OShim&) = delete;

  private:
	OShim();

	// asio state and the child process live behind this, so that asio and
	// platform headers don't leak into every file that includes this one.
	struct Impl;
	std::unique_ptr<Impl> impl;

	// Status update send control
	time_t lastStatusTime{0};
	StatusUpdate lastStatus{};
};

// Shim Process Functions
void I_InitShim();
void I_ShutdownShim();
void I_GameStatusTicker(const StatusUpdate& update);
const ShimEvent* I_ProcessShim();
