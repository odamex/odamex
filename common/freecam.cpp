// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// $Id$
//
// Copyright (C) 2026 Jess W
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
//   Controllable freecam object for various use cases
//
//-----------------------------------------------------------------------------

#include "freecam.h"
#include <p_local.h>

freecam_t::freecam_t(byte id, mapthing2_t spawn, bool noclip) : id(id)
{
	cmd.clear();
	this->build(spawn, true, noclip);
};

void freecam_t::build(mapthing2_t spawn, bool setSpawnPos, bool noclip)
{
	if (setSpawnPos)
	{
		persist.x = INT2FIXED(spawn.x);
		persist.y = INT2FIXED(spawn.y);
		persist.z = ONFLOORZ;
		persist.angle = MapThingToAngle(spawn.angle);
		persist.pitch = 0;
	}

	auto* mobj = new AActor(persist.x, persist.y, persist.z, MT_FREECAM);

	mobj->angle = persist.angle;
	mobj->pitch = persist.pitch;
	mobj->prevx = mobj->x;
	mobj->prevy = mobj->y;
	mobj->prevangle = mobj->angle;
	mobj->prevpitch = mobj->pitch;

	// recalc starting z once we have floorz
	if (setSpawnPos)
	{
		persist.z = mobj->floorz + VIEWHEIGHT;
	}

	mobj->z = persist.z;
	mobj->prevz = persist.z;

	this->mo = mobj->ptr();

	if (noclip)
		this->mo->flags |= MF_NOCLIP;
}

void freecam_t::persistPosition()
{
	if (this->mo)
	{
		persist.x = this->mo->x;
		persist.y = this->mo->y;
		persist.z = this->mo->z;
		persist.angle = this->mo->angle;
		persist.pitch = this->mo->pitch;
	}
}

void freecam_t::teleportToPosition(fixed_t x, fixed_t y, fixed_t z, angle_t angle)
{
	if (this->mo)
	{
		this->mo->angle = angle;
		this->mo->pitch = 0;
		this->mo->SetOrigin(x, y, z);
		this->mo->z = this->mo->floorz + VIEWHEIGHT;

		// this is meant for large movements, so dont interpolate
		this->mo->prevangle = this->mo->angle;
		this->mo->prevpitch = this->mo->pitch;
		this->mo->prevx = this->mo->x;
		this->mo->prevy = this->mo->y;
		this->mo->prevz = this->mo->z;
	}
}

void freecam_t::reset()
{
	persist.clear();
}

bool freecam_t::needsPosition() const
{
	return (persist.x == 0 and persist.y == 0 and persist.z == 0);
}

bool freecam_t::wipedOnLevelChange() const
{
	return (this->mo == nullptr);
}

freecam_t* freecam_t::getfreecam(byte id)
{
	for (auto& fcam : freecams)
	{
		if (fcam.id == id)
			return &fcam;
	}

	return nullptr;
}
