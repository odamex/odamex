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

// asio must come before anything that might pull in <windows.h>.
#include <asio.hpp>

#include <array>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
#else
#include <signal.h>
#include <unistd.h>
#endif

#include "shimapp.h"
#include "discordlib.h"

using asio::ip::tcp;

// If Odamex hasn't said anything for this long, assume it's gone.
static constexpr time_t SHIM_PARENT_TIMEOUT = 30;

// Don't let writes pile up without bound if Odamex stops reading.
static constexpr size_t SHIM_MAX_QUEUED_WRITES = 64;

// How often the debug build reports how many PUMPs it got.
static constexpr time_t SHIM_PUMP_REPORT_INTERVAL = 5;

namespace
{

std::string FrameMessage(const uint8_t type, const std::string& payload)
{
	const size_t length = payload.size() + 1;
	if (length > UINT16_MAX)
		return {};

	const auto length16 = static_cast<uint16_t>(length);
	std::array<char, sizeof(length16)> header{};
	memcpy(header.data(), &length16, sizeof(length16));

	std::string frame;
	frame.reserve(header.size() + length);
	frame.append(header.data(), header.size());
	frame.push_back(static_cast<char>(type));
	frame.append(payload);
	return frame;
}

} // namespace

OShimApp::OShimApp()
    : socket(io), watchdog(io)
{
}

OShimApp& OShimApp::getInstance()
{
	static OShimApp instance;
	return instance;
}

#ifdef _WIN32

void OShimApp::fail(const char* err)
{
	MessageBoxA(nullptr, err, "ERROR", MB_ICONERROR | MB_OK);
	ExitProcess(1);
}

#else

void OShimApp::fail(const char* err)
{
	fprintf(stderr, "%s\n", err);
	_exit(1);
}

#endif

//
// connectToParent
//
// Connect to the port Odamex is listening on and identify ourselves with the
// token it gave us.
//
bool OShimApp::connectToParent()
{
	const char* portStr = std::getenv("SHIM_PORT");
	const char* token = std::getenv("SHIM_TOKEN");
	if (portStr == nullptr or token == nullptr)
	{
		dbgpipe("OdaShim: SHIM_PORT or SHIM_TOKEN is not set.\n");
		return false;
	}

	uint16_t port = 0;
	const char* portEnd = portStr + strlen(portStr);
	const auto [parsedTo, parseErr] = std::from_chars(portStr, portEnd, port);
	if (parseErr != std::errc() or parsedTo != portEnd or port == 0)
	{
		dbgpipe("OdaShim: SHIM_PORT is not a valid port.\n");
		return false;
	}

	asio::error_code ec;
	socket.connect(tcp::endpoint(asio::ip::address_v4::loopback(), port), ec);
	if (ec)
	{
		dbgpipe("OdaShim: Could not connect to Odamex: %s\n", ec.message().c_str());
		return false;
	}

	socket.set_option(tcp::no_delay(true), ec);

	dbgpipe("Child sending SHIMEVENT_HELLO(token).\n");
	asio::write(socket, asio::buffer(FrameMessage(SHIMEVENT_HELLO, token)), ec);
	if (ec)
	{
		dbgpipe("OdaShim: Could not say hello to Odamex: %s\n", ec.message().c_str());
		return false;
	}

	return true;
}

void OShimApp::send(const uint8_t type, const std::string& payload)
{
	if (quitting or writeQueue.size() >= SHIM_MAX_QUEUED_WRITES)
		return;

	std::string frame = FrameMessage(type, payload);
	if (frame.empty())
		return;

	writeQueue.push_back(std::move(frame));
	if (writeQueue.size() == 1)
		writeNext();
}

void OShimApp::writeNext()
{
	asio::async_write(socket, asio::buffer(writeQueue.front()),
	                  [this](const asio::error_code& ec, size_t) {
		                  if (ec)
		                  {
			                  quit();
			                  return;
		                  }

		                  writeQueue.pop_front();
		                  if (not writeQueue.empty())
			                  writeNext();
	                  });
}

//
// quit
//
// Say goodbye if we can, then drop the connection and stop the event loop.
//
void OShimApp::quit()
{
	if (quitting)
		return;
	quitting = true;

	asio::error_code ignored;
	if (writeQueue.empty() and socket.is_open())
	{
		dbgpipe("Child sending SHIMEVENT_BYE().\n");
		asio::write(socket, asio::buffer(FrameMessage(SHIMEVENT_BYE, std::string())),
		            ignored);
	}

	socket.shutdown(tcp::socket::shutdown_both, ignored);
	socket.close(ignored);
	watchdog.cancel();
	io.stop();
}

void OShimApp::startWatchdog()
{
	watchdog.expires_after(std::chrono::seconds(1));
	watchdog.async_wait([this](const asio::error_code& ec) {
		if (ec or quitting)
			return;

		if (std::time(nullptr) - lastParentCommTime >= SHIM_PARENT_TIMEOUT)
		{
			dbgpipe("OdaShim: Exiting due to no communication for %d seconds.\n",
			        static_cast<int>(SHIM_PARENT_TIMEOUT));
			quit();
			return;
		}

		startWatchdog();
	});
}

void OShimApp::readHeader()
{
	asio::async_read(socket, asio::buffer(header), [this](const asio::error_code& ec, size_t) {
		if (ec)
		{
			// Odamex closed the connection or went away.
			dbgpipe("OdaShim: Connection closed: %s\n", ec.message().c_str());
			quit();
			return;
		}

		uint16_t length;
		memcpy(&length, header.data(), sizeof(length));
		if (length == 0)
		{
			readHeader();
			return;
		}

		body.resize(length);
		readBody();
	});
}

void OShimApp::readBody()
{
	asio::async_read(socket, asio::buffer(body), [this](const asio::error_code& ec, size_t) {
		if (ec)
		{
			dbgpipe("OdaShim: Connection closed: %s\n", ec.message().c_str());
			quit();
			return;
		}

		if (not processCommand(body.data(), static_cast<unsigned int>(body.size())))
		{
			quit();
			return;
		}

		readHeader();
	});
}

bool OShimApp::processCommand(const uint8_t* buf, unsigned int buflen)
{
	if (buflen == 0)
		return true;

	const auto cmd = static_cast<ShimCmd>(*(buf++));
	buflen--;

#if DEBUGPIPE
	switch (cmd)
	{
	case SHIMCMD_BYE:
		printf("Child got SHIMCMD_BYE.\n");
		break;
	case SHIMCMD_HELLO:
		printf("Child got SHIMCMD_HELLO.\n");
		break;
	case SHIMCMD_PUMP: {
		const time_t cur = std::time(nullptr);
		if (cur % SHIM_PUMP_REPORT_INTERVAL == 0 and pumpNotifySec != cur)
		{
			printf("Child got %d SHIMCMD_PUMPCOUNT in %d seconds.\n", pumpcount,
			       static_cast<int>(SHIM_PUMP_REPORT_INTERVAL));
			pumpcount = 0;
			pumpNotifySec = cur;
		}
		break;
	}
	case SHIMCMD_SETSTATUS:
		printf("Child got SHIMCMD_SETSTATUS.\n");
		break;
	default:
		printf("Child got unknown shimcmd %d.\n", static_cast<int>(cmd));
		break;
	}
#endif

	lastParentCommTime = std::time(nullptr);

	switch (cmd)
	{
	case SHIMCMD_PUMP:
		ODiscordLib::getInstance().Run_Callbacks();
		pumpcount++;
		break;

	case SHIMCMD_HELLO:
		// send back a hello event
		dbgpipe("Child sending SHIMEVENT_HELLO().\n");
		send(SHIMEVENT_HELLO);
		break;

	case SHIMCMD_BYE:
		// Terminate
		return false;

	case SHIMCMD_SETSTATUS:
		if (buflen)
		{
			StatusUpdate item = {};
			item.status_update_deserialize(buf, buflen);

			ODiscordLib::getInstance().Update_RichPresence(item);
		}
		break;
	}

	return true;
}

void OShimApp::Shim_ProcessLoop()
{
	dbgpipe("Child shim init start.\n");
	if (not connectToParent())
	{
		dbgpipe("OdaShim: Something went wrong with initializing the shim!\n");
		return;
	}
	dbgpipe("Child shim init success!\n");

	lastParentCommTime = std::time(nullptr);

	ODiscordLib::getInstance().Init_DiscordSdk();

	dbgpipe("OdaShim: Entering command loop.\n");
	startWatchdog();
	readHeader();

	try
	{
		io.run();
	}
	catch (const std::exception& e)
	{
		dbgpipe("OdaShim: Event loop failed: %s\n", e.what());
	}

	dbgpipe("Child deinit.\n");
}

void I_ShimLoop()
{
	try
	{
		OShimApp::getInstance().Shim_ProcessLoop();
	}
	catch (const std::exception& e)
	{
		dbgpipe("OdaShim: Unhandled exception: %s\n", e.what());
	}
	catch (...)
	{
		dbgpipe("OdaShim: Unhandled exception.\n");
	}
}

#ifdef _WIN32

int __cdecl main()
{
	I_ShimLoop();
	ExitProcess(0);
	return 0;
}

#else

int main()
{
	// Writes to a closed socket should fail, not kill us.
	signal(SIGPIPE, SIG_IGN);
	I_ShimLoop();
	return 0;
}

#endif
