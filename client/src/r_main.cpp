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
//	Rendering main loop and setup functions,
//	 utility functions (BSP, geometry, trigonometry).
//	See tables.c, too.
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include <algorithm>
#include <chrono>
#include <numeric>
#include <vector>

#include <stdlib.h>
#include <math.h>
#include <numbers>
#include "m_random.h"
#include "p_local.h"
#include "gi.h"
#include "r_local.h"
#include "r_context.h"
#include "r_sky.h"
#include "r_interp.h"
#include "r_voxel.h"
#include "st_stuff.h"
#include "v_video.h"
#include "stats.h"
#include "z_zone.h"
#include "i_video.h"
#include "m_vectors.h"
#include "am_map.h"
#include "cl_demo.h"
#include "cl_main.h"
#include "c_dispatch.h"

extern NetDemo netdemo;

#define DISTMAP			2

int negonearray[MAXWIDTH];
int viewheightarray[MAXWIDTH];

void R_SpanInitData ();

// [RH] Defined in d_main.cpp
extern dyncolormap_t NormalLight;

EXTERN_CVAR (r_flashhom)
EXTERN_CVAR (r_viewsize)
EXTERN_CVAR (sv_allowwidescreen)
EXTERN_CVAR (vid_320x200)
EXTERN_CVAR (vid_640x400)

fixed_t			FocalLengthX;
fixed_t			FocalLengthY;
float			xfoc;		// FIXEDFLOAT(FocalLengthX)
float			yfoc;		// FIXEDFLOAT(FocalLengthY)
fixed_t			fovtan;
float			focratio;
float			ifocratio;

int				fixedlightlev;
shaderef_t		fixedcolormap;

// just for profiling purposes
int 			framecount;

int				scalelight[LIGHTLEVELS][MAXLIGHTSCALE];
int				scalelightfixed[MAXLIGHTSCALE];
int				zlight[LIGHTLEVELS][MAXLIGHTZ];

// [RH] used to keep hires modes dark enough
int				lightscalexmul;
int				lightscaleymul;

static bool		setsizeneeded = true;
int				setblocks;

fixed_t			freelookviewheight;

// [RH] Base blending values (for e.g. underwater)
static argb_t sector_blend_color(0, 255, 255, 255);

// [SL] Current color blending values (including palette effects)
fargb_t blend_color(0.0f, 255.0f, 255.0f, 255.0f);

// [AM] Number of fineangles in a default 90 degree FOV at a 4:3 resolution.
int FieldOfView = 2048;
int CorrectFieldOfView = 2048;

static void R_InitViewWindow();

IWindowSurface* screenblocks_surface;
IWindowSurface* scaled_screenblocks_surface;


//
// R_ForceViewWindowResize
//
// Tells the renderer to recalculate all of the viewing window dimensions
// and any lookup tables dependent on those dimensions prior to rendering
// the next frame.
//
void R_ForceViewWindowResize()
{
	setsizeneeded = true;
}


//
// R_GetRenderingSurface
//
// Returns a pointer to the surface that the rendered scene is drawn on.
//
IWindowSurface* R_GetRenderingSurface()
{
	if ((vid_320x200 || vid_640x400) && I_GetEmulatedSurface() != NULL)
		return I_GetEmulatedSurface();
	else
		return I_GetPrimarySurface();
}


//
//
// R_PointOnSide
//
// Determines which side of a line the point (x, y) is on.
// Returns side 0 (front) or 1 (back)
//
int R_PointOnSide(fixed_t x, fixed_t y, fixed_t xl, fixed_t yl, fixed_t xh, fixed_t yh)
{
	int64_t dx = int64_t(xh) - xl;
	int64_t dy = int64_t(yh) - yl;
	int64_t px = int64_t(x) - xl;
	int64_t py = int64_t(y) - yl;

	static constexpr int64_t limit = int64_t(1) << 31;
	if (dx >= limit || dx < -limit || dy >= limit || dy < -limit ||
	    px >= limit || px < -limit || py >= limit || py < -limit)
	{
		dx >>= FRACBITS;
		dy >>= FRACBITS;
		px >>= FRACBITS;
		py >>= FRACBITS;
	}

	return dx * py - dy * px >= 0;
}

//
//
// R_PointOnSide
//
// Traverse BSP (sub) tree, check point against partition plane.
// Returns side 0 (front) or 1 (back).
//
// killough 5/2/98: reformatted
// [SL] 2013-02-06 - Changed to use cross product a la ZDoom
//
int R_PointOnSide(fixed_t x, fixed_t y, const node_t *node)
{
	return R_PointOnSide(x, y, node->x, node->y, node->x + node->dx, node->y + node->dy);
}

//
//
// R_PointOnSegSide
//
// Same, except takes a lineseg as input instead of a linedef
//
// killough 5/2/98: reformatted
// [SL] 2013-02-06 - Changed to use cross product a la ZDoom
//
int R_PointOnSegSide(fixed_t x, fixed_t y, const seg_t *line)
{
	return R_PointOnSide(x, y, line->v1->x, line->v1->y, line->v2->x, line->v2->y);
}


//
// R_PointOnLine
//
// Determines if a point is sitting on a line.
//
bool R_PointOnLine(fixed_t x, fixed_t y, fixed_t xl, fixed_t yl, fixed_t xh, fixed_t yh)
{
	// 64-bit deltas for the same reason as R_PointOnSide above
	int64_t dx = int64_t(xh) - xl;
	int64_t dy = int64_t(yh) - yl;
	int64_t px = int64_t(x) - xl;
	int64_t py = int64_t(y) - yl;

	static constexpr int64_t limit = int64_t(1) << 31;
	if (dx >= limit || dx < -limit || dy >= limit || dy < -limit ||
	    px >= limit || px < -limit || py >= limit || py < -limit)
	{
		dx >>= FRACBITS;
		dy >>= FRACBITS;
		px >>= FRACBITS;
		py >>= FRACBITS;
	}

	return dx * py - dy * px == 0;
}


//
// R_PointToAngle
//
// To get a global angle from cartesian coordinates, the coordinates are
// flipped until they are in the first octant of the coordinate system,
// then the y (<=x) is scaled and divided by x to get a tangent (slope)
// value which is looked up in the tantoangle[] table.
//
// This version is from prboom-plus
//
angle_t R_PointToAngle2(fixed_t viewx, fixed_t viewy, fixed_t x, fixed_t y)
{
	return (y -= viewy, (x -= viewx) || y) ?
		x >= 0 ?
			y >= 0 ?
				(x > y) ? tantoangle[SlopeDiv(y,x)] :						// octant 0
					ANG90-1-tantoangle[SlopeDiv(x,y)] :						// octant 1
				x > (y = -y) ? 0-tantoangle[SlopeDiv(y,x)] :				// octant 8
						ANG270+tantoangle[SlopeDiv(x,y)] :					// octant 7
			y >= 0 ? (x = -x) > y ? ANG180-1-tantoangle[SlopeDiv(y,x)] :	// octant 3
							ANG90 + tantoangle[SlopeDiv(x,y)] :				// octant 2
				(x = -x) > (y = -y) ? ANG180+tantoangle[ SlopeDiv(y,x)] :	// octant 4
								ANG270-1-tantoangle[SlopeDiv(x,y)] :		// octant 5
		0;
}

//
// R_PointToAngle - wrapper around R_PointToAngle2
//
angle_t R_PointToAngle(fixed_t x, fixed_t y)
{
	return R_PointToAngle2(viewx, viewy, x, y);
}

//
// R_PointToDist
//
// Returns the distance from the viewpoint to some other point. In a
// floating point environment, we'd probably be better off using the
// Pythagorean Theorem to determine the result.
//
// killough 5/2/98: simplified
// [RH] Simplified further [sin (t + 90 deg) == cos (t)]
//
fixed_t R_PointToDist(fixed_t x, fixed_t y)
{
	fixed_t dx = abs(x - viewx);
	fixed_t dy = abs(y - viewy);

	if (dy > dx)
	{
		fixed_t t = dx;
		dx = dy;
		dy = t;
	}

	return FixedDiv(dx, finecosine[tantoangle[FixedDiv(dy, dx) >> DBITS] >> ANGLETOFINESHIFT]);
}

//
//
// R_PointToDist2
//
//
fixed_t R_PointToDist2(fixed_t dx, fixed_t dy)
{
	dx = abs (dx);
	dy = abs (dy);

	if (dy > dx)
	{
		fixed_t t = dx;
		dx = dy;
		dy = t;
	}

	return FixedDiv(dx, finecosine[tantoangle[FixedDiv(dy, dx) >> DBITS] >> ANGLETOFINESHIFT]);
}


void R_RotatePoint(fixed_t x, fixed_t y, angle_t ang, fixed_t &tx, fixed_t &ty)
{
	// Exact rotation with double precision.
	// Because finesine/finecosine are only 16-bit and
	// caused tons of jittering textures and linedefs,
	// especially with mouselook on in high-resolution modes.

	// This will be the same all frame, so cache the sucker per thread.
	static thread_local angle_t cached_ang;
	static thread_local double cached_sin;
	static thread_local double cached_cos = 1.0;

	if (ang != cached_ang)
	{
		cached_ang = ang;
		// Angle-to-rad calculation.
		const double rad = ang * ANGLE_TO_RAD;
		cached_sin = sin(rad);
		cached_cos = cos(rad);
	}

	const double xd = FIXED2DOUBLE(x);
	const double yd = FIXED2DOUBLE(y);


	tx = static_cast<fixed_t>(static_cast<int64_t>(((xd * cached_cos) - (yd * cached_sin)) * static_cast<double>(FRACUNIT)));
	ty = static_cast<fixed_t>(static_cast<int64_t>(((xd * cached_sin) + (yd * cached_cos)) * static_cast<double>(FRACUNIT)));
}

//
// R_Rotate64
//
// Rotates (x, y) by the angle whose sine is s and cosine is c, with the
// same operations as FixedMul but kept in 64 bits.
//
inline void R_Rotate64(int64_t x, int64_t y, fixed_t s, fixed_t c, int64_t& tx, int64_t& ty)
{
	tx = ((x * c) >> FRACBITS) - ((y * s) >> FRACBITS);
	ty = ((x * s) >> FRACBITS) + ((y * c) >> FRACBITS);
}

//
// R_FitRotated
//
// Narrows a 64-bit rotated point to fixed_t, rescaling it if it is too large
// to fit.
// Returns true if the result had to be rescaled.
//
bool R_FitRotated(int64_t tx64, int64_t ty64, fixed_t& tx, fixed_t& ty)
{
	// Max distance for fixed_t (16.16 fixed point)
	static constexpr int64_t limit = (int64_t(1) << 30) - 1;
	const int64_t mag = std::max<int64_t>(tx64 < 0 ? -tx64 : tx64, ty64 < 0 ? -ty64 : ty64);
	if (mag <= limit)
	{
		tx = static_cast<fixed_t>(tx64);
		ty = static_cast<fixed_t>(ty64);
		return false;
	}

	// Max rescale instead of overflow.
	// This only kicks in if the x/y to rotate is larger than ~131,000 fracunits.
	// The maximum possible sightline in a 16-bit coordinate map is ~56636 fracunits.
	if (mag > INT64_MAX / limit)
	{
		const double scale = static_cast<double>(limit) / static_cast<double>(mag);
		tx = static_cast<fixed_t>(tx64 * scale);
		ty = static_cast<fixed_t>(ty64 * scale);
	}
	else
	{
		tx = static_cast<fixed_t>(tx64 * limit / mag);
		ty = static_cast<fixed_t>(ty64 * limit / mag);
	}
	return true;
}

//
// R_RotateToView64
//
// Rotate a view-relative world offset into camera space (tx right, ty
// forward) using viewsin/viewcos, the same fine-table entries the visplane
// mapper uses.
//
void R_RotateToView64(int64_t x, int64_t y, int64_t& tx, int64_t& ty)
{
	R_Rotate64(x, y, viewcos, viewsin, tx, ty);
}

//
// R_RotateToViewSafe
//
// Rotates world space into camera space, but has special provisions to
// keep the calculation 64-bit and to rescale the result if it is too large
// to fit in a fixed_t.
//
// R_RotateToViewSafe takes 16.16 fixed point as input, but it can overflow if it
// tries to rotate world space in a sightline longer than ~32767 fracunits.
//
// Returns true if the result had to be rescaled.
//
bool R_RotateToViewSafe(int64_t x, int64_t y, fixed_t& tx, fixed_t& ty)
{
	int64_t tx64 = 0;
	int64_t ty64 = 0;
	R_Rotate64(x, y, viewcos, viewsin, tx64, ty64);
	return R_FitRotated(tx64, ty64, tx, ty);
}

//
// R_ClipLine
//
// Clips the endpoints of the line defined by in1 & in2 and stores the
// results in out1 & out2. The clipped left endpoint is lclip percent
// of the way between the left and right endpoints and similarly the
// right endpoint is rclip percent of the way between the left and right
// endpoints
//
void R_ClipLine(const v2fixed_t* in1, const v2fixed_t* in2,
				int32_t lclip, int32_t rclip,
				v2fixed_t* out1, v2fixed_t* out2)
{
	const fixed_t dx = in2->x - in1->x;
	const fixed_t dy = in2->y - in1->y;
	const fixed_t x = in1->x;
	const fixed_t y = in1->y;
	constexpr int CLIP_FRACBITS = 30; // lclip and rclip are 2.30 fractions of the line
	out1->x = x + FixedMulN<CLIP_FRACBITS>(lclip, dx);
	out2->x = x + FixedMulN<CLIP_FRACBITS>(rclip, dx);
	out1->y = y + FixedMulN<CLIP_FRACBITS>(lclip, dy);
	out2->y = y + FixedMulN<CLIP_FRACBITS>(rclip, dy);
}

void R_ClipLine(const vertex_t* in1, const vertex_t* in2,
				int32_t lclip, int32_t rclip,
				v2fixed_t* out1, v2fixed_t* out2)
{
	R_ClipLine(reinterpret_cast<const v2fixed_t*>(in1), reinterpret_cast<const v2fixed_t*>(in2), lclip, rclip, out1, out2);
}

//
// R_ClipLineToFrustum
//
// Clips the endpoints of a line to the view frustum.
// v1 and v2 are the endpoints of the line
// clipdist is the distance from the viewer to the near plane of the frustum.
// The left endpoint of the line should be clipped lclip percent of the way
// between the left and right endpoints and similarly the right endpoint
// should be clipped rclip percent of the way between the left and right
// endpoints.
//
// Returns false if the line is entirely clipped.
//
bool R_ClipLineToFrustum(const v2fixed_t* v1, const v2fixed_t* v2, fixed_t clipdist, int32_t& lclip, int32_t& rclip)
{
	// With high user FOVs, we have to make this a 64-bit calculation.
	const v2fixed64_t p1(v1->x, v1->y);
	const v2fixed64_t p2(v2->x, v2->y);
	return R_ClipLineToFrustum64(p1, p2, clipdist, lclip, rclip);
}

//
// 64-bit camera-space clipping/projection.
//
// These mirror R_ClipLine / R_ClipLineToFrustum / R_ProjectPointX exactly,
// but keep the camera-space coordinates in 64 bits
// instead of squeezing them into a fixed_t.
//
static inline int64_t R_iMul30(int64_t a, int64_t b) { return (a * b) >> 30; }
static inline int64_t R_iDiv30(int64_t a, int64_t b) { return (a << 30) / b; }

void R_ClipLine64(const v2fixed64_t& in1, const v2fixed64_t& in2,
                  int32_t lclip, int32_t rclip,
                  v2fixed64_t& out1, v2fixed64_t& out2)
{
	// Capture inputs into locals first so this is safe when an output aliases
	// an input (R_AddLine calls it as R_ClipLine64(t1, t2, ..., t1, t2)).
	const int64_t dx = in2.x - in1.x;
	const int64_t dy = in2.y - in1.y;
	const int64_t x = in1.x;
	const int64_t y = in1.y;
	out1.x = x + R_iMul30(lclip, dx);
	out2.x = x + R_iMul30(rclip, dx);
	out1.y = y + R_iMul30(lclip, dy);
	out2.y = y + R_iMul30(rclip, dy);
}

bool R_ClipLineToFrustum64(const v2fixed64_t& v1, const v2fixed64_t& v2, int64_t clipdist,
                           int32_t& lclip, int32_t& rclip)
{
	static constexpr int32_t CLIPUNIT = 1 << 30;
	v2fixed64_t p1 = v1, p2 = v2;

	lclip = 0;
	rclip = CLIPUNIT;

	// Clip portions of the line that are behind the view plane
	if (p1.y < clipdist)
	{
		if (p2.y < clipdist)
			return false;
		lclip = static_cast<int32_t>(R_iDiv30(clipdist - p1.y, p2.y - p1.y));
	}

	if (p2.y < clipdist)
		rclip = static_cast<int32_t>(R_iDiv30(clipdist - p1.y, p2.y - p1.y));

	const int32_t unclipped_amount = rclip - lclip;

	// apply the clipping against the 'y = clipdist' plane to p1 & p2
	R_ClipLine64(v1, v2, lclip, rclip, p1, p2);

	const int64_t yc1 = FixedMulWide(fovtan, p1.y);
	const int64_t yc2 = FixedMulWide(fovtan, p2.y);

	// is the entire line off the left side or the right side of the screen?
	if ((p1.x < -yc1 && p2.x < -yc2) || (p1.x > yc1 && p2.x > yc2))
		return false;

	// is the left vertex off the left side of the screen?
	if (p1.x < -yc1)
	{
		const int64_t den = p2.x - p1.x + yc2 - yc1;
		if (den == 0)
			return false;
		const int32_t t = static_cast<int32_t>(R_iDiv30(-yc1 - p1.x, den));
		lclip += static_cast<int32_t>(R_iMul30(t, unclipped_amount));
	}

	// is the right vertex off the right side of the screen?
	if (p2.x > yc2)
	{
		const int64_t den = p2.x - p1.x - yc2 + yc1;
		if (den == 0)
			return false;
		const int32_t t = static_cast<int32_t>(R_iDiv30(yc1 - p1.x, den));
		rclip -= static_cast<int32_t>(R_iMul30(CLIPUNIT - t, unclipped_amount));
	}

	if (lclip > rclip)
		return false;

	return true;
}

int R_ProjectPointX64(int64_t x, int64_t y)
{
	if (y > 0)
		return FIXED2INT(centerxfrac + int64_t(FocalLengthX) * x / y);
	else
		return centerx;
}

//
// R_ProjectPointXFrac
//
// The unrounded screen x (in pixels) that R_ProjectPointX64 rounds to a
// column, for callers that need to know where in the column a point is.
//
double R_ProjectPointXFrac(int64_t x, int64_t y)
{
	if (y > 0)
		return FIXED2DOUBLE(centerxfrac) + ((FIXED2DOUBLE(FocalLengthX) * static_cast<double>(x)) / static_cast<double>(y));
	return centerx;
}


//
// R_ProjectPointX
//
// Returns the screen column that a point in camera-space projects to.
//
int R_ProjectPointX(fixed_t x, fixed_t y)
{
	if (y > 0)
		return FIXED2INT(centerxfrac + (static_cast<int64_t>(FocalLengthX) * static_cast<int64_t>(x) / static_cast<int64_t>(y)));
	else
		return centerx;
}

//
// R_ProjectPointY
//
// Returns the screen row that a point in camera-space projects to.
//
int R_ProjectPointY(fixed_t z, fixed_t y)
{
	if (y > 0)
		return FIXED2INT(centeryfrac - (static_cast<int64_t>(FocalLengthY) * static_cast<int64_t>(z) / static_cast<int64_t>(y)));
	else
		return centery;
}

//
// R_CheckProjectionX
//
// Clamps the columns x1 and x2 to the viewing screen and returns false if
// the entire projection is off the screen.
//
bool R_CheckProjectionX(int &x1, int &x2)
{
	x1 = std::max(x1, 0);
	x2 = std::min(x2, viewwidth - 1);
	return (x1 <= x2);
}

//
// R_CheckProjectionY
//
// Clamps the rows y1 and y2 to the viewing screen and returns false if
// the entire projection is off the screen.
//
bool R_CheckProjectionY(int &y1, int &y2)
{
	y1 = std::max(y1, 0);
	y2 = std::min(y2, viewheight - 1);
	return (y1 <= y2);
}


namespace {

//
// R_DrawPixel
//
inline void R_DrawPixel(const rendercontext_t& ctx, int x, int y, byte color)
{
	const drawcolumn_t& dcol = ctx.draw.dcol;

	byte* dest = dcol.destination + (static_cast<ptrdiff_t>(y) * dcol.pitch_in_pixels) + (static_cast<ptrdiff_t>(x) * dcol.colstep);
	*dest = color;
}

} // namespace


//
// R_DrawLine
//
// Draws a colored line between the two endpoints given in world coordinates.
//
void R_DrawLine(const rendercontext_t& ctx, const v3fixed_t* inpt1, const v3fixed_t* inpt2,
                byte color)
{
	// convert from world-space to camera-space
	v3fixed_t pt1, pt2;
	R_RotateToViewSafe(static_cast<int64_t>(inpt1->x) - viewx, static_cast<int64_t>(inpt1->y) - viewy, pt1.x, pt1.y);
	R_RotateToViewSafe(static_cast<int64_t>(inpt2->x) - viewx, static_cast<int64_t>(inpt2->y) - viewy, pt2.x, pt2.y);
	pt1.z = inpt1->z - viewz;
	pt2.z = inpt2->z - viewz;

	if (pt1.x > pt2.x)
	{
		std::swap(pt1.x, pt2.x);
		std::swap(pt1.y, pt2.y);
		std::swap(pt1.z, pt2.z);
	}

	// convert from camera-space to screen-space
	int lclip, rclip;

	if (!R_ClipLineToFrustum(reinterpret_cast<v2fixed_t*>(&pt1), reinterpret_cast<v2fixed_t*>(&pt2), NEARCLIP, lclip, rclip))
		return;

	R_ClipLine(reinterpret_cast<v2fixed_t*>(&pt1), reinterpret_cast<v2fixed_t*>(&pt2), lclip, rclip, reinterpret_cast<v2fixed_t*>(&pt1), reinterpret_cast<v2fixed_t*>(&pt2));

	const int x1 = std::clamp(R_ProjectPointX(pt1.x, pt1.y), 0, viewwidth - 1);
	const int x2 = std::clamp(R_ProjectPointX(pt2.x, pt2.y), 0, viewwidth - 1);
	const int y1 = std::clamp(R_ProjectPointY(pt1.z, pt1.y), 0, viewheight - 1);
	const int y2 = std::clamp(R_ProjectPointY(pt2.z, pt2.y), 0, viewheight - 1);

	// draw the line to the framebuffer
	int dx = x2 - x1;
	int dy = y2 - y1;

	int ax = 2 * (dx<0 ? -dx : dx);
	int sx = dx < 0 ? -1 : 1;

	int ay = 2 * (dy < 0 ? -dy : dy);
	int sy = dy < 0 ? -1 : 1;

	int x = x1;
	int y = y1;
	int d;

	if (ax > ay)
	{
		d = ay - ax/2;

		while (1)
		{
			R_DrawPixel(ctx, x, y, color);
			if (x == x2)
				return;

			if (d >= 0)
			{
				y += sy;
				d -= ax;
			}
			x += sx;
			d += ay;
		}
	}
	else
	{
		d = ax - ay/2;
		while (1)
		{
			R_DrawPixel(ctx, x, y, color);
			if (y == y2)
				return;

			if (d >= 0)
			{
				x += sx;
				d -= ay;
			}
			y += sy;
			d += ax;
		}
	}
}



//
//
// R_SetViewSize
//
// Do not really change anything here, because it might be in the middle
// of a refresh. The change will take effect next refresh.
//
//
void R_SetViewSize(int blocks)
{
	R_ForceViewWindowResize();
	setblocks = blocks;
}


//
//
// CVAR screenblocks
//
// Selects the size of the visible window
//
//

CVAR_FUNC_IMPL(screenblocks)
{
	R_SetViewSize(var.asInt());
}


//
// R_Init
//
//
void R_Init()
{
	R_InitData();
	R_SetViewSize(screenblocks.asInt());
	R_InitPlanes();
	R_InitTranslationTables();

	R_InitParticles();	// [RH] Setup particle engine

	framecount = 0;
}


//
// R_Shutdown
//
void R_Shutdown()
{
    R_FreeTranslationTables();

	R_ClearSkyDefs();
    I_FreeSurface(screenblocks_surface);
    I_FreeSurface(scaled_screenblocks_surface);

}


//
//
// R_PointInSubsector
//
//

subsector_t *R_PointInSubsector (fixed_t x, fixed_t y)
{
	node_t *node;
	int side;
	int nodenum;

	// single subsector is a special case
	if (!numnodes)
		return subsectors;

	nodenum = numnodes-1;

	while (! (nodenum & NF_SUBSECTOR) )
	{
		node = &nodes[nodenum];
		side = R_PointOnSide (x, y, node);
		nodenum = node->children[side];
	}

	return &subsectors[nodenum & ~NF_SUBSECTOR];
}

//
//
// R_SetViewAngle
//
//

void R_SetViewAngle(angle_t ang)
{
	viewangle = ang;

	viewsin = finesine[ang >> ANGLETOFINESHIFT];
	viewcos = finecosine[ang >> ANGLETOFINESHIFT];
}

//
// R_ViewShear
//
// Sets centeryfrac, centery, and fills the yslope array based on the given
// pitch. This allows the y-shearing freelook approximation.
//
static void R_ViewShear(angle_t pitch)
{
	// Same thing here with finesine/finecosine,
	// we need to use double precision (32-bit)
	// to avoid jittering in viewshear.
	//
	// tan(pitch-to-rad)
	const double tanpitch =
	    tan(static_cast<int32_t>(pitch) * ANGLE_TO_RAD);
	const fixed_t dy = DOUBLE2FIXED(-FIXED2DOUBLE(FocalLengthY) * tanpitch);

	centeryfrac = (viewheight << (FRACBITS - 1)) + dy;
	centery = centeryfrac >> FRACBITS;

	int e = viewheight, i = 0;
	fixed_t focus = FocalLengthY;
	fixed_t den;

	if (i < centery)
	{
		den = centeryfrac - (i << FRACBITS) - FRACUNIT / 2;

		if (e <= centery)
		{
			do {
				yslope[i] = FixedDiv(focus, den);
				den -= FRACUNIT;
			} while (++i < e);
		}
		else
		{
			do {
				yslope[i] = FixedDiv(focus, den);
				den -= FRACUNIT;
			} while (++i < centery);

			den = (i << FRACBITS) - centeryfrac + FRACUNIT / 2;

			do {
				yslope[i] = FixedDiv(focus, den);
				den += FRACUNIT;
			} while (++i < e);
		}
	}
	else
	{
		den = (i << FRACBITS) - centeryfrac + FRACUNIT / 2;

		do {
			yslope[i] = FixedDiv(focus, den);
			den += FRACUNIT;
		} while (++i < e);
	}
}


//
// R_SetSectorBlend
//
// Sets the blend color for the camera's current sector to the given color.
//
void R_SetSectorBlend(const argb_t color)
{
	sector_blend_color = color;
}


//
// R_ClearSectorBlend
//
// Sets the blend color for the camera's current sector to white with 0% opacity.
//
void R_ClearSectorBlend()
{
	sector_blend_color.seta(0);
	sector_blend_color.setr(255);
	sector_blend_color.setg(255);
	sector_blend_color.setb(255);
}


//
// R_GetSectorBlend
//
// Returns the blend color for the camera's current sector.
//
argb_t R_GetSectorBlend()
{
	return sector_blend_color;
}


//
//
// R_SetupFrame
//
//
void R_SetupFrame (rendercontext_t& ctx, const AActor::AActorPtr *cam, bool interpEnabled)
{
	camera = cam->get();	// [RH] Use camera instead of viewplayer

	if (!camera || !camera->subsector)
		return;

	// Both VS and clang-tidy think these are null pointer derefs
	// So declare them up here to avoid it.
	const fixed_t camera_pitch = camera->pitch;
	const angle_t camera_prevpitch = camera->prevpitch;

	player_t &consolePlayer = consoleplayer();
	const bool use_localview = consolePlayer.id == cmdstate.GetDisplayPlayerId() and
	                           consolePlayer.health > 0 and
	                           not consolePlayer.mo->reactiontime and
	                           not netdemo.isInPlayback() and not demoplayback;

	if (camera->player && camera->player->xviewshift && !paused)
	{
		int intensity = camera->player->xviewshift;
		viewx += ((M_Random() % (intensity << 2)) - (intensity << 1)) << FRACBITS;
		viewy += ((M_Random() % (intensity << 2)) - (intensity << 1)) << FRACBITS;
	}

	if (camera->player)
		extralight = camera == camera->player->mo ? camera->player->extralight : 0;

	viewsin = finesine[viewangle>>ANGLETOFINESHIFT];
	viewcos = finecosine[viewangle>>ANGLETOFINESHIFT];

	// [SL] Change to a different sector blend color (or colormap in 8bpp mode)
	// if entering a heightsec (via TransferHeight line special)
	if (viewsector->heightsec && !(viewsector->heightsec->MoreFlags & SECF_IGNOREHEIGHTSEC))
	{
		const sector_t* sec = viewsector->heightsec;

		argb_t new_sector_blend_color;
		if (viewz < P_FloorHeight(viewx, viewy, sec))
			new_sector_blend_color = sec->bottommap;
		else if (viewz > P_CeilingHeight(viewx, viewy, sec))
			new_sector_blend_color = sec->topmap;
		else
			new_sector_blend_color = sec->midmap;

		// [RH] Don't override testblend unless entering a sector with a
		//		blend different from the previous sector's. Same goes with
		//		NormalLight's maps pointer.
		if (new_sector_blend_color != R_GetSectorBlend())
		{
			R_SetSectorBlend(new_sector_blend_color);

			// use colormap lumps in 8bpp mode instead of blends
			int colormap_num = 0;
			if (I_GetPrimarySurface()->getBitsPerPixel() == 8)
				colormap_num = R_ColormapForBlend(new_sector_blend_color);

			NormalLight.maps = shaderef_t(&realcolormaps, (NUMCOLORMAPS+1) * colormap_num);
		}
	}
	else
	{
		R_ClearSectorBlend();
		NormalLight.maps = shaderef_t(&realcolormaps, 0);
	}

	fixedcolormap = shaderef_t();
	fixedlightlev = 0;
	const palette_t* pal = V_GetDefaultPalette();

	if (camera->player)
	{
		if (camera == camera->player->mo and camera->player->fixedcolormap)
		{
			if (camera->player->fixedcolormap < NUMCOLORMAPS)
			{
				fixedlightlev = camera->player->fixedcolormap;
				fixedcolormap = shaderef_t(&pal->maps, 0);
			}
			else
			{
				fixedcolormap = shaderef_t(&pal->maps, camera->player->fixedcolormap);
			}

			ctx.seg.walllights = scalelightfixed;

			memset(scalelightfixed, 0, MAXLIGHTSCALE * sizeof(*scalelightfixed));
		}
	}

  // pitch is interpolated the same way angle is in interpolateCamera
	if (render_lerp_amount < FRACUNIT and interpEnabled)
	{
		if (use_localview and not ::localview.skippitch)
		{
			R_ViewShear(std::clamp(camera_pitch - ::localview.pitch, -ANG(32), ANG(56)));
		}
		else
		{
			// Only interpolate if we are spectating/freecam
			const fixed_t pitch = camera_prevpitch + FixedMul(render_lerp_amount, camera_pitch - camera_prevpitch);
			R_ViewShear(pitch);
		}
	}
	else
	{
		R_ViewShear(std::clamp(camera_pitch - ::localview.pitch, -ANG(32), ANG(56)));
	}

	// [RH] Hack to make windows into underwater areas possible
	ctx.bsp.r_fakingunderwater = false;

	framecount++;
	validcount++;
}

//
// R_SetFlatDrawFuncs
//
// Sets the drawing function pointers to functions that floodfill with
// flat colors instead of texture mapping.
//
void R_SetFlatDrawFuncs(rendercontext_t& ctx)
{
	ctx.draw.colfunc = R_FillColumn;
	ctx.draw.spanfunc = R_FillSpan;
	ctx.draw.levelcolfunc = nullptr;
	ctx.draw.slopecolfunc = nullptr;
}

//
// R_SetBlankDrawFuncs
//
// Sets the drawing function pointers to functions that draw nothing.
// These can be used instead of the flat color functions for lucent midtex.
//
void R_SetBlankDrawFuncs(rendercontext_t& ctx)
{
	ctx.draw.colfunc = R_BlankColumn;
	ctx.draw.spanfunc = R_BlankSpan;
	ctx.draw.levelcolfunc = nullptr;
	ctx.draw.slopecolfunc = nullptr;
}

//
// R_ResetDrawFuncs
//
void R_ResetDrawFuncs(rendercontext_t& ctx)
{
	if (nodrawers)
	{
		R_SetBlankDrawFuncs(ctx);
	}
	else if (r_drawflat)
	{
		R_SetFlatDrawFuncs(ctx);
	}
	else
	{
		ctx.draw.colfunc = R_DrawColumn;
		ctx.draw.spanfunc = nullptr;
		ctx.draw.levelcolfunc = R_DrawLevelColumn;
		ctx.draw.slopecolfunc = R_DrawSlopeColumn;
	}
}

void R_SetFuzzDrawFuncs(rendercontext_t& ctx)
{
	if (nodrawers)
	{
		R_SetBlankDrawFuncs(ctx);
	}
	else if (r_drawflat)
	{
		R_SetFlatDrawFuncs(ctx);
	}
	else
	{
		ctx.draw.colfunc = R_DrawFuzzColumn;
		ctx.draw.spanfunc = nullptr;
		ctx.draw.levelcolfunc = R_DrawLevelColumn;
		ctx.draw.slopecolfunc = R_DrawSlopeColumn;
	}
}

void R_SetLucentDrawFuncs(rendercontext_t& ctx)
{
	if (nodrawers)
	{
		R_SetBlankDrawFuncs(ctx);
	}
	else if (r_drawflat)
	{
		R_SetFlatDrawFuncs(ctx);
	}
	else
	{
		ctx.draw.colfunc = R_DrawTranslucentColumn;
	}
}

void R_SetTranslatedDrawFuncs(rendercontext_t& ctx)
{
	if (nodrawers)
	{
		R_SetBlankDrawFuncs(ctx);
	}
	else if (r_drawflat)
	{
		R_SetFlatDrawFuncs(ctx);
	}
	else
	{
		ctx.draw.colfunc = R_DrawTranslatedColumn;
	}
}

void R_SetTranslatedLucentDrawFuncs(rendercontext_t& ctx)
{
	if (nodrawers)
	{
		R_SetBlankDrawFuncs(ctx);
	}
	else if (r_drawflat)
	{
		R_SetFlatDrawFuncs(ctx);
	}
	else
	{
		ctx.draw.colfunc = R_DrawTlatedLucentColumn;
	}
}

void R_SetSkyForegroundDrawFuncs(rendercontext_t& ctx)
{
	if (nodrawers)
	{
		R_SetBlankDrawFuncs(ctx);
	}
	else if (r_drawflat)
	{
		R_SetFlatDrawFuncs(ctx);
	}
	else
	{
		ctx.draw.colfunc = R_DrawSkyForegroundColumn;
	}
}

//
// R_RenderView
//
void R_RenderView(AActor::AActorPtr *cam)
{
	// r_threads changed? Add/remove contexts.
	if (R_SyncRenderContexts())
		setsizeneeded = true;

	// Recalculate the viewing window dimensions, if needed.
	if (setsizeneeded)
	{
		R_InitViewWindow();
		ST_ForceRefresh();
		setsizeneeded = false;
	}

	OInterpolation& oi = OInterpolation::getInstance();
	oi.interpolateView(cam, render_lerp_amount);

	if (!viewactive)
		return;

	R_SetupFrame(rctx, cam, oi.enabled());

	IWindowSurface* surface = R_GetRenderingSurface();

	// [SL] fill the screen with a blinking solid color to make HOM more visible
	if (r_flashhom)
	{
		argb_t color = gametic & 8 ? argb_t(0, 0, 0) : argb_t(0, 0, 255);
		R_ClearViewBuffer(surface, color);
	}

	OInterpolation::getInstance().beginGameInterpolation(render_lerp_amount);

	// [RH] Setup particles for this frame
	R_FindParticleSubsectors();

    // [Russell] - From zdoom 1.22 source, added camera pointer check
	// Never draw the player unless in chasecam mode
	const bool hideplayer = camera and camera->player and not (camera->player->cheats & CF_CHASECAM);
	ActorFlags2 flags2_backup = ActorFlags2::none_set();
	if (hideplayer)
	{
		flags2_backup = camera->flags2;
		camera->flags2 |= MF2_DONTDRAW;
	}

	// Read walllights before it gets mutated.
	int* const frame_walllights = rctx.seg.walllights;

	// Render the view as vertical slices, one context each.
	const int nslices = R_ActiveSlices();

	// Pass 1: traversal and planes.
	//
	// The slices are sized by how long each took in the last pass 1, and
	// handed out slowest first by those times, so the threads that wake first
	// take the heaviest and a late one is left a light slice.
	R_BalanceSlices(nslices);

	std::array<int, MAXRENDERSLICES> pass1order;

	const auto pass1 = [&](bool fakingunderwater)
	{
		std::iota(pass1order.begin(), pass1order.begin() + nslices, 0);
		std::stable_sort(pass1order.begin(), pass1order.begin() + nslices, [](int a, int b) {
			return R_SliceContext(a).pass1time > R_SliceContext(b).pass1time;
		});

		R_BeginSpriteClaims();

		R_RunSlices(nslices, [&](int i)
		{
			const auto slicestart = std::chrono::steady_clock::now();

			rendercontext_t& ctx = R_SliceContext(i);

			ctx.seg.walllights = frame_walllights;
			ctx.bsp.r_fakingunderwater = fakingunderwater;

			// Clear buffers.
			R_ClearClipSegs(ctx);
			R_ClearDrawSegs(ctx);
			R_ClearOpenings(ctx);
			R_ClearPlanes(ctx, true);
			R_ClearSprites(ctx);
			VX_ClearVoxels(ctx);

			R_ResetDrawFuncs(ctx);

			R_RenderBSPNode(ctx, numnodes - 1);

			R_DrawPlanes(ctx);

			ctx.pass1time = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
			    std::chrono::steady_clock::now() - slicestart).count());
		}, pass1order.data());
	};

	R_PrepareBSPNodes();

	pass1(false);

	// If one slice encounters deep water, change it for all of them.
	if (nslices > 1)
	{
		int faking = 0;
		for (int i = 0; i < nslices; i++)
			faking += R_SliceContext(i).bsp.r_fakingunderwater;

		if (faking > 0 and faking < nslices)
			pass1(true);
	}

	// A voxel has depth, so one standing just outside the walked subsectors
	// can still reach into the view. Slice 0's context projects them, after
	// every slice's walk has claimed its sectors.
	VX_NearbySprites(rctx);

	// Pass 2: portals and skyboxes.
	R_DrawPortals(nslices);

	// Pass 3: sprites and masked midtextures.
	static std::vector<rendercontext_t*> allslices;
	allslices.clear();
	for (int i = 0; i < nslices; i++)
		allslices.push_back(&R_SliceContext(i));
	R_RunSlices(nslices, [](int i) { R_DrawMasked(R_SliceContext(i), allslices); });

	if (hideplayer)
		camera->flags2 = flags2_backup;

	// The weapon sprite spans the whole view, so it is drawn once rather than
	// per slice.
	R_DrawPlayerSprites(rctx);

	// NOTE(jsd): Full-screen status color blending:
	const int blend_alpha = static_cast<int>(blend_color.geta() * 255.0f);
	if (surface->getBitsPerPixel() == 32 and blend_alpha > 0)
	{
		// Distribute damage/item flash across render slices
		const argb_t blend_argb = V_GammaCorrect(blend_color);
		R_RunSlices(nslices, [&](int i) {
			const rendercontext_t& ctx = R_SliceContext(i);
			r_dimpatchD(surface, blend_argb, blend_alpha, viewwindowx + ctx.slice_start,
			            viewwindowy, ctx.sliceWidth(), viewheight);
		});
	}

	// mark the slice boundaries the partition would use
	R_ShowContexts();

	OInterpolation::getInstance().endGameInterpolation();
}


//
// R_InitLightTables
//
// Calculates the values for the scalelight and the zlight tables for seg
// and plane lighting.
//
static void R_InitLightTables(int surface_width, int surface_height)
{
	// Calculate the light levels to use for each level / scale combination.
	// [RH] This just stores indices into the colormap rather than pointers to a specific one.
	for (int i = 0; i < LIGHTLEVELS; i++)
	{
		int startmap = ((LIGHTLEVELS-1-i)*2) * NUMCOLORMAPS/LIGHTLEVELS;
		for (int j = 0; j < MAXLIGHTSCALE; j++)
		{
			int level = startmap - (j * surface_width) / ((viewwidth * DISTMAP));
			scalelight[i][j] = std::clamp(level, 0, NUMCOLORMAPS - 1);
		}
	}

	// Calculate the light levels to use for each level / distance combination.
	for (int i = 0; i < LIGHTLEVELS; i++)
	{
		int startmap = ((LIGHTLEVELS-1-i)*2)*NUMCOLORMAPS/LIGHTLEVELS;
		for (int j=0 ; j<MAXLIGHTZ ; j++)
		{
			int scale = FixedDiv(160*FRACUNIT, (j+1) << LIGHTZSHIFT);
			scale >>= LIGHTSCALESHIFT-LIGHTSCALEMULBITS;
			zlight[i][j] = std::clamp(startmap - (scale/DISTMAP), 0, NUMCOLORMAPS - 1);
		}
	}

	lightscalexmul = (320 * (1 << LIGHTSCALEMULBITS)) / surface_height;
}


//
// R_ViewWidth
//
int R_ViewWidth(int width, int height)
{
	if (setblocks == 10 || setblocks == 11 || setblocks == 12)
		return width;
	else
		return (setblocks * width / 10) & ~15;
}


//
// R_ViewHeight
//
int R_ViewHeight(int width, int height)
{
	if (setblocks == 11 || setblocks == 12)
		return height;
	else if (setblocks == 10)
		return ST_StatusBarY(width, height);
	else
		return (setblocks * ST_StatusBarY(width, height) / 10) & ~7;
}


//
// R_ViewWindowX
//
int R_ViewWindowX(int width, int height)
{
	return (width - R_ViewWidth(width, height)) / 2;
}


//
// R_ViewWindowY
//
int R_ViewWindowY(int width, int height)
{
	if (setblocks == 10 || setblocks == 11 || setblocks == 12)
		return 0;
	else
		return (ST_StatusBarY(width, height) - R_ViewHeight(width, height)) / 2;
}


//
// R_InitViewWindow
//
// Initializes the renderer variables and tables that are dependent upon
// the surface dimensions and/or the size of the viewing window.
//
// This replaces R_ExecuteSetViewSize and R_MultiresInit.
//
static void R_InitViewWindow()
{
	IWindowSurface* surface = R_GetRenderingSurface();
	int surface_width = surface->getWidth(), surface_height = surface->getHeight();

	// using a 320x200/640x400 surface or video mode
	bool protected_res = vid_320x200 || vid_640x400
					|| I_IsProtectedResolution(I_GetVideoWidth(), I_GetVideoHeight());

	surface->lock();

	// Calculate viewwidth & viewheight based on the amount of window border
	viewwidth = R_ViewWidth(surface_width, surface_height);
	viewheight = R_ViewHeight(surface_width, surface_height);
	viewwindowx = R_ViewWindowX(surface_width, surface_height);
	viewwindowy = R_ViewWindowY(surface_width, surface_height);

	if (setblocks == 10 || setblocks == 11 || setblocks == 12)
		freelookviewheight = surface_height;
	else
		freelookviewheight = ((setblocks * surface_height) / 10) & ~7;

	centerx = viewwidth / 2;
	centery = viewheight / 2;
	centerxfrac = (viewwidth << FRACBITS) / 2;
	centeryfrac = (viewheight << FRACBITS) / 2;

	// calculate the vertical stretching factor to emulate 320x200
	// it's a 5:4 ratio = (320 / 200) / (4 / 3)
	if (protected_res)
		yaspectmul = FRACUNIT;
	else
		yaspectmul = 320 * 3 * FRACUNIT / (200 * 4);

	// Calculate FieldOfView and CorrectFieldOfView
	constexpr float DEGREES_PER_CIRCLE = 360.0f;
	float desired_fov = 90.0f;
	if (consoleplayer().camera && consoleplayer().camera->player)
		desired_fov = std::clamp(consoleplayer().camera->player->fov, 45.0f, 135.0f);

	FieldOfView = static_cast<int>(desired_fov * FINEANGLES / DEGREES_PER_CIRCLE);

	if (V_UseWidescreen())
	{
		float am = (3.0f * I_GetSurfaceWidth()) / (4.0f * I_GetSurfaceHeight());
		float radfov = desired_fov * PI / 180.0f;
		float widefov = (2 * atan(am * tan(radfov / 2))) * 180.0f / PI;
		CorrectFieldOfView = static_cast<int>(widefov * FINEANGLES / DEGREES_PER_CIRCLE);
	}
	else
 	{
		CorrectFieldOfView = FieldOfView;
 	}

	// Calculate focal length so CorrectFieldOfView angles covers viewwidth.
	fovtan = finetangent[FINEANGLES/4 + CorrectFieldOfView/2];
	FocalLengthX = FixedDiv(centerxfrac, fovtan);
	FocalLengthY = FixedDiv(FixedMul(centerxfrac, yaspectmul), fovtan);
	xfoc = FIXED2FLOAT(FocalLengthX);
	yfoc = FIXED2FLOAT(FocalLengthY);

	focratio = yfoc / xfoc;
	ifocratio = xfoc / yfoc;

	// psprite scales
	// [AM] Using centerxfrac will make our sprite too fat, so we
	//      generate a corrected 4:3 screen width based on our
	//      height, then generate the x-scale based on that.
	int cswidth, crvwidth;
	if (protected_res)
		cswidth = 320 * surface_height / 200;
	else
		cswidth = 4 * surface_height / 3;

	if (setblocks < 10)
		crvwidth = ((setblocks * cswidth) / 10) & ~15;
	else
		crvwidth = cswidth;

	pspritexscale = ((crvwidth / 2) * FRACUNIT) / 160;
	pspriteyscale = FixedMul(pspritexscale, yaspectmul);
	pspritexiscale = FixedDiv(FRACUNIT, pspritexscale);

	// Precalculate all row offsets.
	for (int i = 0; i < surface_width; i++)
	{
		negonearray[i] = -1;
		viewheightarray[i] = static_cast<int>(viewheight);
	}

	R_InitLightTables(surface_width, surface_height);

	for (int i = 0; i < R_ActiveSlices(); i++)
		R_PlaneInitData(R_SliceContext(i), surface);

	R_InitSkyMap();

	for (int i = 0; i < R_ActiveSlices(); i++)
		R_BindViewBuffer(R_SliceContext(i), surface);

	surface->unlock();

	char temp_str[16];
	snprintf(temp_str, 16, "%d x %d", viewwidth, viewheight);
	r_viewsize.ForceSet(temp_str);

	// [SL] clear many renderer variables
	R_ExitLevel();
}


//
// R_BorderVisible
//
// Returns true if the border surrounding the view window should be drawn.
//
bool R_BorderVisible()
{
	return setblocks < 10 && !AM_ClassicAutomapVisible();
}


//
// R_StatusBarVisible
//
// Returns true if the status bar should be drawn below the view window.
//
bool R_StatusBarVisible()
{
  const int maxstatusbarblocks = 10;
	return (setblocks <= maxstatusbarblocks or AM_ClassicAutomapVisible()) and not (displayplayer().spectator or cmdstate.IsFreecam());
}

//
// R_DemoBarVisible
//
// Returns true if the demo bar should not be drawn
//
bool R_DemoBarInvisible()
{
	return screenblocks == 12;
}



//
// R_ExitLevel
//
// Resets internal renderer variables at the end of a level (or the start of
// a new level). This includes clearing any sector blends.
//
void R_ExitLevel()
{
	R_ClearSectorBlend();
	NormalLight.maps = shaderef_t(&realcolormaps, 0);

	blend_color = fargb_t(0.0f, 255.0f, 255.0f, 255.0f);
	V_ForceBlend(blend_color);

	::rctx.bsp.r_underwater = false;
}

// ============================================================================
//
// r_benchmark
//
// Renders the current view repeatedly without ticking the game or presenting, and
// reports the distribution of frame times.
//
// Hand-played A/Bs compare samples that saw different scenes.
// Here the simulation does not advance, so the camera, the world and the
// work are identical every iteration and between runs from the same spot.
//
// READ THE MINIMUM: it is the one figure the OS cannot inflate. The mean and p95
// only say how much interference there was.
//
// Given a cvar and two values, the settings are INTERLEAVED frame by frame rather
// than run back to back, which cancels thermal drift and background load.
//
//   r_benchmark [frames]
//   r_benchmark <frames> <cvar> <valueA> <valueB>
//
// ============================================================================

namespace
{

struct BenchSummary
{
	double min, median, mean, p95;
};

BenchSummary R_SummariseFrameTimes(std::vector<double>& ms)
{
	std::ranges::sort(ms);

	BenchSummary out{};
	out.min = ms.front();
	out.median = ms[ms.size() / 2];
	const std::size_t p95_index = ms.size() * 95 / 100;
	out.p95 = ms[std::min(ms.size() - 1, p95_index)];

	double total = 0.0;
	for (const double v : ms)
		total += v;
	out.mean = total / static_cast<double>(ms.size());

	return out;
}

double R_TimeOneView(AActor::AActorPtr* cam)
{
	const auto start = std::chrono::steady_clock::now();
	R_RenderView(cam);
	const auto elapsed = std::chrono::steady_clock::now() - start;

	constexpr double NS_PER_MS = 1.0e6;
	return std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count() / NS_PER_MS;
}

void R_PrintBenchLine(const char* label, const BenchSummary& b)
{
	PrintFmt(PRINT_HIGH, "  {:<16} min {:7.3f}   median {:7.3f}   mean {:7.3f}   p95 {:7.3f} ms\n",
			label, b.min, b.median, b.mean, b.p95);
}

} // namespace

BEGIN_COMMAND(r_benchmark)
{
	if (not g_ValidLevel or not gametic or not viewactive)
	{
		PrintFmt(PRINT_HIGH, "r_benchmark: needs an active level view\n");
		return;
	}

	constexpr int DEFAULT_FRAMES = 200;
	constexpr int MIN_FRAMES = 10;
	constexpr int MAX_FRAMES = 20000;
	int frames = DEFAULT_FRAMES;
	if (argc > 1)
		frames = std::clamp(ParseNum<int>(argv[1]).value_or(frames), MIN_FRAMES, MAX_FRAMES);

	cvar_t* swept = nullptr;
	std::string value_a;
	std::string value_b;
	std::string restore;

	if (argc > 4)
	{
		swept = cvar_t::FindCVar(argv[2]);

		if (swept == nullptr)
		{
			PrintFmt(PRINT_HIGH, "r_benchmark: no such cvar \"{}\"\n", argv[2]);
			return;
		}

		value_a = argv[3];
		value_b = argv[4];
		restore = swept->cstring();

		// A cvar can decline the write -- CVAR_NOSET refuses outright, CVAR_LATCH
		// only latches while a level runs -- and then both arms measure the same
		// code. Check the value that reads back.
		swept->Set(value_a);
		if (value_a != swept->cstring())
		{
			PrintFmt(PRINT_HIGH, "r_benchmark: {} refused the value \"{}\" (it read back as \"{}\")\n",
					swept->name(), value_a, swept->cstring());
			PrintFmt(PRINT_HIGH, "  A latched or read-only cvar cannot be swept.\n");
			swept->Set(restore);
			return;
		}
	}
	else if (argc > 2)
	{
		PrintFmt(PRINT_HIGH, "r_benchmark: usage is \"r_benchmark <frames> <cvar> <a> <b>\"\n");
		return;
	}

	AActor::AActorPtr* cam = &CL_GetDisplayCamera();

	// Enough to settle the caches, the branch predictors and the clock.
	const int warmup = std::max(16, frames / 4);
	for (int i = 0; i < warmup; i++)
	{
		if (swept)
			swept->Set(value_a);
		R_RenderView(cam);

		if (swept)
		{
			swept->Set(value_b);
			R_RenderView(cam);
		}
	}

	std::vector<double> a;
	std::vector<double> b;
	a.reserve(frames);
	b.reserve(frames);

	for (int i = 0; i < frames; i++)
	{
		if (swept)
			swept->Set(value_a);
		a.push_back(R_TimeOneView(cam));

		if (swept)
		{
			swept->Set(value_b);
			b.push_back(R_TimeOneView(cam));
		}
	}

	if (swept)
		swept->Set(restore);

	const int bpp = I_GetPrimarySurface()->getBitsPerPixel();

	PrintFmt(PRINT_HIGH, "r_benchmark: {} frames{}, column-major view {}x{}, {}bpp\n",
			frames, swept ? " per setting, interleaved" : "",
			viewwidth, viewheight, bpp);

	// What makes two runs comparable: same origin, angle and view size means the
	// two samples rendered the same scene.
	PrintFmt(PRINT_HIGH, "  from  {:.2f},{:.2f},{:.2f}  angle {:.2f}\n",
			FIXED2FLOAT(viewx), FIXED2FLOAT(viewy), FIXED2FLOAT(viewz),
			static_cast<double>(viewangle) * ANGLE_TO_DEG);

	const BenchSummary sa = R_SummariseFrameTimes(a);

	if (not swept)
	{
		R_PrintBenchLine("view render", sa);
		return;
	}

	const BenchSummary sb = R_SummariseFrameTimes(b);

	R_PrintBenchLine((std::string(swept->name()) + " " + value_a).c_str(), sa);
	R_PrintBenchLine((std::string(swept->name()) + " " + value_b).c_str(), sb);

	// Minimum against minimum -- the cleanest statement of the difference.
	if (sb.min > 0.0 and sa.min > 0.0)
	{
		PrintFmt(PRINT_HIGH, "  min-to-min       {:.3f} -> {:.3f} ms   ({:+.1f}%, {:.2f}x)\n",
				sa.min, sb.min, 100.0 * (sb.min - sa.min) / sa.min, sa.min / sb.min);
	}
}
END_COMMAND(r_benchmark)
