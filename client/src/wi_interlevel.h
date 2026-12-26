// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// Copyright (C) 1993-1996 by id Software, Inc.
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
//		ID24 intermission screens.
//
//-----------------------------------------------------------------------------

#pragma once

#include "odamex.h"

enum class animcondition_t
{
	None,
	CurrMapGreater,   // Current map number is greater than the param value
	CurrMapEqual,     // Current map number is equal to the param value
	MapVisited,       // The map number corresponding to the param value has been visited
	CurrMapNotSecret, // The current map is not a secret map
	AnySecretVisited, // Any secret map has been visited
	OnFinishedScreen, // The current screen is the "finished" screen
	OnEnteringScreen, // The current screen is the “entering” screen

	ID24Max,

	// vv extra conditions for zdoom intermission scripts
	CurrMapNotEqual,
	MapNotVisited,
	TravelingBetween,
	NotTravelingBetween,
};

struct interlevelcond_t
{
	animcondition_t condition;
	bool isZDoom;
	int param;
	OLumpName mapname1;
	OLumpName mapname2;

	interlevelcond_t() = default;

	interlevelcond_t(animcondition_t c, int p) :
		condition(c), isZDoom(false), param(p) {}

	interlevelcond_t(animcondition_t c, OLumpName m1, OLumpName m2 = "") :
		condition(c), isZDoom(true), param(0), mapname1(m1), mapname2(m2) {}
};

struct interlevelframe_t
{
	enum frametype_t
	{
		None          = 0x0000,
		DurationInf   = 0x0001,
		DurationFixed = 0x0002,
		DurationRand  = 0x0004,
		RandomStart   = 0x1000,
		Valid         = 0x100F
	};

	OLumpName imagelump;
	ResourceId imageresourceid;
	OLumpName altimagelump;
	ResourceId altimageresourceid;
	frametype_t type;
	int duration;
	int maxduration;

	interlevelframe_t() : interlevelframe_t("", ResourceId::INVALID_ID) {}
	interlevelframe_t(const OLumpName& il, ResourceId iln, const OLumpName& ail = "", ResourceId ailn = ResourceId::INVALID_ID, frametype_t t = None, int d = 0, int md = 0) :
		imagelump(il), imageresourceid(iln), altimagelump(ail), altimageresourceid(ailn), type(t), duration(d), maxduration(md) {}
};

struct interlevelanim_t
{
	std::vector<interlevelframe_t> frames;
	std::vector<interlevelcond_t> conditions;
	int xpos;
	int ypos;

	interlevelanim_t(std::vector<interlevelframe_t> f = {}, std::vector<interlevelcond_t> c = {}, int x = 0, int y = 0) : frames(std::move(f)), conditions(std::move(c)), xpos(x), ypos(y) {}
};

struct interlevellayer_t
{
	std::vector<interlevelanim_t> anims;
	std::vector<interlevelcond_t> conditions;
};

struct interlevel_t
{
	OLumpName musiclump;
	OLumpName backgroundlump;
	std::vector<interlevellayer_t> layers;
};

interlevel_t* WI_GetInterlevel(const OLumpName& lumpname);
interlevel_t* WI_GetIntermissionScript(const OLumpName& lumpname);
void WI_ClearInterlevels();
