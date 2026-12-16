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
//		The actual span/column drawing functions.
//		Here find the main potential for optimization,
//		 e.g. inline assembly, different algorithms.
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include <assert.h>
#include <cmath>
#include <algorithm>
#include <map>
#include <tuple>

#include "i_sdl.h"
#include "r_intrin.h"

#include "z_zone.h"
#include "w_wad.h"
#include "r_local.h"
#include "i_video.h"
#include "v_video.h"

#include "gi.h"
#include "v_text.h"
#include "st_stuff.h"
#include "g_gametype.h"

#undef RANGECHECK

EXTERN_CVAR(r_forceenemycolor)
EXTERN_CVAR(r_forceteamcolor)
EXTERN_CVAR(r_enemycolor)
EXTERN_CVAR(r_teamcolor)

// status bar height at bottom of screen
// [RH] status bar position at bottom of screen
extern	int		ST_Y;

extern IWindowSurface* screenblocks_surface;
extern IWindowSurface* scaled_screenblocks_surface;

//
// All drawing to the view buffer is accomplished in this file.
// The other refresh files only know about ccordinates,
//	not the architecture of the frame buffer.
// Conveniently, the frame buffer is a linear one,
//	and we need only the base address,
//	and the total size == width*height*depth/8.,
//

extern "C" {
drawcolumn_t dcol;
drawspan_t dspan;
}

byte*			viewimage;

extern "C" {
int 			viewwidth;
int 			viewheight;
}

int 			scaledviewwidth;
int 			viewwindowx;
int 			viewwindowy;

// [RH] Pointers to the different column drawers.
//		These get changed depending on the current
//		screen depth.
void (*R_DrawColumn)(void);
void (*R_DrawFuzzColumn)(void);
void (*R_DrawTranslucentColumn)(void);
void (*R_DrawTranslatedColumn)(void);
void (*R_DrawTlatedLucentColumn)(void);
void (*R_DrawSkyForegroundColumn)(void);
void (*R_DrawSpan)(void);
void (*R_DrawTranslucentSpan)(void);
void (*R_DrawSlopeSpan)(void);
void (*R_DrawTranslucentSlopeSpan)(void);
void (*R_FillColumn)(void);
void (*R_FillSpan)(void);
void (*R_FillTranslucentSpan)(void);

// Possibly vectorized functions:
void (*R_DrawSpanD)(void);
void (*R_DrawSlopeSpanD)(void);
void (*r_dimpatchD)(IWindowSurface* surface, argb_t color, int alpha, int x1, int y1, int w, int h);

// ============================================================================
//
// Fuzz Table
//
// Framebuffer postprocessing.
// Creates a fuzzy image by copying pixels from adjacent ones to left and right.
// Used with an all black colormap, this could create the SHADOW effect,
// i.e. spectres and invisible players.
//
// ============================================================================

class FuzzTable
{
public:
	FuzzTable() : pos(0) { }

	forceinline void incrementRow()
	{
		pos = (pos + 1) % FuzzTable::size;
	}

	forceinline void incrementColumn()
	{
		pos = (pos + 3) % FuzzTable::size;
	}

	forceinline int getValue() const
	{
		// [SL] quickly convert the table value (-1 or 1) into (-pitch or pitch).
		// [AM] Replaced with a multiply that returns accurate results.  Hopefully
		//      we can find a way to improve upon an imul someday.
		const int pitch = R_GetRenderingSurface()->getPitchInPixels();
		const int value = table[pos];
		return pitch * value;
	}

private:
	static constexpr size_t size = 64;
	static const int table[FuzzTable::size];
	int pos;
};

constexpr int FuzzTable::table[FuzzTable::size] = {
		1,-1, 1,-1, 1, 1,-1, 1,
		1,-1, 1, 1, 1,-1, 1, 1,
		1,-1,-1,-1,-1, 1,-1,-1,
		1, 1, 1, 1,-1, 1,-1, 1,
		1,-1,-1, 1, 1,-1,-1,-1,
	   -1, 1, 1, 1, 1,-1, 1, 1,
	   -1, 1, 1, 1,-1, 1, 1, 1,
	   -1, 1, 1,-1, 1, 1,-1, 1 };


static FuzzTable fuzztable;

// ============================================================================
//
// Translucency Table
//
// ============================================================================

/*
[RH] This translucency algorithm is based on DOSDoom 0.65's, but uses
a 32k RGB table instead of an 8k one. At least on my machine, it's
slightly faster (probably because it uses only one shift instead of
two), and it looks considerably less green at the ends of the
translucency range. The extra size doesn't appear to be an issue.

The following note is from DOSDoom 0.65:

New translucency algorithm, by Erik Sandberg:

Basically, we compute the red, green and blue values for each pixel, and
then use a RGB table to check which one of the palette colours that best
represents those RGB values. The RGB table is 8k big, with 4 R-bits,
5 G-bits and 4 B-bits. A 4k table gives a bit too bad precision, and a 32k
table takes up more memory and results in more cache misses, so an 8k
table seemed to be quite ultimate.

The computation of the RGB for each pixel is accelerated by using two
1k tables for each translucency level.
The xth element of one of these tables contains the r, g and b values for
the colour x, weighted for the current translucency level (for example,
the weighted rgb values for background colour at 75% translucency are 1/4
of the original rgb values). The rgb values are stored as three
low-precision fixed point values, packed into one long per colour:
Bit 0-4:   Frac part of blue  (5 bits)
Bit 5-8:   Int  part of blue  (4 bits)
Bit 9-13:  Frac part of red   (5 bits)
Bit 14-17: Int  part of red   (4 bits)
Bit 18-22: Frac part of green (5 bits)
Bit 23-27: Int  part of green (5 bits)
Bit 28-31: All zeros          (4 bits)

The point of this format is that the two colours now can be added, and
then be converted to a RGB table index very easily: First, we just set
all the frac bits and the four upper zero bits to 1. It's now possible
to get the RGB table index by anding the current value >> 5 with the
current value >> 19. When asm-optimised, this should be the fastest
algorithm that uses RGB tables.
*/


// ============================================================================
//
// Indexed-color Translation Table
//
// Used to draw player sprites with the green colorramp mapped to others.
// Could be used with different translation tables, e.g. the lighter colored
// version of the BaronOfHell, the HellKnight, uses identical sprites, kinda
// brightened up.
//
// ============================================================================

argb_t translationRGB[MAXPLAYERS+1][16];
struct alignas(256) TranslationTables {
	// 1 player setup menu + 255 players + 3 classic translations
    std::array<byte, 256 * static_cast<size_t>(1 + MAXPLAYERS + 3)> data;
};
static std::unique_ptr<TranslationTables> translationtablesmem = nullptr;

// The colors each text color runs between, brightest first.
// Kept as bytes rather than argb_t because argb_t's channel
// order is only settled at runtime.
namespace
{
struct fontcolor_t
{
	int                    color;
	std::array<uint8_t, 3> bright;
	std::array<uint8_t, 3> dark;
};

// NOLINTBEGIN(readability-magic-numbers)
constexpr auto fontcolors = std::to_array<fontcolor_t>({
	{.color = CR_BRICK,     .bright = {0xFF, 0xB8, 0xB8}, .dark = {0x47, 0x00, 0x00}},
	{.color = CR_TAN,       .bright = {0xFF, 0xEB, 0xDF}, .dark = {0x33, 0x2B, 0x13}},
	{.color = CR_GRAY,      .bright = {0xEF, 0xEF, 0xEF}, .dark = {0x27, 0x27, 0x27}},
	{.color = CR_GREEN,     .bright = {0x77, 0xFF, 0x6F}, .dark = {0x0B, 0x17, 0x07}},
	{.color = CR_BROWN,     .bright = {0xBF, 0xA7, 0x8F}, .dark = {0x53, 0x3F, 0x2F}},
	{.color = CR_GOLD,      .bright = {0xFF, 0xFF, 0x73}, .dark = {0x73, 0x2B, 0x00}},
	{.color = CR_RED,       .bright = {0xFF, 0x00, 0x00}, .dark = {0x3F, 0x00, 0x00}},
	{.color = CR_BLUE,      .bright = {0x00, 0x00, 0xFF}, .dark = {0x00, 0x00, 0x27}},
	{.color = CR_ORANGE,    .bright = {0xFF, 0x80, 0x00}, .dark = {0x20, 0x00, 0x00}},
	{.color = CR_WHITE,     .bright = {0xFF, 0xFF, 0xFF}, .dark = {0x24, 0x24, 0x24}},
	{.color = CR_YELLOW,    .bright = {0xFC, 0xD0, 0x43}, .dark = {0x27, 0x27, 0x27}},
	{.color = CR_BLACK,     .bright = {0x50, 0x50, 0x50}, .dark = {0x13, 0x13, 0x13}},
	{.color = CR_LIGHTBLUE, .bright = {0xB4, 0xB4, 0xFF}, .dark = {0x00, 0x00, 0x73}},
	{.color = CR_CREAM,     .bright = {0xFF, 0xD7, 0xBB}, .dark = {0xCF, 0x83, 0x53}},
	{.color = CR_OLIVE,     .bright = {0x7B, 0x7F, 0x50}, .dark = {0x2F, 0x37, 0x1F}},
	{.color = CR_DARKGREEN, .bright = {0x43, 0x93, 0x37}, .dark = {0x0B, 0x17, 0x07}},
	{.color = CR_DARKRED,   .bright = {0xAF, 0x2B, 0x2B}, .dark = {0x2B, 0x00, 0x00}},
	{.color = CR_DARKBROWN, .bright = {0xA3, 0x6B, 0x3F}, .dark = {0x1F, 0x17, 0x0B}},
	{.color = CR_PURPLE,    .bright = {0xCF, 0x00, 0xCF}, .dark = {0x23, 0x00, 0x23}},
	{.color = CR_DARKGRAY,  .bright = {0x8B, 0x8B, 0x8B}, .dark = {0x23, 0x23, 0x23}},
	{.color = CR_CYAN,      .bright = {0x00, 0xF0, 0xF0}, .dark = {0x00, 0x1F, 0x1F}},
});
// NOLINTEND(readability-magic-numbers)

// every text color but CR_UNTRANSLATED
static_assert(fontcolors.size() == NUM_TEXT_COLORS - 1);
} // namespace

bool R_GetFontColorRange(int color, argb_t& bright, argb_t& dark)
{
	for (const fontcolor_t& fc : fontcolors)
	{
		if (fc.color != color)
			continue;

		bright = argb_t(fc.bright[0], fc.bright[1], fc.bright[2]);
		dark = argb_t(fc.dark[0], fc.dark[1], fc.dark[2]);
		return true;
	}

	return false;
}

/**
 * @brief Apply a soft light filter using Pegtop's formula.
 *
 * @see https://en.wikipedia.org/wiki/Blend_modes#Soft_Light
 *
 * @param bot Bottom channel value.
 * @param top Top channel value.
 * @return Filtered value.
*/
static byte SoftLight(const byte bot, const byte top)
{
	const float a = bot / 255.f;
	const float b = top / 255.f;
	const float res = (1.f - 2.f * b) * pow(a, 2.f) + (2.f * b * a);
	return res * 255;
}

void R_RebuildPlayerGreenTintTables(int player)
{
	argb_t gtop(0x62, 0xff, 0x5c);
	for (size_t i = 0; i < ARRAY_LENGTH(::greentable[player]); i++)
	{
		argb_t bot = argb_t();
		if (i > 0x70 && i < 0x80)
		{
			bot = translationRGB[player][i - 0x70];
		}
		else
		{
			bot = V_GetDefaultPalette()->basecolors[i];
		}

		const argb_t mul(SoftLight(bot.getr(), gtop.getr()),
		                 SoftLight(bot.getg(), gtop.getg()),
		                 SoftLight(bot.getb(), gtop.getb()));

		::greentable[player][i] = V_BestColor(V_GetDefaultPalette()->basecolors, mul);
	}
}

void R_RebuildPlayerRedTintTables(int player)
{
	argb_t rtop(0xff, 0x28, 0x28);
	for (size_t i = 0; i < ARRAY_LENGTH(::redtable[player]); i++)
	{
		argb_t bot = argb_t();
		if (i > 0x70 && i < 0x80)
		{
			bot = translationRGB[player][i - 0x70];
		}
		else
		{
			bot = V_GetDefaultPalette()->basecolors[i];
		}

		const argb_t mul(SoftLight(bot.getr(), rtop.getr()),
		                 SoftLight(bot.getg(), rtop.getg()),
		                 SoftLight(bot.getb(), rtop.getb()));

		::redtable[player][i] = V_BestColor(V_GetDefaultPalette()->basecolors, mul);
	}
}

//
// R_InitTranslationTables
//
// Creates the translation tables to map
//	the green color ramp to gray, brown, red.
// Assumes a given structure of the PLAYPAL.
// Could be read from a lump instead.
//
void R_InitTranslationTables()
{
    R_FreeTranslationTables();

	// Boss translation is a yellow tint.
    const argb_t ytop(0xff, 0xff, 0x73);
	for (size_t i = 0; i < ARRAY_LENGTH(::bosstable); i++)
	{
		const argb_t bot = V_GetDefaultPalette()->basecolors[i];
		const argb_t mul(SoftLight(bot.getr(), ytop.getr()),
		                 SoftLight(bot.getg(), ytop.getg()),
		                 SoftLight(bot.getb(), ytop.getb()));

		::bosstable[i] = V_BestColor(V_GetDefaultPalette()->basecolors, mul);
	}

	// Friend translation is a pink tint.
	const argb_t ptop(0xff, 0x70, 0xB9);
	for (size_t i = 0; i < ARRAY_LENGTH(::friendtable); i++)
	{
		const argb_t bot = V_GetDefaultPalette()->basecolors[i];
		const argb_t mul(SoftLight(bot.getr(), ptop.getr()),
		                 SoftLight(bot.getg(), ptop.getg()),
		                 SoftLight(bot.getb(), ptop.getb()));

		::friendtable[i] = V_BestColor(V_GetDefaultPalette()->basecolors, mul);
	}

	translationtablesmem = std::make_unique<TranslationTables>();

	// [Toke - fix13]
	// denis - cleaned this up somewhat
	// [EB] alignment now ensured by alignas on the type
	translationtables = translationtablesmem->data.data();

	// [RH] Each player now gets their own translation table
	//		(soon to be palettes). These are set up during
	//		netgame arbitration and as-needed rather than
	//		in here. We do, however load some text translation
	//		tables from our PWAD (ala BOOM).

	for (int i = 0; i < 256; i++)
		translationtables[i] = i;

	// Set up default translationRGB tables:
	const palette_t* pal = V_GetDefaultPalette();
	for (int i = 0; i < MAXPLAYERS; ++i)
	{
		for (int j = 0x70; j < 0x80; ++j)
			translationRGB[i][j - 0x70] = pal->basecolors[j];
	}

	for (int i = 1; i < MAXPLAYERS+3; i++)
		memcpy (translationtables + i*256, translationtables, 256);

	// create translation tables for dehacked patches that expect them
	for (int i = 0x70; i < 0x80; i++) {
		// map green ramp to gray, brown, red
		translationtables[i+(MAXPLAYERS+0)*256] = 0x60 + (i&0xf);
		translationtables[i+(MAXPLAYERS+1)*256] = 0x40 + (i&0xf);
		translationtables[i+(MAXPLAYERS+2)*256] = 0x20 + (i&0xf);
	}

	// Create powerup tints by grabbing each players rgb translation table
	for (int i = 0; i < MAXPLAYERS + 1; i++)
	{
		R_RebuildPlayerGreenTintTables(i);
		R_RebuildPlayerRedTintTables(i);
	}

	R_ExpireTranslations(TRANSLIFE_WAD);
	R_RebuildTranslations();
}

void R_FreeTranslationTables (void)
{
	translationtablesmem.reset();
}

// [Nes] Vanilla player translation table.
void R_BuildClassicPlayerTranslation (int player, int color)
{
	const palette_t* pal = V_GetDefaultPalette();

	const auto buildtranslation = [&](int base)
	{
		for (int i = 0x70; i < 0x80; i++)
		{
			translationtables[i + (player * 256)] = base + (i & 0xf);
			translationRGB[player][i - 0x70] = pal->basecolors[translationtables[i + (player * 256)]];
		}
	};

	switch (color)
	{
		case COLOR_GREEN:
			buildtranslation(0x70);
			break;
		case COLOR_INDIGO:
			buildtranslation(0x60);
			break;
		case COLOR_BROWN:
			buildtranslation(0x40);
			break;
		case COLOR_RED:
			buildtranslation(0x20);
			break;
		case COLOR_BLUE:
			buildtranslation(0xC0);
			break;
		case COLOR_ORANGE:
			buildtranslation(0xD0);
			break;
		default:
			break;
	}
}

void R_RebuildPlayerTintTables(int playerid)
{
	R_RebuildPlayerGreenTintTables(playerid);
	R_RebuildPlayerRedTintTables(playerid);
}

void R_CopyTranslationRGB (int fromplayer, int toplayer)
{
	for (int i = 0x70; i < 0x80; ++i)
	{
		translationRGB[toplayer][i - 0x70] = translationRGB[fromplayer][i - 0x70];
		translationtables[i+(toplayer * 256)] = translationtables[i+(fromplayer * 256)];
	}

	R_RebuildPlayerTintTables(toplayer);
}

/*
[Acts 19 quiz] Check if a specific color is being enforced on a sprite due to CVARs or gametype.
- G_IsTeamGame(): Team modes (CTF and Team DM/LMS) enforce blue, red, or green on all sprites, no exceptions.
- r_forceteamcolor 1 enforces a user-specified color on teammates in Coop/Horde, but not DM.
- r_forceenemycolor 1 enforces a user-specified color on rival players in DM, but not Coop/Horde.
- player != displayplayer_id: r_forceXXXXcolor is ignored on the display player.
- !consoleplayer().spectator: r_forceXXXXcolor is ignored on others from a spectating display player's POV.
- player != 0: r_forceXXXXcolor is ignored on the player preview in PLAYER SETUP.
*/
bool R_IsForcedColor(int player, bool forceteamcolor, bool forceenemycolor)
{
	return G_IsTeamGame() or (std::cmp_not_equal(player, cmdstate.GetDisplayPlayerId()) and not consoleplayer().spectator and
	       std::cmp_not_equal(player, nullplayer_id) and ((forceteamcolor and G_IsCoopGame()) or (forceenemycolor and G_IsFFAGame())));
}

CVAR_FUNC_IMPL(cl_customcolor)
{
	EXTERN_CVAR(cl_color)
	cl_color.ForceSet(var.cstring());
}

//
// R_GetPlayerDrawColor
//
// The color a player is drawn in, once the game mode and the r_force*color
// cvars have had their say.
// isconsoleplayer is asked because playerids are recycled between the players
// who hold them (depending on connect/disconnect during a game).
argb_t R_GetPlayerDrawColor(argb_t user_color, team_t team, bool isconsoleplayer)
{
	argb_t base_color(255, user_color.getr(), user_color.getg(), user_color.getb());
	const argb_t shade_color = base_color;

	bool teammate = false;
	if (G_IsCoopGame())
		teammate = true;
	if (G_IsFFAGame())
		teammate = false;
	if (G_IsTeamGame())
	{
		// P_AreTeammates, spelled out against a bare team rather than a player.
		teammate = not isconsoleplayer and (G_IsCoopGame() or team == consoleplayer().userinfo.team);
		base_color = GetTeamInfo(team)->Color;
	}
	if (not isconsoleplayer and not consoleplayer().spectator)
	{
		if (r_forceteamcolor and teammate)
			base_color = V_GetColorFromString(r_teamcolor);
		else if (r_forceenemycolor and not teammate)
			base_color = V_GetColorFromString(r_enemycolor);
	}

	return V_ShadePlayerColor(base_color, shade_color);
}

// Recolor a palette range towards a given color range, writing the
//		8bpp remap into table and the matching 32bpp colors into rgb, which is
//		indexed starting from rgb_base rather than from zero.
void R_BuildColorRamp(argb_t dest_color, palindex_t start, palindex_t end,
                             palindex_t* table, argb_t* rgb, palindex_t rgb_base)
{
	const palette_t* pal = V_GetDefaultPalette();

	constexpr float ramp_length = 16.0f;
	constexpr float sat_offset = 0.23f;
	constexpr float val_offset = 0.1f;
	constexpr float sat_step = 0.014375f;
	constexpr float val_step = -0.05882f;

	const fahsv_t hsv_temp = V_RGBtoHSV(dest_color);
	const float h = hsv_temp.geth();
	float s = std::max(hsv_temp.gets() - sat_offset, 0.0f);
	float v = std::min(hsv_temp.getv() + val_offset, 1.0f);

	const float scale = ramp_length / static_cast<float>(end - start + 1);
	float sdelta = sat_step * scale;
	float vdelta = val_step * scale;

	const int last = end;
	for (int i = start; i <= last; i++)
	{
		argb_t color(V_HSVtoRGB(fahsv_t(h, s, v)));
		color.seta(255);

		// Set up RGB values for 32bpp translation:
		rgb[i - rgb_base] = color;
		table[i] = V_BestColor(pal->basecolors, color);

		s += sdelta;
		if (s > 1.0f)
		{
			s = 1.0f;
			sdelta = 0.0f;
		}

		v += vdelta;
		if (v < 0.0f)
		{
			v = 0.0f;
			vdelta = 0.0f;
		}
	}
}

// [RH] Create a player's translation table based on
//		a given mid-range color.
void R_BuildPlayerTranslation(int player, argb_t dest_color, int colorpreset)
{
	if (!R_IsForcedColor(player, r_forceteamcolor, r_forceenemycolor) && colorpreset < NUMVANILLACOLOR)
	{
		return R_BuildClassicPlayerTranslation(player, colorpreset);
	}

	R_BuildColorRamp(dest_color, PLAYER_COLOR_START, PLAYER_COLOR_END,
	                 &translationtables[static_cast<ptrdiff_t>(player) * 256],
	                 translationRGB[player], PLAYER_COLOR_START);
}

void R_ClearTranslation(translationtable_t& tlate)
{
	for (size_t i = 0; i < tlate.remap.size(); i++)
		tlate.remap[i] = static_cast<palindex_t>(i);

	tlate.rgb.fill(argb_t(0, 0, 0, 0));
}

void R_BuildTranslationRamp(translationtable_t& tlate, palindex_t start, palindex_t end,
                            argb_t dest_color)
{
	R_BuildColorRamp(dest_color, start, end, tlate.remap.data(), tlate.rgb.data(), 0);
}

void R_BuildTranslationGradient(translationtable_t& tlate, const palindex_t* src, size_t count,
                                argb_t start_color, argb_t end_color)
{
	if (count == 0)
		return;

	const palette_t* pal = V_GetDefaultPalette();

	const int range = static_cast<int>(count);
	const int r_diff = end_color.getr() - start_color.getr();
	const int g_diff = end_color.getg() - start_color.getg();
	const int b_diff = end_color.getb() - start_color.getb();

	for (int step = 0; step < range; step++)
	{
		const argb_t color(start_color.getr() + ((step * r_diff) / range),
		                   start_color.getg() + ((step * g_diff) / range),
		                   start_color.getb() + ((step * b_diff) / range));

		const palindex_t index = src[step];
		tlate.rgb[index] = color;
		tlate.remap[index] = V_BestColor(pal->basecolors, color);
	}
}

void R_BuildTranslationGradient(translationtable_t& tlate, palindex_t start, palindex_t end,
                                argb_t start_color, argb_t end_color)
{
	std::array<palindex_t, 256> src{};
	const size_t count = end - start + 1;

	for (size_t i = 0; i < count; i++)
		src[i] = static_cast<palindex_t>(start + i);

	R_BuildTranslationGradient(tlate, src.data(), count, start_color, end_color);
}

//
// R_CountPatchColors
//
// Adds up how many pixels of each palette index a patch uses.
//
void R_CountPatchColors(const patch_t* patch, colorcounts_t& counts)
{
	if (patch == nullptr)
		return;

	for (int col = 0; col < patch->width(); col++)
	{
		// A need to view this as a byte buffer with an offset.
		// NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
		const auto* post = reinterpret_cast<const tallpost_t*>(
		    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
		    reinterpret_cast<const byte*>(patch) + LELONG(patch->columnofs[col]));

		while (not post->end())
		{
			const byte* data = post->data();
			for (unsigned int pixel = 0; pixel < post->length; pixel++)
				counts[data[pixel]]++;

			post = post->next();
		}
	}
}

void R_BuildTranslationLuminance(translationtable_t& tlate, const colorcounts_t& counts,
                                 argb_t bright, argb_t dark, bool stretch)
{
	const palette_t* pal = V_GetDefaultPalette();

	float darkest = stretch ? 1.0f : 0.0f;
	float brightest = 0.0f;
	for (int i = 0; i < 256; i++)
	{
		if (counts[i] == 0)
			continue;

		const float lum = V_Luminance(pal->basecolors[i]);
		if (stretch)
			darkest = std::min(darkest, lum);
		brightest = std::max(lum, brightest);
	}

	const float spread = brightest - darkest;

	const auto blend = [](uint8_t from, uint8_t to, float t) {
		const float span = static_cast<float>(to) - static_cast<float>(from);
		return static_cast<uint8_t>(std::lround(static_cast<float>(from) + (span * t)));
	};

	for (int i = 0; i < 256; i++)
	{
		if (counts[i] == 0)
			continue;

		// art in a single shade has nothing to place, so it takes the bright end
		const float t =
		    spread > 0.0f ? (V_Luminance(pal->basecolors[i]) - darkest) / spread : 1.0f;

		const argb_t color(blend(dark.getr(), bright.getr(), t),
		                   blend(dark.getg(), bright.getg(), t),
		                   blend(dark.getb(), bright.getb(), t));

		tlate.rgb[i] = color;
		tlate.remap[i] = V_BestColor(pal->basecolors, color);
	}
}

void R_BuildTranslationMatch(translationtable_t& tlate, const colorcounts_t& counts,
                             const colorcounts_t& target)
{
	const palette_t* pal = V_GetDefaultPalette();

	// the target's colors, darkest first
	std::vector<std::pair<float, argb_t>> ramp;
	for (size_t i = 0; i < target.size(); i++)
	{
		if (target[i] != 0)
			ramp.emplace_back(V_Luminance(pal->basecolors[i]), pal->basecolors[i]);
	}
	if (ramp.empty())
		return;

	std::ranges::sort(ramp, {}, &std::pair<float, argb_t>::first);

	float darkest = 1.0f;
	float brightest = 0.0f;
	for (size_t i = 0; i < counts.size(); i++)
	{
		if (counts[i] == 0)
			continue;

		const float lum = V_Luminance(pal->basecolors[i]);
		darkest = std::min(lum, darkest);
		brightest = std::max(lum, brightest);
	}

	const float spread = brightest - darkest;
	const float ramp_dark = ramp.front().first;
	const float ramp_spread = ramp.back().first - ramp_dark;

	const auto blend = [](uint8_t from, uint8_t to, float t) {
		const float span = static_cast<float>(to) - static_cast<float>(from);
		return static_cast<uint8_t>(std::lround(static_cast<float>(from) + (span * t)));
	};

	for (size_t i = 0; i < counts.size(); i++)
	{
		if (counts[i] == 0)
			continue;

		// a glyph in a single shade has nothing to place, so it takes the bright end
		const float t =
		    spread > 0.0f ? (V_Luminance(pal->basecolors[i]) - darkest) / spread : 1.0f;
		const float want = ramp_dark + (t * ramp_spread);

		// the first of the target's colors that's at least as bright, and the one before
		const auto upper =
		    std::ranges::lower_bound(ramp, want, {}, &std::pair<float, argb_t>::first);

		argb_t color;
		if (upper == ramp.begin())
		{
			color = upper->second;
		}
		else if (upper == ramp.end())
		{
			color = ramp.back().second;
		}
		else
		{
			const auto lower = std::prev(upper);
			const float gap = upper->first - lower->first;
			const float u = gap > 0.0f ? (want - lower->first) / gap : 0.0f;
			color = argb_t(blend(lower->second.getr(), upper->second.getr(), u),
			               blend(lower->second.getg(), upper->second.getg(), u),
			               blend(lower->second.getb(), upper->second.getb(), u));
		}

		tlate.rgb[i] = color;
		tlate.remap[i] = V_BestColor(pal->basecolors, color);
	}
}

//
// Shared translations
//
// Entries are keyed on the recipe that built them, which is also what lets them
// be rebuilt in place when the palette changes.
//
// The map owns the tables that translationrefs point into, so it has to be a
// container with stable references - a ref outlives any number of later insertions.
//
namespace
{
enum translationkind_t
{
	TRANSLATE_RAMP,
	TRANSLATE_GRADIENT,
	TRANSLATE_PLAYER,
	TRANSLATE_GRAPHIC,
};

struct translationrecipe_t
{
	translationkind_t kind;
	palindex_t        start;
	palindex_t        end;
	uint32_t          color;
	uint32_t          endcolor;
	int               team;   // TRANSLATE_PLAYER: who they were, so that
	bool              isself; // R_GetPlayerDrawColor can be redone on demand
	std::vector<int>  lumps;  // TRANSLATE_GRAPHIC: the art, color is a text color
	std::vector<int>  exclude; // TRANSLATE_GRAPHIC: art whose colors are left as drawn

	bool operator<(const translationrecipe_t& other) const
	{
		return std::tie(kind, start, end, color, endcolor, team, isself, lumps, exclude) <
		       std::tie(other.kind, other.start, other.end, other.color, other.endcolor,
		                other.team, other.isself, other.lumps, other.exclude);
	}
};

struct cachedtranslation_t
{
	translationtable_t table;
	translationlife_t life = translationlife_t::TRANSLIFE_MAP;
};

using translationcache_t = std::map<translationrecipe_t, cachedtranslation_t>;

// Built on first use rather than during static initialization, so that a throw
// while constructing it is catchable.
translationcache_t& CachedTranslations()
{
	static translationcache_t cachedtranslations;
	return cachedtranslations;
}

// Below this, a color is a neutral that frames or outlines a graphic.
constexpr float graphic_min_saturation = 0.25f;

// Drops a graphic's neutral colors from counts, unless it has nothing else.
void R_KeepChromaticColors(colorcounts_t& counts)
{
	const palette_t* pal = V_GetDefaultPalette();

	colorcounts_t chromatic{};
	bool found = false;
	for (size_t i = 0; i < counts.size(); i++)
	{
		if (counts[i] != 0 and
		    V_RGBtoHSV(pal->basecolors[i]).gets() >= graphic_min_saturation)
		{
			chromatic[i] = counts[i];
			found = true;
		}
	}

	if (found)
		counts = chromatic;
}

void R_BuildRecipe(translationtable_t& tlate, const translationrecipe_t& recipe)
{
	R_ClearTranslation(tlate);

	switch (recipe.kind)
	{
	case TRANSLATE_RAMP:
		R_BuildTranslationRamp(tlate, recipe.start, recipe.end, recipe.color);
		break;
	case TRANSLATE_GRADIENT:
		R_BuildTranslationGradient(tlate, recipe.start, recipe.end, recipe.color,
		                           recipe.endcolor);
		break;
	case TRANSLATE_PLAYER:
		R_BuildTranslationRamp(tlate, recipe.start, recipe.end,
		                       R_GetPlayerDrawColor(recipe.color,
		                                            static_cast<team_t>(recipe.team),
		                                            recipe.isself));
		break;
	case TRANSLATE_GRAPHIC: {
		argb_t bright;
		argb_t dark;
		if (not R_GetFontColorRange(static_cast<int>(recipe.color), bright, dark))
			break;

		colorcounts_t counts{};
		for (const int lump : recipe.lumps)
		{
			if (lump != -1)
				R_CountPatchColors(W_CachePatch(lump), counts);
		}

		colorcounts_t excluded{};
		for (const int lump : recipe.exclude)
		{
			if (lump != -1)
				R_CountPatchColors(W_CachePatch(lump), excluded);
		}
		for (size_t i = 0; i < counts.size(); i++)
		{
			if (excluded[i] != 0)
				counts[i] = 0;
		}

		R_KeepChromaticColors(counts);
		R_BuildTranslationLuminance(tlate, counts, bright, dark, false);
		break;
	}
	}
}

translationref_t R_GetTranslation(translationlife_t life, const translationrecipe_t& recipe)
{
	translationcache_t& cache = CachedTranslations();

	auto it = cache.find(recipe);
	if (it == cache.end())
	{
		it = cache.emplace(recipe, cachedtranslation_t()).first;
		it->second.life = life;
		R_BuildRecipe(it->second.table, recipe);
	}
	else if (it->second.life < life)
	{
		// Someone needs this to outlast whoever asked for it first.
		it->second.life = life;
	}

	return it->second.table.ref();
}
} // namespace

translationref_t R_GetRampTranslation(translationlife_t life, palindex_t start, palindex_t end,
                                      argb_t color)
{
	const translationrecipe_t recipe = {
	    .kind = TRANSLATE_RAMP,
	    .start = start,
	    .end = end,
	    .color = color,
	    .endcolor = 0,
	    .team = TEAM_NONE,
	    .isself = false,
	    .lumps = {},
	    .exclude = {},
	};
	return R_GetTranslation(life, recipe);
}

translationref_t R_GetPlayerTranslation(translationlife_t life, argb_t user_color, team_t team,
                                        bool isconsoleplayer)
{
	const translationrecipe_t recipe = {
	    .kind = TRANSLATE_PLAYER,
	    .start = PLAYER_COLOR_START,
	    .end = PLAYER_COLOR_END,
	    .color = user_color,
	    .endcolor = 0,
	    .team = team,
	    .isself = isconsoleplayer,
	    .lumps = {},
	    .exclude = {},
	};
	return R_GetTranslation(life, recipe);
}

translationref_t R_GetGradientTranslation(translationlife_t life, palindex_t start,
                                          palindex_t end, argb_t start_color, argb_t end_color)
{
	const translationrecipe_t recipe = {
	    .kind = TRANSLATE_GRADIENT,
	    .start = start,
	    .end = end,
	    .color = start_color,
	    .endcolor = end_color,
	    .team = TEAM_NONE,
	    .isself = false,
	    .lumps = {},
	    .exclude = {},
	};
	return R_GetTranslation(life, recipe);
}

translationref_t R_GetGraphicTranslation(const std::vector<int>& lumps, int color,
                                         const std::vector<int>& exclude)
{
	const translationrecipe_t recipe = {
	    .kind = TRANSLATE_GRAPHIC,
	    .start = 0,
	    .end = 0,
	    .color = static_cast<uint32_t>(color),
	    .endcolor = 0,
	    .team = TEAM_NONE,
	    .isself = false,
	    .lumps = lumps,
	    .exclude = exclude,
	};
	return R_GetTranslation(TRANSLIFE_WAD, recipe);
}

void R_ExpireTranslations(translationlife_t life)
{
	translationcache_t& cache = CachedTranslations();

	for (auto it = cache.begin(); it != cache.end();)
	{
		if (it->second.life <= life)
			it = cache.erase(it);
		else
			++it;
	}
}

void R_RebuildTranslations()
{
	for (auto& [recipe, cached] : CachedTranslations())
		R_BuildRecipe(cached.table, recipe);
}


// ============================================================================
//
// Spans
//
// With DOOM style restrictions on view orientation,
// the floors and ceilings consist of horizontal slices
// or spans with constant z depth.
// However, rotation around the world z axis is possible,
// thus this mapping, while simpler and faster than
// perspective correct texture mapping, has to traverse
// the texture at an angle in all but a few cases.
// In consequence, flats are not stored by column (like walls),
// and the inner loop has to step in texture space u and v.
//
// ============================================================================


// ============================================================================
//
// Generic Drawers
//
// Templated versions of column and span drawing functions
//
// ============================================================================

//
// R_BlankColumn
//
// [SL] - Does nothing (obviously). Used when a column drawing function
// pointer should not draw anything.
//
void R_BlankColumn()
{
}

//
// R_BlankSpan
//
// [SL] - Does nothing (obviously). Used when a span drawing function
// pointer should not draw anything.
//
void R_BlankSpan()
{
}

//
// R_FillColumnGeneric
//
// Templated version of a function to fill a column with a solid color.
// The data type of the destination pixels and a color-remapping functor
// are passed as template parameters.
//
template<typename PIXEL_T, typename COLORFUNC>
static forceinline void R_FillColumnGeneric(PIXEL_T* dest, const drawcolumn_t& drawcolumn)
{
#ifdef RANGECHECK
	if (drawcolumn.x < 0 || drawcolumn.x >= viewwidth || drawcolumn.yl < 0 || drawcolumn.yh >= viewheight)
	{
		PrintFmt(PRINT_HIGH, "R_FillColumn: {} to {} at {}\n", drawcolumn.yl, drawcolumn.yh, drawcolumn.x);
		return;
	}
#endif

	int color = drawcolumn.color;
	int pitch = drawcolumn.pitch_in_pixels;
	int count = drawcolumn.yh - drawcolumn.yl + 1;
	if (count <= 0)
		return;

	COLORFUNC colorfunc(drawcolumn);

	do {
		colorfunc(color, dest);
		dest += pitch;
	} while (--count);
}


//
// R_DrawColumnGeneric
//
// A column is a vertical slice/span from a wall texture that,
// given the DOOM style restrictions on the view orientation,
// will always have constant z depth.
// Thus a special case loop for very fast rendering can
// be used. It has also been used with Wolfenstein 3D.
//
// Templated version of a column mapping function.
// The data type of the destination pixels and a color-remapping functor
// are passed as template parameters.
//
template<typename PIXEL_T, typename COLORFUNC>
static forceinline void R_DrawColumnGeneric(PIXEL_T* dest, const drawcolumn_t& drawcolumn)
{
#ifdef RANGECHECK
	if (drawcolumn.x < 0 || drawcolumn.x >= viewwidth || drawcolumn.yl < 0 || drawcolumn.yh >= viewheight)
	{
		PrintFmt(PRINT_HIGH, "R_DrawColumn: {} to {} at {}\n", drawcolumn.yl, drawcolumn.yh, drawcolumn.x);
		return;
	}
#endif

	palindex_t* source = drawcolumn.source;
	int pitch = drawcolumn.pitch_in_pixels;
	int count = drawcolumn.yh - drawcolumn.yl + 1;
	if (count <= 0)
		return;

	const fixed_t fracstep = drawcolumn.iscale;
	fixed_t frac = drawcolumn.texturefrac;

	const int texheight = drawcolumn.textureheight;
	const int mask = (texheight >> FRACBITS) - 1;

	COLORFUNC colorfunc(drawcolumn);

	// [SL] Properly tile textures whose heights are not a power-of-2,
	// avoiding a tutti-frutti effect.  From Eternity Engine.
	if (texheight & (texheight - 1))
	{
		// texture height is NOT a power-of-2
		// just do a simple blit to the dest buffer (I'm lazy)

		if (frac < 0)
			while ((frac += texheight) < 0);
		else
			while (frac >= texheight)
				frac -= texheight;

		while (count--)
		{
			colorfunc(source[frac >> FRACBITS], dest);
			dest += pitch;
			if ((frac += fracstep) >= texheight)
				frac -= texheight;
		}
	}
	else
	{
		// texture height is a power-of-2
		// do some loop unrolling
		while (count >= 8)
		{
			colorfunc(source[(frac >> FRACBITS) & mask], dest);
			dest += pitch; frac += fracstep;
			colorfunc(source[(frac >> FRACBITS) & mask], dest);
			dest += pitch; frac += fracstep;
			colorfunc(source[(frac >> FRACBITS) & mask], dest);
			dest += pitch; frac += fracstep;
			colorfunc(source[(frac >> FRACBITS) & mask], dest);
			dest += pitch; frac += fracstep;
			colorfunc(source[(frac >> FRACBITS) & mask], dest);
			dest += pitch; frac += fracstep;
			colorfunc(source[(frac >> FRACBITS) & mask], dest);
			dest += pitch; frac += fracstep;
			colorfunc(source[(frac >> FRACBITS) & mask], dest);
			dest += pitch; frac += fracstep;
			colorfunc(source[(frac >> FRACBITS) & mask], dest);
			dest += pitch; frac += fracstep;
			count -= 8;
		}

		if (count & 1)
		{
			colorfunc(source[(frac >> FRACBITS) & mask], dest);
			dest += pitch; frac += fracstep;
		}

		if (count & 2)
		{
			colorfunc(source[(frac >> FRACBITS) & mask], dest);
			dest += pitch; frac += fracstep;
			colorfunc(source[(frac >> FRACBITS) & mask], dest);
			dest += pitch; frac += fracstep;
		}

		if (count & 4)
		{
			colorfunc(source[(frac >> FRACBITS) & mask], dest);
			dest += pitch; frac += fracstep;
			colorfunc(source[(frac >> FRACBITS) & mask], dest);
			dest += pitch; frac += fracstep;
			colorfunc(source[(frac >> FRACBITS) & mask], dest);
			dest += pitch; frac += fracstep;
			colorfunc(source[(frac >> FRACBITS) & mask], dest);
			dest += pitch;
		}
	}
}


//
// R_FillSpanGeneric
//
// Templated version of a function to fill a span with a solid color.
// The data type of the destination pixels and a color-remapping functor
// are passed as template parameters.
//
template<typename PIXEL_T, typename COLORFUNC>
static forceinline void R_FillSpanGeneric(PIXEL_T* dest, const drawspan_t& drawspan)
{
#ifdef RANGECHECK
	if (drawspan.x2 < drawspan.x1 || drawspan.x1 < 0 || drawspan.x2 >= viewwidth ||
		drawspan.y >= viewheight || drawspan.y < 0)
	{
		PrintFmt(PRINT_HIGH, "R_FillSpan: {} to {} at {}", drawspan.x1, drawspan.x2, drawspan.y);
		return;
	}
#endif

	int color = drawspan.color;
	int count = drawspan.x2 - drawspan.x1 + 1;
	if (count <= 0)
		return;

	COLORFUNC colorfunc(drawspan);

	do {
		colorfunc(color, dest);
		dest++;
	} while (--count);
}


//
// R_DrawLevelSpanGeneric
//
// Templated version of a function to fill a horizontal span with a texture map.
// The data type of the destination pixels and a color-remapping functor
// are passed as template parameters.
//
template<typename PIXEL_T, typename COLORFUNC>
static forceinline void R_DrawLevelSpanGeneric(PIXEL_T* dest, const drawspan_t& drawspan)
{
#ifdef RANGECHECK
	if (drawspan.x2 < drawspan.x1 || drawspan.x1 < 0 || drawspan.x2 >= viewwidth ||
		drawspan.y >= viewheight || drawspan.y < 0)
	{
		PrintFmt(PRINT_HIGH, "R_DrawLevelSpan: {} to {} at {}", drawspan.x1, drawspan.x2, drawspan.y);
		return;
	}
#endif

	palindex_t* source = drawspan.source;
	int count = drawspan.x2 - drawspan.x1 + 1;
	if (count <= 0)
		return;

	dsfixed_t xfrac = drawspan.xfrac;
	dsfixed_t yfrac = drawspan.yfrac;
	const dsfixed_t xstep = drawspan.xstep;
	const dsfixed_t ystep = drawspan.ystep;

	COLORFUNC colorfunc(drawspan);

	do {
		// Current texture index in u,v.
		const int spot = ((yfrac >> (32-6-6)) & (63*64)) + (xfrac >> (32-6));

		// Lookup pixel from flat texture tile,
		//  re-index using light/colormap.

		colorfunc(source[spot], dest);
		dest++;

		// Next step in u,v.
		xfrac += xstep;
		yfrac += ystep;
	} while (--count);
}


//
// R_DrawSlopedSpanGeneric
//
// Texture maps a sloped surface using affine texturemapping for each row of
// the span.  Not as pretty as a perfect texturemapping but should be much
// faster.
//
// Based on R_DrawSlope_8_64 from Eternity Engine, written by SoM/Quasar
//
// The data type of the destination pixels and a color-remapping functor
// are passed as template parameters.
//
template<typename PIXEL_T, typename COLORFUNC>
static forceinline void R_DrawSlopedSpanGeneric(PIXEL_T* dest, const drawspan_t& drawspan)
{
#ifdef RANGECHECK
	if (drawspan.x2 < drawspan.x1 || drawspan.x1 < 0 || drawspan.x2 >= viewwidth ||
		drawspan.y >= viewheight || drawspan.y < 0)
	{
		PrintFmt(PRINT_HIGH, "R_DrawSlopedSpan: {} to {} at {}", drawspan.x1, drawspan.x2, drawspan.y);
		return;
	}
#endif

	palindex_t* source = drawspan.source;
	int count = drawspan.x2 - drawspan.x1 + 1;
	if (count <= 0)
		return;

	float iu = drawspan.iu, iv = drawspan.iv;
	const float ius = drawspan.iustep, ivs = drawspan.ivstep;
	float id = drawspan.id, ids = drawspan.idstep;

	int ltindex = 0;

	shaderef_t colormap;
	COLORFUNC colorfunc(drawspan);

	while (count >= SPANJUMP)
	{
		const float mulstart = 65536.0f / id;
		id += ids * SPANJUMP;
		const float mulend = 65536.0f / id;

		const float ustart = iu * mulstart;
		const float vstart = iv * mulstart;

		fixed_t ufrac = static_cast<fixed_t>(ustart);
		fixed_t vfrac = static_cast<fixed_t>(vstart);

		iu += ius * SPANJUMP;
		iv += ivs * SPANJUMP;

		const float uend = iu * mulend;
		const float vend = iv * mulend;

		const fixed_t ustep = static_cast<fixed_t>((uend - ustart) * INTERPSTEP);
		const fixed_t vstep = static_cast<fixed_t>((vend - vstart) * INTERPSTEP);

		int incount = SPANJUMP;
		while (incount--)
		{
			colormap = drawspan.slopelighting[ltindex++];

			const int spot = ((vfrac >> 10) & 0xFC0) | ((ufrac >> 16) & 63);
			colorfunc(source[spot], dest);
			dest++;
			ufrac += ustep;
			vfrac += vstep;
		}

		count -= SPANJUMP;
	}

	if (count > 0)
	{
		const float mulstart = 65536.0f / id;
		id += ids * count;
		const float mulend = 65536.0f / id;

		const float ustart = iu * mulstart;
		const float vstart = iv * mulstart;

		fixed_t ufrac = static_cast<fixed_t>(ustart);
		fixed_t vfrac = static_cast<fixed_t>(vstart);

		iu += ius * count;
		iv += ivs * count;

		const float uend = iu * mulend;
		const float vend = iv * mulend;

		const fixed_t ustep = static_cast<fixed_t>((uend - ustart) / count);
		const fixed_t vstep = static_cast<fixed_t>((vend - vstart) / count);

		int incount = count;
		while (incount--)
		{
			colormap = drawspan.slopelighting[ltindex++];

			const int spot = ((vfrac >> 10) & 0xFC0) | ((ufrac >> 16) & 63);
			colorfunc(source[spot], dest);
			++dest;
			ufrac += ustep;
			vfrac += vstep;
		}
	}
}


/************************************/
/*									*/
/* Palettized drawers (C versions)	*/
/*									*/
/************************************/

// ----------------------------------------------------------------------------
//
// 8bpp color remapping functors
//
// These functors provide a variety of ways to manipulate a source pixel
// color (given by 8bpp palette index) and write the result to the destination
// buffer.
//
// The functors are instantiated with a shaderef_t* parameter (typically
// dcol.colormap or dspan.colormap) that will be used to shade the pixel.
//
// ----------------------------------------------------------------------------

class PaletteFunc
{
public:
	PaletteFunc(const drawcolumn_t& drawcolumn) { }
	PaletteFunc(const drawspan_t& drawspan) { }

	forceinline void operator()(byte c, palindex_t* dest) const
	{
		*dest = c;
	}
};

class PaletteColormapFunc
{
public:
	PaletteColormapFunc(const drawcolumn_t& drawcolumn) :
			colormap(drawcolumn.colormap) { }
	PaletteColormapFunc(const drawspan_t& drawspan) :
			colormap(drawspan.colormap) { }

	forceinline void operator()(byte c, palindex_t* dest) const
	{
		*dest = colormap.index(c);
	}

private:
	const shaderef_t& colormap;
};

class PaletteFuzzyFunc
{
public:
	PaletteFuzzyFunc(const drawcolumn_t& drawcolum) :
			colormap(&V_GetDefaultPalette()->maps, 6) { }

	forceinline void operator()(byte c, palindex_t* dest) const
	{
		*dest = colormap.index(dest[fuzztable.getValue()]);
		fuzztable.incrementRow();
	}

private:
	shaderef_t colormap;
};

class PaletteTranslucentColormapFunc
{
public:
	PaletteTranslucentColormapFunc(const drawcolumn_t& drawcolumn) :
			colormap(drawcolumn.colormap)
	{
		calculate_alpha(drawcolumn.translevel);
	}

	PaletteTranslucentColormapFunc(const drawspan_t& drawspan) :
			colormap(drawspan.colormap)
	{
		calculate_alpha(drawspan.translevel);
	}

	forceinline void operator()(byte c, palindex_t* dest) const
	{
		const palindex_t fg = colormap.index(c);
		const palindex_t bg = *dest;

		*dest = rt_blend2<palindex_t>(bg, bga, fg, fga);
	}

private:
	void calculate_alpha(fixed_t translevel)
	{
		fga = (translevel & ~0x03FF) >> 8;
		fga = fga > 255 ? 255 : fga;
		bga = 255 - fga;
	}

	const shaderef_t& colormap;
	int fga, bga;
};

class PaletteTranslatedColormapFunc
{
public:
	PaletteTranslatedColormapFunc(const drawcolumn_t& drawcolumn) :
			colormap(drawcolumn.colormap), translation(drawcolumn.translation) { }

	forceinline void operator()(byte c, palindex_t* dest) const
	{
		*dest = colormap.index(translation.tlate(c));
	}

private:
	const shaderef_t& colormap;
	const translationref_t& translation;
};

class PaletteTranslatedTranslucentColormapFunc
{
public:
	PaletteTranslatedTranslucentColormapFunc(const drawcolumn_t& drawcolumn) :
			tlatefunc(drawcolumn), translation(drawcolumn.translation) { }

	forceinline void operator()(byte c, palindex_t* dest) const
	{
		tlatefunc(translation.tlate(c), dest);
	}

private:
	PaletteTranslucentColormapFunc tlatefunc;
	const translationref_t& translation;
};

class PaletteSlopeColormapFunc
{
public:
	PaletteSlopeColormapFunc(const drawspan_t& drawspan) :
			colormap(drawspan.slopelighting) { }

	forceinline void operator()(byte c, palindex_t* dest)
	{
		*dest = colormap->index(c);
		colormap++;
	}

private:
	const shaderef_t* colormap;
};

class PaletteSlopeTranslucentColormapFunc
{
public:
	PaletteSlopeTranslucentColormapFunc(const drawspan_t& drawspan) :
			colormap(drawspan.slopelighting)
	{
		calculate_alpha(drawspan.translevel);
	}

	forceinline void operator()(byte c, palindex_t* dest)
	{
		const palindex_t fg = colormap->index(c);
		const palindex_t bg = *dest;
		*dest = rt_blend2<palindex_t>(bg, bga, fg, fga);
		colormap++;
	}

private:
	void calculate_alpha(fixed_t translevel)
	{
		fga = (translevel & ~0x03FF) >> 8;
		fga = fga > 255 ? 255 : fga;
		bga = 255 - fga;
	}

	const shaderef_t* colormap;
	int fga, bga;
};

class PaletteSkyForegroundColormapFunc
{
public:
	PaletteSkyForegroundColormapFunc(const drawcolumn_t& drawcolumn) : colormap(drawcolumn.colormap) {}

	PaletteSkyForegroundColormapFunc(const drawspan_t& drawspan) : colormap(drawspan.colormap) {}

	forceinline void operator()(byte c, palindex_t* dest) const
	{
		*dest = c == 0 ? *dest : colormap.index(c);
	}

private:
	const shaderef_t& colormap;
};

// ----------------------------------------------------------------------------
//
// 8bpp color column drawing wrappers
//
// ----------------------------------------------------------------------------

#define FB_COLDEST_P (static_cast<palindex_t*>(dcol.destination) + dcol.yl * dcol.pitch_in_pixels + dcol.x)

//
// R_FillColumnP
//
// Fills a column in the 8bpp palettized screen buffer with a solid color,
// determined by dcol.color. Performs no shading.
//
void R_FillColumnP()
{
	R_FillColumnGeneric<palindex_t, PaletteFunc>(FB_COLDEST_P, dcol);
}

//
// R_DrawColumnP
//
// Renders a column to the 8bpp palettized screen buffer from the source buffer
// dcol.source and scaled by dcol.iscale. Shading is performed using dcol.colormap.
//
void R_DrawColumnP()
{
	R_DrawColumnGeneric<palindex_t, PaletteColormapFunc>(FB_COLDEST_P, dcol);
}

//
// R_StretchColumnP
//
// Renders a column to the 8bpp palettized screen buffer from the source buffer
// dcol.source and scaled by dcol.iscale. Performs no shading.
//
void R_StretchColumnP()
{
	R_DrawColumnGeneric<palindex_t, PaletteFunc>(FB_COLDEST_P, dcol);
}

//
// R_DrawFuzzColumnP
//
// Alters a column in the 8bpp palettized screen buffer using Doom's partial
// invisibility effect, which shades the column and rearranges the ordering
// the pixels to create distortion. Shading is performed using colormap 6.
//
void R_DrawFuzzColumnP()
{
	// adjust the borders (prevent buffer over/under-reads)
	if (dcol.yl <= 0)
		dcol.yl = 1;
	if (dcol.yh >= viewheight - 1)
		dcol.yh = viewheight - 2;

	R_FillColumnGeneric<palindex_t, PaletteFuzzyFunc>(FB_COLDEST_P, dcol);
	fuzztable.incrementColumn();
}

//
// R_DrawTranslucentColumnP
//
// Renders a translucent column to the 8bpp palettized screen buffer from the
// source buffer dcol.source and scaled by dcol.iscale. The amount of
// translucency is controlled by dcol.translevel. Shading is performed using
// dcol.colormap.
//
void R_DrawTranslucentColumnP()
{
	R_DrawColumnGeneric<palindex_t, PaletteTranslucentColormapFunc>(FB_COLDEST_P, dcol);
}

//
// R_DrawTranslatedColumnP
//
// Renders a column to the 8bpp palettized screen buffer with color-remapping
// from the source buffer dcol.source and scaled by dcol.iscale. The translation
// table is supplied by dcol.translation. Shading is performed using dcol.colormap.
//
void R_DrawTranslatedColumnP()
{
	R_DrawColumnGeneric<palindex_t, PaletteTranslatedColormapFunc>(FB_COLDEST_P, dcol);
}

//
// R_DrawTlatedLucentColumnP
//
// Renders a translucent column to the 8bpp palettized screen buffer with
// color-remapping from the source buffer dcol.source and scaled by dcol.iscale.
// The translation table is supplied by dcol.translation and the amount of
// translucency is controlled by dcol.translevel. Shading is performed using
// dcol.colormap.
//
void R_DrawTlatedLucentColumnP()
{
	R_DrawColumnGeneric<palindex_t, PaletteTranslatedTranslucentColormapFunc>(FB_COLDEST_P, dcol);
}

//
// R_DrawSkyForegroundColumnP
//
// Renders a column to the 8bpp palettized screen buffer from the source buffer
// dcol.source and scaled by dcol.iscale. Shading is performed using dcol.colormap.
// Palette index 0 is treated as transparent.
// This is because we can't use SKYTRAN.
//
void R_DrawSkyForegroundColumnP()
{
	R_DrawColumnGeneric<palindex_t, PaletteSkyForegroundColormapFunc>(FB_COLDEST_P, dcol);
}

// ----------------------------------------------------------------------------
//
// 8bpp color span drawing wrappers
//
// ----------------------------------------------------------------------------

#define FB_SPANDEST_P (dspan.destination + dspan.y * dspan.pitch_in_pixels + dspan.x1)

//
// R_FillSpanP
//
// Fills a span in the 8bpp palettized screen buffer with a solid color,
// determined by dspan.color. Performs no shading.
//
void R_FillSpanP()
{
	R_FillSpanGeneric<palindex_t, PaletteFunc>(FB_SPANDEST_P, dspan);
}

//
// R_FillTranslucentSpanP
//
// Fills a span in the 8bpp palettized screen buffer with a solid color,
// determined by dspan.color using translucency. Shading is performed
// using dspan.colormap.
//
void R_FillTranslucentSpanP()
{
	R_FillSpanGeneric<palindex_t, PaletteTranslucentColormapFunc>(FB_SPANDEST_P, dspan);
}

//
// R_DrawSpanP
//
// Renders a span for a level plane to the 8bpp palettized screen buffer from
// the source buffer dspan.source. Shading is performed using dspan.colormap.
//
void R_DrawSpanP()
{
	R_DrawLevelSpanGeneric<palindex_t, PaletteColormapFunc>(FB_SPANDEST_P, dspan);
}

//
// R_DrawTranslucentSpanP
//
// Renders a span for a level plane to the 8bpp palettized screen buffer from
// the source buffer dspan.source, blended with the framebuffer by
// dspan.translevel. Shading is performed using dspan.colormap.
//
void R_DrawTranslucentSpanP()
{
	R_DrawLevelSpanGeneric<palindex_t, PaletteTranslucentColormapFunc>(FB_SPANDEST_P, dspan);
}

//
// R_DrawSlopeSpanP
//
// Renders a span for a sloped plane to the 8bpp palettized screen buffer from
// the source buffer dspan.source. Shading is performed using dspan.colormap.
//
void R_DrawSlopeSpanP()
{
	R_DrawSlopedSpanGeneric<palindex_t, PaletteSlopeColormapFunc>(FB_SPANDEST_P, dspan);
}

//
// R_DrawTranslucentSlopeSpanP
//
// Renders a span for a sloped plane to the 8bpp palettized screen buffer from
// the source buffer dspan.source, blended with the framebuffer by
// dspan.translevel. Shading is performed using dspan.slopelighting.
//
void R_DrawTranslucentSlopeSpanP()
{
	R_DrawSlopedSpanGeneric<palindex_t, PaletteSlopeTranslucentColormapFunc>(FB_SPANDEST_P, dspan);
}


/****************************************/
/*										*/
/* [RH] ARGB8888 drawers (C versions)	*/
/*										*/
/****************************************/

// ----------------------------------------------------------------------------
//
// 32bpp color remapping functors
//
// These functors provide a variety of ways to manipulate a source pixel
// color (given by 8bpp palette index) and write the result to the destination
// buffer.
//
// The functors are instantiated with a shaderef_t* parameter (typically
// dcol.colormap or dspan.colormap) that will be used to shade the pixel.
//
// ----------------------------------------------------------------------------

class DirectFunc
{
public:
	DirectFunc(const drawcolumn_t& drawcolumn) { }
	DirectFunc(const drawspan_t& drawspan) { }

	forceinline void operator()(byte c, argb_t* dest) const
	{
		*dest = basecolormap.shade(c);
	}
};

class DirectColormapFunc
{
public:
	DirectColormapFunc(const drawcolumn_t& drawcolumn) :
			colormap(drawcolumn.colormap) { }
	DirectColormapFunc(const drawspan_t& drawspan) :
			colormap(drawspan.colormap) { }

	forceinline void operator()(byte c, argb_t* dest) const
	{
		*dest = colormap.shade(c);
	}

private:
	const shaderef_t& colormap;
};

class DirectFuzzyFunc
{
public:
	DirectFuzzyFunc(const drawcolumn_t& drawcolumn) { }

	forceinline void operator()(byte c, argb_t* dest) const
	{
		const argb_t work = dest[fuzztable.getValue()];
		*dest = work - ((work >> 2) & 0x3f3f3f);
		fuzztable.incrementRow();
	}
};

class DirectTranslucentColormapFunc
{
public:
	DirectTranslucentColormapFunc(const drawcolumn_t& drawcolumn) :
			colormap(drawcolumn.colormap)
	{
		calculate_alpha(drawcolumn.translevel);
	}

	DirectTranslucentColormapFunc(const drawspan_t& drawspan) :
			colormap(drawspan.colormap)
	{
		calculate_alpha(drawspan.translevel);
	}

	forceinline void operator()(byte c, argb_t* dest) const
	{
		const argb_t fg = colormap.shade(c);
		const argb_t bg = *dest;
		*dest = alphablend2a(bg, bga, fg, fga);
	}

private:
	void calculate_alpha(fixed_t translevel)
	{
		fga = (translevel & ~0x03FF) >> 8;
		fga = fga > 255 ? 255 : fga;
		bga = 255 - fga;
	}

	const shaderef_t& colormap;
	int fga, bga;
};

class DirectTranslatedColormapFunc
{
public:
	DirectTranslatedColormapFunc(const drawcolumn_t& drawcolumn) :
			colormap(drawcolumn.colormap), translation(drawcolumn.translation) { }

	forceinline void operator()(byte c, argb_t* dest) const
	{
		*dest = colormap.tlate(translation, c);
	}

private:
	const shaderef_t& colormap;
	const translationref_t& translation;
};

class DirectTranslatedTranslucentColormapFunc
{
public:
	DirectTranslatedTranslucentColormapFunc(const drawcolumn_t& drawcolumn) :
			tlatefunc(drawcolumn), translation(drawcolumn.translation) { }

	forceinline void operator()(byte c, argb_t* dest) const
	{
		tlatefunc(translation.tlate(c), dest);
	}

private:
	DirectTranslucentColormapFunc tlatefunc;
	const translationref_t& translation;
};

class DirectSlopeColormapFunc
{
public:
	DirectSlopeColormapFunc(const drawspan_t& drawspan) :
			colormap(drawspan.slopelighting) { }

	forceinline void operator()(byte c, argb_t* dest)
	{
		*dest = colormap->shade(c);
		colormap++;
	}

private:
	const shaderef_t* colormap;
};

class DirectSlopeTranslucentColormapFunc
{
public:
	DirectSlopeTranslucentColormapFunc(const drawspan_t& drawspan) :
			colormap(drawspan.slopelighting)
	{
		calculate_alpha(drawspan.translevel);
	}

	forceinline void operator()(byte c, argb_t* dest)
	{
		const argb_t fg = colormap->shade(c);
		const argb_t bg = *dest;
		*dest = alphablend2a(bg, bga, fg, fga);
		colormap++;
	}

private:
	void calculate_alpha(fixed_t translevel)
	{
		fga = (translevel & ~0x03FF) >> 8;
		fga = fga > 255 ? 255 : fga;
		bga = 255 - fga;
	}

	const shaderef_t* colormap;
	int fga, bga;
};

class DirectSkyForegroundColormapFunc
{
public:
	DirectSkyForegroundColormapFunc(const drawcolumn_t& drawcolumn) : colormap(drawcolumn.colormap) {}

	DirectSkyForegroundColormapFunc(const drawspan_t& drawspan) : colormap(drawspan.colormap) {}

	forceinline void operator()(byte c, argb_t* dest) const
	{
		*dest = c == 0 ? *dest : colormap.shade(c);
	}

private:
	const shaderef_t& colormap;
};


// ----------------------------------------------------------------------------
//
// 32bpp color drawing wrappers
//
// ----------------------------------------------------------------------------

#define FB_COLDEST_D (reinterpret_cast<argb_t*>(dcol.destination) + dcol.yl * dcol.pitch_in_pixels + dcol.x)

//
// R_FillColumnD
//
// Fills a column in the 32bpp ARGB8888 screen buffer with a solid color,
// determined by dcol.color. Performs no shading.
//
void R_FillColumnD()
{
	R_FillColumnGeneric<argb_t, DirectFunc>(FB_COLDEST_D, dcol);
}

//
// R_DrawColumnD
//
// Renders a column to the 32bpp ARGB8888 screen buffer from the source buffer
// dcol.source and scaled by dcol.iscale. Shading is performed using dcol.colormap.
//
void R_DrawColumnD()
{
	R_DrawColumnGeneric<argb_t, DirectColormapFunc>(FB_COLDEST_D, dcol);
}

//
// R_DrawFuzzColumnD
//
// Alters a column in the 32bpp ARGB8888 screen buffer using Doom's partial
// invisibility effect, which shades the column and rearranges the ordering
// the pixels to create distortion. Shading is performed using colormap 6.
//
void R_DrawFuzzColumnD()
{
	// adjust the borders (prevent buffer over/under-reads)
	if (dcol.yl <= 0)
		dcol.yl = 1;
	if (dcol.yh >= viewheight - 1)
		dcol.yh = viewheight - 2;

	R_FillColumnGeneric<argb_t, DirectFuzzyFunc>(FB_COLDEST_D, dcol);
	fuzztable.incrementColumn();
}

//
// R_DrawTranslucentColumnD
//
// Renders a translucent column to the 32bpp ARGB8888 screen buffer from the
// source buffer dcol.source and scaled by dcol.iscale. The amount of
// translucency is controlled by dcol.translevel. Shading is performed using
// dcol.colormap.
//
void R_DrawTranslucentColumnD()
{
	R_DrawColumnGeneric<argb_t, DirectTranslucentColormapFunc>(FB_COLDEST_D, dcol);
}

//
// R_DrawTranslatedColumnD
//
// Renders a column to the 32bpp ARGB8888 screen buffer with color-remapping
// from the source buffer dcol.source and scaled by dcol.iscale. The translation
// table is supplied by dcol.translation. Shading is performed using dcol.colormap.
//
void R_DrawTranslatedColumnD()
{
	R_DrawColumnGeneric<argb_t, DirectTranslatedColormapFunc>(FB_COLDEST_D, dcol);
}

//
// R_DrawTlatedLucentColumnD
//
// Renders a translucent column to the 32bpp ARGB8888 screen buffer with
// color-remapping from the source buffer dcol.source and scaled by dcol.iscale.
// The translation table is supplied by dcol.translation and the amount of
// translucency is controlled by dcol.translevel. Shading is performed using
// dcol.colormap.
//
void R_DrawTlatedLucentColumnD()
{
	R_DrawColumnGeneric<argb_t, DirectTranslatedTranslucentColormapFunc>(FB_COLDEST_D, dcol);
}

//
// R_DrawSkyForegroundColumnD
//
// Renders a column to the 32bpp ARGB8888 screen buffer from the source buffer
// dcol.source and scaled by dcol.iscale. Shading is performed using dcol.colormap.
// Palette index 0 is treated as transparent.
// This is because we can't use SKYTRAN.
//
void R_DrawSkyForegroundColumnD()
{
	R_DrawColumnGeneric<argb_t, DirectSkyForegroundColormapFunc>(FB_COLDEST_D, dcol);
}

// ----------------------------------------------------------------------------
//
// 32bpp color span drawing wrappers
//
// ----------------------------------------------------------------------------

#define FB_SPANDEST_D (reinterpret_cast<argb_t*>(dspan.destination) + dspan.y * dspan.pitch_in_pixels + dspan.x1)

//
// R_FillSpanD
//
// Fills a span in the 32bpp ARGB8888 screen buffer with a solid color,
// determined by dspan.color. Performs no shading.
//
void R_FillSpanD()
{
	R_FillSpanGeneric<argb_t, DirectFunc>(FB_SPANDEST_D, dspan);
}

//
// R_FillTranslucentSpanD
//
// Fills a span in the 32bpp ARGB8888 screen buffer with a solid color,
// determined by dspan.color using translucency. Shading is performed
// using dspan.colormap.
//
void R_FillTranslucentSpanD()
{
	R_FillSpanGeneric<argb_t, DirectTranslucentColormapFunc>(FB_SPANDEST_D, dspan);
}

//
// R_DrawSpanD
//
// Renders a span for a level plane to the 32bpp ARGB8888 screen buffer from
// the source buffer dspan.source. Shading is performed using dspan.colormap.
//
void R_DrawSpanD_c()
{
	R_DrawLevelSpanGeneric<argb_t, DirectColormapFunc>(FB_SPANDEST_D, dspan);
}

//
// R_DrawTranslucentSpanD
//
// Renders a span for a level plane to the 32bpp ARGB8888 screen buffer from
// the source buffer dspan.source, blended with the framebuffer by
// dspan.translevel. Shading is performed using dspan.colormap.
//
void R_DrawTranslucentSpanD()
{
	R_DrawLevelSpanGeneric<argb_t, DirectTranslucentColormapFunc>(FB_SPANDEST_D, dspan);
}

//
// R_DrawTranslucentSlopeSpanD
//
// Renders a span for a sloped plane to the 32bpp ARGB8888 screen buffer from
// the source buffer dspan.source, blended with the framebuffer by
// dspan.translevel. Shading is performed using dspan.slopelighting.
//
void R_DrawTranslucentSlopeSpanD()
{
	R_DrawSlopedSpanGeneric<argb_t, DirectSlopeTranslucentColormapFunc>(FB_SPANDEST_D, dspan);
}

//
// R_DrawSlopeSpanD
//
// Renders a span for a sloped plane to the 32bpp ARGB8888 screen buffer from
// the source buffer dspan.source. Shading is performed using dspan.colormap.
//
void R_DrawSlopeSpanD_c()
{
	R_DrawSlopedSpanGeneric<argb_t, DirectSlopeColormapFunc>(FB_SPANDEST_D, dspan);
}


/****************************************************/

void R_InitializeScreenblocksCanvas()
{
	IWindowSurface* primary_surface = R_GetRenderingSurface();
	int surface_width = primary_surface->getWidth(),
	    surface_height = primary_surface->getHeight();

	// background
	int lumpnum = W_CheckNumForName(::gameinfo.borderFlat, ns_flats);

	// Draw screenblocks to a 320x200 surface and scale it based on viewport height
	// If it doesn't reach the side edges of viewport or over, scale it via
	// top of surface and spill over the bottom and right
	int screenblockWidth = I_GetAspectCorrectWidth(surface_height, 200.0f, 320);
	int screenblockHeight = surface_height;

	if (screenblockWidth < surface_width)
	{
		float width_scale_ratio = static_cast<float>(surface_width) / static_cast<float>(screenblockWidth);
		screenblockWidth *= width_scale_ratio;
		screenblockHeight *= width_scale_ratio;
	}

	if (screenblocks_surface == NULL)
		screenblocks_surface = I_AllocateSurface(320, 200, 8);
	if (scaled_screenblocks_surface == NULL)
		scaled_screenblocks_surface = I_AllocateSurface(surface_width, surface_height, 8);

	screenblocks_surface->clear();
	scaled_screenblocks_surface->clear();

	screenblocks_surface->lock();
	scaled_screenblocks_surface->lock();

	scaled_screenblocks_surface->getDefaultCanvas();

	if (lumpnum >= 0)
	{
		// Support high resolution flats
		unsigned int length = W_LumpLength(lumpnum);
		const byte* patch_data = W_CacheLumpNum<byte>(lumpnum, PU_CACHE);

		screenblocks_surface->getDefaultCanvas()->FlatFill(0, 0, 320, 200, length, patch_data);
	}
	else
	{
		screenblocks_surface->getDefaultCanvas()->Clear(0, 0, 320, 200, argb_t(0, 0, 0));
	}

	// Blit the smaller screenblocks into the big one
	scaled_screenblocks_surface->blitcrop(screenblocks_surface, 0, 0, 320, 200,
	   0, 0, screenblockWidth, screenblockHeight);

	screenblocks_surface->unlock();
	scaled_screenblocks_surface->unlock();
}

void R_DrawBorder(int x1, int y1, int x2, int y2)
{
	IWindowSurface* primary_surface = R_GetRenderingSurface();

	if (!scaled_screenblocks_surface || !screenblocks_surface)
		R_InitializeScreenblocksCanvas();

	scaled_screenblocks_surface->lock();

	primary_surface->blit(scaled_screenblocks_surface, x1, y1,
	   x1 + x2, y1 + y2,
	   x1, y1, x1 + x2, y1 + y2);

	scaled_screenblocks_surface->unlock();
}


//
// R_DrawViewBorder
// Draws the border around the view
//  for different size windows?
//
void V_MarkRect (int x, int y, int width, int height);

void R_DrawViewBorder()
{
	if (!R_BorderVisible())
		return;

	IWindowSurface* surface = R_GetRenderingSurface();
	const DCanvas* canvas = surface->getDefaultCanvas();
	const int surface_width = surface->getWidth();
	const int surface_height = surface->getHeight();
	const int top = 0, bottom = ST_StatusBarY(surface_width, surface_height);
	const int left = 0, right = surface_width;

	// draw top border
	R_DrawBorder(left, top, right, viewwindowy);
	// draw bottom border
	R_DrawBorder(left, viewwindowy + viewheight, right, bottom);
	// draw left border
	R_DrawBorder(left, viewwindowy, viewwindowx, viewwindowy + viewheight);
	// draw right border
	R_DrawBorder(viewwindowx + viewwidth, viewwindowy, right, viewwindowy + viewheight);

	const gameborder_t& border = gameinfo.border;
	const int offset = border.offset;
	const int size = border.size;

	if (size == 0)
		return;

	// draw beveled edge for the viewing window's top and bottom edges
	for (int x = viewwindowx; x < viewwindowx + viewwidth; x += size)
	{
		canvas->DrawPatch(W_CachePatch(border.t), x, viewwindowy - offset);
		canvas->DrawPatch(W_CachePatch(border.b), x, viewwindowy + viewheight);
	}

	// draw beveled edge for the viewing window's left and right edges
	for (int y = viewwindowy; y < viewwindowy + viewheight; y += size)
	{
		canvas->DrawPatch(W_CachePatch(border.l), viewwindowx - offset, y);
		canvas->DrawPatch(W_CachePatch(border.r), viewwindowx + viewwidth, y);
	}

	// draw beveled edge for the viewing window's corners
	canvas->DrawPatch(W_CachePatch(border.tl), viewwindowx - offset, viewwindowy - offset);
	canvas->DrawPatch(W_CachePatch(border.tr), viewwindowx + viewwidth, viewwindowy - offset);
	canvas->DrawPatch(W_CachePatch(border.bl), viewwindowx - offset, viewwindowy + viewheight);
	canvas->DrawPatch(W_CachePatch(border.br), viewwindowx + viewwidth, viewwindowy + viewheight);

	V_MarkRect(left, top, right, bottom);
}


enum r_optimize_kind {
	OPTIMIZE_NONE,
	OPTIMIZE_SSE2,
	OPTIMIZE_MMX,
	OPTIMIZE_ALTIVEC
};

static r_optimize_kind optimize_kind = OPTIMIZE_NONE;
static std::vector<r_optimize_kind> optimizations_available;

static const char *get_optimization_name(r_optimize_kind kind)
{
	switch (kind)
	{
		case OPTIMIZE_SSE2:    return "sse2";
		case OPTIMIZE_MMX:     return "mmx";
		case OPTIMIZE_ALTIVEC: return "altivec";
		case OPTIMIZE_NONE:
		default:
			return "none";
	}
}

static std::string get_optimization_name_list(const bool includeNone)
{
	std::string str;
	std::vector<r_optimize_kind>::const_iterator it = optimizations_available.begin();
	if (!includeNone)
		++it;

	for (; it != optimizations_available.end(); ++it)
	{
		str.append(get_optimization_name(*it));
		if (it+1 != optimizations_available.end())
			str.append(", ");
	}
	return str;
}

static void print_optimizations()
{
	PrintFmt(PRINT_HIGH, "r_optimize detected \"{}\"\n", get_optimization_name_list(false));
}

static bool detect_optimizations()
{
	if (!optimizations_available.empty())
		return false;

	optimizations_available.clear();

	// Start with default non-optimized:
	optimizations_available.push_back(OPTIMIZE_NONE);

	// Detect CPU features in ascending order of preference:
	#ifdef __MMX__
	if (SDL_HasMMX())
		optimizations_available.push_back(OPTIMIZE_MMX);
	#endif
	#ifdef __SSE2__
	if (SDL_HasSSE2())
		optimizations_available.push_back(OPTIMIZE_SSE2);
	#endif
	#ifdef __ALTIVEC__
	if (SDL_HasAltiVec())
		optimizations_available.push_back(OPTIMIZE_ALTIVEC);
	#endif

	return true;
}

//
// R_IsOptimizationAvailable
//
// Returns true if Odamex was compiled with support for the optimization
// and the current CPU also supports it.
//
static bool R_IsOptimizationAvailable(r_optimize_kind kind)
{
	return std::find(optimizations_available.begin(), optimizations_available.end(), kind)
			!= optimizations_available.end();
}


CVAR_FUNC_IMPL(r_optimize)
{
	const char* val = var.cstring();

	// Only print the detected list the first time:
	if (detect_optimizations())
		print_optimizations();

	// Set the optimization based on availability:
	if (stricmp(val, "none") == 0)
		optimize_kind = OPTIMIZE_NONE;
	else if (stricmp(val, "sse2") == 0 && R_IsOptimizationAvailable(OPTIMIZE_SSE2))
		optimize_kind = OPTIMIZE_SSE2;
	else if (stricmp(val, "mmx") == 0 && R_IsOptimizationAvailable(OPTIMIZE_MMX))
		optimize_kind = OPTIMIZE_MMX;
	else if (stricmp(val, "altivec") == 0 && R_IsOptimizationAvailable(OPTIMIZE_ALTIVEC))
		optimize_kind = OPTIMIZE_ALTIVEC;
	else if (stricmp(val, "detect") == 0)
		// Default to the most preferred:
		optimize_kind = optimizations_available.back();
	else
	{
		PrintFmt(PRINT_HIGH, "Invalid value for r_optimize. Available options are \"{}, detect\"\n",
		         get_optimization_name_list(true));

		// Restore the original setting:
		var.Set(get_optimization_name(optimize_kind));
		return;
	}

	const char* optimize_name = get_optimization_name(optimize_kind);
	if (stricmp(val, optimize_name) != 0)
	{
		// update the cvar string
		// this will trigger the callback to run a second time
		PrintFmt(PRINT_HIGH, "r_optimize set to \"{}\" based on availability\n", optimize_name);
		var.Set(optimize_name);
	}
	else
	{
		// cvar string is current, now intialize the drawing function pointers
		R_InitVectorizedDrawers();
		R_InitColumnDrawers();
	}
}


//
// R_InitVectorizedDrawers
//
// Sets up the function pointers based on CPU optimization selected.
//
void R_InitVectorizedDrawers()
{
	if (optimize_kind == OPTIMIZE_NONE)
	{
		// [SL] set defaults to non-vectorized drawers
		R_DrawSpanD				= R_DrawSpanD_c;
		R_DrawSlopeSpanD		= R_DrawSlopeSpanD_c;
		r_dimpatchD             = r_dimpatchD_c;
	}
	#ifdef __SSE2__
	if (optimize_kind == OPTIMIZE_SSE2)
	{
		R_DrawSpanD				= R_DrawSpanD_SSE2;
		R_DrawSlopeSpanD		= R_DrawSlopeSpanD_SSE2;
		r_dimpatchD             = r_dimpatchD_SSE2;
	}
	#endif
	#ifdef __MMX__
	else if (optimize_kind == OPTIMIZE_MMX)
	{
		R_DrawSpanD				= R_DrawSpanD_c;		// TODO
		R_DrawSlopeSpanD		= R_DrawSlopeSpanD_c;	// TODO
		r_dimpatchD             = r_dimpatchD_MMX;
	}
	#endif
	#ifdef __ALTIVEC__
	else if (optimize_kind == OPTIMIZE_ALTIVEC)
	{
		R_DrawSpanD				= R_DrawSpanD_c;		// TODO
		R_DrawSlopeSpanD		= R_DrawSlopeSpanD_c;	// TODO
		r_dimpatchD             = r_dimpatchD_ALTIVEC;
	}
	#endif

	// Check that all pointers are definitely assigned!
	assert(R_DrawSpanD != NULL);
	assert(R_DrawSlopeSpanD != NULL);
	assert(r_dimpatchD != NULL);
}

// [RH] Initialize the column drawer pointers
void R_InitColumnDrawers ()
{
	if (!I_VideoInitialized())
		return;

	if (I_GetPrimarySurface()->getBitsPerPixel() == 8)
	{
		R_DrawColumn			= R_DrawColumnP;
		R_DrawFuzzColumn		= R_DrawFuzzColumnP;
		R_DrawTranslucentColumn	= R_DrawTranslucentColumnP;
		R_DrawTranslatedColumn	= R_DrawTranslatedColumnP;
		R_DrawTlatedLucentColumn = R_DrawTlatedLucentColumnP;
		R_DrawSkyForegroundColumn= R_DrawSkyForegroundColumnP;
		R_DrawSlopeSpan			= R_DrawSlopeSpanP;
		R_DrawTranslucentSlopeSpan = R_DrawTranslucentSlopeSpanP;
		R_DrawSpan				= R_DrawSpanP;
		R_DrawTranslucentSpan	= R_DrawTranslucentSpanP;
		R_FillColumn			= R_FillColumnP;
		R_FillSpan				= R_FillSpanP;
		R_FillTranslucentSpan	= R_FillTranslucentSpanP;
	}
	else
	{
		// 32bpp rendering functions:
		R_DrawColumn			= R_DrawColumnD;
		R_DrawFuzzColumn		= R_DrawFuzzColumnD;
		R_DrawTranslucentColumn	= R_DrawTranslucentColumnD;
		R_DrawTranslatedColumn	= R_DrawTranslatedColumnD;
		R_DrawTlatedLucentColumn = R_DrawTlatedLucentColumnD;
		R_DrawSkyForegroundColumn= R_DrawSkyForegroundColumnD;
		R_DrawSlopeSpan			= R_DrawSlopeSpanD;
		R_DrawTranslucentSlopeSpan = R_DrawTranslucentSlopeSpanD;
		R_DrawSpan				= R_DrawSpanD;
		R_DrawTranslucentSpan	= R_DrawTranslucentSpanD;
		R_FillColumn			= R_FillColumnD;
		R_FillSpan				= R_FillSpanD;
		R_FillTranslucentSpan	= R_FillTranslucentSpanD;
	}
}
