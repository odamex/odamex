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
//	Refresh module, BSP traversal and handling.
//
//-----------------------------------------------------------------------------

#pragma once

#include "c_cvars.h"
#include "m_fixed.h"

struct sector_t;

extern const fixed_t NEARCLIP;

extern bool			skymap;

EXTERN_CVAR (r_drawflat)		// [RH] Don't texture segs?

struct rendercontext_t;

// BSP?
void R_ClearClipSegs (rendercontext_t& ctx);
void R_ReallocDrawSegs(rendercontext_t& ctx);
void R_ClearDrawSegs (rendercontext_t& ctx);
void R_RenderBSPNode (rendercontext_t& ctx, int bspnum);

// Counts the subsectors under each node, when the level's nodes change.
void R_PrepareBSPNodes();

// A sector that fades to a color ignores extralight.
bool R_SectorIsFoggy(const sector_t* sector);

// killough 4/13/98: fake floors/ceilings for deep water / fake ceilings:
sector_t *R_FakeFlat(rendercontext_t& ctx, sector_t *, sector_t *, int *, int *, bool);
