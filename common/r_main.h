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
//	System specific interface stuff.
//
//-----------------------------------------------------------------------------

#pragma once

#include "d_player.h"

#include <algorithm>
#include "r_data.h"
#include "v_palette.h"
#include "m_vectors.h"
#include "v_video.h"

// killough 10/98: special mask indicates sky flat comes from sidedef
#define PL_SKYFLAT (0x80000000)

bool R_AlignFlat (int linenum, int side, int fc);

extern int negonearray[MAXWIDTH];
extern int viewheightarray[MAXWIDTH];

//
// POV related.
//
inline fixed_t			viewcos;
inline fixed_t			viewsin;

extern int				viewwidth;
extern int				viewheight;
extern int				viewwindowx;
extern int				viewwindowy;

inline int				centerx;
inline int				centery;

inline fixed_t			centerxfrac;
inline fixed_t			centeryfrac;
inline fixed_t			yaspectmul;

// increment every time a check is made
inline int				validcount = 1;

// just for profiling purposes
inline int				linecount;
inline int				loopcount;

inline fixed_t			render_lerp_amount;

// [SL] Current color blending values (including palette effects)
extern fargb_t blend_color;

void R_SetSectorBlend(const argb_t color);
void R_ClearSectorBlend();
argb_t R_GetSectorBlend();

//
// Lighting LUT.
// Used for z-depth cuing per column/row,
//	and other lighting effects (sector ambient, flash).
//

// Lighting constants.
// Now why not 32 levels here?
#define LIGHTLEVELS 			16
#define LIGHTSEGSHIFT			 4

#define MAXLIGHTSCALE			48
#define LIGHTSCALEMULBITS		 8	// [RH] for hires lighting fix
#define LIGHTSCALESHIFT 		(12+LIGHTSCALEMULBITS)
#define MAXLIGHTZ			   128
#define LIGHTZSHIFT 			20

// [RH] Changed from shaderef_t* to int.
extern int				scalelight[LIGHTLEVELS][MAXLIGHTSCALE];
extern int				scalelightfixed[MAXLIGHTSCALE];
extern int				zlight[LIGHTLEVELS][MAXLIGHTZ];

// bumped light from gun blasts
inline int				extralight;

extern int				fixedlightlev;
extern shaderef_t		fixedcolormap;

extern int				lightscalexmul;	// [RH] for hires lighting fix
extern int				lightscaleymul;


// Number of diminishing brightness levels.
// There a 0-31, i.e. 32 LUT in the COLORMAP lump.
#define NUMCOLORMAPS			32



//
// Utility functions.

int R_PointOnSide(fixed_t x, fixed_t y, const node_t* node);
int R_PointOnSide(fixed_t x, fixed_t y, fixed_t xl, fixed_t yl, fixed_t xh, fixed_t yh);
int R_PointOnSegSide(fixed_t x, fixed_t y, const seg_t* line);
bool R_PointOnLine(fixed_t x, fixed_t y, fixed_t xl, fixed_t yl, fixed_t xh, fixed_t yh);

angle_t
R_PointToAngle
( fixed_t	x,
  fixed_t	y );

// 2/1/10: Updated (from EE) to restore vanilla style, with tweak for overflow tolerance
angle_t R_PointToAngle2(fixed_t viewx, fixed_t viewy, fixed_t x, fixed_t y);

fixed_t
R_PointToDist
( fixed_t	x,
  fixed_t	y );

int R_ProjectPointX(fixed_t x, fixed_t y);
int R_ProjectPointX64(int64_t x, int64_t y);
double R_ProjectPointXFrac(int64_t x, int64_t y);
int R_ProjectPointY(fixed_t z, fixed_t y);
bool R_CheckProjectionX(int &x1, int &x2);
bool R_CheckProjectionY(int &y1, int &y2);

void R_RotatePoint(fixed_t x, fixed_t y, angle_t ang, fixed_t &tx, fixed_t &ty);
void R_RotateToView64(int64_t x, int64_t y, int64_t& tx, int64_t& ty);
bool R_RotateToViewSafe(int64_t x, int64_t y, fixed_t& tx, fixed_t& ty);
bool R_ClipLineToFrustum(const v2fixed_t* v1, const v2fixed_t* v2, fixed_t clipdist, int32_t& lclip, int32_t& rclip);
bool R_ClipLineToFrustum64(const v2fixed64_t& v1, const v2fixed64_t& v2, int64_t clipdist,
						   int32_t& lclip, int32_t& rclip);

void R_ClipLine(const v2fixed_t* in1, const v2fixed_t* in2,
				int32_t lclip, int32_t rclip,
				v2fixed_t* out1, v2fixed_t* out2);
void R_ClipLine(const vertex_t* in1, const vertex_t* in2,
				int32_t lclip, int32_t rclip,
				v2fixed_t* out1, v2fixed_t* out2);
void R_ClipLine64(const v2fixed64_t& in1, const v2fixed64_t& in2,
				  int32_t lclip, int32_t rclip,
				  v2fixed64_t& out1, v2fixed64_t& out2);

subsector_t*
R_PointInSubsector
( fixed_t	x,
  fixed_t	y );

void
R_AddPointToBox
( int		x,
  int		y,
  fixed_t*	box );

fixed_t R_PointToDist2 (fixed_t dx, fixed_t dy);
void R_SetFOV(float fov, bool force);
float R_GetFOV (void);

#define WIDE_STRETCH 0
#define WIDE_ZOOM 1
#define WIDE_TRUE 2

int R_GetWidescreen(void);

//
// REFRESH - the actual rendering functions.
//

// Called by G_Drawer.
void R_RenderView (AActor::AActorPtr *cam);

// Called by startup code.
void R_Init();

// Called by exit code.
void R_Shutdown();

void R_ExitLevel();

// Called by M_Responder.
void R_SetViewSize(int blocks);

class IWindowSurface;
IWindowSurface* R_GetRenderingSurface();

bool R_BorderVisible();
bool R_StatusBarVisible();
bool R_DemoBarInvisible();

int R_ViewWidth(int width, int height);
int R_ViewHeight(int width, int height);
int R_ViewWindowX(int width, int height);
int R_ViewWindowY(int width, int height);

void R_SetViewAngle(angle_t ang);


void R_ForceViewWindowResize();

struct rendercontext_t;

// Each of these selects the drawers for one context.
void R_ResetDrawFuncs(rendercontext_t& ctx);
void R_SetFuzzDrawFuncs(rendercontext_t& ctx);
void R_SetLucentDrawFuncs(rendercontext_t& ctx);
void R_SetTranslatedDrawFuncs(rendercontext_t& ctx);
void R_SetTranslatedLucentDrawFuncs(rendercontext_t& ctx);
void R_SetSkyForegroundDrawFuncs(rendercontext_t& ctx);

inline byte shaderef_t::ramp() const
{
	if (m_mapnum >= NUMCOLORMAPS)
		return 0;

	int index = std::clamp(m_mapnum * 256 / NUMCOLORMAPS, 0, 255);
	return m_colors->ramp[index];
}

extern argb_t translationRGB[MAXPLAYERS+1][16];

inline argb_t shaderef_t::tlate(const translationref_t &translation, const byte c) const
{
	static constexpr palindex_t range_start = 0x70;
	static constexpr palindex_t range_stop = 0x7F;

	const int pid = translation.getPlayerID();
	const argb_t* rgb = translation.getRGB();

	// Not a player color translation:
	if (pid == -1 and rgb == nullptr)
		return shade(translation.tlate(c));

	// Special effect:
	if (m_mapnum >= NUMCOLORMAPS)
		return shade(translation.tlate(c));

	// A translation carrying its own colors says which indices it covers by
	// leaving the rest at zero alpha:
	if (rgb != nullptr and rgb[c].geta() == 0)
		return shade(translation.tlate(c));

	// Is a player color translation, but not a player color index:
	if (rgb == nullptr and (c < range_start or c > range_stop))
		return shade(c);

	// Default to white light:
	argb_t lightcolor = argb_t(255, 255, 255);
	argb_t fadecolor(level.fadeto_color[0], level.fadeto_color[1], level.fadeto_color[2], level.fadeto_color[3]);

	// Use the dynamic lighting's light color if we have one:
	if (m_dyncolormap != NULL)
	{
		lightcolor = m_dyncolormap->color;
		fadecolor = m_dyncolormap->fade;
	}

	// Find the shading for the custom colors.
	const argb_t trancolor = rgb != nullptr ? rgb[c] : translationRGB[pid][c - range_start];

	unsigned int r = (trancolor.getr() * lightcolor.getr() * (NUMCOLORMAPS - m_mapnum) / 255
					+ fadecolor.getr() * m_mapnum + NUMCOLORMAPS / 2) / NUMCOLORMAPS;
	unsigned int g = (trancolor.getg() * lightcolor.getg() * (NUMCOLORMAPS - m_mapnum) / 255
					+ fadecolor.getg() * m_mapnum + NUMCOLORMAPS / 2) / NUMCOLORMAPS;
	unsigned int b = (trancolor.getb() * lightcolor.getb() * (NUMCOLORMAPS - m_mapnum) / 255
					+ fadecolor.getb() * m_mapnum + NUMCOLORMAPS / 2) / NUMCOLORMAPS;

	return argb_t(gammatable[r], gammatable[g], gammatable[b]);
}


//
// shaderef_t::shadeargb
//
// Applies this colormap's light diminishing and fade to a native ARGB
// color, mirroring the math used to build the shademaps (see tlate above
// for the player-color equivalent). The source alpha is preserved so the
// drawers can blend translucent texels.
//
inline argb_t shaderef_t::shadeargb(const argb_t c) const
{
	// Defensive clamp; special colormaps (m_mapnum >= NUMCOLORMAPS) have no
	// RGB equivalent and belong on the palettized path.
	const int mapnum = m_mapnum < NUMCOLORMAPS ? m_mapnum : NUMCOLORMAPS;

	// Default to white light:
	argb_t lightcolor = argb_t(255, 255, 255);
	argb_t fadecolor(level.fadeto_color[0], level.fadeto_color[1], level.fadeto_color[2], level.fadeto_color[3]);

	// Use the dynamic lighting's light color if we have one:
	if (m_dyncolormap != nullptr)
	{
		lightcolor = m_dyncolormap->color;
		fadecolor = m_dyncolormap->fade;
	}

	const unsigned int r = ((c.getr() * lightcolor.getr() * (NUMCOLORMAPS - mapnum) / 255)
					+ (fadecolor.getr() * mapnum) + (NUMCOLORMAPS / 2)) / NUMCOLORMAPS;
	const unsigned int g = ((c.getg() * lightcolor.getg() * (NUMCOLORMAPS - mapnum) / 255)
					+ (fadecolor.getg() * mapnum) + (NUMCOLORMAPS / 2)) / NUMCOLORMAPS;
	const unsigned int b = ((c.getb() * lightcolor.getb() * (NUMCOLORMAPS - mapnum) / 255)
					+ (fadecolor.getb() * mapnum) + (NUMCOLORMAPS / 2)) / NUMCOLORMAPS;

	return {c.geta(), gammatable[r], gammatable[g], gammatable[b]};
}

// angle_t to radians (tau / 2^32)
// kind of overboard but we need more
// than what finesine/finecosine can give us.
static constexpr double ANGLE_TO_RAD = 6.28318530717958647692 / 4294967296.0;

// angle_t to degrees
inline constexpr double ANGLE_TO_DEG = 360.0 / 4294967296.0;

// The 0-255 blend weight of a fixed_t translucency level, taken in whole
// Col2RGB8 steps.
[[nodiscard]] inline int R_TranslevelToAlpha(fixed_t translevel)
{
	return std::clamp((translevel & ~COL2RGB8_LEVEL_MASK) >> 8, 0, 255);
}

// The column drawers' iscale for a positive 16.16 scale: 2^32 / scale, with
// 2^32 - 1 as the numerator so that it fits in 32 bits.
[[nodiscard]] inline fixed_t R_ScaleToIScale(fixed_t scale)
{
	constexpr uint32_t NUMERATOR = 0xffffffffu;
	return static_cast<fixed_t>(NUMERATOR / static_cast<uint32_t>(scale));
}

void R_DrawLine(const rendercontext_t& ctx, const v3fixed_t* inpt1, const v3fixed_t* inpt2,
                byte color);
