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
//		BSP traversal, handling of LineSegs for rendering.
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include "r_context.h"

#include <math.h>
#include <vector>
#include "m_alloc.h"
#include "m_bbox.h"
#include "i_system.h"
#include "r_main.h"
#include "r_plane.h"
#include "r_draw.h"
#include "r_things.h"
#include "r_sky.h"
#include "p_local.h"
#include "m_vectors.h"

// State.
#include "r_state.h"
#include "v_palette.h"
#include "r_intrin.h"

EXTERN_CVAR (r_particles)

const fixed_t NEARCLIP = 2*FRACUNIT;

//
// R_ClearClipSegs
//
void R_ClearClipSegs (rendercontext_t& ctx)
{
	memset(ctx.bsp.solidcol.data(), 0, viewwidth);

	// Seed the columns outside this slice as solid.
	if (ctx.slice_start > 0)
		memset(ctx.bsp.solidcol.data(), 1, ctx.slice_start);
	if (ctx.slice_stop < viewwidth - 1)
		memset(ctx.bsp.solidcol.data() + ctx.slice_stop + 1, 1, viewwidth - ctx.slice_stop - 1);
}

//
// R_ReallocDrawSegs
//
// [SL] From prboom-plus. Moved out of R_StoreWallRange()
void R_ReallocDrawSegs(rendercontext_t& ctx)
{
	if (ctx.bsp.ds_p == ctx.bsp.drawsegs+ctx.bsp.maxdrawsegs)		// killough 1/98 -- fix 2s line HOM
	{
		const unsigned pos = ctx.bsp.ds_p - ctx.bsp.drawsegs;	// jff 8/9/98 fix from ZDOOM1.14a
		const unsigned firstofs = ctx.bsp.firstdrawseg - ctx.bsp.drawsegs;
		const unsigned newmax = ctx.bsp.maxdrawsegs ? ctx.bsp.maxdrawsegs*2 : 128; // killough
		ctx.bsp.drawsegs = static_cast<drawseg_t*>(M_Realloc(ctx.bsp.drawsegs, newmax*sizeof(*ctx.bsp.drawsegs)));
		ctx.bsp.firstdrawseg = ctx.bsp.drawsegs + firstofs;
		ctx.bsp.ds_p = ctx.bsp.drawsegs + pos;				// jff 8/9/98 fix from ZDOOM1.14a
		ctx.bsp.maxdrawsegs = newmax;
		DPrintFmt("MaxDrawSegs increased to {}\n", ctx.bsp.maxdrawsegs);
	}
}

//
// R_ClearDrawSegs
//
void R_ClearDrawSegs(rendercontext_t& ctx)
{
	if (ctx.bsp.drawsegs == nullptr)
	{
		ctx.bsp.maxdrawsegs = 256;
		ctx.bsp.firstdrawseg = ctx.bsp.drawsegs = static_cast<drawseg_t*>(M_Malloc(ctx.bsp.maxdrawsegs * sizeof(drawseg_t)));
	}
	ctx.bsp.ds_p = ctx.bsp.drawsegs;
}

namespace {

//
// R_ClipWallSegment
//
// [SL] From prboom-plus. Modified for clarity.
//
// Calls R_StoreWallRange for each span of non-solid range of columns that
// is within the range of first to (and including) last. Non-solid columns
// are those which have not yet had a 1s lineseg drawn to them. If makesolid
// is specified, any range of non-solid columns found will be marked as solid.
//
void R_ClipWallSegment(rendercontext_t& ctx, int first, int last, bool makesolid)
{
	while (first <= last)
	{
		if (ctx.bsp.solidcol[first])
		{
			// find the first remaining non-solid column
			// if all columns remaining are solid, we're done
			const byte* p = static_cast<byte*>(memchr(ctx.bsp.solidcol.data() + first, 0, last - first + 1));
			if (p == NULL)
				return;

			first = p - ctx.bsp.solidcol.data();
		}
		else
		{
			int to;
			// find where the span of non-solid columns ends
			const byte* p = static_cast<byte*>(memchr(ctx.bsp.solidcol.data() + first, 1, last - first + 1));
			if (p == NULL)
				to = last;
			else
				to = p - ctx.bsp.solidcol.data() - 1;

			// set the range for this wall to the range of non-solid columns
			R_StoreWallRange(ctx, first, to);

			// mark the  columns as solid
			if (makesolid)
				memset(ctx.bsp.solidcol.data() + first, 1, to - first + 1);

			first = to + 1;
		}
	}
}

} // namespace

bool CopyPlaneIfValid (plane_t *dest, const plane_t *source, const plane_t *opp)
{
	bool copy = false;

	// If the planes do not have matching slopes, then always copy them
	// because clipping would require creating new sectors.
	if (source->a != dest->a || source->b != dest->b || source->c != dest->c)
	{
		copy = true;
	}
	else if (opp->a != -dest->a || opp->b != -dest->b || opp->c != -dest->c)
	{
		if (source->d < dest->d)
		{
			copy = true;
		}
	}
	else if (source->d < dest->d && source->d > -opp->d)
	{
		copy = true;
	}

	if (copy)
	{
		memcpy(dest, source, sizeof(plane_t));
	}

	return copy;
}

//
// R_SectorIsFoggy
//
bool R_SectorIsFoggy(const sector_t* sector)
{
	return level.fadeto_color[0] or level.fadeto_color[1] or level.fadeto_color[2] or
	       level.fadeto_color[3] or sector->colormap->fade.getr() or
	       sector->colormap->fade.getg() or sector->colormap->fade.getb();
}

//
// killough 3/7/98: Hack floor/ceiling heights for deep water etc.
//
// If player's view height is underneath fake floor, lower the
// drawn ceiling to be just under the floor height, and replace
// the drawn floor and ceiling textures, and light level, with
// the control sector's.
//
// Similar for ceiling, only reflected.
//
// killough 4/11/98, 4/13/98: fix bugs, add 'back' parameter
//

sector_t *R_FakeFlat(rendercontext_t& ctx, sector_t *sec, sector_t *tempsec,
					 int *floorlightlevel, int *ceilinglightlevel,
					 bool back)
{
	// [RH] allow per-plane lighting
	if (floorlightlevel != NULL)
	{
		*floorlightlevel = sec->floorlightsec == NULL ?
			sec->lightlevel : sec->floorlightsec->lightlevel;
	}

	if (ceilinglightlevel != NULL)
	{
		*ceilinglightlevel = sec->ceilinglightsec == NULL ? // killough 4/11/98
			sec->lightlevel : sec->ceilinglightsec->lightlevel;
	}

	ctx.bsp.fakeside = FAKED_Center;

	if (!sec->heightsec || sec->heightsec->MoreFlags & SECF_IGNOREHEIGHTSEC)
		return sec;
	if (!camera || !camera->subsector || !camera->subsector->sector)
		return sec;

	const sector_t* s = sec->heightsec;

	sector_t* heightsec = viewsector->heightsec;

	// Gate r_fakingunderwater to only apply to heightsecs with
	// possible deep water, since it applies to every heightsec in frame.
	const bool underwater = (ctx.bsp.r_fakingunderwater and P_FloorHeight(s) >P_FloorHeight(sec)) or
		(heightsec and viewz <= P_FloorHeight(viewx, viewy, heightsec));
	bool doorunderwater = false;
	int diffTex = (s->MoreFlags & SECF_CLIPFAKEPLANES);

	// Replace sector being drawn with a copy to be hacked
	*tempsec = *sec;

	// Replace floor and ceiling height with control sector's heights.
	if (diffTex)
	{
		if (CopyPlaneIfValid (&tempsec->floorplane, &s->floorplane, &sec->ceilingplane))
			tempsec->floor_res_id = s->floor_res_id;
		else if (s->MoreFlags & SECF_FAKEFLOORONLY)
		{
			if (underwater)
			{
				tempsec->colormap = s->colormap;

				if (!(s->MoreFlags & SECF_NOFAKELIGHT))
				{
					tempsec->lightlevel = s->lightlevel;

					if (floorlightlevel != NULL)
					{
						*floorlightlevel = s->floorlightsec == NULL ?
							s->lightlevel : s->floorlightsec->lightlevel;
					}

					if (ceilinglightlevel != NULL)
					{
						*ceilinglightlevel = s->ceilinglightsec == NULL ?
							s->lightlevel : s->ceilinglightsec->lightlevel;
					}
				}

				ctx.bsp.fakeside = FAKED_BelowFloor;
				return tempsec;
			}
			return sec;
		}
	}
	else
	{
		tempsec->floorplane = s->floorplane;
	}

	if (!(s->MoreFlags & SECF_FAKEFLOORONLY))
	{
		if (diffTex)
		{
			if (CopyPlaneIfValid (&tempsec->ceilingplane, &s->ceilingplane, &sec->floorplane))
				tempsec->ceiling_res_id = s->ceiling_res_id;
		}
		else
		{
			tempsec->ceilingplane  = s->ceilingplane;
		}
	}

	fixed_t refceilz = P_CeilingHeight(viewx, viewy, s);
	fixed_t orgceilz = P_CeilingHeight(viewx, viewy, sec);

	// [RH] Allow viewing underwater areas through doors/windows that
	// are underwater but not in a water sector themselves.
	// Only works if you cannot see the top surface of any deep water
	// sectors at the same time.

	if (back and not ctx.bsp.r_fakingunderwater and ctx.bsp.curline->frontsector->heightsec == nullptr and
		P_FloorHeight(s) > P_FloorHeight(sec))
	{
		const fixed_t fcz1 = P_CeilingHeight(ctx.bsp.curline->v1->x, ctx.bsp.curline->v1->y, ctx.bsp.frontsector);
		const fixed_t fcz2 = P_CeilingHeight(ctx.bsp.curline->v2->x, ctx.bsp.curline->v2->y, ctx.bsp.frontsector);

		// will any columns of this window be visible or will they be blocked
		// by 1s lines and closed doors?
		if (fcz1 <= P_FloorHeight(ctx.bsp.curline->v1->x, ctx.bsp.curline->v1->y, s) and
			fcz2 <= P_FloorHeight(ctx.bsp.curline->v2->x, ctx.bsp.curline->v2->y, s) and
			memchr(ctx.bsp.solidcol.data() + ctx.seg.rw_start, 0, ctx.seg.rw_stop - ctx.seg.rw_start + 1) != nullptr)
		{
			doorunderwater = true;
			ctx.bsp.r_fakingunderwater = true;
		}
	}

	if (underwater || doorunderwater)
	{
		tempsec->floorplane = sec->floorplane;
		tempsec->ceilingplane = s->floorplane;
		P_InvertPlane(&tempsec->ceilingplane);
		P_ChangeCeilingHeight(tempsec, -1);
		tempsec->colormap = s->colormap;
	}

	// killough 11/98: prevent sudden light changes from non-water sectors:
	if ((underwater && !back) || doorunderwater)
	{					// head-below-floor hack
		tempsec->floor_res_id		= diffTex ? sec->floor_res_id : s->floor_res_id;
		tempsec->floor_xoffs		= s->floor_xoffs;
		tempsec->floor_yoffs		= s->floor_yoffs;
		tempsec->floor_xscale		= s->floor_xscale;
		tempsec->floor_yscale		= s->floor_yscale;
		tempsec->floor_angle		= s->floor_angle;
		tempsec->base_floor_angle	= s->base_floor_angle;
		tempsec->base_floor_yoffs	= s->base_floor_yoffs;

		tempsec->ceilingplane		= s->floorplane;
		P_InvertPlane(&tempsec->ceilingplane);
		P_ChangeCeilingHeight(tempsec, -1);
		if (R_ResourceIdIsSkyFlat(s->ceiling_res_id))
		{
			tempsec->floorplane			= tempsec->ceilingplane;
			P_InvertPlane(&tempsec->floorplane);
			P_ChangeFloorHeight(tempsec, +1);
			tempsec->ceiling_res_id		= tempsec->floor_res_id;
			tempsec->ceiling_xoffs		= tempsec->floor_xoffs;
			tempsec->ceiling_yoffs		= tempsec->floor_yoffs;
			tempsec->ceiling_xscale		= tempsec->floor_xscale;
			tempsec->ceiling_yscale		= tempsec->floor_yscale;
			tempsec->ceiling_angle		= tempsec->floor_angle;
			tempsec->base_ceiling_angle	= tempsec->base_floor_angle;
			tempsec->base_ceiling_yoffs	= tempsec->base_floor_yoffs;
		}
		else
		{
			tempsec->ceiling_res_id		= diffTex ? s->floor_res_id : s->ceiling_res_id;
			tempsec->ceiling_xoffs		= s->ceiling_xoffs;
			tempsec->ceiling_yoffs		= s->ceiling_yoffs;
			tempsec->ceiling_xscale		= s->ceiling_xscale;
			tempsec->ceiling_yscale		= s->ceiling_yscale;
			tempsec->ceiling_angle		= s->ceiling_angle;
			tempsec->base_ceiling_angle	= s->base_ceiling_angle;
			tempsec->base_ceiling_yoffs	= s->base_ceiling_yoffs;
		}

		if (!(s->MoreFlags & SECF_NOFAKELIGHT))
		{
			tempsec->lightlevel = s->lightlevel;

			if (floorlightlevel != NULL)
			{
				*floorlightlevel = s->floorlightsec == NULL ?
					s->lightlevel : s->floorlightsec->lightlevel;
			}

			if (ceilinglightlevel != NULL)
			{
				*ceilinglightlevel = s->ceilinglightsec == NULL ?
					s->lightlevel : s->ceilinglightsec->lightlevel;
			}
		}
		ctx.bsp.fakeside = FAKED_BelowFloor;
	}
	else if (heightsec && viewz >= P_CeilingHeight(viewx, viewy, heightsec) &&
			 orgceilz > refceilz && !(s->MoreFlags & SECF_FAKEFLOORONLY))
	{	// Above-ceiling hack
		tempsec->ceilingplane		= s->ceilingplane;
		tempsec->floorplane			= s->ceilingplane;
		P_InvertPlane(&tempsec->floorplane);
		P_ChangeFloorHeight(tempsec, +1);

		tempsec->colormap			= s->colormap;

		tempsec->ceiling_res_id = diffTex ? sec->ceiling_res_id : s->ceiling_res_id;
		tempsec->floor_res_id										= s->ceiling_res_id;
		tempsec->floor_xoffs		= tempsec->ceiling_xoffs		= s->ceiling_xoffs;
		tempsec->floor_yoffs		= tempsec->ceiling_yoffs		= s->ceiling_yoffs;
		tempsec->floor_xscale		= tempsec->ceiling_xscale		= s->ceiling_xscale;
		tempsec->floor_yscale		= tempsec->ceiling_yscale		= s->ceiling_yscale;
		tempsec->floor_angle		= tempsec->ceiling_angle		= s->ceiling_angle;
		tempsec->base_floor_angle	= tempsec->base_ceiling_angle	= s->base_ceiling_angle;
		tempsec->base_floor_yoffs	= tempsec->base_ceiling_yoffs	= s->base_ceiling_yoffs;

		if (not R_ResourceIdIsSkyFlat(s->floor_res_id))
		{
			tempsec->ceilingplane	= sec->ceilingplane;
			tempsec->floor_res_id	= s->floor_res_id;
			tempsec->floor_xoffs	= s->floor_xoffs;
			tempsec->floor_yoffs	= s->floor_yoffs;
			tempsec->floor_xscale	= s->floor_xscale;
			tempsec->floor_yscale	= s->floor_yscale;
			tempsec->floor_angle	= s->floor_angle;
		}

		if (!(s->MoreFlags & SECF_NOFAKELIGHT))
		{
			tempsec->lightlevel  = s->lightlevel;

			if (floorlightlevel != NULL)
			{
				*floorlightlevel = s->floorlightsec == NULL ?
					s->lightlevel : s->floorlightsec->lightlevel;
			}

			if (ceilinglightlevel != NULL)
			{
				*ceilinglightlevel = s->ceilinglightsec == NULL ?
					s->lightlevel : s->ceilinglightsec->lightlevel;
			}
		}
		ctx.bsp.fakeside = FAKED_AboveCeiling;
	}
	sec = tempsec;					// Use other sector

	return sec;
}


namespace {

//
// R_CheckClippedSegForFakeFlat
//
// We clip lines within NEARCLIP of the viewpoint, but these lines
// may be needed to run R_FakeFlat.
//
// Check the clipped  segs for being within NEARCLIP of the view
// point and if so, run R_FakeFlat on them
//
void R_CheckClippedSegForFakeFlat(rendercontext_t& ctx, const seg_t* line)
{
	if (ctx.bsp.r_fakingunderwater or not line->backsector or not line->backsector->heightsec)
		return;

	// segs entirely behind the view plane cannot occupy the view
	v2fixed64_t t1, t2;
	R_RotateToView64(static_cast<int64_t>(line->v1->x) - viewx, static_cast<int64_t>(line->v1->y) - viewy, t1.x, t1.y);
	R_RotateToView64(static_cast<int64_t>(line->v2->x) - viewx, static_cast<int64_t>(line->v2->y) - viewy, t2.x, t2.y);
	if (t1.y < 0 && t2.y < 0)
		return;

	// is the view point within NEARCLIP of the seg?
	const double dx = double(int64_t(line->v2->x) - line->v1->x);
	const double dy = double(int64_t(line->v2->y) - line->v1->y);
	const double px = double(int64_t(viewx) - line->v1->x);
	const double py = double(int64_t(viewy) - line->v1->y);

	const double len2 = dx * dx + dy * dy;
	double u = len2 > 0.0 ? (px * dx + py * dy) / len2 : 0.0;
	u = u < 0.0 ? 0.0 : (u > 1.0 ? 1.0 : u);

	const double ex = px - u * dx;
	const double ey = py - u * dy;

	if (ex * ex + ey * ey >= double(NEARCLIP) * double(NEARCLIP))
		return;

	// let R_FakeFlat run the deep water window checks, considering the
	// entire width of the view since the rejected seg has no column range
	static thread_local sector_t tempsec;
	ctx.seg.rw_start = 0;
	ctx.seg.rw_stop = viewwidth - 1;
	R_FakeFlat(ctx, line->backsector, &tempsec, nullptr, nullptr, true);
}

} // namespace

//
// R_AddLine
// Clips the given segment
// and adds any visible pieces to the line list.
//
void R_AddLine (rendercontext_t& ctx, const seg_t *line)
{
	ctx.bsp.curline = line;

	// skip this line if it's not facing the camera
	if (R_PointOnSegSide(viewx, viewy, line) != 0)
	{
		// a seg passing exactly through the view point is also rejected here
		R_CheckClippedSegForFakeFlat(ctx, line);
		return;
	}

	// NOLINTNEXTLINE(readability-magic-numbers) - one of 32 debug colors
	ctx.draw.dcol.color = ((line - R_GetSegs().data()) & 31) * 4;	// [RH] Color if not texturing line

	// translate the line seg endpoints from world-space to camera-space,
	// keeping full 64-bit precision (t1, t2) so distant walls on huge maps
	// (Planisphere 2) do not lose precision.
	v2fixed64_t t1, t2;
	R_RotateToView64(static_cast<int64_t>(line->v1->x) - viewx, static_cast<int64_t>(line->v1->y) - viewy, t1.x, t1.y);
	R_RotateToView64(static_cast<int64_t>(line->v2->x) - viewx, static_cast<int64_t>(line->v2->y) - viewy, t2.x, t2.y);

	// Clip the line seg to the viewing window
	int32_t lclip, rclip;
	if (!R_ClipLineToFrustum64(t1, t2, NEARCLIP, lclip, rclip))
	{
		R_CheckClippedSegForFakeFlat(ctx, line);
		return;
	}

	// apply the view frustum clipping to t1 & t2
	R_ClipLine64(t1, t2, lclip, rclip, t1, t2);

	// project the line endpoints to determine which columns the line seg occupies
	int x1 = R_ProjectPointX64(t1.x, t1.y);
	int x2 = R_ProjectPointX64(t2.x, t2.y) - 1;
	if (!R_CheckProjectionX(x1, x2))
	{
		R_CheckClippedSegForFakeFlat(ctx, line);
		return;
	}

	ctx.seg.rw_start = x1;
	ctx.seg.rw_stop = x2;

	// clip the line seg endpoints in world-space
	// and store in (w1.x, w1.y) and (w2.x, w2.y)
	v2fixed_t w1, w2;
	R_ClipLine(line->v1, line->v2, lclip, rclip, &w1, &w2);

	// killough 3/8/98, 4/4/98: hack for invisible ceilings / deep water
	static thread_local sector_t tempsec;
	ctx.bsp.backsector = line->backsector ? R_FakeFlat(ctx, line->backsector, &tempsec, nullptr, nullptr, true) : nullptr;

	// Only the columns still open can be drawn.
	int first = x1;
	int last = x2;
	while (first <= last and ctx.bsp.solidcol[first])
		first++;
	while (last >= first and ctx.bsp.solidcol[last])
		last--;
	if (first > last)
		return;

	// Clamp the max scaling distance to prevent an overflow
	static constexpr int64_t maxwalldist = int64_t{16384} * FRACUNIT;
	const auto d1 = static_cast<fixed_t>(std::min(t1.y, maxwalldist));
	const auto d2 = static_cast<fixed_t>(std::min(t2.y, maxwalldist));

	// within columns x1 and x2 + 1, find the clipped endpoints
	// R_PrepWall re-anchors its per column interpolation at the column centers
	const double fracscreenx1 = R_ProjectPointXFrac(t1.x, t1.y);
	const double fracscreenx2 = R_ProjectPointXFrac(t2.x, t2.y);
	R_PrepWall(ctx, w1.x, w1.y, w2.x, w2.y, d1, d2, fracscreenx1, fracscreenx2, x1, x2, first, last);

	// [SL] Check for single-sided line, closed doors or other scenarios that
	// would make this line seg solid.
	//
	// This fixes the automap floor height bug -- killough 1/18/98:
	// killough 4/7/98: optimize: save result in doorclosed for use in r_segs.c

	if (not ctx.bsp.backsector or not (line->linedef->flags & ML_TWOSIDED) or
		(ctx.seg.rw_backcz1 <= ctx.seg.rw_frontfz1 and ctx.seg.rw_backcz2 <= ctx.seg.rw_frontfz2) or
		(ctx.seg.rw_backfz1 >= ctx.seg.rw_frontcz1 and ctx.seg.rw_backfz2 >= ctx.seg.rw_frontcz2) or

		// if door is closed because back is shut:
		((ctx.seg.rw_backcz1 <= ctx.seg.rw_backfz1 and ctx.seg.rw_backcz2 <= ctx.seg.rw_backfz2) and

		// preserve a kind of transparent door/lift special effect:
		((ctx.seg.rw_backcz1 >= ctx.seg.rw_frontcz1 and ctx.seg.rw_backcz2 >= ctx.seg.rw_frontcz2) or
		 not line->sidedef->toptexture.empty()) and

		((ctx.seg.rw_backfz1 <= ctx.seg.rw_frontfz1 and ctx.seg.rw_backfz2 <= ctx.seg.rw_frontfz2) or
		 not line->sidedef->bottomtexture.empty()) and

		// properly render skies (consider door "open" if both ceilings are sky):
		(not R_ResourceIdIsSkyFlat(ctx.bsp.backsector->ceiling_res_id) or 
		 not R_ResourceIdIsSkyFlat(ctx.bsp.frontsector->ceiling_res_id))))
	{
		ctx.bsp.doorclosed = true;
		R_ClipWallSegment(ctx, first, last, true);
		return;
	}

	// Reject empty lines used for triggers and special events.
	// Identical floor and ceiling on both sides,
	// identical light levels on both sides, and no middle texture.
	if (P_IdenticalPlanes(&ctx.bsp.frontsector->ceilingplane, &ctx.bsp.backsector->ceilingplane)
		and P_IdenticalPlanes(&ctx.bsp.frontsector->floorplane, &ctx.bsp.backsector->floorplane)
		and ctx.bsp.backsector->lightlevel == ctx.bsp.frontsector->lightlevel
		and ctx.bsp.backsector->floor_res_id == ctx.bsp.frontsector->floor_res_id
		and ctx.bsp.backsector->ceiling_res_id == ctx.bsp.frontsector->ceiling_res_id
		and ctx.bsp.curline->sidedef->midtexture.empty()

		// killough 3/7/98: Take flats offsets into account:
		and ctx.bsp.backsector->floor_xoffs == ctx.bsp.frontsector->floor_xoffs
		and (ctx.bsp.backsector->floor_yoffs + ctx.bsp.backsector->base_floor_yoffs) == (ctx.bsp.frontsector->floor_yoffs + ctx.bsp.frontsector->base_floor_yoffs)
		and ctx.bsp.backsector->ceiling_xoffs == ctx.bsp.frontsector->ceiling_xoffs
		and (ctx.bsp.backsector->ceiling_yoffs + ctx.bsp.backsector->base_ceiling_yoffs) == (ctx.bsp.frontsector->ceiling_yoffs + ctx.bsp.frontsector->base_ceiling_yoffs)

		// killough 4/16/98: consider altered lighting
		and ctx.bsp.backsector->floorlightsec == ctx.bsp.frontsector->floorlightsec
		and ctx.bsp.backsector->ceilinglightsec == ctx.bsp.frontsector->ceilinglightsec

		// [RH] Also consider colormaps
		and ctx.bsp.backsector->colormap == ctx.bsp.frontsector->colormap

		// [RH] and scaling
		and ctx.bsp.backsector->floor_xscale == ctx.bsp.frontsector->floor_xscale
		and ctx.bsp.backsector->floor_yscale == ctx.bsp.frontsector->floor_yscale
		and ctx.bsp.backsector->ceiling_xscale == ctx.bsp.frontsector->ceiling_xscale
		and ctx.bsp.backsector->ceiling_yscale == ctx.bsp.frontsector->ceiling_yscale

		// [RH] and rotation
		and (ctx.bsp.backsector->floor_angle + ctx.bsp.backsector->base_floor_angle) == (ctx.bsp.frontsector->floor_angle + ctx.bsp.frontsector->base_floor_angle)
		and (ctx.bsp.backsector->ceiling_angle + ctx.bsp.backsector->base_ceiling_angle) == (ctx.bsp.frontsector->ceiling_angle + ctx.bsp.frontsector->base_ceiling_angle)
		)
	{
		return;
	}

	ctx.bsp.doorclosed = false;
	R_ClipWallSegment(ctx, first, last, false);
}


static constexpr int checkcoord[12][4] = // killough -- static const
{
	{3,0,2,1},
	{3,0,2,0},
	{3,1,2,0},
	{0},
	{2,0,2,1},
	{0,0,0,0},
	{3,1,3,0},
	{0},
	{2,0,3,1},
	{2,1,3,1},
	{2,1,3,0}
};

//
// R_BBoxView
//
// Checks BSP node/subtree bounding box.
// 
// We now check hether some part of it might be visible in the slice, and if not,
// whether it projects onto closed columns (which include every column outside
// the slice), or nowhere in the view.
//
// killough 1/28/98: static
// CPhipps - const parameter, reformatted
// [SL] Rewritten to use R_ClipLineToFrustum to determine if any part of the
//      bbox's two diagonals would be drawn in a non-solid screen column.
//
enum class bboxview_t
{
	open,		// some column it projects to is still open in the slice
	closed,		// it projects into the view, but only onto closed columns
	offscreen,	// it projects nowhere in the view
};

namespace {

bboxview_t R_BBoxView(rendercontext_t& ctx, const fixed_t *bspcoord)
{
	// Find the corners of the box that define the edges from current viewpoint
	int boxpos = (viewx <= bspcoord[BOXLEFT] ? 0 : viewx < bspcoord[BOXRIGHT ] ? 1 : 2) +
				(viewy >= bspcoord[BOXTOP ] ? 0 : viewy > bspcoord[BOXBOTTOM] ? 4 : 8);

	if (boxpos == 5)
		return bboxview_t::open;

	fixed_t xl = bspcoord[checkcoord[boxpos][0]];
	fixed_t yl = bspcoord[checkcoord[boxpos][1]];
	fixed_t xh = bspcoord[checkcoord[boxpos][2]];
	fixed_t yh = bspcoord[checkcoord[boxpos][3]];

	// translate the bounding box vertices from world-space to camera-space
	// and store in (t1.x, t1.y) and (t2.x, t2.y)
	// if we scale it down here, don't let it cull any bsp subtrees
	// rewritten to use  64-bit calculation to avoid overflow on large maps, causing
	// a lack of culling on huge maps with corners beyond 16,384 map units away
	v2fixed64_t t1;
	v2fixed64_t t2;
	R_RotateToView64(static_cast<int64_t>(xl) - viewx, static_cast<int64_t>(yl) - viewy, t1.x, t1.y);
	R_RotateToView64(static_cast<int64_t>(xh) - viewx, static_cast<int64_t>(yh) - viewy, t2.x, t2.y);

	// The view point is on the silhouette line, so the box has no width to test.
	if (static_cast<double>(t1.x) * static_cast<double>(t2.y) ==
	    static_cast<double>(t1.y) * static_cast<double>(t2.x))
		return bboxview_t::open;

	int32_t lclip;
	int32_t rclip;
	if (not R_ClipLineToFrustum64(t1, t2, 0, lclip, rclip))
		return bboxview_t::offscreen;

	R_ClipLine64(t1, t2, lclip, rclip, t1, t2);

	// A column wider on each side than a seg would round to, so no seg inside
	// the box can project outside the range tested.
	int sx1 = R_ProjectPointX64(t1.x, t1.y) - 1;
	int sx2 = R_ProjectPointX64(t2.x, t2.y);
	if (not R_CheckProjectionX(sx1, sx2))
		return bboxview_t::offscreen;

	if (memchr(ctx.bsp.solidcol.data() + sx1, 0, sx2 - sx1 + 1) != nullptr)
		return bboxview_t::open;

	return bboxview_t::closed;
}

} // namespace

//
// R_CheckBBox
//
// Checks BSP node/subtree bounding box.
// Returns true if some part of the bbox might be visible in the slice.
//
bool R_CheckBBox(rendercontext_t& ctx, const fixed_t *bspcoord)
{
	return R_BBoxView(ctx, bspcoord) == bboxview_t::open;
}

EXTERN_CVAR(r_thingsectorlight)

//
// R_Subsector
// Determine floor/ceiling planes.
// Add sprites of things in sector.
// Draw one or more line segments.
//
void R_Subsector (rendercontext_t& ctx, int num)
{
	sector_t     tempsec;				// killough 3/7/98: deep water hack
	int          floorlightlevel;		// killough 3/16/98: set floor lightlevel
	int          ceilinglightlevel;		// killough 4/11/98

#ifdef RANGECHECK
    if (num>=numsubsectors)
		I_Error("R_Subsector: ss {} with numss = {}",
				num,
				numsubsectors);
#endif

	const subsector_t& sub = subsectors[num];
	ctx.bsp.frontsector = sub.sector;
	int count = sub.numlines;
	const seg_t* line = &R_GetSegs()[sub.firstline];

	// This helps a tiny bit with cache locality,
	// but it can't prevent memory stalling forever.
	for (int i = 0; i < count; i++)
	{
		R_PREFETCH(line[i].v1);
		R_PREFETCH(line[i].v2);
		R_PREFETCH(&line[i].linedef->sidenum[0]);
		R_PREFETCH(line[i].sidedef);
	}

	// killough 3/8/98, 4/4/98: Deep water / fake ceiling effect
	ctx.bsp.frontsector = R_FakeFlat(ctx, ctx.bsp.frontsector, &tempsec, &floorlightlevel,
						   &ceilinglightlevel, false);	// killough 4/11/98

	ctx.draw.basecolormap = ctx.bsp.frontsector->colormap->maps;

	// Set foggy flag
	// Before the planes are found, which keep it for when they are drawn.
	ctx.bsp.foggy = R_SectorIsFoggy(ctx.bsp.frontsector);

	ctx.plane.ceilingplane = P_CeilingHeight(viewx, viewy, ctx.bsp.frontsector) > viewz or
		R_ResourceIdIsSkyFlat(ctx.bsp.frontsector->ceiling_res_id) or
		R_IsStackBoundary(ctx.bsp.frontsector->SkyboxCeiling) or
		(ctx.bsp.frontsector->heightsec and
		not (ctx.bsp.frontsector->heightsec->MoreFlags & SECF_IGNOREHEIGHTSEC) and
		R_ResourceIdIsSkyFlat(ctx.bsp.frontsector->heightsec->floor_res_id)) ?
		R_FindPlane(ctx, ctx.bsp.frontsector->ceilingplane,		// killough 3/8/98
					ctx.bsp.frontsector->ceiling_res_id,
					R_ResourceIdIsSkyFlat(ctx.bsp.frontsector->ceiling_res_id) and  // killough 10/98
						(ctx.bsp.frontsector->sky & PL_SKYFLAT) ? ctx.bsp.frontsector->sky : 0,
					ceilinglightlevel,				// killough 4/11/98
					ctx.bsp.frontsector->ceiling_xoffs,		// killough 3/7/98
					ctx.bsp.frontsector->ceiling_yoffs + ctx.bsp.frontsector->base_ceiling_yoffs,
					ctx.bsp.frontsector->ceiling_xscale,
					ctx.bsp.frontsector->ceiling_yscale,
					ctx.bsp.frontsector->ceiling_angle + ctx.bsp.frontsector->base_ceiling_angle,
					ctx.bsp.frontsector->SkyboxCeiling
					) : NULL;

	// killough 3/7/98: Add (x,y) offsets to flats, add deep water check
	// killough 3/16/98: add floorlightlevel
	// killough 10/98: add support for skies transferred from sidedefs
	ctx.plane.floorplane = P_FloorHeight(viewx, viewy, ctx.bsp.frontsector) < viewz or // killough 3/7/98
		R_IsStackBoundary(ctx.bsp.frontsector->SkyboxFloor) or
		(ctx.bsp.frontsector->heightsec and
		not (ctx.bsp.frontsector->heightsec->MoreFlags & SECF_IGNOREHEIGHTSEC) and
		R_ResourceIdIsSkyFlat(ctx.bsp.frontsector->heightsec->ceiling_res_id)) ?
		R_FindPlane(ctx, ctx.bsp.frontsector->floorplane,
					ctx.bsp.frontsector->floor_res_id,
					R_ResourceIdIsSkyFlat(ctx.bsp.frontsector->floor_res_id) and  // killough 10/98
						(ctx.bsp.frontsector->sky & PL_SKYFLAT) ? ctx.bsp.frontsector->sky : 0,
					floorlightlevel,				// killough 3/16/98
					ctx.bsp.frontsector->floor_xoffs,		// killough 3/7/98
					ctx.bsp.frontsector->floor_yoffs + ctx.bsp.frontsector->base_floor_yoffs,
					ctx.bsp.frontsector->floor_xscale,
					ctx.bsp.frontsector->floor_yscale,
					ctx.bsp.frontsector->floor_angle + ctx.bsp.frontsector->base_floor_angle,
					ctx.bsp.frontsector->SkyboxFloor
					) : NULL;


	// killough 9/18/98: Fix underwater slowdown, by passing real sector
	// instead of fake one. Improve sprite lighting by basing sprite
	// lightlevels on floor & ceiling lightlevels in the surrounding area.
	const int lightlevel = r_thingsectorlight ?
		(floorlightlevel + ceilinglightlevel) / 2 : ctx.bsp.frontsector->lightlevel;
	R_AddSprites(ctx, sub.sector, lightlevel, ctx.bsp.fakeside);

	// [RH] Add particles
	if (r_particles)
		R_AddParticles(ctx, num, ctx.bsp.fakeside);

	if (sub.poly)
	{ // Render the polyobj in the subsector first
		int polyCount = sub.poly->numsegs;
		seg_t **polySeg = sub.poly->segs;
		while (polyCount--)
			R_AddLine (ctx, *polySeg++);
	}

	while (count--)
		R_AddLine(ctx, line++);
}


//
// Subsectors under each node
//
// R_RenderBSPNode tests a front subtree only when it holds at least
// FRONT_CULL_MIN subsectors -- below that, the test costs about as much as the
// walk it would save.
//
static constexpr uint32_t FRONT_CULL_MIN = 4;

namespace {
std::vector<uint32_t> nodesubsectors;
const node_t* nodesubsectorsfor = nullptr;
} // namespace

uint32_t R_CountSubsectors(unsigned int child)
{
	if (child & NF_SUBSECTOR)
		return 1;

	uint32_t& count = nodesubsectors[child];
	if (count == 0)
		count = R_CountSubsectors(nodes[child].children[0]) + R_CountSubsectors(nodes[child].children[1]);
	return count;
}

//
// R_PrepareBSPNodes
//
void R_PrepareBSPNodes()
{
	if (nodesubsectorsfor == nodes and nodesubsectors.size() == static_cast<size_t>(numnodes))
		return;

	nodesubsectors.assign(numnodes, 0);
	for (int i = 0; i < numnodes; i++)
		R_CountSubsectors(i);
	nodesubsectorsfor = nodes;
}

//
// RenderBSPNode
//
// Renders all subsectors below a given node, traversing subtree recursively.
// Just call with BSP root.
// killough 5/2/98: reformatted, removed tail recursion
//
void R_RenderBSPNode (rendercontext_t& ctx, int bspnum)
{
	while (!(bspnum & NF_SUBSECTOR))  // Found a subsector?
	{
		node_t *bsp = &nodes[bspnum];

		// Decide which side the view point is on.
		int frontside = R_PointOnSide(viewx, viewy, bsp);
		int backside = frontside ^ 1;

		// Recursively divide front space, unless it can't show in this slice.
		//
		// Vanilla enters the front side unconditionally, and with slices that
		// had every slice walking front subtrees that belong to other slices.
		// One that projects only onto this slice's closed columns (which
		// include every column outside it) is hidden in the whole view, so
		// it is skipped.
		//
		// One that projects nowhere in the view is still entered, by every
		// slice: walking it can switch on deep water (R_FakeFlat via
		// R_CheckClippedSegForFakeFlat).
		//
		// A subtree of fewer than FRONT_CULL_MIN subsectors is walked
		// without a closed test.
		const unsigned int front = bsp->children[frontside];
		const uint32_t frontsize = (front & NF_SUBSECTOR) ? 1 : nodesubsectors[front];

		if (frontsize < FRONT_CULL_MIN or R_BBoxView(ctx, bsp->bbox[frontside]) != bboxview_t::closed)
			R_RenderBSPNode(ctx, front);

		// Possibly divide back space.
		if (not R_CheckBBox(ctx, bsp->bbox[backside]))
			return;

		bspnum = bsp->children[backside];
	}

	R_Subsector(ctx, bspnum == -1 ? 0 : bspnum & ~NF_SUBSECTOR);
}

