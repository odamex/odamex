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
//  AutoMap module.
//
//-----------------------------------------------------------------------------

#include "odamex.h"

#include <algorithm>

#include "c_bind.h"
#include "m_ptrcast.h"
#include "p_lnspec.h"
#include "p_local.h"
#include "st_stuff.h"
#include "resources/res_main.h"
#include "resources/res_texture.h"
#include "v_palette.h"
#include "w_wad.h"
#include "z_zone.h"

#include "c_dispatch.h"
#include "cl_demo.h"
#include "g_gametype.h"
#include "g_mapinfo.h"
#include "m_cheat.h"

// Needs access to LFB.
#include "i_video.h"
#include "v_video.h"

#include "v_text.h"
#include "v_font.h"

// State.
#include "r_state.h"

#include "r_interp.h"

// Data.
#include "gstrings.h"

#include "am_map.h"

#include "gi.h"
#include "g_skill.h"
#include "p_mapformat.h"

AActor::AActorPtr& CL_GetDisplayCamera();
argb_t CL_GetPlayerColor(const player_t&);
bool CL_FreecamAllowSpy();

EXTERN_CVAR(am_followplayer)

static int lockglow = 0;
static int bossglow = 0;

// Tics the map name and the author each rest before handing the line over.
static constexpr int AM_AUTHORHOLD = 4 * TICRATE;

// Tics a crossfade takes.
static constexpr int AM_AUTHORFADE = 1 * TICRATE;

// Unscaled pixels the marquee travels per tic.
static constexpr int AM_AUTHORSCROLLPX = 2;

// Tics the teletype spends on each character it types or takes back.
static constexpr int AM_AUTHORTYPETICS = 2;

static constexpr int AM_LINE_MAPNAME = 1;
static constexpr int AM_LINE_AUTHOR = 2;

static constexpr int AM_LINE_TIME = 1;
static constexpr int AM_LINE_SECRETS = 2;
static constexpr int AM_LINE_MONSTERS = 2;
static constexpr int AM_LINE_ITEMS = 3;

static constexpr int AM_OVLINE_TIME = 2;
static constexpr int AM_OVLINE_SECRETS = 3;
static constexpr int AM_OVLINE_MONSTERS = 4;
static constexpr int AM_OVLINE_ITEMS = 5;

EXTERN_CVAR(am_rotate)
EXTERN_CVAR(am_overlay)
EXTERN_CVAR(am_thickness)
EXTERN_CVAR(am_showsecrets)
EXTERN_CVAR(am_showmonsters)
EXTERN_CVAR(am_showitems)
EXTERN_CVAR(am_showtime)
EXTERN_CVAR(am_classicmapstring)
EXTERN_CVAR(am_showauthor)
EXTERN_CVAR(hud_transparency)
EXTERN_CVAR(am_usecustomcolors)
EXTERN_CVAR(am_showlocked)
EXTERN_CVAR(am_ovshare)

EXTERN_CVAR(am_backcolor)
EXTERN_CVAR(am_yourcolor)
EXTERN_CVAR(am_wallcolor)
EXTERN_CVAR(am_tswallcolor)
EXTERN_CVAR(am_fdwallcolor)
EXTERN_CVAR(am_cdwallcolor)
EXTERN_CVAR(am_thingcolor)
EXTERN_CVAR(am_thingcolor_item)
EXTERN_CVAR(am_thingcolor_countitem)
EXTERN_CVAR(am_thingcolor_monster)
EXTERN_CVAR(am_thingcolor_nocountmonster)
EXTERN_CVAR(am_thingcolor_friend)
EXTERN_CVAR(am_thingcolor_projectile)
EXTERN_CVAR(am_gridcolor)
EXTERN_CVAR(am_xhaircolor)
EXTERN_CVAR(am_notseencolor)
EXTERN_CVAR(am_lockedcolor)
EXTERN_CVAR(am_exitcolor)
EXTERN_CVAR(am_teleportcolor)

EXTERN_CVAR(am_ovyourcolor)
EXTERN_CVAR(am_ovwallcolor)
EXTERN_CVAR(am_ovtswallcolor)
EXTERN_CVAR(am_ovfdwallcolor)
EXTERN_CVAR(am_ovcdwallcolor)
EXTERN_CVAR(am_ovthingcolor)
EXTERN_CVAR(am_ovthingcolor_item)
EXTERN_CVAR(am_ovthingcolor_countitem)
EXTERN_CVAR(am_ovthingcolor_monster)
EXTERN_CVAR(am_ovthingcolor_nocountmonster)
EXTERN_CVAR(am_ovthingcolor_friend)
EXTERN_CVAR(am_ovthingcolor_projectile)
EXTERN_CVAR(am_ovgridcolor)
EXTERN_CVAR(am_ovxhaircolor)
EXTERN_CVAR(am_ovnotseencolor)
EXTERN_CVAR(am_ovlockedcolor)
EXTERN_CVAR(am_ovexitcolor)
EXTERN_CVAR(am_ovteleportcolor)
EXTERN_CVAR(am_ovminimap)
EXTERN_CVAR(am_ovbackcolor)
EXTERN_CVAR(am_ovbackalpha)
EXTERN_CVAR(am_ovscalesize)
EXTERN_CVAR(am_ovlocation)

EXTERN_CVAR(netdebug_automap)

BEGIN_COMMAND(resetcustomcolors)
{
	am_backcolor = "00 00 3a";
	am_yourcolor = "fc e8 d8";
	am_wallcolor = "00 8b ff";
	am_tswallcolor = "10 32 7e";
	am_fdwallcolor = "1a 1a 8a";
	am_cdwallcolor = "00 00 5a";
	am_thingcolor = "9f d3 ff";
	am_thingcolor_item = "navy";
	am_thingcolor_countitem = "sky blue";
	am_thingcolor_monster = "74 fc 6c";
	am_thingcolor_nocountmonster = "yellow";
	am_thingcolor_friend = "dark green";
	am_thingcolor_projectile = "orange";
	am_gridcolor = "44 44 88";
	am_xhaircolor = "80 80 80";
	am_notseencolor = "00 22 6e";
	am_lockedcolor = "bb bb bb";
	am_exitcolor = "ff ff 00";
	am_teleportcolor = "ff a3 00";

	am_ovyourcolor = "fc e8 d8";
	am_ovwallcolor = "00 8b ff";
	am_ovtswallcolor = "10 32 7e";
	am_ovfdwallcolor = "1a 1a 8a";
	am_ovcdwallcolor = "00 00 5a";
	am_ovthingcolor = "9f d3 ff";
	am_ovthingcolor_item = "navy";
	am_ovthingcolor_countitem = "sky blue";
	am_ovthingcolor_monster = "74 fc 6c";
	am_ovthingcolor_nocountmonster = "yellow";
	am_ovthingcolor_friend = "dark green";
	am_ovthingcolor_projectile = "orange";
	am_ovgridcolor = "44 44 88";
	am_ovxhaircolor = "80 80 80";
	am_ovnotseencolor = "00 22 6e";
	am_ovlockedcolor = "bb bb bb";
	am_ovexitcolor = "ff ff 00";
	am_ovteleportcolor = "ff a3 00";

	PrintFmt(PRINT_HIGH, "Custom automap colors reset to default.\n");
}
END_COMMAND(resetcustomcolors)

EXTERN_CVAR(screenblocks)

// drawing stuff
#define AM_NUMMARKPOINTS 10

// scale on entry
#define INITSCALEMTOF (.2 * FRACUNIT64)
// how much the automap moves window per tic in frame-buffer coordinates
// moves 140 pixels in 1 second
#define F_PANINC (140 / TICRATE)
// how much zoom-in per tic
// goes to 2x in 1 second
#define M_ZOOMIN (static_cast<int>(1.02 * FRACUNIT64))
// how much zoom-out per tic
// pulls out to 0.5x in 1 second
#define M_ZOOMOUT (static_cast<int>(FRACUNIT64 / 1.02))

// translates between frame-buffer and map distances
#define FTOM(x) FixedMul64((INT2FIXED64((x))), scale_ftom)
#define MTOF(x) FIXED642INT(FixedMul64((x), scale_mtof))

typedef v2int_t fpoint_t;

typedef struct
{
	fpoint_t a, b;
} fline_t;

typedef struct
{
	fixed64_t slp, islp;
} islope_t;

// vector graphics for the automap for things.
std::vector<mline_t> thintriangle_guy;
std::vector<mline_t> thinrectangle_guy;
std::vector<mline_t> hordeboss_guy;

am_default_colors_t AutomapDefaultColors;
am_colors_t AutomapDefaultCurrentColors;
static bool grid = false;
static bool bigstate = false; // Bigmode

static bool leveljuststarted = true; // kluge until AM_LevelInit() is called

// location of window on screen
static v2int_t f;

// size of window on screen
static int f_w;
static int f_h;
static int f_p; // [RH] # of bytes from start of a line to start of next
namespace {
int f_cs; // # of bytes from one pixel to the next along a row
} // namespace

static byte* fb; // pseudo-frame buffer
static int amclock;

static mpoint_t m_paninc;    // how far the window pans each tic (map coords)
static fixed64_t ftom_zoommul; // how far the window zooms in each tic (fb coords)

static v2fixed64_t m_ll;   // LL x,y where the window is on the map (map coords)
static v2fixed64_t m_ur; // UR x,y where the window is on the map (map coords)

//
// width/height of window on map (map coords)
//
static v2fixed64_t m_wh;

// based on level size
static v2fixed64_t min;
static v2fixed64_t max;

static fixed64_t min_scale_mtof; // used to tell when to stop zooming out
static fixed64_t max_scale_mtof; // used to tell when to stop zooming in

// old stuff for recovery later
static v2fixed64_t old_m_wh;
static v2fixed64_t old_m_ll;

// old location used by the Follower routine
static mpoint_t f_oldloc;

// used by MTOF to scale from map-to-frame-buffer coords
static fixed64_t scale_mtof = static_cast<fixed64_t>(INITSCALEMTOF);
// used by FTOM to scale from frame-buffer-to-map coords (=1/scale_mtof)
static fixed64_t scale_ftom;

namespace {
std::array<const Texture*, AM_NUMMARKPOINTS> marknums; // numbers used for marking by the automap
} // namespace
static mpoint_t markpoints[AM_NUMMARKPOINTS]; // where the points are
static int markpointnum = 0;                  // next point to be assigned

static bool stopped = true;

extern NetDemo netdemo;

void AM_clearMarks();
void AM_addMark();
void AM_saveScaleAndLoc();
void AM_restoreScaleAndLoc();
void AM_minOutWindowScale();

#define NUMALIASES 3
#define WALLCOLORS -1
#define FDWALLCOLORS -2
#define CDWALLCOLORS -3

#define WEIGHTBITS 6
#define WEIGHTSHIFT (FRACBITS - WEIGHTBITS)
#define NUMWEIGHTS (1 << WEIGHTBITS)
#define WEIGHTMASK (NUMWEIGHTS - 1)

BEGIN_COMMAND(am_grid)
{
	grid = !grid;
	PrintFmt(PRINT_HIGH, "{}\n", grid ? GStrings(AMSTR_GRIDON) : GStrings(AMSTR_GRIDOFF));
}
END_COMMAND(am_grid)

BEGIN_COMMAND(am_setmark)
{
	AM_addMark();
	PrintFmt(PRINT_HIGH, "{} {}\n", GStrings(AMSTR_MARKEDSPOT), markpointnum);
}
END_COMMAND(am_setmark)

BEGIN_COMMAND(am_clearmarks)
{
	AM_clearMarks();
	PrintFmt(PRINT_HIGH, "{}\n", GStrings(AMSTR_MARKSCLEARED));
}
END_COMMAND(am_clearmarks)

BEGIN_COMMAND(am_big)
{
	bigstate = !bigstate;
	if (bigstate)
	{
		AM_saveScaleAndLoc();
		AM_minOutWindowScale();
	}
	else
		AM_restoreScaleAndLoc();
}
END_COMMAND(am_big)

BEGIN_COMMAND(am_togglefollow)
{
	am_followplayer = !am_followplayer;
	f_oldloc.x = limits::MAXINT;
	PrintFmt(PRINT_HIGH, "{}\n",
	         am_followplayer ? GStrings(AMSTR_FOLLOWON) : GStrings(AMSTR_FOLLOWOFF));
}
END_COMMAND(am_togglefollow)

void AM_rotatePoint(mpoint_t& pt);

// translates between frame-buffer and map coordinates
int CXMTOF(fixed64_t x)
{
	return MTOF((x)-m_ll.x);
}

int CYMTOF(fixed64_t y)
{
	return f_h - MTOF((y)-m_ll.y);
}

//
//
//
void AM_activateNewScale()
{
	m_ll.x += m_wh.x / 2;
	m_ll.y += m_wh.y / 2;
	M_SetVec2Fixed64(&m_wh, FTOM(f_w), FTOM(f_h));
	m_ll.x -= m_wh.x / 2;
	m_ll.y -= m_wh.y / 2;
	M_AddVec2Fixed64(&m_ur, &m_ll, &m_wh);
}

//
//
//
void AM_saveScaleAndLoc()
{
	old_m_ll = m_ll;
	old_m_wh = m_wh;
}

//
//
//
void AM_restoreScaleAndLoc()
{
	const AActor* camera = CL_GetDisplayCamera();

	m_wh = old_m_wh;
	if (!am_followplayer)
	{
		m_ll = old_m_ll;
	}
	else
	{
		M_SetVec2Fixed64(&m_ll, FIXED2FIXED64(camera->x) - (m_wh.x / 2), FIXED2FIXED64(camera->y) - (m_wh.y / 2));
	}
	M_AddVec2Fixed64(&m_ur, &m_ll, &m_wh);

	// Change the scaling multipliers
	scale_mtof = FixedDiv64(INT2FIXED64(f_w), m_wh.x);
	scale_ftom = FixedDiv64(FRACUNIT64, scale_mtof);
}

//
// adds a marker at the current location
//
void AM_addMark()
{
	markpoints[markpointnum].x = m_ll.x + m_wh.x / 2;
	markpoints[markpointnum].y = m_ll.y + m_wh.y / 2;
	markpointnum = (markpointnum + 1) % AM_NUMMARKPOINTS;
}

//
// Determines bounding box of all vertices,
// sets global variables controlling zoom range.
//
void AM_findMinMaxBoundaries()
{
	M_SetVec2Fixed64(&min, limits::MAXFIXED64, limits::MAXFIXED64);
	M_SetVec2Fixed64(&max, limits::MINFIXED64, limits::MINFIXED64);

	for (const auto [x, y]: R_GetVertices())
	{
		fixed64_t vx = FIXED2FIXED64(x);
		if (vx < min.x)
			min.x = vx;
		else if (vx > max.x)
			max.x = vx;

		fixed64_t vy = FIXED2FIXED64(y);
		if (vy < min.y)
			min.y = vy;
		else if (vy > max.y)
			max.y = vy;
	}

	const fixed64_t max_w = max.x - min.x;
	const fixed64_t max_h = max.y - min.y;

	const fixed64_t a = FixedDiv64(INT2FIXED64(I_GetSurfaceWidth()), max_w);
	const fixed64_t b = FixedDiv64(INT2FIXED64(I_GetSurfaceHeight()), max_h);

	min_scale_mtof = a < b ? a : b;
	max_scale_mtof = FixedDiv64(INT2FIXED64(I_GetSurfaceHeight()), 2 * PLAYERRADIUS64);
}

//
//
//
void AM_changeWindowLoc()
{
	if (m_paninc.x || m_paninc.y)
	{
		am_followplayer.Set(0.0f);
		f_oldloc.x = limits::MAXINT;
	}

	M_AddVec2Fixed64(&m_ll, &m_paninc, &m_ll);

	if (m_ll.x + m_wh.x / 2 > max.x)
		m_ll.x = max.x - m_wh.x / 2;
	else if (m_ll.x + m_wh.x / 2 < min.x)
		m_ll.x = min.x - m_wh.x / 2;

	if (m_ll.y + m_wh.y / 2 > max.y)
		m_ll.y = max.y - m_wh.y / 2;
	else if (m_ll.y + m_wh.y / 2 < min.y)
		m_ll.y = min.y - m_wh.y / 2;

	M_AddVec2Fixed64(&m_ur, &m_ll, &m_wh);
}

//
//
//
void AM_initVariables()
{
	static event_t st_notify(ev_keyup, AM_MSGENTERED, 0, 0);

	thintriangle_guy.clear();
	thinrectangle_guy.clear();
	hordeboss_guy.clear();

	mline_t ml;

#define L(a) ((a)*FRACUNIT64)
#define ADD_TO_VEC(vec, ax, ay, bx, by) \
	ml.a.x = L(ax); \
	ml.a.y = L(ay); \
	ml.b.x = L(bx); \
	ml.b.y = L(by); \
	vec.push_back(ml);

	ADD_TO_VEC(thintriangle_guy, -.5, -.7,   1,   0)
	ADD_TO_VEC(thintriangle_guy,   1,   0, -.5,  .7)
	ADD_TO_VEC(thintriangle_guy, -.5,  .7, -.5, -.7)

	ADD_TO_VEC(thinrectangle_guy,  1,  1,  1, -1)
	ADD_TO_VEC(thinrectangle_guy,  1, -1, -1, -1)
	ADD_TO_VEC(thinrectangle_guy, -1, -1, -1,  1)
	ADD_TO_VEC(thinrectangle_guy, -1,  1,  1,  1)

	static const OLumpName bossicon = "OBOSSMAP";
	const auto hordeboss_lines = AM_ParseVectorLump(bossicon);
	if (!hordeboss_lines)
	{
		switch (hordeboss_lines.error())
		{
			case am_lump_parse_error_t::LUMP_NOT_FOUND:
				DPrintFmt("Horde boss automap icon lump \"{}\" could not be found", bossicon);
				break;
			default:
				DPrintFmt("Error while parsing horde boss automap icon lump \"{}\"", bossicon);
		}
	}
	else
	{
		hordeboss_guy = hordeboss_lines.value();
	}

#undef ADD_TO_VEC
#undef L

	automapactive = true;

	f_oldloc.x = limits::MAXINT;
	amclock = 0;

	M_SetVec2Fixed64(&m_wh, FTOM(I_GetSurfaceWidth()), FTOM(I_GetSurfaceHeight()));

	// find player to center on initially
	player_t* pl = &displayplayer();
	if (!pl->ingame())
	{
		for (auto& player : players)
		{
			if (player.ingame())
			{
				pl = &player;
				break;
			}
		}
	}

	// prioritize active freecam
	const AActor* camera = cmdstate.IsFreecam() ? CL_GetDisplayCamera() : pl->camera;

	if (not camera)
		return;

	m_ll.x = FIXED2FIXED64(camera->x) - (m_wh.x / 2);
	m_ll.y = FIXED2FIXED64(camera->y) - (m_wh.y / 2);
	AM_changeWindowLoc();

	AM_saveScaleAndLoc();

	// inform the status bar of the change
	ST_Responder(st_notify);
}

am_color_t AM_GetColorFromString(const argb_t* palette_colors, const std::string& colorstring)
{
	am_color_t c;
	c.rgb = V_GetColorFromString(colorstring);
	c.index = V_BestColor(palette_colors, c.rgb);
	return c;
}

am_color_t AM_BestColor(const argb_t* palette_colors, const int r, const int g,
                        const int b)
{
	am_color_t c;
	c.rgb = argb_t(r, g, b);
	c.index = V_BestColor(palette_colors, c.rgb);
	return c;
}

void AM_SetBaseColorDoom()
{
	gameinfo.defaultAutomapColors.Background		= "00 00 00";
	gameinfo.defaultAutomapColors.YourColor			= "ff ff ff";
	gameinfo.defaultAutomapColors.AlmostBackground	= "10 10 10";
	gameinfo.defaultAutomapColors.SecretWallColor	= "fc 00 00";
	gameinfo.defaultAutomapColors.WallColor			= "fc 00 00";
	gameinfo.defaultAutomapColors.TSWallColor		= "80 80 80";
	gameinfo.defaultAutomapColors.FDWallColor		= "bc 78 48";
	gameinfo.defaultAutomapColors.LockedColor		= "fc fc 00";
	gameinfo.defaultAutomapColors.CDWallColor		= "fc fc 00";
	gameinfo.defaultAutomapColors.ThingColor		= "dark grey";
	gameinfo.defaultAutomapColors.ThingColor_Item			= "navy";
	gameinfo.defaultAutomapColors.ThingColor_CountItem		= "sky blue";
	gameinfo.defaultAutomapColors.ThingColor_Monster		= "74 fc 6c";
	gameinfo.defaultAutomapColors.ThingColor_NoCountMonster	= "yellow";
	gameinfo.defaultAutomapColors.ThingColor_Friend			= "dark green";
	gameinfo.defaultAutomapColors.ThingColor_Projectile		= "orange";
	gameinfo.defaultAutomapColors.GridColor			= "4c 4c 4c";
	gameinfo.defaultAutomapColors.XHairColor		= "80 80 80";
	gameinfo.defaultAutomapColors.NotSeenColor		= "6c 6c 6c";
}

void AM_SetBaseColorRaven()
{
	gameinfo.defaultAutomapColors.Background		= "00 00 00";
	gameinfo.defaultAutomapColors.YourColor			= "ff ff ff";
	gameinfo.defaultAutomapColors.AlmostBackground	= "10 10 10";
	gameinfo.defaultAutomapColors.SecretWallColor	= "4c 33 11";
	gameinfo.defaultAutomapColors.WallColor			= "4c 33 11";
	gameinfo.defaultAutomapColors.TSWallColor		= "59 5e 57";
	gameinfo.defaultAutomapColors.FDWallColor		= "d0 b0 85";
	gameinfo.defaultAutomapColors.LockedColor		= "fc fc 00";
	gameinfo.defaultAutomapColors.CDWallColor		= "68 3c 20";
	gameinfo.defaultAutomapColors.ThingColor		= "38 38 38";
	gameinfo.defaultAutomapColors.ThingColor_Item			= "38 38 38"; // todo
	gameinfo.defaultAutomapColors.ThingColor_CountItem		= "38 38 38"; // todo
	gameinfo.defaultAutomapColors.ThingColor_Monster		= "38 38 38"; // todo
	gameinfo.defaultAutomapColors.ThingColor_NoCountMonster	= "38 38 38"; // todo
	gameinfo.defaultAutomapColors.ThingColor_Friend			= "38 38 38"; // todo
	gameinfo.defaultAutomapColors.ThingColor_Projectile		= "38 38 38"; // todo
	gameinfo.defaultAutomapColors.GridColor			= "4c 4c 4c";
	gameinfo.defaultAutomapColors.XHairColor		= "80 80 80";
	gameinfo.defaultAutomapColors.NotSeenColor		= "6c 6c 6c";
}

void AM_SetBaseColorStrife()
{
	gameinfo.defaultAutomapColors.Background		= "00 00 00";
	gameinfo.defaultAutomapColors.YourColor			= "ef ef 00";
	gameinfo.defaultAutomapColors.AlmostBackground	= "10 10 10";
	gameinfo.defaultAutomapColors.SecretWallColor	= "c7 c3 c3";
	gameinfo.defaultAutomapColors.WallColor			= "c7 c3 c3";
	gameinfo.defaultAutomapColors.TSWallColor		= "77 73 73";
	gameinfo.defaultAutomapColors.FDWallColor		= "37 3B 5B";
	gameinfo.defaultAutomapColors.LockedColor		= "77 73 73";
	gameinfo.defaultAutomapColors.CDWallColor		= "77 73 73";
	gameinfo.defaultAutomapColors.ThingColor		= "fc 00 00";
	gameinfo.defaultAutomapColors.ThingColor_Item			= "fc 00 00"; // todo
	gameinfo.defaultAutomapColors.ThingColor_CountItem		= "fc 00 00"; // todo
	gameinfo.defaultAutomapColors.ThingColor_Monster		= "fc 00 00"; // todo
	gameinfo.defaultAutomapColors.ThingColor_NoCountMonster	= "fc 00 00"; // todo
	gameinfo.defaultAutomapColors.ThingColor_Friend			= "fc 00 00"; // todo
	gameinfo.defaultAutomapColors.ThingColor_Projectile		= "fc 00 00"; // todo
	gameinfo.defaultAutomapColors.GridColor			= "4c 4c 4c";
	gameinfo.defaultAutomapColors.XHairColor		= "80 80 80";
	gameinfo.defaultAutomapColors.NotSeenColor		= "6c 6c 6c";
}

void AM_initColors(const bool overlayed)
{
	// Look up the colors in the current palette:
	const argb_t* palette_colors = V_GetDefaultPalette()->colors;

	if (overlayed && !am_ovshare)
	{
		gameinfo.currentAutomapColors.YourColor = AM_GetColorFromString(palette_colors, am_ovyourcolor.str());
		gameinfo.currentAutomapColors.SecretWallColor = gameinfo.currentAutomapColors.WallColor =
		    AM_GetColorFromString(palette_colors, am_ovwallcolor.str());
		gameinfo.currentAutomapColors.TSWallColor = AM_GetColorFromString(palette_colors, am_ovtswallcolor.str());
		gameinfo.currentAutomapColors.FDWallColor = AM_GetColorFromString(palette_colors, am_ovfdwallcolor.str());
		gameinfo.currentAutomapColors.CDWallColor = AM_GetColorFromString(palette_colors, am_ovcdwallcolor.str());
		gameinfo.currentAutomapColors.ThingColor = AM_GetColorFromString(palette_colors, am_ovthingcolor.str());
		gameinfo.currentAutomapColors.ThingColor_Item = AM_GetColorFromString(palette_colors, am_ovthingcolor_item.str());
		gameinfo.currentAutomapColors.ThingColor_CountItem = AM_GetColorFromString(palette_colors, am_ovthingcolor_countitem.str());
		gameinfo.currentAutomapColors.ThingColor_Monster = AM_GetColorFromString(palette_colors, am_ovthingcolor_monster.str());
		gameinfo.currentAutomapColors.ThingColor_NoCountMonster = AM_GetColorFromString(palette_colors, am_ovthingcolor_nocountmonster.str());
		gameinfo.currentAutomapColors.ThingColor_Friend = AM_GetColorFromString(palette_colors, am_ovthingcolor_friend.str());
		gameinfo.currentAutomapColors.ThingColor_Projectile = AM_GetColorFromString(palette_colors, am_ovthingcolor_projectile.str());
		gameinfo.currentAutomapColors.GridColor = AM_GetColorFromString(palette_colors, am_ovgridcolor.str());
		gameinfo.currentAutomapColors.XHairColor = AM_GetColorFromString(palette_colors, am_ovxhaircolor.str());
		gameinfo.currentAutomapColors.NotSeenColor = AM_GetColorFromString(palette_colors, am_ovnotseencolor.str());
		gameinfo.currentAutomapColors.LockedColor = AM_GetColorFromString(palette_colors, am_ovlockedcolor.str());
		gameinfo.currentAutomapColors.ExitColor = AM_GetColorFromString(palette_colors, am_ovexitcolor.str());
		gameinfo.currentAutomapColors.TeleportColor =
		    AM_GetColorFromString(palette_colors, am_ovteleportcolor.str());
	}
	else if (am_usecustomcolors || (overlayed && am_ovshare))
	{
		/* Use the custom colors in the am_* cvars */
		gameinfo.currentAutomapColors.Background = AM_GetColorFromString(palette_colors, am_backcolor.str());
		gameinfo.currentAutomapColors.YourColor = AM_GetColorFromString(palette_colors, am_yourcolor.str());
		gameinfo.currentAutomapColors.SecretWallColor = gameinfo.currentAutomapColors.WallColor =
		    AM_GetColorFromString(palette_colors, am_wallcolor.str());
		gameinfo.currentAutomapColors.TSWallColor = AM_GetColorFromString(palette_colors, am_tswallcolor.str());
		gameinfo.currentAutomapColors.FDWallColor = AM_GetColorFromString(palette_colors, am_fdwallcolor.str());
		gameinfo.currentAutomapColors.CDWallColor = AM_GetColorFromString(palette_colors, am_cdwallcolor.str());
		gameinfo.currentAutomapColors.ThingColor = AM_GetColorFromString(palette_colors, am_thingcolor.str());
		gameinfo.currentAutomapColors.ThingColor_Item = AM_GetColorFromString(palette_colors, am_thingcolor_item.str());
		gameinfo.currentAutomapColors.ThingColor_CountItem = AM_GetColorFromString(palette_colors, am_thingcolor_countitem.str());
		gameinfo.currentAutomapColors.ThingColor_Monster = AM_GetColorFromString(palette_colors, am_thingcolor_monster.str());
		gameinfo.currentAutomapColors.ThingColor_NoCountMonster = AM_GetColorFromString(palette_colors, am_thingcolor_nocountmonster.str());
		gameinfo.currentAutomapColors.ThingColor_Friend = AM_GetColorFromString(palette_colors, am_thingcolor_friend.str());
		gameinfo.currentAutomapColors.ThingColor_Projectile = AM_GetColorFromString(palette_colors, am_thingcolor_projectile.str());
		gameinfo.currentAutomapColors.GridColor = AM_GetColorFromString(palette_colors, am_gridcolor.str());
		gameinfo.currentAutomapColors.XHairColor = AM_GetColorFromString(palette_colors, am_xhaircolor.str());
		gameinfo.currentAutomapColors.NotSeenColor = AM_GetColorFromString(palette_colors, am_notseencolor.str());
		gameinfo.currentAutomapColors.LockedColor = AM_GetColorFromString(palette_colors, am_lockedcolor.str());
		gameinfo.currentAutomapColors.ExitColor = AM_GetColorFromString(palette_colors, am_exitcolor.str());
		gameinfo.currentAutomapColors.TeleportColor = AM_GetColorFromString(palette_colors, am_teleportcolor.str());
		{
			argb_t ba = AM_GetColorFromString(palette_colors, am_backcolor.str()).rgb;

			if (ba.getr() < 16)
				ba.setr(ba.getr() + 32);
			if (ba.getg() < 16)
				ba.setg(ba.getg() + 32);
			if (ba.getb() < 16)
				ba.setb(ba.getb() + 32);

			gameinfo.currentAutomapColors.AlmostBackground.rgb = argb_t(ba.getr() - 16, ba.getg() - 16, ba.getb() - 16);
			gameinfo.currentAutomapColors.AlmostBackground.index = V_BestColor(palette_colors, gameinfo.currentAutomapColors.AlmostBackground.rgb);
		}
	}
	else
	{
		gameinfo.currentAutomapColors.Background =
			AM_GetColorFromString(palette_colors, gameinfo.defaultAutomapColors.Background);
		gameinfo.currentAutomapColors.YourColor =
			AM_GetColorFromString(palette_colors, gameinfo.defaultAutomapColors.YourColor);
		gameinfo.currentAutomapColors.AlmostBackground =
			AM_GetColorFromString(palette_colors, gameinfo.defaultAutomapColors.AlmostBackground);
		gameinfo.currentAutomapColors.SecretWallColor =
			AM_GetColorFromString(palette_colors, gameinfo.defaultAutomapColors.SecretWallColor);
		gameinfo.currentAutomapColors.WallColor =
			AM_GetColorFromString(palette_colors, gameinfo.defaultAutomapColors.WallColor);
		gameinfo.currentAutomapColors.TSWallColor =
			AM_GetColorFromString(palette_colors, gameinfo.defaultAutomapColors.TSWallColor);
		gameinfo.currentAutomapColors.FDWallColor =
			AM_GetColorFromString(palette_colors, gameinfo.defaultAutomapColors.FDWallColor);
		gameinfo.currentAutomapColors.LockedColor =
			AM_GetColorFromString(palette_colors, gameinfo.defaultAutomapColors.LockedColor);
		gameinfo.currentAutomapColors.CDWallColor =
			AM_GetColorFromString(palette_colors, gameinfo.defaultAutomapColors.CDWallColor);
		gameinfo.currentAutomapColors.ThingColor =
			AM_GetColorFromString(palette_colors, gameinfo.defaultAutomapColors.ThingColor);
		gameinfo.currentAutomapColors.ThingColor_Item =
			AM_GetColorFromString(palette_colors, gameinfo.defaultAutomapColors.ThingColor_Item);
		gameinfo.currentAutomapColors.ThingColor_CountItem =
			AM_GetColorFromString(palette_colors, gameinfo.defaultAutomapColors.ThingColor_CountItem);
		gameinfo.currentAutomapColors.ThingColor_Monster =
			AM_GetColorFromString(palette_colors, gameinfo.defaultAutomapColors.ThingColor_Monster);
		gameinfo.currentAutomapColors.ThingColor_NoCountMonster =
			AM_GetColorFromString(palette_colors, gameinfo.defaultAutomapColors.ThingColor_NoCountMonster);
		gameinfo.currentAutomapColors.ThingColor_Friend =
			AM_GetColorFromString(palette_colors, gameinfo.defaultAutomapColors.ThingColor_Friend);
		gameinfo.currentAutomapColors.ThingColor_Projectile =
			AM_GetColorFromString(palette_colors, gameinfo.defaultAutomapColors.ThingColor_Projectile);
		gameinfo.currentAutomapColors.GridColor =
			AM_GetColorFromString(palette_colors, gameinfo.defaultAutomapColors.GridColor);
		gameinfo.currentAutomapColors.XHairColor =
			AM_GetColorFromString(palette_colors, gameinfo.defaultAutomapColors.XHairColor);
		gameinfo.currentAutomapColors.NotSeenColor =
			AM_GetColorFromString(palette_colors, gameinfo.defaultAutomapColors.NotSeenColor);
	}

	if (am_showlocked)
	{
		gameinfo.currentAutomapColors.LockedColor =
			AM_GetColorFromString(palette_colors, "ff ff ff");
	}
}

//
//
//
void AM_loadPics()
{
	for (int i = 0; i < 10; i++)
	{
		marknums[i] = W_CachePatch(fmt::format("AMMNUM{}", i).c_str(), PU_STATIC);
	}
}

void AM_unloadPics()
{
	for (auto& marknum : marknums)
		marknum = nullptr;
}

void AM_clearMarks()
{
	for (int i = AM_NUMMARKPOINTS - 1; i >= 0; i--)
		markpoints[i].x = -1; // means empty
	markpointnum = 0;
}

//
// should be called at the start of every level
// right now, i figure it out myself
//
void AM_LevelInit()
{
	leveljuststarted = false;
	am_cheating = 0; // force-reset IDDT after loading a map

	AM_clearMarks();

	AM_findMinMaxBoundaries();
	scale_mtof = FixedDiv64(min_scale_mtof, static_cast<int>(0.7 * FRACUNIT64));
	if (scale_mtof > max_scale_mtof)
		scale_mtof = min_scale_mtof;
	scale_ftom = FixedDiv64(FRACUNIT64, scale_mtof);
}

//
//
//
void AM_Stop()
{
	if (!automapactive)
		return;

	AM_unloadPics();
	automapactive = false;

	static event_t st_notify(ev_keyup, AM_MSGEXITED, 0, 0);
	ST_Responder(st_notify);

	stopped = true;
	viewactive = true;
}

//
//
//
void AM_Start()
{
	if (!stopped)
		AM_Stop();

	stopped = false;

	// todo: rather than call this every time automap is opened, do this once on level
	// init
	static OLumpName lastmap = "";
	if (level.mapname != lastmap)
	{
		AM_LevelInit();
		lastmap = level.mapname;
	}

	AM_initVariables();
	AM_loadPics();
}

//
// set the window scale to the maximum size
//
void AM_minOutWindowScale()
{
	scale_mtof = min_scale_mtof;
	scale_ftom = FixedDiv64(FRACUNIT64, scale_mtof);
}

//
// set the window scale to the minimum size
//
void AM_maxOutWindowScale()
{
	scale_mtof = max_scale_mtof;
	scale_ftom = FixedDiv64(FRACUNIT64, scale_mtof);
}

BEGIN_COMMAND(togglemap)
{
	if (gamestate != GS_LEVEL)
		return;

	if (!automapactive)
	{
		AM_Start();
		viewactive = am_overlay != 0;
	}
	else
	{
		if (am_overlay > 0 && am_overlay < 3 && viewactive)
			viewactive = false;
		else
			AM_Stop();
	}

	if (automapactive)
		AM_initColors(viewactive);

	// status bar is drawn in classic automap
	ST_ForceRefresh();
}
END_COMMAND(togglemap)

//
// Handle events (user inputs) in automap mode
//
bool AM_Responder(const event_t& ev)
{
	if (automapactive && (ev.type == ev_keydown || ev.type == ev_keyup))
	{
		if (am_followplayer)
		{
			// check for am_pan* and ignore in follow mode
			const auto defbind = AutomapBindings.Binds[ev.data1];
			if (defbind.starts_with("+am_pan"))
				return false;
		}

		if (ev.type == ev_keydown)
		{
			const auto defbind = Bindings.Binds[ev.data1];
			// Check for automap, in order not to be stuck
			if (iequals(defbind, "togglemap"))
				return false;
		}

		const bool res = C_DoKey(ev, &AutomapBindings, NULL);
		if (res && ev.type == ev_keyup)
		{
			// If this is a release event we also need to check if it released a button in
			// the main Bindings so that that button does not get stuck.
			const auto defbind = Bindings.Binds[ev.data1];

			// Check for automap, in order not to be stuck
			if (iequals(defbind, "togglemap"))
				return false;

			return (defbind[0] != '+'); // Let G_Responder handle button releases
		}
		return res;
	}

	return false;
}

//
// Zooming
//
void AM_changeWindowScale()
{
	static fixed64_t mtof_zoommul; // how far the window zooms in each tic (map coords)

	if (Actions[ACTION_AUTOMAP_ZOOMOUT])
	{
		mtof_zoommul = M_ZOOMOUT;
		ftom_zoommul = M_ZOOMIN;
	}
	else if (Actions[ACTION_AUTOMAP_ZOOMIN])
	{
		mtof_zoommul = M_ZOOMIN;
		ftom_zoommul = M_ZOOMOUT;
	}
	else
	{
		mtof_zoommul = FRACUNIT64;
		ftom_zoommul = FRACUNIT64;
	}

	// Change the scaling multipliers
	scale_mtof = FixedMul64(scale_mtof, mtof_zoommul);
	scale_ftom = FixedDiv64(FRACUNIT64, scale_mtof);

	if (scale_mtof < min_scale_mtof)
		AM_minOutWindowScale();
	else if (scale_mtof > max_scale_mtof)
		AM_maxOutWindowScale();
}

//
//
//
void AM_doFollowPlayer()
{
	M_SetVec2Fixed64(&m_ll,
		FIXED2FIXED64(viewx) - m_wh.x / 2,
		FIXED2FIXED64(viewy) - m_wh.y / 2);

	M_SetVec2Fixed64(&m_ur,
		m_ll.x + m_wh.x,
		m_ll.y + m_wh.y);
}

struct
{
	std::array<uint8_t, 3> reddoor;
	std::array<uint8_t, 3> bluedoor;
	std::array<uint8_t, 3> yellowdoor;
	std::array<uint8_t, 3> multidoor;
} doorColors;


//
// Updates on Game Tick
//
void AM_Ticker()
{
	if (!automapactive)
		return;

	amclock++;

	// NES - Glowing effect on locked doors.
	if (lockglow < 90)
		lockglow++;
	else
		lockglow = 0;

	if (bossglow < 60)
		bossglow++;
	else
		bossglow = 0;

	const std::array<uint8_t,3> baseDoorColor = {
		gameinfo.currentAutomapColors.LockedColor.rgb.getr(),
		gameinfo.currentAutomapColors.LockedColor.rgb.getg(),
		gameinfo.currentAutomapColors.LockedColor.rgb.getb()
	};

	if (am_usecustomcolors || am_showlocked)
	{
		const auto lerp = [](uint8_t a, uint8_t b, int t, int max) -> uint8_t
		{
			return static_cast<uint8_t>(a + (b - a) * t / max);
		};

		const auto lerp3 = [&lerp](const std::array<uint8_t,3>& a,
		                           const std::array<uint8_t,3>& b,
		                           int t, int max)
		{
			return std::array<uint8_t, 3>{
				lerp(a[0], b[0], t, max),
				lerp(a[1], b[1], t, max),
				lerp(a[2], b[2], t, max)
			};
		};

		const auto pulse = [&baseDoorColor, &lerp3](const std::array<uint8_t, 3>& color) -> std::array<uint8_t, 3>
		{
			if (lockglow < 30)
			{
				return lerp3(baseDoorColor, color, lockglow, 30);
			}
			else if (lockglow < 60)
			{
				return lerp3(baseDoorColor, color, 60 - lockglow, 30);
			}
			else
			{
				return baseDoorColor;
			}
		};

		static constexpr std::array<uint8_t, 3> red = {255, 0, 0};
		static constexpr std::array<uint8_t, 3> blue = {0, 0, 255};
		static constexpr std::array<uint8_t, 3> yellow = {255, 255, 0};

		doorColors.reddoor    = pulse(red);
		doorColors.bluedoor   = pulse(blue);
		doorColors.yellowdoor = pulse(yellow);

		static constexpr std::array<std::array<uint8_t,3>, 3> seq = {
			red, blue, yellow
		};

		const int segment = (lockglow / 30) % 3;
		const int next    = (segment + 1) % 3;
		const int t       = lockglow % 30;

		doorColors.multidoor = lerp3(seq[segment], seq[next], t, 30);
	}
	else
	{
		doorColors.reddoor    = baseDoorColor;
		doorColors.bluedoor   = baseDoorColor;
		doorColors.yellowdoor = baseDoorColor;
		doorColors.multidoor  = baseDoorColor;
	}
}

//
// Clear automap frame buffer.
//
void AM_clearFB(am_color_t color)
{
	// A fill is a run of pixels repeated with a stride. The surface stores
	// columns, so the contiguous run is a screen column and the stride between
	// runs is the column step.
	const int pixelsize = I_GetPrimarySurface()->getBytesPerPixel();

	const int run = f_h;
	const int count = f_w;
	const int stride = f_cs;

	if (pixelsize == 1)
	{
		for (int i = 0; i < count; i++)
			memset(fb + (static_cast<ptrdiff_t>(i) * stride), color.index, run);
	}
	else
	{
		for (int i = 0; i < count; i++)
		{
			auto* line = ptr_cast<argb_t>(fb + (static_cast<ptrdiff_t>(i) * stride));
			for (int j = 0; j < run; j++)
				line[j] = color.rgb;
		}
	}
}

//
// Automap clipping of lines.
//
// Based on Cohen-Sutherland clipping algorithm but with a slightly
// faster reject and precalculated slopes.  If the speed is needed,
// use a hash algorithm to handle the common cases.
//
bool AM_clipMline(mline_t* ml, fline_t* fl)
{
	enum
	{
		LEFT = 1,
		RIGHT = 2,
		BOTTOM = 4,
		TOP = 8
	};

	int outcode1 = 0;
	int outcode2 = 0;
	int outside;

	fpoint_t tmp;

	tmp.x = 0;
	tmp.y = 0;
	int dx;
	int dy;

#define DOOUTCODE(oc, mx, my) \
	(oc) = 0;                 \
	if ((my) < 0)             \
		(oc) |= TOP;          \
	else if ((my) >= f_h)     \
		(oc) |= BOTTOM;       \
	if ((mx) < 0)             \
		(oc) |= LEFT;         \
	else if ((mx) >= f_w)     \
		(oc) |= RIGHT;

	// do trivial rejects and outcodes
	if (ml->a.y > m_ur.y)
		outcode1 = TOP;
	else if (ml->a.y < m_ll.y)
		outcode1 = BOTTOM;

	if (ml->b.y > m_ur.y)
		outcode2 = TOP;
	else if (ml->b.y < m_ll.y)
		outcode2 = BOTTOM;

	if (outcode1 & outcode2)
		return false; // trivially outside

	if (ml->a.x < m_ll.x)
		outcode1 |= LEFT;
	else if (ml->a.x > m_ur.x)
		outcode1 |= RIGHT;

	if (ml->b.x < m_ll.x)
		outcode2 |= LEFT;
	else if (ml->b.x > m_ur.x)
		outcode2 |= RIGHT;

	if (outcode1 & outcode2)
		return false; // trivially outside

	// transform to frame-buffer coordinates.
	fl->a.x = CXMTOF(ml->a.x);
	fl->a.y = CYMTOF(ml->a.y);
	fl->b.x = CXMTOF(ml->b.x);
	fl->b.y = CYMTOF(ml->b.y);

	DOOUTCODE(outcode1, fl->a.x, fl->a.y);
	DOOUTCODE(outcode2, fl->b.x, fl->b.y);

	if (outcode1 & outcode2)
		return false;

	while (outcode1 | outcode2)
	{
		// may be partially inside box
		// find an outside point
		if (outcode1)
			outside = outcode1;
		else
			outside = outcode2;

		// clip to each side
		if (outside & TOP)
		{
			dy = fl->a.y - fl->b.y;
			dx = fl->b.x - fl->a.x;
			tmp.x = fl->a.x + (dx * (fl->a.y)) / dy;
			tmp.y = 0;
		}
		else if (outside & BOTTOM)
		{
			dy = fl->a.y - fl->b.y;
			dx = fl->b.x - fl->a.x;
			tmp.x = fl->a.x + (dx * (fl->a.y - f_h)) / dy;
			tmp.y = f_h - 1;
		}
		else if (outside & RIGHT)
		{
			dy = fl->b.y - fl->a.y;
			dx = fl->b.x - fl->a.x;
			tmp.y = fl->a.y + (dy * (f_w - 1 - fl->a.x)) / dx;
			tmp.x = f_w - 1;
		}
		else if (outside & LEFT)
		{
			dy = fl->b.y - fl->a.y;
			dx = fl->b.x - fl->a.x;
			tmp.y = fl->a.y + (dy * (-fl->a.x)) / dx;
			tmp.x = 0;
		}

		if (outside == outcode1)
		{
			fl->a = tmp;
			DOOUTCODE(outcode1, fl->a.x, fl->a.y);
		}
		else
		{
			fl->b = tmp;
			DOOUTCODE(outcode2, fl->b.x, fl->b.y);
		}

		if (outcode1 & outcode2)
			return false; // trivially outside
	}

	return true;
}
#undef DOOUTCODE

// [EB] adapted from International Doom am_map.c
template <typename PIXEL_T>
static inline void PUTDOT_THICK(
	int x, int y,
	PIXEL_T color,
	void (*PUTDOT)(int, int, PIXEL_T),
	PIXEL_T* fbuf,
	int pitch,
	int colstep)
{
	// Thin point fast path
	if (am_thickness.asInt() == 1)
	{
		PUTDOT(x, y, color);
		return;
	}

	// Thickness: 0 == auto (depends on resolution)
	const int thickness = (am_thickness == 0) ? (CleanXfac >> 2) : am_thickness.asInt() - 1;

	// Clamp bbox once
	const int fwm1 = f.x + f_w - 1, fhm1 = f.y + f_h - 1;
	int minx = x - thickness; if (minx < 0)   minx = 0;
	int maxx = x + thickness; if (maxx > fwm1) maxx = fwm1;
	int miny = y - thickness; if (miny < 0)   miny = 0;
	int maxy = y + thickness; if (maxy > fhm1) maxy = fhm1;

	const int thick_sq = thickness * thickness;

	for (int nx = minx; nx <= maxx; ++nx)
	{
		const int dx  = nx - x;
		const int dx2 = dx * dx;

		PIXEL_T* pix = fbuf + (miny * pitch) + (nx * colstep);

		for (int ny = miny; ny <= maxy; ++ny, pix += pitch)
		{
			const int dy = ny - y;
			if (dx2 + dy * dy > thick_sq) continue;
			*pix = color;
		}
	}
}

static inline void PUTDOT_THICK(int x, int y, argb_t color)
{
	PUTDOT_THICK<argb_t>(x, y, color, [](int x, int y, argb_t color){ *ptr_cast<argb_t>(fb + (static_cast<ptrdiff_t>(y) * f_p) + (static_cast<ptrdiff_t>(x) * f_cs)) = color; }, ptr_cast<argb_t>(fb), f_p >> 2, f_cs >> 2);
}

static inline void PUTDOT_THICK(int x, int y, byte color)
{
	PUTDOT_THICK<byte>(x, y, color, [](int x, int y, byte color){ fb[(y * f_p) + (x * f_cs)] = color; }, fb, f_p, f_cs);
}

//
// Classic Bresenham w/ whatever optimizations needed for speed
//

template<typename PIXEL_T>
void AM_drawFline(fline_t* fl, PIXEL_T color)
{
	fl->a.x += f.x;
	fl->a.y += f.y;
	fl->b.x += f.x;
	fl->b.y += f.y;

	const int dx = fl->b.x - fl->a.x;
	const int ax = 2 * (dx < 0 ? -dx : dx);
	const int sx = dx < 0 ? -1 : 1;

	const int dy = fl->b.y - fl->a.y;
	const int ay = 2 * (dy < 0 ? -dy : dy);
	const int sy = dy < 0 ? -1 : 1;

	int x = fl->a.x;
	int y = fl->a.y;

	if (ax > ay)
	{
		int d = ay - ax / 2;
		while (true)
		{
			PUTDOT_THICK(x, y, color);
			if (x == fl->b.x)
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
		int d = ax - ay / 2;
		while (true)
		{
			PUTDOT_THICK(x, y, color);
			if (y == fl->b.y)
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
// Clip lines, draw visible part sof lines.
//
void AM_drawMline(mline_t* ml, am_color_t color)
{
	static fline_t fl;

	if (AM_clipMline(ml, &fl))
	{
		// draws it on frame buffer using fb coords
		if (I_GetPrimarySurface()->getBitsPerPixel() == 8)
			AM_drawFline<byte>(&fl, color.index);
		else
			AM_drawFline<argb_t>(&fl, color.rgb);
	}
}

//
// Draws flat (floor/ceiling tile) aligned grid lines.
//
void AM_drawGrid(am_color_t color)
{
	// find maximum distance lines should be drawn from center of screen in world coordinates
	v2fixed64_t distVec;
	M_SubVec2Fixed64(&distVec, &m_ll, &m_ur);
	const fixed64_t dist = FIXED2FIXED64(P_AproxDistance(FIXED642FIXED(distVec.x), FIXED642FIXED(distVec.y)));
	const fixed64_t half_dist = FixedDiv64(dist, INT2FIXED64(2));

	// find center point of screen in world coordinates
	v2fixed64_t centerp;
	centerp.x = FixedDiv64(m_ur.x + m_ll.x, INT2FIXED64(2));
	centerp.y = FixedDiv64(m_ur.y + m_ll.y, INT2FIXED64(2));

	static constexpr fixed64_t w = INT2FIXED(MAPBLOCKUNITS);
	const fixed64_t minimum_x = centerp.x - half_dist;
	const fixed64_t maximum_x = centerp.x + half_dist;
	const fixed64_t minimum_y = centerp.y - half_dist;
	const fixed64_t maximum_y = centerp.y + half_dist;

	fixed64_t start = w + minimum_x - ((minimum_x % w) + w) % w;

	mline_t ml;

	// draw vertical gridlines
	for (fixed64_t x = start; x < maximum_x; x += w)
	{
		ml.a.y = minimum_y;
		ml.b.y = maximum_y;

		ml.a.x = x;
		ml.b.x = x;
		if (am_rotate)
		{
			AM_rotatePoint(ml.a);
			AM_rotatePoint(ml.b);
		}
		AM_drawMline(&ml, color);
	}

	start = w + minimum_y - ((minimum_y % w) + w) % w;

	// draw horizontal gridlines
	for (fixed64_t y = start; y < maximum_y; y += w)
	{
		ml.a.x = minimum_x;
		ml.b.x = maximum_x;

		ml.a.y = y;
		ml.b.y = y;
		if (am_rotate)
		{
			AM_rotatePoint(ml.a);
			AM_rotatePoint(ml.b);
		}
		AM_drawMline(&ml, color);
	}
}

//
// Determines visible lines, draws them.
// This is LineDef based, not LineSeg based.
//
void AM_drawWalls()
{
	int r, g, b;
	static mline_t l;
	const palette_t* pal = V_GetDefaultPalette();

	for (const line_t& line : R_GetLines())
	{
		M_SetVec2Fixed64(&l.a, FIXED2FIXED64(line.v1->x), FIXED2FIXED64(line.v1->y));
		M_SetVec2Fixed64(&l.b, FIXED2FIXED64(line.v2->x), FIXED2FIXED64(line.v2->y));

		if (am_rotate)
		{
			AM_rotatePoint(l.a);
			AM_rotatePoint(l.b);
		}

		if (am_cheating || (line.flags & ML_MAPPED))
		{
			if ((line.flags & ML_DONTDRAW) && !am_cheating)
				continue;
			if (!line.backsector && ((am_usecustomcolors || viewactive) ||
			                         (!am_usecustomcolors && !viewactive)))
			{
				AM_drawMline(&l, gameinfo.currentAutomapColors.WallColor);
			}
			else
			{
				if ((P_IsTeleportLine(line.special)) &&
				    (am_usecustomcolors || viewactive))
				{ // teleporters
					AM_drawMline(&l, gameinfo.currentAutomapColors.TeleportColor);
				}
				else if ((P_IsExitLine(line.special)) &&
				         (am_usecustomcolors || viewactive))
				{ // exit
					AM_drawMline(&l, gameinfo.currentAutomapColors.ExitColor);
				}
				else if (line.flags & ML_SECRET)
				{ // secret door
					if (am_cheating)
						AM_drawMline(&l, gameinfo.currentAutomapColors.SecretWallColor);
					else
						AM_drawMline(&l, gameinfo.currentAutomapColors.WallColor);
				}
				else if (P_FloorHeight(line.backsector) !=
				         P_FloorHeight(line.frontsector))
				{
					AM_drawMline(&l, gameinfo.currentAutomapColors.FDWallColor); // floor level change
				}
				else if (P_CeilingHeight(line.backsector) !=
				         P_CeilingHeight(line.frontsector))
				{
					AM_drawMline(&l, gameinfo.currentAutomapColors.CDWallColor); // ceiling level change
				}
				else if (am_cheating)
				{
					AM_drawMline(&l, gameinfo.currentAutomapColors.TSWallColor);
				}

				// NES - Locked doors glow from a predefined color to either blue,
				// yellow, or red.
				if (map_format.getZDoom())
				{
					if (line.special == Door_LockedRaise || line.special == Generic_Door)
					{
						const short lock = line.special == Door_LockedRaise ? line.args[3] : line.args[4];
						switch (lock)
						{
							case zk_blue_card:
							case zk_blue:
							case zk_blue_skull:
							case zk_bluex:
								r = doorColors.bluedoor[0];
								g = doorColors.bluedoor[1];
								b = doorColors.bluedoor[2];
								break;
							case zk_yellow_card:
							case zk_yellow:
							case zk_yellow_skull:
							case zk_yellowx:
								r = doorColors.yellowdoor[0];
								g = doorColors.yellowdoor[1];
								b = doorColors.yellowdoor[2];
								break;
							case zk_red_card:
							case zk_red:
							case zk_red_skull:
							case zk_redx:
								r = doorColors.reddoor[0];
								g = doorColors.reddoor[1];
								b = doorColors.reddoor[2];
								break;
							case zk_all:
							case zk_any:
							case zk_each_color:
								r = doorColors.multidoor[0];
								g = doorColors.multidoor[1];
								b = doorColors.multidoor[2];
								break;
							case zk_none:
								r = gameinfo.currentAutomapColors.CDWallColor.rgb.getr();
								g = gameinfo.currentAutomapColors.CDWallColor.rgb.getg();
								b = gameinfo.currentAutomapColors.CDWallColor.rgb.getb();
								break;
							default:
								r = gameinfo.currentAutomapColors.LockedColor.rgb.getr();
								g = gameinfo.currentAutomapColors.LockedColor.rgb.getg();
								b = gameinfo.currentAutomapColors.LockedColor.rgb.getb();
								break;
						}

						AM_drawMline(&l, AM_BestColor(pal->basecolors, r, g, b));
					}
				}
				else
				{
					if (P_IsCompatibleLockedDoorLine(line.special))
					{
						// NES - Locked doors glow from a predefined color to either blue,
						// yellow, or red.
						if (P_IsCompatibleMultiKeyDoorLine(line.special))
						{
							r = doorColors.multidoor[0];
							g = doorColors.multidoor[1];
							b = doorColors.multidoor[2];
						}
						else
						{
							if (P_IsCompatibleBlueDoorLine(line.special))
							{
								r = doorColors.bluedoor[0];
								g = doorColors.bluedoor[1];
								b = doorColors.bluedoor[2];
							}
							else if (P_IsCompatibleYellowDoorLine(line.special))
							{
								r = doorColors.yellowdoor[0];
								g = doorColors.yellowdoor[1];
								b = doorColors.yellowdoor[2];
							}
							else
							{
								r = doorColors.reddoor[0];
								g = doorColors.reddoor[1];
								b = doorColors.reddoor[2];
							}
						}

						AM_drawMline(&l, AM_BestColor(pal->basecolors, r, g, b));
					}
				}
			}
		}
		else if (consoleplayer().powers[pw_allmap])
		{
			if (!(line.flags & ML_DONTDRAW))
				AM_drawMline(&l, gameinfo.currentAutomapColors.NotSeenColor);
		}
	}
}

//
// Rotation in 2D.
// Used to rotate player arrow line character.
//
void AM_rotate(mpoint_t& pt, angle_t a)
{
	const fixed64_t tmpx = FixedMul64(pt.x, FIXED2FIXED64(finecosine[a >> ANGLETOFINESHIFT])) -
	                     FixedMul64(pt.y, FIXED2FIXED64(finesine[a >> ANGLETOFINESHIFT]));

	pt.y = FixedMul64(pt.x, FIXED2FIXED64(finesine[a >> ANGLETOFINESHIFT])) +
	       FixedMul64(pt.y, FIXED2FIXED64(finecosine[a >> ANGLETOFINESHIFT]));

	pt.x = tmpx;
}

void AM_rotatePoint(mpoint_t& pt)
{
	const AActor* camera = CL_GetDisplayCamera();

	OInterpolation& oi = OInterpolation::getInstance();

	fixed64_t x;
	fixed64_t y;
	angle_t pangle;

	if (oi.enabled())
	{
		x = FIXED2FIXED64(
			camera->prevx +
			FixedMul(camera->x - camera->prevx, render_lerp_amount));

		y = FIXED2FIXED64(
			camera->prevy +
			FixedMul(camera->y - camera->prevy, render_lerp_amount));

		pangle = camera->prevangle +
			FixedMul(camera->angle - camera->prevangle, render_lerp_amount);
	}
	else
	{
		x = FIXED2FIXED64(camera->x);
		y = FIXED2FIXED64(camera->y);
		pangle = camera->angle;
	}

	pt.x -= x;
	pt.y -= y;
	AM_rotate(pt, ANG90 - pangle);
	pt.x += x;
	pt.y += y;
}

void AM_drawLineCharacter(std::span<const mline_t> lineguy, fixed64_t scale,
                          angle_t angle, am_color_t color, fixed64_t x, fixed64_t y)
{
	for (const auto& mline : lineguy)
	{
		mline_t l;
		M_SetVec2Fixed64(&l.a, mline.a.x, mline.a.y);

		if (scale)
			M_ScaleVec2Fixed64(&l.a, &l.a, scale);

		if (angle)
			AM_rotate(l.a, angle);

		l.a.x += x;
		l.a.y += y;

		M_SetVec2Fixed64(&l.b, mline.b.x, mline.b.y);

		if (scale)
			M_ScaleVec2Fixed64(&l.b, &l.b, scale);

		if (angle)
			AM_rotate(l.b, angle);

		l.b.x += x;
		l.b.y += y;

		AM_drawMline(&l, color);
	}
}

void AM_drawPlayers()
{
	const AActor* camera = CL_GetDisplayCamera();
	OInterpolation& oi = OInterpolation::getInstance();

	angle_t angle;
	fixed64_t x;
	fixed64_t y;
	fixed_t cangle;

	if (oi.enabled())
	{
		x = FIXED2FIXED64(
			camera->prevx +
			FixedMul(camera->x - camera->prevx, render_lerp_amount));

		y = FIXED2FIXED64(
			camera->prevy +
			FixedMul(camera->y - camera->prevy, render_lerp_amount));

		cangle = camera->prevangle +
			FixedMul(camera->angle - camera->prevangle, render_lerp_amount);
	}
	else
	{
		x = FIXED2FIXED64(camera->x);
		y = FIXED2FIXED64(camera->y);
		cangle = camera->angle;
	}

	if (!multiplayer)
	{
		if (am_rotate)
			angle = ANG90;
		else
			angle = cangle;

		if (am_cheating && !gameinfo.mapArrowCheat.empty())
			AM_drawLineCharacter(gameinfo.mapArrowCheat, INT2FIXED64(16), angle,
				gameinfo.currentAutomapColors.YourColor, x, y);
		else
			AM_drawLineCharacter(gameinfo.mapArrow, INT2FIXED64(16), angle,
				gameinfo.currentAutomapColors.YourColor, x, y);
		return;
	}

	for (auto& p : players)
	{
		am_color_t color;

		if (not p.ingame() or not p.mo or p.spectator)
			continue;

		if (camera->player
			and not netdemo.isInPlayback()
			and not demoplayback
			and not camera->player->spectator
			and
			(
				(G_IsFFAGame() and &p != camera->player) or
				(G_IsTeamGame() and p.userinfo.team != camera->player->userinfo.team)
			)
		)
		{
			continue;
		}

		if (p.powers[pw_invisibility])
		{
			color = gameinfo.currentAutomapColors.AlmostBackground;
		}
		else if (demoplayback)
		{
			const argb_t* palette = V_GetDefaultPalette()->colors;

			switch (p.id)
			{
			case 1:
				color = AM_GetColorFromString(palette, "00 FF 00");
				break;
			case 2:
				color = AM_GetColorFromString(palette, "60 60 B0");
				break;
			case 3:
				color = AM_GetColorFromString(palette, "B0 B0 30");
				break;
			case 4:
				color = AM_GetColorFromString(palette, "C0 00 00");
				break;
			default:
				break;
			}
		}
		else
		{
			color.rgb = CL_GetPlayerColor(p);
			color.index = V_BestColor(V_GetDefaultPalette()->basecolors, color.rgb);
		}

		mpoint_t pt;

		fixed_t moangle;
		fixed_t mox;
		fixed_t moy;

		if (oi.enabled() and not paused)
		{
			moangle = p.mo->prevangle + FixedMul(p.mo->angle - p.mo->prevangle, render_lerp_amount);
			mox = p.mo->prevx + FixedMul(p.mo->x - p.mo->prevx, render_lerp_amount);
			moy = p.mo->prevy + FixedMul(p.mo->y - p.mo->prevy, render_lerp_amount);
		}
		else
		{
			moangle = p.mo->angle;
			mox = p.mo->x;
			moy = p.mo->y;
		}

		M_SetVec2Fixed64(&pt, FIXED2FIXED64(mox), FIXED2FIXED64(moy));

		angle = moangle;

		if (am_rotate)
		{
			AM_rotatePoint(pt);
			angle -= cangle - ANG90;
		}

		AM_drawLineCharacter(gameinfo.mapArrow, INT2FIXED64(16), angle, color, pt.x, pt.y);
	}
}

void AM_drawFreecams()
{
	if (not CL_FreecamAllowSpy())
		return;

	const AActor* camera = CL_GetDisplayCamera();
	OInterpolation& oi = OInterpolation::getInstance();
	const argb_t* palette = V_GetDefaultPalette()->colors;
	const am_color_t fcam_color = AM_GetColorFromString(palette, "FF FF FF");

	for (auto& f : freecams)
	{
		mpoint_t pt;

		angle_t angle;
		fixed_t cangle;
		fixed_t moangle;
		fixed_t mox;
		fixed_t moy;

		if (oi.enabled())
		{
			moangle = f.mo->prevangle + FixedMul(f.mo->angle - f.mo->prevangle, render_lerp_amount);
			mox = f.mo->prevx + FixedMul(f.mo->x - f.mo->prevx, render_lerp_amount);
			moy = f.mo->prevy + FixedMul(f.mo->y - f.mo->prevy, render_lerp_amount);
			cangle = camera->prevangle +
			         FixedMul(camera->angle - camera->prevangle, render_lerp_amount);
		}
		else
		{
			moangle = f.mo->angle;
			mox = f.mo->x;
			moy = f.mo->y;
			cangle = camera->angle;
		}

		M_SetVec2Fixed64(&pt, FIXED2FIXED64(mox), FIXED2FIXED64(moy));

		angle = moangle;

		if (am_rotate)
		{
			AM_rotatePoint(pt);
			angle -= cangle - ANG90;
		}

		AM_drawLineCharacter(gameinfo.mapArrow, INT2FIXED64(8), angle, fcam_color, pt.x, pt.y);
	}
}

bool AM_actorIsKey(const AActor* t)
{
	if (t->sprite == SPR_BKEY || t->sprite == SPR_YKEY || t->sprite == SPR_RKEY ||
	    t->sprite == SPR_BSKU || t->sprite == SPR_YSKU || t->sprite == SPR_RSKU)
	{
		return true;
	}

	return false;
}

am_color_t AM_getKeyColor(const AActor *t)
{
	am_color_t color = gameinfo.currentAutomapColors.ThingColor;
	const argb_t* palette = V_GetDefaultPalette()->colors;

	if (t->sprite == SPR_BKEY || t->sprite == SPR_BSKU)
		color = AM_GetColorFromString(palette, "blue");
	if (t->sprite == SPR_YKEY || t->sprite == SPR_YSKU)
		color = AM_GetColorFromString(palette, "yellow");
	if (t->sprite == SPR_RKEY || t->sprite == SPR_RSKU)
		color = AM_GetColorFromString(palette, "red");

	return color;
}

void AM_drawEasyKey(const AActor* t)
{
	if (AM_actorIsKey(t))
	{
		mpoint_t p;
		M_SetVec2Fixed64(&p, FIXED2FIXED64(t->x), FIXED2FIXED64(t->y));

		const am_color_t key_color = AM_getKeyColor(t);

		AM_drawLineCharacter(gameinfo.easyKey, FIXED2FIXED64(t->radius), 0, key_color, p.x, p.y);
	}
}

void AM_drawHordeBoss(const AActor* t)
{
	OInterpolation& oi = OInterpolation::getInstance();

	if (t->oflags & MFO_ISHORDEBOSS && t->health > 0)
	{
		fixed_t thingx;
		fixed_t thingy;

		if (oi.enabled() and not paused)
		{
			thingx = t->prevx + FixedMul(t->x - t->prevx, render_lerp_amount);
			thingy = t->prevy + FixedMul(t->y - t->prevy, render_lerp_amount);
		}
		else
		{
			thingx = t->x;
			thingy = t->y;
		}

		mpoint_t p;
		M_SetVec2Fixed64(&p, FIXED2FIXED64(thingx), FIXED2FIXED64(thingy));
		if (am_rotate)
			AM_rotatePoint(p);

		const palette_t* palette = V_GetDefaultPalette();
		am_color_t gold = AM_GetColorFromString(palette->colors, "light goldenrod yellow");
		auto r = gold.rgb.getr();
		auto g = gold.rgb.getg();
		auto b = gold.rgb.getb();
		float rdif = (255 - r) / 30;
		float gdif = (0 - g) / 30;
		float bdif = (0 - b) / 30;

		if (bossglow < 20)
		{
			r += static_cast<int>(rdif) * bossglow;
			g += static_cast<int>(gdif) * bossglow;
			b += static_cast<int>(bdif) * bossglow;
		}
		else if (bossglow < 40)
		{
			r += static_cast<int>(rdif) * (40 - bossglow);
			g += static_cast<int>(gdif) * (40 - bossglow);
			b += static_cast<int>(bdif) * (40 - bossglow);
		}

		AM_drawLineCharacter(hordeboss_guy, FIXED2FIXED64(t->radius), 0, AM_BestColor(palette->basecolors, r, g, b),
		                     p.x, p.y);
	}
}

void AM_drawCheatThing(const AActor* t)
{
	OInterpolation& oi = OInterpolation::getInstance();

	mpoint_t p;

	fixed_t thingx;
	fixed_t thingy;

	fixed_t tangle;

	if (oi.enabled() and not paused)
	{
		thingx = t->prevx + FixedMul(t->x - t->prevx, render_lerp_amount);
		thingy = t->prevy + FixedMul(t->y - t->prevy, render_lerp_amount);
		tangle = t->prevangle + FixedMul(t->angle - t->prevangle, render_lerp_amount);
	}
	else
	{
		thingx = t->x;
		thingy = t->y;
		tangle = t->angle;
	}

	M_SetVec2Fixed64(&p, FIXED2FIXED64(thingx), FIXED2FIXED64(thingy));
	angle_t rotate_angle = 0;
	angle_t triangle_angle = tangle;

	const fixed64_t radius = FIXED2FIXED64(t->radius);

	if (am_rotate)
	{
		AM_rotatePoint(p);
		const AActor* camera = CL_GetDisplayCamera();

		fixed_t conangle;

		if (oi.enabled())
		{
			conangle = camera->prevangle + FixedMul(camera->angle - camera->prevangle, render_lerp_amount);
		}
		else
		{
			conangle = camera->angle;
		}

		rotate_angle = ANG90 - conangle;
		triangle_angle += rotate_angle;
	}

	if (AM_actorIsKey(t))
	{
		if (!G_GetCurrentSkill().easy_key)
		{
			const am_color_t key_color = AM_getKeyColor(t);

			AM_drawLineCharacter(gameinfo.cheatKey, radius, 0, key_color, p.x, p.y);
		}
	}
	else
	{
		am_color_t color = gameinfo.currentAutomapColors.ThingColor;

		AM_drawLineCharacter(thintriangle_guy, radius, triangle_angle, color, p.x, p.y);

		if (t->flags & MF_MISSILE)
		{
			color = gameinfo.currentAutomapColors.ThingColor_Projectile;
		}
		else if (t->flags & MF_SPECIAL)
		{
			if (t->flags & MF_COUNTITEM)
				color = gameinfo.currentAutomapColors.ThingColor_CountItem;
			else
				color = gameinfo.currentAutomapColors.ThingColor_Item;
		}
		else if (t->flags & MF_SOLID && t->flags & MF_SHOOTABLE)
		{
			if (t->flags & MF_FRIEND)
				color = gameinfo.currentAutomapColors.ThingColor_Friend;
			else if (t->flags & MF_COUNTKILL)
				color = gameinfo.currentAutomapColors.ThingColor_Monster;
			else
				color = gameinfo.currentAutomapColors.ThingColor_NoCountMonster;
		}

		AM_drawLineCharacter(thinrectangle_guy, radius, rotate_angle, color, p.x, p.y);
	}

	if (netdebug_automap and V_FontsReady())
	{
		// Because gametic is incremented before the renderer runs.
		const int mostRecentGametic = gametic - 1;
		const OFont* font = V_GetHudFontSized(16);
		screen->DrawFontText(font,
		                     CR_GREY,
		                     CXMTOF(p.x - radius),
		                     CYMTOF(p.y + radius) - font->getHeight(),
		                     fmt::sprintf("%d%s", t->netid,
		                                  t->updatedDuringLocalTic == mostRecentGametic ? "!" : "").c_str());
	}
}

void AM_drawThings()
{
	for (const sector_t& sector : R_GetSectors())
	{
		const AActor* t = sector.thinglist;
		while (t)
		{
			if (G_IsHordeMode())
				AM_drawHordeBoss(t);
			if (G_GetCurrentSkill().easy_key)
				AM_drawEasyKey(t);
			if (am_cheating == 2)
				AM_drawCheatThing(t);
			t = t->snext;
		}
	}
}

void AM_drawMarks()
{
	for (int i = 0; i < AM_NUMMARKPOINTS; i++)
	{
		if (markpoints[i].x != -1)
		{
			mpoint_t pt;
			pt.x = markpoints[i].x;
			pt.y = markpoints[i].y;

			if (am_rotate)
				AM_rotatePoint(pt);

			const int fx = CXMTOF(pt.x);
			const int fy = CYMTOF(pt.y) - 3;

			//      w = LESHORT(marknums[i]->width);
			//      h = LESHORT(marknums[i]->height);
			static constexpr int w = 5; // because something's wrong with the wad, i guess
			static constexpr int h = 6; // because something's wrong with the wad, i guess

			if (fx >= f.x && fx <= f_w - w && fy >= f.y && fy <= f_h - h)
				screen->DrawTextureCleanNoMove(marknums[i], fx, fy);
		}
	}
}

void AM_drawCrosshair(am_color_t color)
{
	// Don't draw on top of the player arrow
	if (am_followplayer || minimapactive)
		return;

	// single point for now
	if (I_GetPrimarySurface()->getBitsPerPixel() == 8)
		PUTDOT_THICK(f_w / 2, (f_h + 1) / 2, color.index);
	else
		PUTDOT_THICK(f_w / 2, (f_h + 1) / 2, color.rgb);
}

namespace
{

//
// AM_authorLine
//
// The author as it appears on the automap.
// Strips any prefix before displaying.
//
std::string AM_authorLine()
{
	return TEXTCOLOR_RED "Author:" TEXTCOLOR_NORMAL " " +
	       G_StripAuthorPrefix(level.author);
}

//
// AM_TextFont
//
// The face the automap draws its text with, at the same clean scale AM_Drawer
// uses. The font bakes its scale into its glyphs, so every measurement taken
// from it is already in real pixels.
//
const OFont* AM_TextFont()
{
	return V_GetHudFontSized(8 * std::min(CleanXfac, CleanYfac));
}

//
// Draws a line of automap text with the automap's font.
//
void AM_drawText(int color, int x, int y, const char* line)
{
	screen->DrawFontText(AM_TextFont(), color, x, y, line);
}

//
// Resting position of a line of automap text, matching the map name's column.
//
int AM_textRestX(const std::string& line, int surface_width)
{
	if (!AM_OverlayAutomapVisible())
		return 0;

	return surface_width - AM_TextFont()->getTextWidth(line.c_str());
}

//
// Draws a line of automap text at the given translucency.
//
// The translucent drawers read their blend straight off
// hud_transparency, the same way the toasts fade themselves out.
//
void AM_drawTextLuc(int color, int x, int y, const std::string& line, float alpha)
{
	if (alpha <= 0.0f)
		return;

	const float oldtrans = ::hud_transparency;
	::hud_transparency.ForceSet(alpha);

	screen->DrawFontText(AM_TextFont(), color, x, y, line.c_str(), false);

	::hud_transparency.ForceSet(oldtrans);
}

struct amchar_t
{
	char c;
	int color;
};

std::vector<amchar_t> AM_explodeLine(const std::string& line, int basecolor)
{
	std::vector<amchar_t> chars;
	int color = basecolor;

	for (size_t i = 0; i < line.length(); i++)
	{
		if (line[i] == TEXTCOLOR_ESCAPE && i + 1 < line.length())
		{
			const int newcolor = V_GetTextColor(line.substr(i, 2));
			if (newcolor != -1)
				color = newcolor;
			i++;
			continue;
		}

		chars.push_back({.c = line[i], .color = color});
	}

	return chars;
}

// Width of a character in the automap font, matching what AM_drawText advances
// by (including spaces).
int AM_charWidth(char c)
{
	return AM_TextFont()->getTextWidth(c);
}

int AM_lineWidth(const std::vector<amchar_t>& chars)
{
	int width = 0;
	for (const amchar_t& ch : chars)
		width += AM_charWidth(ch.c);

	return width;
}

//
// AM_assembleLine
//
// Puts the first so many characters of a line back together, with the color
// escapes the teletype needs to have typed out along the way.
//
std::string AM_assembleLine(const std::vector<amchar_t>& chars, size_t count)
{
	std::string result;
	int state = -1;

	for (size_t i = 0; i < count && i < chars.size(); i++)
	{
		if (chars[i].color != state)
		{
			state = chars[i].color;
			result += TextColorFromRange(static_cast<EColorRange>(state));
		}

		result += chars[i].c;
	}

	return result;
}

//
// AM_drawClipped
//
// Draws as much of a line as fits between two edges, given where its first
// character would sit.
//
// Characters falling outside are dropped whole rather than clipped.
//
void AM_drawClipped(const std::vector<amchar_t>& chars, int color, int x, int y,
                           int clipleft, int clipright)
{
	std::string display;
	int state = -1;
	int drawx = 0;
	int pos = x;

	for (const amchar_t& ch : chars)
	{
		const int charwidth = AM_charWidth(ch.c);

		if (pos >= clipleft && pos + charwidth <= clipright)
		{
			if (display.empty())
				drawx = pos;

			if (ch.color != state)
			{
				state = ch.color;
				display += TextColorFromRange(static_cast<EColorRange>(ch.color));
			}

			display += ch.c;
		}
		else if (!display.empty())
		{
			// Past the far edge, so nothing after this fits either.
			break;
		}

		pos += charwidth;
	}

	if (!display.empty())
		AM_drawText(color, drawx, y, display.c_str());
}

//
// AM_drawMapNameLine
//
// Draws the map name in the animation mode that was selected.
//
void AM_drawMapNameLine(const std::string& mapline, int mapcolor, int y,
                               int surface_width)
{
	const bool animated =
	    am_showauthor == AM_AUTHOR_FADE || am_showauthor == AM_AUTHOR_MARQUEE ||
	    am_showauthor == AM_AUTHOR_TELETYPE;

	if (!animated || level.author.empty())
	{
		AM_drawText(mapcolor, AM_textRestX(mapline, surface_width), y, mapline.c_str());
		return;
	}

	const std::string authorline = AM_authorLine();
	const bool marquee = am_showauthor == AM_AUTHOR_MARQUEE;
	const bool teletype = am_showauthor == AM_AUTHOR_TELETYPE;

	std::vector<amchar_t> mapchars;
	std::vector<amchar_t> authorchars;
	int region = 0;
	int toauthor = AM_AUTHORFADE;
	int tomap = AM_AUTHORFADE;

	if (marquee || teletype)
	{
		mapchars = AM_explodeLine(mapline, mapcolor);
		authorchars = AM_explodeLine(authorline, CR_GREY);
	}

	if (marquee)
	{
		// The marquee runs in the width of the longer line plus a blank, so that
		// whichever line is showing, the next one starts arriving from the same
		// place.
		region =
		    std::max(AM_lineWidth(mapchars), AM_lineWidth(authorchars)) + AM_charWidth(' ');

		// Both directions carry a line the width of that same space.
		toauthor = tomap = std::max(1, region / AM_AUTHORSCROLLPX);
	}
	else if (teletype)
	{
		// One line is taken back a character at a time and the other typed out,
		// so either direction is the same amount of typing.
		const int characters =
		    static_cast<int>(mapchars.size() + authorchars.size()) * AM_AUTHORTYPETICS;

		toauthor = tomap = std::max(1, characters);
	}

	const int cycle = (2 * AM_AUTHORHOLD) + toauthor + tomap;
	if (cycle <= 0)
	{
		AM_drawText(mapcolor, AM_textRestX(mapline, surface_width), y, mapline.c_str());
		return;
	}

	const int t = amclock % cycle;

	// Which line is on its way out, and how far along the handover is.
	const std::string* out = &mapline;
	const std::string* in = &authorline;
	const std::vector<amchar_t>* outchars = &mapchars;
	const std::vector<amchar_t>* inchars = &authorchars;
	int outcolor = mapcolor;
	int incolor = CR_GREY;
	double progress;

	if (t < AM_AUTHORHOLD)
	{
		AM_drawText(mapcolor, AM_textRestX(mapline, surface_width), y, mapline.c_str());
		return;
	}

	if (t >= AM_AUTHORHOLD + toauthor && t < (2 * AM_AUTHORHOLD) + toauthor)
	{
		AM_drawText(CR_GREY, AM_textRestX(authorline, surface_width), y,
		            authorline.c_str());
		return;
	}

	if (t < AM_AUTHORHOLD + toauthor)
	{
		progress = static_cast<double>(t - AM_AUTHORHOLD) / toauthor;
	}
	else
	{
		std::swap(out, in);
		std::swap(outchars, inchars);
		std::swap(outcolor, incolor);
		progress = static_cast<double>(t - ((2 * AM_AUTHORHOLD) + toauthor)) / tomap;
	}

	if (teletype)
	{
		// The outgoing line is taken back a character at a time, and once it has
		// gone the incoming one is typed out the same way.
		const auto typed = static_cast<size_t>(
		    progress * static_cast<double>(outchars->size() + inchars->size()));

		const bool typing = typed >= outchars->size();
		const std::vector<amchar_t>& line = typing ? *inchars : *outchars;
		const size_t count = typing ? typed - outchars->size() : outchars->size() - typed;

		const std::string display = AM_assembleLine(line, count);

		// Where the typing happens is the same place the line comes to rest, so
		// it works from the left edge normally and the right edge on the overlay.
		AM_drawText(typing ? incolor : outcolor, AM_textRestX(display, surface_width), y,
		            display.c_str());
		return;
	}

	if (!marquee)
	{
		// The outgoing line is gone before the incoming one starts to arrive,
		// so the two are never on the line together.
		if (progress < 0.5)
		{
			AM_drawTextLuc(outcolor, AM_textRestX(*out, surface_width), y, *out,
			               static_cast<float>(1.0 - (progress / 0.5)));
		}
		else
		{
			AM_drawTextLuc(incolor, AM_textRestX(*in, surface_width), y, *in,
			               static_cast<float>((progress - 0.5) / 0.5));
		}
		return;
	}

	// The pair is carried a steady number of pixels per tic, the incoming line
	// trailing the outgoing one by the width of the space they run in.
	const int scrolled = static_cast<int>(progress * region);
	const int width = region;

	const int outwidth = AM_lineWidth(*outchars);
	const int inwidth = AM_lineWidth(*inchars);

	int clipleft = 0;
	int clipright = 0;
	int outx = 0;
	int inx = 0;

	if (AM_OverlayAutomapVisible())
	{
		// Right aligned text travels the other way.
		clipright = surface_width;
		clipleft = surface_width - width;

		outx = clipright - outwidth + scrolled;
		inx = clipleft - inwidth + scrolled;
	}
	else
	{
		clipleft = 0;
		clipright = width;

		outx = clipleft - scrolled;
		inx = clipright - scrolled;
	}

	AM_drawClipped(*outchars, outcolor, outx, y, clipleft, clipright);
	AM_drawClipped(*inchars, incolor, inx, y, clipleft, clipright);
}

} // namespace

//
// AM_Drawer
//
void AM_Drawer()
{
	if (!AM_ClassicAutomapVisible() && !AM_OverlayAutomapVisible())
		return;

	IWindowSurface* surface = I_GetPrimarySurface();
	const int surface_width = surface->getWidth(), surface_height = surface->getHeight();

	fb = surface->getBuffer();

	minimapactive = false;

	if (AM_ClassicAutomapVisible())
	{
		f.x = f.y = 0;
		f_w = surface_width;
		f_h = ST_StatusBarY(surface_width, surface_height);
		f_p = surface->getRowStepInBytes();
		f_cs = surface->getColStepInBytes();

		AM_clearFB(gameinfo.currentAutomapColors.Background);
	}
	else if (!am_ovminimap)
	{
		f.x = R_ViewWindowX(surface_width, surface_height);
		f.y = R_ViewWindowY(surface_width, surface_height);
		f_w = R_ViewWidth(surface_width, surface_height);
		f_h = R_ViewHeight(surface_width, surface_height);
		f_p = surface->getRowStepInBytes();
		f_cs = surface->getColStepInBytes();
	}
	else
	{
		minimapactive = true;

		const int v_width = R_ViewWidth(surface_width, surface_height);
		const int v_height = R_ViewHeight(surface_width, surface_height);
		const int loc = am_ovlocation;

		int x_offset = 0;
		int y_offset = 0;

		f_w = v_width * am_ovscalesize;
		f_h = std::min(f_w, v_height);

		switch (loc)
		{
		case 1:
		case 4:
			y_offset = (v_height - f_h) / 2;
			break;
		case 2:
		case 5:
			y_offset = v_height - f_h;
			break;
		default:
			break;
		}

		if (loc >= 3)
			x_offset = v_width - f_w;

		f.x = R_ViewWindowX(surface_width, surface_height) + x_offset;
		f.y = R_ViewWindowY(surface_width, surface_height) + y_offset;
		f_p = surface->getRowStepInBytes();
		f_cs = surface->getColStepInBytes();

		if (const DCanvas* canvas = surface->getDefaultCanvas())
			canvas->Dim(f.x, f.y, f_w, f_h, am_ovbackcolor.str(), am_ovbackalpha);
	}

	if (am_followplayer || minimapactive)
	{
		AM_doFollowPlayer();
	}
	else
	{
		M_ZeroVec2Fixed64(&m_paninc);

		// pan according to the direction
		if (Actions[ACTION_AUTOMAP_PANLEFT])
			m_paninc.x = -FTOM(F_PANINC);
		if (Actions[ACTION_AUTOMAP_PANRIGHT])
			m_paninc.x = FTOM(F_PANINC);
		if (Actions[ACTION_AUTOMAP_PANUP])
			m_paninc.y = FTOM(F_PANINC);
		if (Actions[ACTION_AUTOMAP_PANDOWN])
			m_paninc.y = -FTOM(F_PANINC);
	}

	// Change the zoom if necessary
	if (ftom_zoommul != FRACUNIT64 || Actions[ACTION_AUTOMAP_ZOOMIN] ||
	    Actions[ACTION_AUTOMAP_ZOOMOUT])
		AM_changeWindowScale();

	// Change x,y location
	if (m_paninc.x || m_paninc.y)
		AM_changeWindowLoc();

	AM_activateNewScale();

	if (grid)
		AM_drawGrid(gameinfo.currentAutomapColors.GridColor);

	AM_drawWalls();
	AM_drawPlayers();
	AM_drawFreecams();

	if (G_IsHordeMode() || G_GetCurrentSkill().easy_key || (am_cheating == 2))
		AM_drawThings();

	AM_drawCrosshair(gameinfo.currentAutomapColors.XHairColor);

	AM_drawMarks();

	if (not (viewactive and am_overlay < 2) and V_FontsReady())
	{
		std::string line;
		const int time = level.time / TICRATE;

		// Same clean scale the bitmap path drew at. The font bakes its scale
		// into its glyphs, so its metrics are already in real pixels and the
		// old external CleanXfac multiply is gone from every measurement here.
		const OFont* font = V_GetHudFontSized(8 * std::min(CleanXfac, CleanYfac));

		const int text_height = font->getHeight() + CleanYfac;
		const int OV_Y = surface_height - (surface_height * 32 / 200);

		const bool showauthor = am_showauthor != AM_AUTHOR_OFF && !level.author.empty();
		const int authorline = (showauthor && am_showauthor == AM_AUTHOR_STATIC) ? 1 : 0;

		if (G_IsCoopGame())
		{
			if (am_showmonsters)
			{
				if (G_IsHordeMode())
				{
					line = fmt::sprintf(TEXTCOLOR_RED "MONSTERS:" TEXTCOLOR_NORMAL " %d",
				        level.killed_monsters);
				}
				else
				{
					line = fmt::sprintf(TEXTCOLOR_RED "MONSTERS:" TEXTCOLOR_NORMAL " %d / %d",
				        level.killed_monsters,
				        (level.total_monsters + level.respawned_monsters));
				}

				int x, y;
				const int text_width = font->getTextWidth(line.c_str());

				if (AM_OverlayAutomapVisible())
				{
					x = surface_width - text_width;
					y = OV_Y - (text_height * (AM_OVLINE_MONSTERS + authorline)) + 1;
					if (G_IsHordeMode())
					{
						y -= text_height * 2;
					}
				}
				else
				{
					x = 0;
					y = OV_Y - (text_height * (AM_LINE_MONSTERS + authorline)) + 1;
				}

				screen->DrawFontText(font, CR_GREY, x, y, line.c_str());
			}

			if (am_showitems && !G_IsHordeMode())
			{
				line = fmt::sprintf(TEXTCOLOR_RED "ITEMS:" TEXTCOLOR_NORMAL " %d / %d",
				                    level.found_items,
				                    level.total_items);

				int x, y;
				const int text_width = font->getTextWidth(line.c_str());

				if (AM_OverlayAutomapVisible())
				{
					x = surface_width - text_width;
					y = OV_Y - (text_height * (AM_OVLINE_ITEMS + authorline)) + 1;
				}
				else
				{
					x = 0;
					y = OV_Y - (text_height * (AM_LINE_ITEMS + authorline)) + 1;
				}

				screen->DrawFontText(font, CR_GREY, x, y, line.c_str());
			}

			if (am_showsecrets && !G_IsHordeMode())
			{
				line = fmt::sprintf(TEXTCOLOR_RED "SECRETS:" TEXTCOLOR_NORMAL " %d / %d",
				                    level.found_secrets, level.total_secrets);
				int x, y;
				const int text_width = font->getTextWidth(line.c_str());

				if (AM_OverlayAutomapVisible())
				{
					x = surface_width - text_width;
					y = OV_Y - (text_height * (AM_OVLINE_SECRETS + authorline)) + 1;
				}
				else
				{
					x = surface_width - text_width;
					y = OV_Y - (text_height * (AM_LINE_SECRETS + authorline)) + 1;
				}

				screen->DrawFontText(font, CR_GREY, x, y, line.c_str());
			}
		}

		if (am_classicmapstring)
		{
			int firstmap;
			int mapoffset = 1;
			switch (gamemission)
			{
			case doom2:
			case commercial_freedoom:
			case commercial_hacx:
				firstmap = GStrings.toIndex(HUSTR_1);
				break;
			case pack_plut:
				firstmap = GStrings.toIndex(PHUSTR_1);
				break;
			case pack_tnt:
				firstmap = GStrings.toIndex(THUSTR_1);
				break;
			default:
				firstmap = GStrings.toIndex(HUSTR_E1M1);
				mapoffset = level.cluster; // Episodes skip map numbers.
				break;
			}

			line = GStrings.getIndex(firstmap + level.levelnum - mapoffset);

			int y = OV_Y - (text_height * AM_LINE_MAPNAME) + 1;
			if (AM_OverlayAutomapVisible() && G_IsHordeMode())
			{
				y -= text_height * 3;
			}

			AM_drawMapNameLine(line, CR_RED, y, surface_width);
		}
		else
		{
			if (level.clearlabel)
			{
				line.clear();
			}
			else
			{
				line = TEXTCOLOR_RED;

				// use user provided label if one exists
				if (!level.label.empty())
				{
					line += level.label + ": " + TEXTCOLOR_NORMAL;
				}
				else
				{
					for (int i = 0; i < 8 && level.mapname[i]; i++)
						line += level.mapname[i];
					line += ":" TEXTCOLOR_NORMAL " ";
				}
			}

			line += level.level_name;

			int y = OV_Y - (text_height * AM_LINE_MAPNAME) + 1;
			if (AM_OverlayAutomapVisible() && G_IsHordeMode())
			{
				y -= text_height * 3;
			}

			AM_drawMapNameLine(line, CR_GREY, y, surface_width);
		}

		if (showauthor && am_showauthor == AM_AUTHOR_STATIC)
		{
			const std::string authorline = AM_authorLine();

			int y = OV_Y - (text_height * AM_LINE_AUTHOR) + 1;
			if (AM_OverlayAutomapVisible() && G_IsHordeMode())
			{
				y -= text_height * 3;
			}

			AM_drawText(CR_GREY, AM_textRestX(authorline, surface_width), y,
			            authorline.c_str());
		}

		if (am_showtime)
		{
			line = fmt::sprintf(" %02d:%02d:%02d", time / 3600, (time % 3600) / 60, time % 60); // Time

			int x, y;
			const int text_width = font->getTextWidth(line.c_str());

			if (AM_OverlayAutomapVisible())
			{
				x = surface_width - text_width;
				y = OV_Y - (text_height * (AM_OVLINE_TIME + authorline)) + 1;
			}
			else
			{
				x = surface_width - text_width;
				y = OV_Y - (text_height * AM_LINE_TIME) + 1;
			}
			if (G_IsHordeMode())
			{
				y -= text_height * 3;
			}

			screen->DrawFontText(font, CR_GREY, x, y, line.c_str());
		}
	}
}
