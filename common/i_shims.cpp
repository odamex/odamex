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

#include "odamex.h"

#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <asio.hpp>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
// macOS doesn't declare this in unistd.h.
extern char** environ;
#endif
#endif

#include "i_shims.h"
#include "m_fileio.h"

using asio::ip::tcp;

namespace
{

// Send a hello this often so the shim knows we're still here.
constexpr time_t SHIM_HELLO_INTERVAL = 5;

// If the shim hasn't said anything for this long, restart it.
constexpr time_t SHIM_TIMEOUT = 45;

// Minimum time between launch attempts.
constexpr time_t SHIM_RESTART_DELAY = 5;

// Give up after this many launches in a row that never connected.
constexpr int SHIM_MAX_LAUNCH_ATTEMPTS = 5;

// Don't let writes pile up without bound if the shim stops reading.
constexpr size_t SHIM_MAX_QUEUED_WRITES = 64;

// How long to wait for the shim to exit on its own before killing it.
constexpr int SHIM_EXIT_WAIT_MS = 2000;

constexpr size_t SHIM_TOKEN_BYTES = 16;

std::string FrameMessage(const uint8_t type, const std::string& payload = std::string())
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

std::string GenerateToken()
{
	static constexpr std::string_view hex = "0123456789abcdef";
	constexpr unsigned int nibbleBits = 4;
	constexpr unsigned int nibbleMask = 0xFU;

	std::random_device rd;
	std::uniform_int_distribution<unsigned int> byteDist(0, UINT8_MAX);
	std::string token;
	token.reserve(SHIM_TOKEN_BYTES * 2);
	for (size_t i = 0; i < SHIM_TOKEN_BYTES; i++)
	{
		const unsigned int byte = byteDist(rd);
		token.push_back(hex[byte >> nibbleBits]);
		token.push_back(hex[byte & nibbleMask]);
	}
	return token;
}

bool SetEnvVar(const char* key, const std::string& val)
{
#ifdef _WIN32
	return SetEnvironmentVariableA(key, val.c_str()) != 0;
#else
	return setenv(key, val.c_str(), 1) == 0;
#endif
}

#ifdef _WIN32
std::wstring WidenUtf8(const std::string& str)
{
	std::wstring out;
	const int wlen = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, nullptr, 0);
	if (wlen > 0)
	{
		out.resize(wlen - 1);
		MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, out.data(), wlen);
	}
	return out;
}
#endif

void ShimWarning(const std::string& err)
{
	PrintFmt(PRINT_WARNING, "I_Shim: Cannot run shim -- {}\n", err);
	PrintFmt(PRINT_WARNING,
	         "This generally happens because odashim isn't in the same directory as "
	         "Odamex!\n");
}

} // namespace

//
// ShimSession
//
// One connection from the shim.
//
// Handlers hold a shared_ptr to the session, so its socket and buffers
// stay valid until every outstanding operation has completed, even after
// the session has been closed.
//
class ShimSession : public std::enable_shared_from_this<ShimSession>
{
  public:
	using FrameHandler = std::function<void(const uint8_t*, size_t)>;
	using CloseHandler = std::function<void(const asio::error_code&)>;

	ShimSession(tcp::socket socket, FrameHandler onFrame, CloseHandler onClose)
	    : m_socket(std::move(socket)), m_onFrame(std::move(onFrame)),
	      m_onClose(std::move(onClose))
	{
	}

	void start()
	{
		asio::error_code ignored;
		m_socket.set_option(tcp::no_delay(true), ignored);
		readHeader();
	}

	bool isOpen() const { return not m_closed; }
	bool writeQueueEmpty() const { return m_writeQueue.empty(); }

	void send(std::string frame)
	{
		if (m_closed or frame.empty() or m_writeQueue.size() >= SHIM_MAX_QUEUED_WRITES)
			return;

		m_writeQueue.push_back(std::move(frame));
		if (m_writeQueue.size() == 1)
			writeNext();
	}

	// Write a frame immediately, but only if no asynchronous write is in
	// flight, so the two can't interleave on the wire.
	void sendNow(const std::string& frame)
	{
		if (m_closed or not m_writeQueue.empty())
			return;

		asio::error_code ignored;
		asio::write(m_socket, asio::buffer(frame), ignored);
	}

	void close()
	{
		if (m_closed)
			return;

		m_closed = true;
		asio::error_code ignored;
		m_socket.shutdown(tcp::socket::shutdown_both, ignored);
		m_socket.close(ignored);
	}

  private:
	tcp::socket m_socket;
	std::array<uint8_t, 2> m_header = {};
	std::vector<uint8_t> m_body;
	std::deque<std::string> m_writeQueue;
	FrameHandler m_onFrame;
	CloseHandler m_onClose;
	bool m_closed = false;

	void fail(const asio::error_code& ec)
	{
		if (m_closed)
			return;

		close();
		m_onClose(ec);
	}

	void readHeader()
	{
		std::shared_ptr<ShimSession> const self = shared_from_this();
		asio::async_read(m_socket, asio::buffer(m_header),
		                 [self](const asio::error_code& ec, size_t) {
			                 if (ec)
			                 {
				                 self->fail(ec);
				                 return;
			                 }

			                 uint16_t length;
			                 memcpy(&length, self->m_header.data(), sizeof(length));
			                 if (length == 0)
			                 {
				                 self->readHeader();
				                 return;
			                 }

			                 self->m_body.resize(length);
			                 self->readBody();
		                 });
	}

	void readBody()
	{
		std::shared_ptr<ShimSession> const self = shared_from_this();
		asio::async_read(m_socket, asio::buffer(m_body),
		                 [self](const asio::error_code& ec, size_t) {
			                 if (ec)
			                 {
				                 self->fail(ec);
				                 return;
			                 }

			                 self->m_onFrame(self->m_body.data(), self->m_body.size());

			                 if (not self->m_closed)
				                 self->readHeader();
		                 });
	}

	void writeNext()
	{
		std::shared_ptr<ShimSession> const self = shared_from_this();
		asio::async_write(m_socket, asio::buffer(m_writeQueue.front()),
		                  [self](const asio::error_code& ec, size_t) {
			                  if (ec)
			                  {
				                  self->fail(ec);
				                  return;
			                  }

			                  self->m_writeQueue.pop_front();
			                  if (not self->m_writeQueue.empty())
				                  self->writeNext();
		                  });
	}
};

struct OShim::Impl
{
	explicit Impl(OShim& owner) : owner(owner), acceptor(io) { }

	~Impl()
	{
		try
		{
			stop(false);
		}
		catch (...)
		{
			// Can't let this escape a destructor; just note it.
			std::fputs("I_Shim: Error while shutting down the shim.\n", stderr);
		}
	}

	OShim& owner;

	asio::io_context io;
	tcp::acceptor acceptor;
	std::shared_ptr<ShimSession> session;
	bool authenticated = false;
	std::string token;

	// Never launch again (missing executable, or it keeps failing)
	bool backoff = false;
	int launchAttempts = 0;

	time_t lastLaunchTime = 0;
	time_t lastRecvTime = 0;
	time_t lastHelloTime = 0;

	ShimEvent event = {};
	const ShimEvent* lastEvent = nullptr;

#ifdef _WIN32
	PROCESS_INFORMATION child = {};
#else
	pid_t child = -1;
#endif

	[[nodiscard]] bool isRunning() const { return acceptor.is_open() or (session and session->isOpen()); }

	void poll()
	{
		if (io.stopped())
			io.restart();

		try
		{
			io.poll();
		}
		catch (const std::exception& e)
		{
			PrintFmt(PRINT_WARNING, "I_Shim: Event loop failed: {}\n", e.what());
		}
	}

	void send(const uint8_t type, const std::string& payload = std::string()) const
	{
		if (session and authenticated)
			session->send(FrameMessage(type, payload));
	}

	//
	// start
	//
	// Open the listener, launch the shim and wait for it to connect.
	//
	void start()
	{
		if (backoff)
			return;

		stop(false);

		lastLaunchTime = std::time(nullptr);

		if (++launchAttempts > SHIM_MAX_LAUNCH_ATTEMPTS)
		{
			PrintFmt(PRINT_WARNING,
			         "I_Shim: Shim failed to start {} times in a row, giving up.\n",
			         SHIM_MAX_LAUNCH_ATTEMPTS);
			backoff = true;
			return;
		}

		asio::error_code ec;
		const tcp::endpoint endpoint(asio::ip::address_v4::loopback(), 0);

		acceptor.open(endpoint.protocol(), ec);
		if (not ec)
		{
#ifndef _WIN32
			// The shim doesn't need our listening socket.
			fcntl(acceptor.native_handle(), F_SETFD, FD_CLOEXEC);
#endif
			acceptor.bind(endpoint, ec);
		}
		if (not ec)
			acceptor.listen(1, ec);

		tcp::endpoint local;
		if (not ec)
			local = acceptor.local_endpoint(ec);

		if (ec)
		{
			ShimWarning(fmt::format("failed to open loopback listener: {}", ec.message()));
			closeAcceptor();
			return;
		}

		token = GenerateToken();
		if (not SetEnvVar("SHIM_PORT", std::to_string(local.port())) or
		    not SetEnvVar("SHIM_TOKEN", token))
		{
			ShimWarning("failed to set environment variables");
			closeAcceptor();
			return;
		}

		int launchError = 0;
		if (not launchChild(launchError))
		{
			// The executable isn't there or can't run; retrying won't help.
			ShimWarning(fmt::format("shim launch error code {}", launchError));
			closeAcceptor();
			backoff = true;
			return;
		}

		lastRecvTime = lastHelloTime = lastLaunchTime;
		startAccept();
	}

	//
	// stop
	//
	// Close the connection and the listener, then reap the shim process.
	//
	void stop(const bool sayBye)
	{
		if (session)
		{
			if (sayBye and authenticated)
				session->sendNow(FrameMessage(SHIMCMD_BYE));
			session->close();
			session.reset();
		}
		authenticated = false;

		closeAcceptor();

		// Let the aborted handlers run so they release their sessions.
		poll();

		reapChild(SHIM_EXIT_WAIT_MS);
	}

	void tick()
	{
		if (backoff)
			return;

		poll();

		const time_t now = std::time(nullptr);

		if (childExited() and not authenticated and isRunning())
		{
			// It died before connecting.
			DPrintFmt("I_Shim: Shim exited before connecting.\n");
			stop(false);
		}

		if (not isRunning())
		{
			if (now - lastLaunchTime >= SHIM_RESTART_DELAY)
				start();
			return;
		}

		if (not authenticated)
		{
			if (now - lastLaunchTime >= SHIM_TIMEOUT)
			{
				PrintFmt(PRINT_WARNING,
				         "I_Shim: Shim did not connect within {} seconds, restarting it.\n",
				         SHIM_TIMEOUT);
				stop(false);
			}
			return;
		}

		if (now - lastHelloTime >= SHIM_HELLO_INTERVAL)
		{
			lastHelloTime = now;
			send(SHIMCMD_HELLO);
		}

		if (now - lastRecvTime >= SHIM_TIMEOUT)
		{
			PrintFmt(PRINT_WARNING,
			         "I_Shim: Communication with shim last happened {} seconds ago.\n",
			         now - lastRecvTime);
			PrintFmt(PRINT_HIGH, "I_Shim: Attempting to clean up and restart shim.\n");
			stop(true);
			start();
		}
	}

	const ShimEvent* pump()
	{
		lastEvent = nullptr;
		poll();

		// Ask the shim to run its library callbacks, but don't queue another
		// request while the last one is still on its way.
		if (session and authenticated and session->writeQueueEmpty())
			send(SHIMCMD_PUMP);

		return lastEvent;
	}

  private:
	void closeAcceptor()
	{
		asio::error_code ignored;
		acceptor.close(ignored);
	}

	void startAccept()
	{
		acceptor.async_accept([this](const asio::error_code& ec, tcp::socket peer) {
			if (ec == asio::error::operation_aborted or not acceptor.is_open())
				return;

			if (ec)
			{
				// Transient failure; keep waiting for the shim.
				startAccept();
				return;
			}

			if (session and session->isOpen())
			{
				// Already talking to someone who hasn't authenticated yet.
				asio::error_code ignored;
				peer.close(ignored);
				startAccept();
				return;
			}

			authenticated = false;
			session = std::make_shared<ShimSession>(
			    std::move(peer),
			    [this](const uint8_t* buf, size_t len) { onFrame(buf, len); },
			    [this](const asio::error_code& ec) { onSessionClosed(ec); });
			session->start();
		});
	}

	void onSessionClosed(const asio::error_code& ec)
	{
		if (ec == asio::error::operation_aborted)
			return;

		if (authenticated)
		{
			PrintFmt(PRINT_WARNING, "I_Shim: Lost connection to shim ({}).\n",
			         ec.message());
			authenticated = false;
			session.reset();
			closeAcceptor();
			// tick() relaunches it after SHIM_RESTART_DELAY.
			lastLaunchTime = std::time(nullptr);
		}
		else if (acceptor.is_open())
		{
			// An unauthenticated connection went away; wait for another.
			session.reset();
			startAccept();
		}
	}

	void onFrame(const uint8_t* buf, size_t len)
	{
		if (len == 0)
			return;

		const auto type = static_cast<ShimEventType>(buf[0]);
		buf++;
		len--;

		if (not authenticated)
		{
			const std::string presented(buf, buf + len);
			if (type != SHIMEVENT_HELLO or presented != token)
			{
				DPrintFmt("I_Shim: Rejected a connection that didn't present the token.\n");
				session->close();
				session.reset();
				startAccept();
				return;
			}

			authenticated = true;
			launchAttempts = 0;
			closeAcceptor();
			lastRecvTime = std::time(nullptr);
			DPrintFmt("I_Shim: Shim connected.\n");

			// A restarted shim knows nothing; bring it up to date.
			if (owner.lastStatusTime != 0)
			{
				std::ostringstream status;
				owner.lastStatus.status_update_serialize(status);
				send(SHIMCMD_SETSTATUS, status.str());
			}
			return;
		}

		lastRecvTime = std::time(nullptr);

		switch (type)
		{
		case SHIMEVENT_BYE:
			PrintFmt(PRINT_WARNING,
			         "I_Shim: Shim sent BYE event, this may indicate it has exited.\n");
			break;
		case SHIMEVENT_HELLO:
			// Do nothing but record the time
			break;
		default: // uh oh
			return;
		}

		event = {};
		event.type = type;
		event.okay = 1;
		lastEvent = &event;
	}

#ifdef _WIN32

	bool launchChild(int& error)
	{
		const std::wstring exe = WidenUtf8(M_GetBinaryDir() + "\\odashim.exe");
		std::wstring cmdline = L"\"" + exe + L"\"";

		STARTUPINFOW si;
		memset(&si, 0, sizeof(si));
		si.cb = sizeof(si);
		si.dwFlags = STARTF_USESHOWWINDOW;
		si.wShowWindow = SW_HIDE;

		memset(&child, 0, sizeof(child));
		if (not CreateProcessW(exe.c_str(), cmdline.data(), nullptr, nullptr, FALSE,
		                    CREATE_NO_WINDOW, nullptr, nullptr, &si, &child))
		{
			error = static_cast<int>(GetLastError());
			memset(&child, 0, sizeof(child));
			return false;
		}
		return true;
	}

	[[nodiscard]] bool childExited() const
	{
		return child.hProcess != nullptr and
		       WaitForSingleObject(child.hProcess, 0) == WAIT_OBJECT_0;
	}

	void reapChild(const int waitMs)
	{
		if (child.hProcess == nullptr)
			return;

		if (WaitForSingleObject(child.hProcess, waitMs) != WAIT_OBJECT_0)
		{
			TerminateProcess(child.hProcess, 1);
			WaitForSingleObject(child.hProcess, waitMs);
		}

		CloseHandle(child.hProcess);
		CloseHandle(child.hThread);
		memset(&child, 0, sizeof(child));
	}

#else

	bool launchChild(int& error)
	{
		std::string exe = M_GetBinaryDir() + "/odashim";
		const std::array<char*, 2> argv = {exe.data(), nullptr};

		pid_t pid = 0;
		error = posix_spawn(&pid, exe.c_str(), nullptr, nullptr, argv.data(), environ);
		if (error != 0)
			return false;

		child = pid;
		return true;
	}

	bool childExited()
	{
		if (child <= 0)
			return false;

		int status = 0;
		pid_t rc = 0;
		while ((rc = waitpid(child, &status, WNOHANG)) == -1 and errno == EINTR)
		{
		}

		if (rc == child or (rc == -1 and errno == ECHILD))
		{
			child = -1;
			return true;
		}
		return false;
	}

	void reapChild(const int waitMs)
	{
		if (child <= 0)
			return;

		// How often to check whether it has exited while waiting.
		constexpr int pollMs = 10;

		for (int waited = 0; waited < waitMs; waited += pollMs)
		{
			if (childExited())
				return;
			std::this_thread::sleep_for(std::chrono::milliseconds(pollMs));
		}

		kill(child, SIGKILL);
		while (waitpid(child, nullptr, 0) == -1 and errno == EINTR)
		{
		}
		child = -1;
	}

#endif
};

OShim::OShim() : impl(new Impl(*this)) { }

OShim::~OShim() = default;

OShim& OShim::getInstance()
{
	static OShim instance;
	return instance;
}

void OShim::Shim_initialize()
{
	impl->start();
}

void OShim::Shim_deinitialize()
{
	impl->stop(true);
}

void OShim::Shim_tick()
{
	impl->tick();
}

//
// Shim_pump
//
// Run any pending network handlers and ask the shim to pump its libraries.
// Returns the last event the shim sent during this call, if any.
//
const ShimEvent* OShim::Shim_pump()
{
	return impl->pump();
}

void OShim::Shim_sendStatusUpdate(const StatusUpdate& update)
{
	std::ostringstream status;
	update.status_update_serialize(status);
	impl->send(SHIMCMD_SETSTATUS, status.str());

	lastStatus = update;
	lastStatusTime = std::time(nullptr);
}

const StatusUpdate& OShim::GetLastStatus()
{
	return lastStatus;
}

time_t OShim::GetLastStatusTime() const
{
	return lastStatusTime;
}

//
// I_InitShim
//
// Opens the loopback listener and launches the child shim process.
//
void I_InitShim()
{
	PrintFmt("I_InitShim: Initialize Commercial Shims.\n");

	OShim::getInstance().Shim_initialize();
}

//
// I_GameStatusTicker
//
// Main ticker for in-game status updates
//
void I_GameStatusTicker(const StatusUpdate& update)
{
	time_t const curtime = std::time(nullptr);

	if (OShim::getInstance().GetLastStatusTime() == curtime)
	{
		return;
	}

	const StatusUpdate& s = OShim::getInstance().GetLastStatus();

	if (&update != &s)
	{
		OShim::getInstance().Shim_sendStatusUpdate(update);
	}
}

//
// I_ShutdownShim
//
// Sends a goodbye to the shim, closes the connection and waits for it to exit.
//
void I_ShutdownShim()
{
	PrintFmt("I_ShutdownShim: shutting down.\n");

	OShim::getInstance().Shim_deinitialize();
}

//
// I_ProcessShim
//
// Main process loop for shims.
//
const ShimEvent* I_ProcessShim()
{
	return OShim::getInstance().Shim_pump();
}
