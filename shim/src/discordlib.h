// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// $Id: 7dad9e147373c6ba395d9424b884ca022c3ef499 $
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
// THE SOFTWARE IS PROVIDED “AS IS”,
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
// Helper library to make the bridge between Discord SDK and the shim.
//
//-----------------------------------------------------------------------------

#pragma once

#include <array>
#include <chrono>
#include <cstring>
#include <memory>
#include <string>
#include <sstream>

#include <cstdint>

#include <discord.h>

static constexpr uint64_t OdamexDiscordAppId = 1295042491409498222;

struct StatusUpdate
{
	int current_size = 0;
	int max_size = 0;

	int64_t start = 0;
	int64_t end = 0;

	discord::ActivityPartyPrivacy privacy = discord::ActivityPartyPrivacy::Private;

	std::string details;
	std::string state;

	std::string large_image;
	std::string large_image_text;

	std::string small_image;
	std::string small_image_text;

	std::string party_id;
	std::string join_secret;

	void status_update_deserialize(const uint8_t* buf, unsigned int buflen)
	{
		std::istringstream iss(std::string(buf, buf + buflen));

		// Copy each value's bytes in as is -- Odamex writes them the same way.
		const auto raw = [&iss](auto& value) {
			std::array<char, sizeof(value)> bytes{};
			iss.read(bytes.data(), bytes.size());
			memcpy(&value, bytes.data(), sizeof(value));
		};

		raw(current_size);
		raw(max_size);
		raw(start);
		raw(end);
		raw(privacy);
		std::getline(iss, details, '\0');
		std::getline(iss, state, '\0');
		std::getline(iss, large_image, '\0');
		std::getline(iss, large_image_text, '\0');
		std::getline(iss, small_image, '\0');
		std::getline(iss, small_image_text, '\0');
		std::getline(iss, party_id, '\0');
		std::getline(iss, join_secret, '\0');
	}
};

class ODiscordLib
{
  public:
	static ODiscordLib& getInstance(); // returns the instantiated ODiscordLib
	                                   // object
	void Init_DiscordSdk();
	void Update_RichPresence(const StatusUpdate& update);
	void Run_Callbacks();

  private:
	std::unique_ptr<discord::Core> core;

	// When we last tried to connect to Discord, so we don't hammer it
	// while it isn't running.
	std::chrono::steady_clock::time_point lastConnectAttempt;

	// The most recent status from Odamex, re-sent whenever we (re)connect.
	StatusUpdate lastStatus;
	bool haveStatus = false;

	bool initializeDiscordSdk();
	void updateRichPresence(const StatusUpdate& update);
	void applyRichPresence(const StatusUpdate& update);
	void runCallbacks();
};
