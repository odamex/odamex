// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// $Id$
//
// Copyright (C) 2006-2020 by The Odamex Team.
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
// Objects to create and serialize status updates of player activity to
// any external IPC processes that need them. This is mainly the Odashim.
//
//-----------------------------------------------------------------------------

#pragma once

#include <array>
#include <cstring>
#include <string>
#include <sstream>

#include "cmdlib.h"

enum MatchJoinPrivacy
{
	Private = 0,
	Public = 1,
};

struct StatusUpdate
{
	int current_size{};
	int max_size{};

	int64_t start{};
	int64_t end{};

	MatchJoinPrivacy privacy;

	std::string details;
	std::string state;

	std::string large_image;
	std::string large_image_text;

	std::string small_image;
	std::string small_image_text;

	std::string party_id;
	std::string join_secret;

	std::ostringstream& status_update_serialize(std::ostringstream& stream) const
	{
		// Copy each value's bytes out as-is; the shim reads them back the same way.
		const auto raw = [&stream](const auto& value) {
			std::array<char, sizeof(value)> bytes{};
			memcpy(bytes.data(), &value, sizeof(value));
			stream.write(bytes.data(), bytes.size());
		};

		raw(current_size);
		raw(max_size);
		raw(start);
		raw(end);
		raw(privacy);

		// Discord can't render our color codes, so strip them from
		// anything that's displayed.
		const auto text = [&stream](std::string str) {
			StripColorCodes(str);
			stream << str << '\0';
		};

		text(details);
		text(state);
		stream << large_image << '\0';
		text(large_image_text);
		stream << small_image << '\0';
		text(small_image_text);
		stream << party_id << '\0';
		stream << join_secret << '\0';

		return stream;
	}

	bool operator==(const StatusUpdate& comp) const
	{
		if (
				this->current_size == comp.current_size and
				this->details == comp.details and
				this->end == comp.end and
				this->join_secret == comp.join_secret and
				this->large_image == comp.large_image and
				this->large_image_text == comp.large_image_text and
				this->max_size == comp.max_size and
				this->party_id == comp.party_id and
				this->privacy == comp.privacy and
				this->small_image == comp.small_image and
				this->small_image_text == comp.small_image_text and
				this->start == comp.start and
				this->state == comp.state
			)
		{
			return true;
		}
		return false;
	}
};
