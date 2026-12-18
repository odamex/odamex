// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// $Id$
//
// Copyright (C) 2006-2024 by The Odamex Team.
//
// Permission is hereby granted, free of charge,
// to any person obtaining a copy of this software and associated documentation
// files(the “Software”),
// to deal in the Software without restriction,
// including without limitation the rights to use, copy, modify, merge, publish,
// distribute, sublicense, and / or sell copies of the Software,
// and to permit persons to whom the Software is furnished to do so,
// subject to the following conditions :
//
// The above copyright notice and this permission notice shall be included in all copies
// or
// substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS",
// WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
// INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT
// .IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
// DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
// ARISING FROM,
// OUT OF OR IN
// CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
//
// DESCRIPTION:
//
// A small application that acts as a shim to link commercial libraries against,
// so that Odamex can utilize commercial SDKs like Steam, Discord etc.
// without having to link against a non-GPL library.
//
//-----------------------------------------------------------------------------

#pragma once

#include <array>
#include <cstdint>
#include <ctime>
#include <deque>
#include <string>
#include <vector>

#include <asio.hpp>

#define DEBUGPIPE 1
#if DEBUGPIPE
#define dbgpipe printf
#else
static inline void dbgpipe(const char* fmt, ...) { }
#endif

using ShimCmd = enum ShimCmd
{
	SHIMCMD_BYE,
	SHIMCMD_HELLO,
	SHIMCMD_PUMP,
	SHIMCMD_SETSTATUS,
};

using ShimEvent = enum ShimEventType
{
	SHIMEVENT_BYE,
	SHIMEVENT_HELLO,
};

//
// OShimApp
//
// Connects back to Odamex over loopback TCP (the port and an auth token come
// from the SHIM_PORT and SHIM_TOKEN environment variables) and services its
// commands.
//
// The first message we send is SHIMEVENT_HELLO carrying the token.
//
class OShimApp
{
  public:
	static OShimApp& getInstance(); // returns the instantiated OShimApp
	                                    // object
	void Shim_ProcessLoop();

  private:
	OShimApp();

	asio::io_context io;
	asio::ip::tcp::socket socket;
	asio::steady_timer watchdog;

	std::array<uint8_t, 2> header{};
	std::vector<uint8_t> body;
	std::deque<std::string> writeQueue;

	bool quitting{false};

	int pumpcount{0};
	time_t pumpNotifySec{0};

	// Last communication time.
	// If no communication within 30 seconds
	// Exit the process
	time_t lastParentCommTime{0};

	bool connectToParent();
	void startWatchdog();
	void readHeader();
	void readBody();
	bool processCommand(const uint8_t* buf, unsigned int buflen);

	void send(const uint8_t type, const std::string& payload = std::string());
	void writeNext();
	void quit();

	static void fail(const char* err);
};

// Shim process control
void I_ShimLoop();
