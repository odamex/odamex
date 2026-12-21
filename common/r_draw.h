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

#include "r_intrin.h"
#include "r_defs.h"

#include <array>

struct rendercontext_t;

// ----------------------------------------------------------------------------
//
// Fuzz Table
//
// Framebuffer postprocessing. Creates a fuzzy image by copying pixels from
// adjacent ones to left and right. Used with an all black colormap, this could
// create the SHADOW effect, i.e. spectres and invisible players.
//
// The cursor is mutated while a column draws, so each render context owns one;
// the offset table itself is shared and read-only.
//
// ----------------------------------------------------------------------------

class FuzzTable
{
public:
	FuzzTable() = default;

	forceinline void incrementRow()
	{
		pos = (pos + 1) % FuzzTable::size;
	}

	forceinline void incrementColumn()
	{
		pos = (pos + 3) % FuzzTable::size;
	}

	[[nodiscard]] forceinline int getValue(int pitch) const
	{
		// [SL] quickly convert the table value (-1 or 1) into (-pitch or pitch).
		// [AM] Replaced with a multiply that returns accurate results.  Hopefully
		//      we can find a way to improve upon an imul someday.
		return pitch * table[pos];
	}

private:
	static constexpr size_t size = 64;
	static constexpr std::array<int, FuzzTable::size> table = {
			1,-1, 1,-1, 1, 1,-1, 1,
			1,-1, 1, 1, 1,-1, 1, 1,
			1,-1,-1,-1,-1, 1,-1,-1,
			1, 1, 1, 1,-1, 1,-1, 1,
			1,-1,-1, 1, 1,-1,-1,-1,
		   -1, 1, 1, 1, 1,-1, 1, 1,
		   -1, 1, 1, 1,-1, 1, 1, 1,
		   -1, 1, 1,-1, 1, 1,-1, 1,
	};
	int pos{0};
};

typedef struct
{
	const palindex_t*	source;

	// palletized texture data
	const palindex_t*	texturedata;

	// raw argb texture data (null if not argb)
	const argb_t*		argbtexturedata;

	// transparency mask plane, parallel to texturedata (null if every pixel
	// is drawn); read only by masked columns
	const uint8_t*		masktexturedata;

	uint8_t*			destination;

	// Steps, in pixels, to the neighbouring element one row down and one column
	// right. The view buffer is column-major, so this is (1, pitch).
	// pitch_in_pixels stays because some callers read it directly -- the fuzz
	// effect samples a screen row away, R_DrawPixel addresses with it.
	int					pitch_in_pixels;
	int					colstep;

	shaderef_t			colormap;

	int					x;
	int					yl;
	int					yh;

	fixed_t				iscale;
	fixed_t				texturemid;
	fixed_t				texturefrac;
	fixed_t				textureheight;

	fixed_t				translevel;

	translationref_t	translation;

	palindex_t			color;				// for r_drawflat
	bool				masked;

	FuzzTable*			fuzz;
	const shaderef_t*	basecolormap;
} drawcolumn_t;

//
// R_ColumnMask
//
// The column's transparency mask, parallel to dcol.source, or nullptr when
// every pixel of it is drawn.
//
inline const uint8_t* R_ColumnMask(const drawcolumn_t& dcol)
{
	if (dcol.masktexturedata == nullptr or dcol.texturedata == nullptr)
		return nullptr;
	return dcol.masktexturedata + (dcol.source - dcol.texturedata);
}

// A solid-color row: planes under r_drawflat and nodrawers, particles, and the
// netgraph.
// Textured planes are drawn a column at a time (drawplanecol_t).
typedef struct
{
	uint8_t*			destination;

	// See drawcolumn_t: row step then column step.
	int					pitch_in_pixels;
	int					colstep;

	shaderef_t			colormap;

	int					y;
	int					x1;
	int					x2;

	fixed_t				translevel;

	palindex_t			color;

	const shaderef_t*	basecolormap;
} drawspan_t;


// Shades native ARGB texels for one colormap.
class ARGBShader;

// ----------------------------------------------------------------------------
//
// Level plane column drawing
//
// Spans need no per-pixel divide, because a screen row of a level plane has
// constant depth -- but against a column-major framebuffer every pixel of a span
// is a separate cache line.
//
// Columns need no divide either. Collecting the span mapping's arithmetic on
// distance rather than on x gives, for a fixed column,
//
//     u(y) = ubase + eu * yslope[y]
//     v(y) = vbase + ev * yslope[y]
//
// so the whole dependence on y is one yslope[] load.
//
// ----------------------------------------------------------------------------

struct drawplanecol_t
{
	const palindex_t* source;
	const argb_t*     argbsource;  // null if the texture carries no ARGB plane

	uint8_t*    destination;

	// See drawcolumn_t: row step then column step.
	int         pitch_in_pixels;
	int         colstep;

	int         x;
	int         yl;
	int         yh;

	// Already scaled so that (ubase + eu * yslope[y]) is a 16.16 value: yslope
	// is 16.16, so FIXED2DOUBLE's 1/65536 and the conversion's 65536 cancel and
	// eu/ev multiply the raw table entry.
	double				ubase, vbase;
	double				eu, ev;

	int					umask, vmask;
	int					ushift, vshift;

	// Lighting. A level plane's colormap is a pure function of screen y -- x
	// appears nowhere in Doom's selection, which goes by a row's distance -- so
	// one table serves the whole plane. Entries are the relative colormap index
	// pre-multiplied by 256, so cbase[lightoff[y] + c] is
	// basecolormap.with(rel).index(c).
	const uint16_t*		lightoff;		// indexed by view-relative y, as yl/yh are;
									// NULL when the plane is one flat colormap
	const palindex_t*	cbase;			// basecolormap.m_colormap
	const argb_t*		sbase;			// basecolormap.m_shademap

	const ARGBShader*	argbshade;

	// Sloped planes.
	float				iu, iv, id;
	float				iustep, ivstep, idstep;
	fixed_t				lmap, lmapstep;	// colormap index in 16.16, before lbias
	int					lbias;			// +1 rounding, less extralight
	bool				slopelight;		// false when the light is one colormap

	fixed_t				translevel;
};

// ----------------------------------------------------------------------------
//
// Level planes, four rows at a time
//
// Walking DOWN a column makes yslope[y] vary per pixel -- a reciprocal ramp, not
// linear in y -- so there is no DDA and every pixel pays two double multiplies
// and two cvttsd2si.
//
// But a 16-byte store only needs its four pixels VERTICALLY ADJACENT; it does not
// need the loop to walk down a column. So put four consecutive screen rows in the
// four lanes and march in x instead:
//
//   * yslope[y] becomes a per-LANE CONSTANT, so the mapping is the span
//     mapping's own 16.16 integer DDA again -- one paddd. Exactly: the 16.16 step is
//     eu_step * yslope[y], a per-row constant independent of x.
//
//   * lightoff is a pure function of y, and y is now the lane index, so per-y
//     lighting collapses into four loop-invariant colormap bases and costs
//     nothing. No CONSTLIGHT variant is needed -- constant light is just
//     shade[0] == shade[1] == shade[2] == shade[3].
//
// Four rows of one column are 16 contiguous bytes at 32bpp, which is what makes
// this worth doing.
//
// ----------------------------------------------------------------------------

struct drawplanegroup_t
{
	const palindex_t*	source;

	uint8_t*			destination;
	int					colstep;		// pixels from one column to the next

	int					xa, xb;			// inclusive column range to march
	int					y0;				// first of the four rows

	// Lane i carries screen row y0 + i. ufrac/vfrac are anchored at column xa
	// with the same expression the scalar column drawer uses, so the anchor is
	// bit-identical to it; the steps are the span mapping's.
	std::array<dsfixed_t, 4>	ufrac;
	std::array<dsfixed_t, 4>	vfrac;
	std::array<dsfixed_t, 4>	ustep;
	std::array<dsfixed_t, 4>	vstep;

	int					umask, vmask;
	int					ushift, vshift;

	// Already offset by lightoff[y0 + i], so the drawer indexes them with the
	// raw texel. NULL lightoff folds to four copies of the same base.
	std::array<const argb_t*, 4>		shade;		// 32bpp
	std::array<const palindex_t*, 4>	cmap;		// 8bpp

	// True-colour flats
	const argb_t*		argbsource;
	const ARGBShader*	argbshade;
	std::array<int, 4>					argbband;
};



//
// R_PixelCeil
//
// ceil(num / den) in whole pixels, for raw fixed-point numbers where
// num >= 0 and den > 0.
//
// For when you need to ceiling divide 16.16 floating point numbers and NOT
// discard remainders after a certain quotient.
//
// Used for calculating texturefrac post coordinates.
//
static inline int R_PixelCeil(fixed_t num, fixed_t den)
{
	return static_cast<int>((static_cast<int64_t>(num) + den - 1) / den);
}


// [RH] Temporary buffer for column drawing

struct rendercontext_t;

void R_RenderColumnRange(rendercontext_t& ctx, int start, int stop, const int* top, const int* bottom,
		const palindex_t* const* posts, void (*colblast)(rendercontext_t&), bool calc_light, int columnmethod);

// [RH] Pointers to the different column and span drawers...

// The span blitting interface.
// Hook in assembler or system specific BLT here.
extern void (*R_DrawColumn)(rendercontext_t&);

// The Spectre/Invisibility effect.
extern void (*R_DrawFuzzColumn)(rendercontext_t&);

// [RH] Draw translucent column;
extern void (*R_DrawTranslucentColumn)(rendercontext_t&);

// Draw with color translation tables,
//	for player sprite rendering,
//	Green/Red/Blue/Indigo shirts.
extern void (*R_DrawTranslatedColumn)(rendercontext_t&);

extern void (*R_DrawTlatedLucentColumn)(rendercontext_t&);

// [EB] Draw sky foreground with palette 0 transparency
extern void (*R_DrawSkyForegroundColumn)(rendercontext_t&);

// Draws one column of a level plane. NULL whenever planes must go through the
// span path (r_drawflat and nodrawers)
extern void (*R_DrawLevelColumn)(rendercontext_t&);

// Draws one four-row group of a level plane across [xa, xb].
extern void (*R_DrawLevelGroup)(rendercontext_t&);
extern void (*R_DrawTranslucentLevelColumn)(rendercontext_t&);

// Draws one column of a sloped plane from dpcol.
extern void (*R_DrawSlopeColumn)(rendercontext_t&);
extern void (*R_DrawTranslucentSlopeColumn)(rendercontext_t&);

// Fills dpcol.argbshade for a plane lit from `light` (its m_colormap is cbase),
// or sets it NULL when the plane must stay palettized.
// Returns whether it is set.
bool R_PrepareARGBPlaneShading(rendercontext_t& ctx, const shaderef_t& light);

// The four-row group drawer for a true-color flat.
extern void (*R_DrawLevelGroupARGBD)(rendercontext_t&);
void R_DrawLevelGroupARGBD_c(rendercontext_t& ctx);

extern void (*R_FillColumn)(rendercontext_t&);
extern void (*R_FillSpan)(rendercontext_t&);
extern void (*R_FillTranslucentSpan)(rendercontext_t&);

// [RH] Initialize the above function pointers
void R_InitColumnDrawers ();

void R_InitVectorizedDrawers();


void	R_BlankColumn (rendercontext_t& ctx);
void	R_BlankSpan (rendercontext_t& ctx);

void R_DrawLevelGroupD_c(rendercontext_t& ctx);

void R_UpdateARGBShadeLUT();

// Shade tables for the true color drawers
struct argbshadelut_t;

// Allocates (PU_LEVEL, freed with the level's dynamic colormaps) and fills one.
argbshadelut_t* R_NewARGBShadeLUT(argb_t color, argb_t fade);

// Refills one, for a gamma change.
void R_BuildARGBShadeLUT(argbshadelut_t* lut, argb_t color, argb_t fade);

// White light under the level fade: NormalLight's tables, rebuilt by
// R_UpdateARGBShadeLUT.
argbshadelut_t* R_DefaultARGBShadeLUT();


class IWindowSurface;

void r_dimpatchD_c(IWindowSurface* surface, argb_t color, int alpha, int x1, int y1, int w, int h);

// ----------------------------------------------------------------------------
//
// Transposed view buffer
//
// EVERY surface is column-major -- a screen column is a contiguous run of pixels
// -- and the GPU turns the primary one the right way round at present time. This
// is not a setting: there is one drawer table and it addresses the view
// column-major.
//
// That includes every secondary surface: the scaled status bar, patch canvases,
// the wipe capture, the vid_320x200 / vid_640x400 emulated surface. IWindowSurface
// still exposes a row/column step pair, but only as the vocabulary for walking a
// surface -- the pair is now always (1, pitch), and nothing branches on it.
//
// ----------------------------------------------------------------------------

// Points ctx.draw's dcol/dspan/dpcol at the view rect of the surface.
void R_BindViewBuffer(rendercontext_t& ctx, IWindowSurface* surface);

// Fills the view with a solid colour (r_flashhom).
void R_ClearViewBuffer(IWindowSurface* surface, argb_t color);

#ifdef __SSE2__
// Four vertically adjacent pixels per iteration -- see R_DrawColumnQuadGeneric.
// Both read dcol, and both require a 32bpp column-major destination.
void R_DrawColumnD_SSE2(rendercontext_t& ctx);
void R_DrawTranslucentColumnD_SSE2(rendercontext_t& ctx);
void R_DrawLevelGroupD_SSE2(rendercontext_t& ctx);
// The same for columns and flats that sample a texture's native ARGB plane.
void R_DrawARGBColumnD_SSE2(rendercontext_t& ctx);
void R_DrawARGBTranslucentColumnD_SSE2(rendercontext_t& ctx);
void R_DrawLevelGroupARGBD_SSE2(rendercontext_t& ctx);
void r_dimpatchD_SSE2(IWindowSurface*, argb_t color, int alpha, int x1, int y1, int w, int h);
void R_StreamStoredLines8_SSE2(argb_t* dest, const palindex_t* source, int destpitchpixels,
                               int srcpitchpixels, int line_length, int line_count, const argb_t* palette);
void R_StreamStoredLines32_SSE2(argb_t* dest, const argb_t* source, int destpitchpixels,
                                int srcpitchpixels, int line_length, int line_count);
#endif

#ifdef __MMX__
void R_DrawColumnD_MMX(rendercontext_t& ctx);
void R_DrawTranslucentColumnD_MMX(rendercontext_t& ctx);
void R_DrawLevelGroupD_MMX(rendercontext_t& ctx);
void R_DrawARGBColumnD_MMX(rendercontext_t& ctx);
void R_DrawARGBTranslucentColumnD_MMX(rendercontext_t& ctx);
void R_DrawLevelGroupARGBD_MMX(rendercontext_t& ctx);
void r_dimpatchD_MMX(IWindowSurface*, argb_t color, int alpha, int x1, int y1, int w, int h);
#endif

#ifdef __ALTIVEC__
void R_DrawTranslucentColumnD_ALTIVEC(rendercontext_t& ctx);
void R_DrawLevelGroupD_ALTIVEC(rendercontext_t& ctx);
void R_DrawARGBColumnD_ALTIVEC(rendercontext_t& ctx);
void R_DrawARGBTranslucentColumnD_ALTIVEC(rendercontext_t& ctx);
void R_DrawLevelGroupARGBD_ALTIVEC(rendercontext_t& ctx);
void r_dimpatchD_ALTIVEC(IWindowSurface*, argb_t color, int alpha, int x1, int y1, int w, int h);
void R_StreamStoredLines32_ALTIVEC(argb_t* dest, const argb_t* source, int destpitchpixels,
                                   int srcpitchpixels, int line_length, int line_count);
#endif

#ifdef __ARM_NEON
void R_DrawColumnD_NEON(rendercontext_t& ctx);
void R_DrawTranslucentColumnD_NEON(rendercontext_t& ctx);
void R_DrawLevelGroupD_NEON(rendercontext_t& ctx);
void R_DrawARGBColumnD_NEON(rendercontext_t& ctx);
void R_DrawARGBTranslucentColumnD_NEON(rendercontext_t& ctx);
void R_DrawLevelGroupARGBD_NEON(rendercontext_t& ctx);
void r_dimpatchD_NEON(IWindowSurface*, argb_t color, int alpha, int x1, int y1, int w, int h);
void R_StreamStoredLines8_NEON(argb_t* dest, const palindex_t* source, int destpitchpixels,
                               int srcpitchpixels, int line_length, int line_count, const argb_t* palette);
void R_StreamStoredLines32_NEON(argb_t* dest, const argb_t* source, int destpitchpixels,
                                int srcpitchpixels, int line_length, int line_count);
#endif

// Vectorizable function pointers:
extern void (*R_DrawLevelGroupD)(rendercontext_t&);
extern void (*r_dimpatchD)(IWindowSurface* surface, argb_t color, int alpha, int x1, int y1, int w, int h);

// The texture upload: copies line_count stored lines of line_length pixels to a
// destination whose address and pitch are 16-byte aligned, converting 8bpp
// through the palette.
// NULL where the selected optimization is not available, and
// IWindowSurface::copyLinesTo32 then copies using the C drawers.
extern void (*R_StreamStoredLines8)(argb_t* dest, const palindex_t* source, int destpitchpixels,
                                    int srcpitchpixels, int line_length, int line_count, const argb_t* palette);
extern void (*R_StreamStoredLines32)(argb_t* dest, const argb_t* source, int destpitchpixels,
                                     int srcpitchpixels, int line_length, int line_count);

inline byte bosstable[256];
inline byte friendtable[256];
inline byte greentable[MAXPLAYERS+1][256];
inline byte redtable[MAXPLAYERS + 1][256];
inline byte*			translationtables;
// 1 player setup menu + 255 players + 3 classic translations + 21 font translations
inline constexpr size_t TRANSLATIONTABLES_SIZE = size_t{256} * (1 + MAXPLAYERS + 3 + 21);
extern argb_t           translationRGB[MAXPLAYERS+1][16];

enum
{
	TRANSLATION_Shaded,
	TRANSLATION_Players,
	TRANSLATION_PlayersExtra,
	TRANSLATION_Standard,
	TRANSLATION_LevelScripted,
	TRANSLATION_Decals,

	NUM_TRANSLATION_TABLES
};

#define TRANSLATION(a,b)	(((a)<<8)|(b))

constexpr int MAX_ACS_TRANSLATIONS = 32;


// Initialize color translation tables,
//	for player rendering etc.
void R_InitTranslationTables (void);
void R_FreeTranslationTables (void);

void R_CopyTranslationRGB (int fromplayer, int toplayer);
void R_RebuildPlayerTintTables(int player);

// [RH] Actually create a player's translation table.
void R_BuildPlayerTranslation(int player, argb_t dest_color, int colorpreset);

// [Nes] Classic player translation table.
void R_BuildClassicPlayerTranslation(int player, int color);

// The green ramp that player colors are built out of.
constexpr palindex_t PLAYER_COLOR_START = 0x70;
constexpr palindex_t PLAYER_COLOR_END = 0x7F;

//
// A self-contained color translation
//
// Unlike the global translationtables / translationRGB pair, which are fixed
// arrays indexed by player id and only ever recolor the player range, this owns
// both halves of a translation over any part of the palette and can be handed
// out by pointer.
//
// Corpses use these today, but can be expanded for:
// 
// 1. blood colors
// 2. recolored fonts
// 3. player translations
//
// An rgb entry with zero alpha means that index is not translated in 32bpp and
// falls back to the 8bpp remap, so a translation may cover as much or as
// little of the palette as it likes.
//
struct translationtable_t
{
	std::array<palindex_t, 256> remap{}; // 8bpp palette remap
	std::array<argb_t, 256>     rgb;     // 32bpp colors, alpha 0 where untranslated

	[[nodiscard]] translationref_t ref() const { return {remap.data(), rgb.data()}; }
};

// Resets a translation to the identity, translating nothing.
void R_ClearTranslation(translationtable_t& tlate);

// Recolors from start to end into a ramp running towards dest_color, the way player
// colors are built.
void R_BuildTranslationRamp(translationtable_t& tlate, palindex_t start, palindex_t end,
                            argb_t dest_color);

//
// Shared translation lifetime
//
enum translationlife_t
{
	TRANSLIFE_MAP,    // until the map is unloaded - corpses and the like
	TRANSLIFE_WAD,    // until the resource set changes - dehacked and font recolors
	TRANSLIFE_STATIC, // for the run - fonts and other engine-defined colors
};

//
// Shared translations, built on demand and reused between everyone asking for
// the same one.
//
// If you request a translation with a color that exists in a shorter lifetime,
// that translation gets "promoted" rather than rebuilt.
//
translationref_t R_GetRampTranslation(translationlife_t life, palindex_t start, palindex_t end,
                                      argb_t color);

// Drops every shared translation that does not outlive the specified lifetime.
void R_ExpireTranslations(translationlife_t life);

// Rebuilds every shared translation against the current palette.
// The tables keep their addresses, so refs already handed out pick up the new colors.
void R_RebuildTranslations();

// The color a player is drawn in, once the game mode and the r_force*color
// cvars have had their say.
// isconsoleplayer is asked because playerids are recycled between the players
// who hold them (depending on connect/disconnect during a game).
argb_t R_GetPlayerDrawColor(argb_t user_color, team_t team, bool isconsoleplayer);

// A translation for one player identity.
translationref_t R_GetPlayerTranslation(translationlife_t life, argb_t user_color, team_t team,
                                        bool isconsoleplayer);

// The identity a corpse's owner died with.
// Corpses do not survive the map, so neither do their translations.
inline translationref_t R_GetCorpseTranslation(argb_t user_color, team_t team, bool isconsoleplayer)
{
	return R_GetPlayerTranslation(TRANSLIFE_MAP, user_color, team, isconsoleplayer);
}

// If the view size is not full screen, draws a border around it.
void R_DrawViewBorder (void);
void R_DrawBorder (int x1, int y1, int x2, int y2);
