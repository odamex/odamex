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
//		All the clipping: columns, horizontal spans, sky columns.
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include "r_context.h"

#include <algorithm>
#include <atomic>

#include <math.h>

#include "m_mempool.h"

#include "i_system.h"


#include "p_local.h"
#include "r_local.h"
#include "r_sky.h"
#include "v_video.h"

#include "m_vectors.h"

#include "p_mapformat.h"

#include "p_lnspec.h"

#include "resources/res_texture.h"

// OPTIMIZE: closed two sided lines as single sided

// killough 1/6/98: replaced globals with statics where appropriate

extern fixed_t FocalLengthY;
extern float xfoc, yfoc;

EXTERN_CVAR(r_clipmaskedspecial)

//
// R_OrthogonalLightnumAdjustment
//
int R_OrthogonalLightnumAdjustment(const rendercontext_t& ctx)
{
	// [RH] Only do it if not foggy and allowed
    if (not ctx.bsp.foggy and not (level.flags & LEVEL_EVENLIGHTING))
	{
		if (ctx.bsp.curline->linedef->slopetype == ST_HORIZONTAL)
			return -1;
		if (ctx.bsp.curline->linedef->slopetype == ST_VERTICAL)
			return 1;
	}

	return 0;	// no adjustment for diagonal lines
}


//
// R_FillWallHeightArray
//
// Calculates the wall-texture screen coordinates for a span of columns.
//
// h1 and h2 are the screen heights above the view center at the centers of
// columns start and stop + 1.
// Each column in first..last is evaluated from start on its own, so a slice
// that only fills part of the wall gets the same rows as one that fills all of it.
//
static void R_FillWallHeightArray(
	int *array,
	int start, int stop,
	int first, int last,
	double h1, double h2)
{
	if (first > last)
		return;

	const double step = (h2 - h1) / (stop - start + 1);

	// Project from the fractional view center and round to the NEAREST row so
	// a boundary row belongs to the tier its pixel center falls in.
	const double frac = FIXED2DOUBLE(centeryfrac) - h1 + 0.5;

	const auto top = static_cast<double>(ceilingclipinitial[0]);
	const auto bottom = static_cast<double>(floorclipinitial[0]);

	for (int i = first; i <= last; i++)
		array[i] = static_cast<int>(std::clamp(frac - (step * (i - start)), top, bottom));
}


namespace {

//
// R_BlastMaskedSegColumn
//
inline void R_BlastMaskedSegColumn(rendercontext_t& ctx, void (*drawfunc)(rendercontext_t&))
{
	// R_PrepWall uses floats to calculate scale1 and scale2, which left
	// the scalestep values vulnerable to floating-point rounding errors.
	// If a wall is tall enough and a resolution big enough, the scalestep
	// can be off enough that by accumulation, it draws a row with no data.
	// Your midtex gap! :)
	ctx.sprite.spryscale = ctx.seg.masked_midscales[ctx.draw.dcol.x];

	if (ctx.draw.dcol.source == nullptr or ctx.sprite.spryscale <= 0)
		return;

	ctx.draw.dcol.iscale = R_ScaleToIScale(ctx.sprite.spryscale);

	// R_FillWallHeightArray uses centeryfrac and so should we.
	// Otherwise we can have textures drawing at different
	// heights when mouselook is on.

	// calculate unclipped screen coordinates for the whole dense column
	const int64_t topscreen =
	    static_cast<int64_t>(centeryfrac) - ((static_cast<int64_t>(ctx.draw.dcol.texturemid) * ctx.sprite.spryscale) >> FRACBITS);
	const int64_t bottomscreen =
	    topscreen + ((static_cast<int64_t>(ctx.sprite.spryscale) * ctx.draw.dcol.textureheight) >> FRACBITS);

	// iscale is already in the texture's scaled space (spryscale was
	// divided by the y-scale), so this tracks y-scaling automatically.
	R_BlastDenseColumn(ctx, topscreen, bottomscreen, drawfunc);
}


//
// R_BlastSolidSegColumn
//
inline void R_BlastSolidSegColumn(rendercontext_t& ctx, void (*drawfunc)(rendercontext_t&))
{
	const fixed_t scale = ctx.seg.wallscalex[ctx.draw.dcol.x];
	if (scale <= 0)
		return;

	// TODO: move iscale calculation outside this function
	ctx.draw.dcol.iscale = FixedMul(R_ScaleToIScale(scale), ctx.seg.wallscaley);
	ctx.draw.dcol.texturefrac = ctx.draw.dcol.texturemid +
	                   FixedMul(((ctx.draw.dcol.yl + 1) << FRACBITS) - centeryfrac, ctx.draw.dcol.iscale);

	if (ctx.draw.dcol.yl <= ctx.draw.dcol.yh)
		drawfunc(ctx);
}

} // namespace

inline void SolidColumnBlaster(rendercontext_t& ctx)
{
	R_BlastSolidSegColumn(ctx, ctx.draw.colfunc);
}

inline void MaskedColumnBlaster(rendercontext_t& ctx)
{
	R_BlastMaskedSegColumn(ctx, ctx.draw.colfunc);
}

namespace {

inline int R_ColumnRangeMinimumHeight(int start, int stop, const int* top)
{
	int minheight = viewheight - 1;
	for (int x = start; x <= stop; x++)
		minheight = std::min(minheight, top[x]);

	return std::max(minheight, 0);
}

inline int R_ColumnRangeMaximumHeight(int start, int stop, const int* bottom)
{
	int maxheight = 0;
	for (int x = start; x <= stop; x++)
		maxheight = std::max(maxheight, bottom[x]);

	return std::min(maxheight, viewheight - 1);
}

} // namespace


//
// R_RenderColumnRange
//
//
void R_RenderColumnRange(rendercontext_t& ctx, int start, int stop, const int* top, const int* bottom,
		const palindex_t* const* posts, void (*colblast)(rendercontext_t&), bool calc_light, int columnmethod)
{
	if (start > stop)
		return;

	if (calc_light)
	{
		if (fixedlightlev)
		{
			ctx.draw.dcol.colormap = ctx.draw.basecolormap.with(fixedlightlev);
			calc_light = false;
		}
		else if (fixedcolormap.isValid())
		{
			ctx.draw.dcol.colormap = fixedcolormap;
			calc_light = false;
		}
		else
		{
			if (not ctx.seg.walllights)
				ctx.seg.walllights = scalelight[0];
		}
	}

	if (columnmethod == 0)
	{
		for (int x = start; x <= stop; x++)
		{
			if (calc_light)
			{
				const int light_index = std::clamp(ctx.seg.rw_light >> LIGHTSCALESHIFT, 0, MAXLIGHTSCALE - 1);
				ctx.draw.dcol.colormap = ctx.draw.basecolormap.with(ctx.seg.walllights[light_index]);
				ctx.seg.rw_light += ctx.seg.rw_lightstep;
			}

			ctx.draw.dcol.x = x;
			ctx.draw.dcol.yl = std::max(0, top[x]);
			ctx.draw.dcol.yh = std::min(viewheight -1, bottom[x]);
			ctx.draw.dcol.source = posts[x];
			colblast(ctx);
		}
	}
	else if (columnmethod == 2)
	{
		// [SL] Render the range of columns in 64x64 pixel blocks, aligned to a grid
		// on the screen. This is to make better use of spatial locality in the cache.
		#define BLOCKBITS 6
		#define BLOCKSIZE (1 << BLOCKBITS)
		#define BLOCKMASK (BLOCKSIZE - 1)

		// pre-calculate the color map number for lighting for each screen column
		static int light_lookup[MAXWIDTH];
		if (calc_light)
		{
			for (int x = start; x <= stop; x++)
			{
				const int index = std::clamp(ctx.seg.rw_light >> LIGHTSCALESHIFT, 0, MAXLIGHTSCALE - 1);
				light_lookup[x] = ctx.seg.walllights[index];
				ctx.seg.rw_light += ctx.seg.rw_lightstep;
			}
		}

		for (int bx = start; bx <= stop; bx = (bx & ~BLOCKMASK) + BLOCKSIZE)
		{
			const int blockstartx = bx;
			const int blockstopx = std::min((bx & ~BLOCKMASK) + BLOCKSIZE - 1, stop);

			const int miny = R_ColumnRangeMinimumHeight(blockstartx, blockstopx, top);
			const int maxy = R_ColumnRangeMaximumHeight(blockstartx, blockstopx, bottom);

			for (int by = miny; by <= maxy; by = (by & ~BLOCKMASK) + BLOCKSIZE)
			{
				const int blockstarty = by;
				const int blockstopy = std::min((by & ~BLOCKMASK) + BLOCKSIZE - 1, viewheight - 1);

				for (int x = blockstartx; x <= blockstopx; x++)
				{
					if (calc_light)
						ctx.draw.dcol.colormap = ctx.draw.basecolormap.with(light_lookup[x]);

					ctx.draw.dcol.x = x;
					ctx.draw.dcol.yl = std::max(top[x], blockstarty);
					ctx.draw.dcol.yh = std::min(bottom[x], blockstopy);
					ctx.draw.dcol.source = posts[x];
					colblast(ctx);
				}
			}
		}
	}
}

//
// R_RenderSolidSegRange
//
// Clips each of the three possible seg tiers of the column (top, mid, and bottom),
// sets the appropriate drawcolumn variables and calls R_RenderColumnRange for each
// tier to render the range of columns.
//
// The clipping of the seg tiers also vertically clips the ceiling and floor
// planes.
//
void R_RenderSolidSegRange(rendercontext_t& ctx, int start, int stop)
{
	static int lower[MAXWIDTH];
	const int count = stop - start + 1;
	const int initial_light = ctx.seg.rw_light;

	if (start > stop)
		return;

	ctx.draw.dcol.masked = false;

	// clip the front of the walls to the ceiling and floor
	for (int x = start; x <= stop; x++)
	{
		ctx.seg.walltopf[x] = std::max(ctx.seg.walltopf[x], ctx.plane.ceilingclip[x]);
		ctx.seg.wallbottomf[x] = std::min(ctx.seg.wallbottomf[x], ctx.plane.floorclip[x]);
	}

	// mark ceiling-plane areas
	if (ctx.seg.markceiling)
	{
		for (int x = start; x <= stop; x++)
		{
			const int top = std::max(ctx.plane.ceilingclip[x], 0);
			const int bottom = std::min({ctx.seg.walltopf[x] - 1, ctx.plane.floorclip[x] - 1, viewheight - 1});

			if (top <= bottom)
			{
				ctx.plane.ceilingplane->top[x] = top;
				ctx.plane.ceilingplane->bottom[x] = bottom;
			}
		}
	}

	// mark floor-plane areas
	if (ctx.seg.markfloor)
	{
		for (int x = start; x <= stop; x++)
		{
			const int top = std::max({ctx.seg.wallbottomf[x], ctx.plane.ceilingclip[x], 0});
			const int bottom = std::min(ctx.plane.floorclip[x] - 1, viewheight - 1);

			if (top <= bottom)
			{
				ctx.plane.floorplane->top[x] = top;
				ctx.plane.floorplane->bottom[x] = bottom;
			}
		}
	}

	if (ctx.seg.midtexture)		// 1-sided line
	{
		// draw the middle wall tier
		for (int x = start; x <= stop; x++)
			lower[x] = ctx.seg.wallbottomf[x] - 1;

		ctx.seg.rw_light = initial_light;

		ctx.seg.wallscaley = ctx.seg.midtexture->mScaleY;
		ctx.draw.dcol.textureheight = ctx.seg.midtexture->mHeight << FRACBITS;
		ctx.draw.dcol.texturemid = FixedMul(ctx.seg.rw_midtexturemid, ctx.seg.wallscaley) + ctx.bsp.curline->sidedef->rowoffset;
		ctx.draw.dcol.texturedata = ctx.seg.midtexture->mData;
		ctx.draw.dcol.argbtexturedata = ctx.seg.midtexture->mARGBData;

		R_RenderColumnRange(ctx, start, stop, ctx.seg.walltopf.data(), lower, ctx.seg.midposts.data(), SolidColumnBlaster, true, 0);

		// indicate that no further drawing can be done in this column
		memcpy(&ctx.plane.ceilingclip[start], &floorclipinitial[start], count * sizeof(ctx.plane.ceilingclip[0]));
		memcpy(&ctx.plane.floorclip[start], &ceilingclipinitial[start], count * sizeof(ctx.plane.floorclip[0]));
	}
	else			// 2-sided line
	{
		if (ctx.seg.toptexture)
		{
			// draw the upper wall tier
			ctx.seg.rw_light = initial_light;

			for (int x = start; x <= stop; x++)
			{
				ctx.seg.walltopb[x] = std::max(std::min(ctx.seg.walltopb[x], ctx.plane.floorclip[x]), ctx.seg.walltopf[x]);
				lower[x] = ctx.seg.walltopb[x] - 1;
			}

			ctx.seg.wallscaley = ctx.seg.toptexture->mScaleY;
			ctx.draw.dcol.textureheight = ctx.seg.toptexture->mHeight << FRACBITS;
			ctx.draw.dcol.texturemid = FixedMul(ctx.seg.rw_toptexturemid, ctx.seg.wallscaley) + ctx.bsp.curline->sidedef->rowoffset;
			ctx.draw.dcol.texturedata = ctx.seg.toptexture->mData;
			ctx.draw.dcol.argbtexturedata = ctx.seg.toptexture->mARGBData;

			R_RenderColumnRange(ctx, start, stop, ctx.seg.walltopf.data(), lower, ctx.seg.topposts.data(), SolidColumnBlaster, true, 0);

			memcpy(&ctx.plane.ceilingclip[start], ctx.seg.walltopb.data() + start, count * sizeof(ctx.plane.ceilingclip[0]));
		}
		else if (ctx.seg.markceiling)
		{
			// no upper wall
			memcpy(&ctx.plane.ceilingclip[start], ctx.seg.walltopf.data() + start, count * sizeof(ctx.plane.ceilingclip[0]));
		}

		if (ctx.seg.bottomtexture)
		{
			// draw the lower wall tier
			ctx.seg.rw_light = initial_light;

			for (int x = start; x <= stop; x++)
			{
				ctx.seg.wallbottomb[x] = std::min(std::max(ctx.seg.wallbottomb[x], ctx.plane.ceilingclip[x]), ctx.seg.wallbottomf[x]);
				lower[x] = ctx.seg.wallbottomf[x] - 1;
			}

			ctx.seg.wallscaley = ctx.seg.bottomtexture->mScaleY;
			ctx.draw.dcol.textureheight = ctx.seg.bottomtexture->mHeight << FRACBITS;
			ctx.draw.dcol.texturemid = FixedMul(ctx.seg.rw_bottomtexturemid, ctx.seg.wallscaley) + ctx.bsp.curline->sidedef->rowoffset;
			ctx.draw.dcol.texturedata = ctx.seg.bottomtexture->mData;
			ctx.draw.dcol.argbtexturedata = ctx.seg.bottomtexture->mARGBData;

			R_RenderColumnRange(ctx, start, stop, ctx.seg.wallbottomb.data(), lower, ctx.seg.bottomposts.data(), SolidColumnBlaster, true, 0);

			memcpy(&ctx.plane.floorclip[start], ctx.seg.wallbottomb.data() + start, count * sizeof(ctx.plane.floorclip[0]));
		}
		else if (ctx.seg.markfloor)
		{
			// no lower wall
			memcpy(&ctx.plane.floorclip[start], ctx.seg.wallbottomf.data() + start, count * sizeof(ctx.plane.floorclip[0]));
		}

		if (ctx.seg.maskedtexture)
		{
			// save texturecol for backdrawing of masked mid texture
			for (int x = start; x <= stop; x++)
			{
				const int colnum = ctx.seg.maskedtexture->wrapColumn(FixedMul(ctx.seg.texoffs[x], ctx.seg.maskedtexture->mScaleX) >> FRACBITS);
				ctx.seg.masked_midposts[x] = ctx.seg.maskedtexture->getColumn(colnum);
			}
		}
	}

	for (int x = start; x <= stop; x++)
	{
		// cph - if we completely blocked further sight through this column,
		// add this info to the solid columns array
		if ((ctx.seg.markceiling or ctx.seg.markfloor) and (ctx.plane.floorclip[x] <= ctx.plane.ceilingclip[x]))
		{
			ctx.bsp.solidcol[x] = 1;
			ctx.seg.didsolidcol = true;
		}
	}
}


//
// R_RenderMaskedSegRange
//
// Renders a masked seg
//
// NOLINTNEXTLINE(misc-const-correctness) - clears ds->midposts
void R_RenderMaskedSegRange(rendercontext_t& ctx, drawseg_t* ds, int x1, int x2)
{
	sector_t	tempsec;		// killough 4/13/98

	ctx.draw.dcol.color = (ctx.draw.dcol.color + 4) & 0xFF;	// color if using r_drawflat
	ctx.draw.dcol.masked = true;

	// Calculate light table.
	// Use different light tables
	//	 for horizontal / vertical / diagonal. Diagonal?
	// OPTIMIZE: get rid of LIGHTSEGSHIFT globally
	ctx.bsp.curline = ds->curline;

	// killough 4/11/98: draw translucent 2s normal textures
	// [RH] modified because we don't use user-definable
	//		translucency maps
	constexpr int MIN_OPAQUE_LUCENCY = 240; // from here up the line is drawn solid
	if (ctx.bsp.curline->linedef->lucency < MIN_OPAQUE_LUCENCY)
	{
		R_SetLucentDrawFuncs(ctx);
		ctx.draw.dcol.translevel = ctx.bsp.curline->linedef->lucency << 8;
	}
	else
	{
		R_ResetDrawFuncs(ctx);
	}

	ctx.bsp.frontsector = ctx.bsp.curline->frontsector;
	ctx.bsp.backsector = ctx.bsp.curline->backsector;
	ctx.bsp.foggy = R_SectorIsFoggy(ctx.bsp.frontsector);

	const Texture* texture = Res_CacheTexture(Res_GetAnimatedTextureResourceId(ctx.bsp.curline->sidedef->midtexture));
	const fixed_t texheight = FixedMul(texture->mHeight << FRACBITS, texture->mScaleY);

	// find texture positioning
	if (ctx.bsp.curline->linedef->flags & ML_DONTPEGBOTTOM)
		// offset by the world-space height of one tile (texel height / y-scale)
		ctx.draw.dcol.texturemid = std::max(ctx.bsp.frontsector->floortexz, ctx.bsp.backsector->floortexz) +
		                  FixedDiv(texture->mHeight << FRACBITS, texture->mScaleY);
	else
		ctx.draw.dcol.texturemid = std::min(ctx.bsp.frontsector->ceilingtexz, ctx.bsp.backsector->ceilingtexz);

	ctx.draw.dcol.texturemid = FixedMul(ctx.draw.dcol.texturemid - viewz, texture->mScaleY) +
	                  ctx.bsp.curline->sidedef->rowoffset;
	
	const int64_t topscreenclip = static_cast<int64_t>(centeryfrac) << FRACBITS;
	const int64_t botscreenclip = static_cast<int64_t>(centeryfrac - (viewheight << FRACBITS)) << FRACBITS;
 
	// top of texture entirely below screen?
	if (static_cast<int64_t>(ctx.draw.dcol.texturemid) * ds->scale1 <= botscreenclip and
		static_cast<int64_t>(ctx.draw.dcol.texturemid) * ds->scale2 <= botscreenclip)
		return;

	// bottom of texture entirely above screen?
	if (static_cast<int64_t>(ctx.draw.dcol.texturemid - texheight) * ds->scale1 > topscreenclip and
		static_cast<int64_t>(ctx.draw.dcol.texturemid - texheight) * ds->scale2 > topscreenclip)
		return;

	ctx.draw.basecolormap = ctx.bsp.frontsector->colormap->maps;	// [RH] Set basecolormap

	// killough 4/13/98: get correct lightlevel for 2s normal textures
	int lightnum = (R_FakeFlat(ctx, ctx.bsp.frontsector, &tempsec, nullptr, nullptr, false)->lightlevel >> LIGHTSEGSHIFT) + (ctx.bsp.foggy ? 0 : extralight);
	lightnum += R_OrthogonalLightnumAdjustment(ctx);

	ctx.seg.walllights = scalelight[std::clamp(lightnum, 0, LIGHTLEVELS - 1)];

	ctx.seg.masked_midposts = ds->midposts;
	ctx.seg.masked_midscales = ds->midscales;

	ctx.seg.rw_lightstep = ds->lightstep;
	ctx.seg.rw_light = ds->light + ((x1 - ds->x1) * ctx.seg.rw_lightstep);

	ctx.sprite.mfloorclip = ds->sprbottomclip;
	ctx.sprite.mceilingclip = ds->sprtopclip;

	ctx.draw.dcol.textureheight = texture->mHeight << FRACBITS;
	ctx.draw.dcol.texturedata = texture->mData;
	ctx.draw.dcol.argbtexturedata = texture->mARGBData;
	ctx.draw.dcol.masktexturedata = texture->mMask;

	// [SL] pre-calculate scaling for each column
	if (ctx.seg.masked_midscales)
	{
		memcpy(ctx.seg.wallscalex.data() + x1, ctx.seg.masked_midscales + x1, (x2 - x1 + 1) * sizeof(ctx.seg.wallscalex[0]));
	}
	else
	{
		ctx.seg.rw_scalestep = FixedDiv(ds->scalestep, texture->mScaleY);
		fixed_t scale = FixedDiv(ds->scale1, texture->mScaleY) + ((x1 - ds->x1) * ctx.seg.rw_scalestep);
		for (int x = x1; x <= x2; x++)
		{
			ctx.seg.wallscalex[x] = scale;
			scale += ctx.seg.rw_scalestep;
		}
	}

	// draw the columns
	R_RenderColumnRange(ctx, x1, x2, negonearray, viewheightarray, ds->midposts, MaskedColumnBlaster, true, 0);

	// Mark these columns as having been drawn by setting the midpost ptr to NULL for each column
	std::fill_n(ds->midposts + x1, x2 - x1 + 1, nullptr);
}


static constexpr fixed_t R_LineLength(fixed_t px1, fixed_t py1, fixed_t px2, fixed_t py2)
{
	const float dx = FIXED2FLOAT(px2 - px1);
	const float dy = FIXED2FLOAT(py2 - py1);

	return FLOAT2FIXED(sqrt(dx*dx + dy*dy));
}


//
// R_PrepWall
//
// Prepares a lineseg for rendering. It fills the walltopf, wallbottomf,
// walltopb, and wallbottomb arrays with the top and bottom pixel heights
// of the wall for the span from start to stop.
//
// It also fills in the wallscalex and texoffs arrays with the vertical
// scaling for each column and the horizontal texture offset for each column
// respectively.
//
// Only the columns first..last, the ones still open in this slice, are
// filled. Each is evaluated from start directly rather than stepped to, so
// the values do not depend on where the slice begins.
//
void R_PrepWall(rendercontext_t& ctx, fixed_t px1, fixed_t py1, fixed_t px2, fixed_t py2,
                fixed_t dist1, fixed_t dist2, double fracscreenx1, double fracscreenx2,
                int start, int stop, int first, int last)
{
	const int width = stop - start + 1;
	if (width <= 0 or first > last)
		return;

	// clipped lineseg length
	const fixed_t seglen = R_LineLength(px1, py1, px2, py2);

	// Calculate distance from lineseg start to start of clipped lineseg
	vertex_t *v1;			// determine which vertex of the linedef should be used for texture alignment
	if (ctx.bsp.curline->linedef->sidenum[0] == ctx.bsp.curline->sidedef - sides)
		v1 = ctx.bsp.curline->linedef->v1;
	else
		v1 = ctx.bsp.curline->linedef->v2;
	const fixed_t segoffs = R_LineLength(v1->x, v1->y, px1, py1) + ctx.bsp.curline->sidedef->textureoffset;

	const fixed_t mindist = NEARCLIP;
	static constexpr fixed_t maxdist = 16384 * FRACUNIT;
	dist1 = std::clamp(dist1, mindist, maxdist);
	dist2 = std::clamp(dist2, mindist, maxdist);

	// [SL] Quick note on texture mapping: we can not linearly interpolate along the length of the seg
	// as it will yield evenly spaced texels instead of correct perspective (taking depth Z into account).
	// We also can not linearly interpolate Z, but we can linearly interpolate 1/Z (scale), so we linearly
	// interpolate the texture coordinates u / Z and then divide by 1/Z to get the correct u for each column.

	// The clipped endpoints project to screen x fracscreenx1 and fracscreenx2, which lie up to
	// half a column away from the centers of columns start and stop + 1 that
	// the stepping below anchors them to.
	//
	// Since 1/Z and u/Z are linear in screen x, evaluate both anchors at those
	// column centers instead, so every column carries the values through its own center
	// (the wall heights follow, being proportional to 1/Z).
	const double invz1 = 1.0 / FIXED2DOUBLE(dist1);
	const double invz2 = 1.0 / FIXED2DOUBLE(dist2);

	// anchorstart and anchorend are where the centers of columns start and
	// stop + 1 fall between the clipped endpoints, as a fraction of the way
	// from fracscreenx1 to fracscreenx2.
	const double delta = fracscreenx2 - fracscreenx1;
	double anchorstart = 0.0;
	double anchorend = 1.0;
	if (delta > 0.0)
	{
		anchorstart = (start + 0.5 - fracscreenx1) / delta;
		anchorend = ((stop + 1) + 0.5 - fracscreenx1) / delta;
	}
	const double scale1 = yfoc * (invz1 + ((invz2 - invz1) * anchorstart));
	const double scale2 = yfoc * (invz1 + ((invz2 - invz1) * anchorend));

	// u/Z (in the same units as scale) is 0 at fracscreenx1 and seglen * yfoc / dist2 at fracscreenx2
	const double uinvzend = FIXED2DOUBLE(seglen) * yfoc * invz2;
	const double uinvzstart = anchorstart * uinvzend;

	const double scalestep = (scale2 - scale1) / width;
	const double uinvzstep = ((anchorend - anchorstart) * uinvzend) / width;

	// The centers of the end columns can lie just past the clipped endpoints,
	// and on a seg seen nearly edge-on that carries 1/Z well past either
	// end. Keep each column's scale within the depths a wall can have.
	const double minscale = yfoc / FIXED2DOUBLE(maxdist);
	const double maxscale = yfoc / FIXED2DOUBLE(mindist);
	const auto columnscale = [&](int i)
	{
		return std::clamp(scale1 + (scalestep * (i - start)), minscale, maxscale);
	};

	for (int i = first; i <= last; i++)
	{
		const double curscale = columnscale(i);
		const double uinvz = uinvzstart + (uinvzstep * (i - start));

		ctx.seg.wallscalex[i] = DOUBLE2FIXED(curscale);
		ctx.seg.texoffs[i] = segoffs +
		             static_cast<fixed_t>(static_cast<int64_t>((uinvz / curscale) * FRACUNIT));
	}

	// the step spans the whole seg, whichever part of it was filled
	ctx.seg.rw_scalestep = DOUBLE2FIXED(scalestep);
	ctx.seg.rw_startscale = DOUBLE2FIXED(columnscale(start));
	ctx.seg.rw_stopscale = DOUBLE2FIXED(columnscale(stop));

	// The screen height of a point on the wall is its height over Z, which is
	// also linear in screen x, so take it at the same two column centers. A
	// sloped plane's height changes along the seg, and this keeps it exact.
	const auto wallheights = [&](int* array, fixed_t z1, fixed_t z2)
	{
		const double zinvz1 = FIXED2DOUBLE(z1 - viewz) * invz1;
		const double zinvz2 = FIXED2DOUBLE(z2 - viewz) * invz2;
		const double h1 = yfoc * (zinvz1 + ((zinvz2 - zinvz1) * anchorstart));
		const double h2 = yfoc * (zinvz1 + ((zinvz2 - zinvz1) * anchorend));
		R_FillWallHeightArray(array, start, stop, first, last, h1, h2);
	};

	// get the z coordinates of the line's vertices on each side of the line
	ctx.seg.rw_frontcz1 = P_CeilingHeight(px1, py1, ctx.bsp.frontsector);
	ctx.seg.rw_frontfz1 = P_FloorHeight(px1, py1, ctx.bsp.frontsector);
	ctx.seg.rw_frontcz2 = P_CeilingHeight(px2, py2, ctx.bsp.frontsector);
	ctx.seg.rw_frontfz2 = P_FloorHeight(px2, py2, ctx.bsp.frontsector);

	// calculate the upper and lower heights of the walls in the front
	wallheights(ctx.seg.walltopf.data(), ctx.seg.rw_frontcz1, ctx.seg.rw_frontcz2);
	wallheights(ctx.seg.wallbottomf.data(), ctx.seg.rw_frontfz1, ctx.seg.rw_frontfz2);

	ctx.seg.rw_hashigh = ctx.seg.rw_haslow = false;

	if (ctx.bsp.backsector)
	{
		ctx.seg.rw_backcz1 = P_CeilingHeight(px1, py1, ctx.bsp.backsector);
		ctx.seg.rw_backfz1 = P_FloorHeight(px1, py1, ctx.bsp.backsector);
		ctx.seg.rw_backcz2 = P_CeilingHeight(px2, py2, ctx.bsp.backsector);
		ctx.seg.rw_backfz2 = P_FloorHeight(px2, py2, ctx.bsp.backsector);

		// calculate the upper and lower heights of the walls in the back
		wallheights(ctx.seg.walltopb.data(), ctx.seg.rw_backcz1, ctx.seg.rw_backcz2);
		wallheights(ctx.seg.wallbottomb.data(), ctx.seg.rw_backfz1, ctx.seg.rw_backfz2);

		static constexpr fixed_t tolerance = FRACUNIT / 2;

		// determine if an upper texture is showing
		ctx.seg.rw_hashigh	= (P_CeilingHeight(ctx.bsp.curline->v1->x, ctx.bsp.curline->v1->y, ctx.bsp.frontsector) - tolerance >
					   P_CeilingHeight(ctx.bsp.curline->v1->x, ctx.bsp.curline->v1->y, ctx.bsp.backsector)) or
					  (P_CeilingHeight(ctx.bsp.curline->v2->x, ctx.bsp.curline->v2->y, ctx.bsp.frontsector) - tolerance>
					   P_CeilingHeight(ctx.bsp.curline->v2->x, ctx.bsp.curline->v2->y, ctx.bsp.backsector));

		// determine if a lower texture is showing
		ctx.seg.rw_haslow	= (P_FloorHeight(ctx.bsp.curline->v1->x, ctx.bsp.curline->v1->y, ctx.bsp.frontsector) + tolerance <
					   P_FloorHeight(ctx.bsp.curline->v1->x, ctx.bsp.curline->v1->y, ctx.bsp.backsector)) or
					  (P_FloorHeight(ctx.bsp.curline->v2->x, ctx.bsp.curline->v2->y, ctx.bsp.frontsector) + tolerance <
					   P_FloorHeight(ctx.bsp.curline->v2->x, ctx.bsp.curline->v2->y, ctx.bsp.backsector));

		// hack to allow height changes in outdoor areas (sky hack)
		// copy back ceiling height array to front ceiling height array
		if (R_ResourceIdIsSkyFlat(ctx.bsp.frontsector->ceiling_res_id) and
			R_ResourceIdIsSkyFlat(ctx.bsp.backsector->ceiling_res_id))
			memcpy(ctx.seg.walltopf.data()+first, ctx.seg.walltopb.data()+first, (last-first+1)*sizeof(ctx.seg.walltopb[0]));
	}

	// Cache the wall textures
	ctx.seg.toptexture = ctx.seg.midtexture = ctx.seg.bottomtexture = ctx.seg.maskedtexture = nullptr;

	if (not ctx.bsp.backsector)
		ctx.seg.midtexture = Res_CacheTexture(Res_GetAnimatedTextureResourceId(ctx.bsp.curline->sidedef->midtexture));

	if (ctx.seg.rw_hashigh)
		ctx.seg.toptexture = Res_CacheTexture(Res_GetAnimatedTextureResourceId(ctx.bsp.curline->sidedef->toptexture));

	if (ctx.seg.rw_haslow)
		ctx.seg.bottomtexture = Res_CacheTexture(Res_GetAnimatedTextureResourceId(ctx.bsp.curline->sidedef->bottomtexture));

	// determine which texture posts will be used for each screen
	// column in this range.
	for (int i = first; i <= last; i++)
	{
		const fixed_t colfrac = ctx.seg.texoffs[i];

		if (ctx.seg.toptexture)
		{
			const int colnum = ctx.seg.toptexture->wrapColumn(FixedMul(colfrac, ctx.seg.toptexture->mScaleX) >> FRACBITS);
			ctx.seg.topposts[i] = ctx.seg.toptexture->getColumn(colnum);
		}
		if (ctx.seg.midtexture)
		{
			const int colnum = ctx.seg.midtexture->wrapColumn(FixedMul(colfrac, ctx.seg.midtexture->mScaleX) >> FRACBITS);
			ctx.seg.midposts[i] = ctx.seg.midtexture->getColumn(colnum);
		}
		if (ctx.seg.bottomtexture)
		{
			const int colnum = ctx.seg.bottomtexture->wrapColumn(FixedMul(colfrac, ctx.seg.bottomtexture->mScaleX) >> FRACBITS);
			ctx.seg.bottomposts[i] = ctx.seg.bottomtexture->getColumn(colnum);
		}
	}
}


namespace {

//
// R_MarkLineMapped
//
// Sets ML_MAPPED for the automap.
//
// Apple Clang libc++ doesn't have std::atomic_ref yet for some reason.
//
inline void R_MarkLineMapped(line_t* line)
{
#ifdef __cpp_lib_atomic_ref
	std::atomic_ref<unsigned int>(line->flags).fetch_or(ML_MAPPED, std::memory_order_relaxed);
#else
	__atomic_fetch_or(&line->flags, ML_MAPPED, __ATOMIC_RELAXED);
#endif
}

} // namespace


//
// R_StoreWallRange
// A wall segment will be drawn
//	between start and stop pixels (inclusive).
//
void R_StoreWallRange(rendercontext_t& ctx, int start, int stop)
{
#ifdef RANGECHECK
	if (start >= viewwidth || start > stop)
		I_FatalError("Bad R_StoreWallRange: {} to {}", start , stop);
#endif

	const int count = stop - start + 1;
	if (count <= 0)
		return;

	R_ReallocDrawSegs(ctx);	// don't overflow and crash

	ctx.bsp.sidedef = ctx.bsp.curline->sidedef;
	ctx.bsp.linedef = ctx.bsp.curline->linedef;

	// mark the segment as visible for auto map
	R_MarkLineMapped(ctx.bsp.linedef);

	ctx.bsp.ds_p->x1 = start;
	ctx.bsp.ds_p->x2 = stop;
	ctx.bsp.ds_p->curline = ctx.bsp.curline;

	// calculate scale at both ends and step
	ctx.bsp.ds_p->scale1 = ctx.seg.rw_scale = ctx.seg.wallscalex[start];
	ctx.bsp.ds_p->scale2 = ctx.seg.wallscalex[stop];

	// Determine sprite sort scale so we don't cut off sprites too early
	ctx.bsp.ds_p->sortscale1 = (start == ctx.slice_start and ctx.seg.rw_start < start)
	                               ? ctx.seg.rw_startscale : ctx.bsp.ds_p->scale1;
	ctx.bsp.ds_p->sortscale2 = (stop == ctx.slice_stop and ctx.seg.rw_stop > stop)
	                               ? ctx.seg.rw_stopscale : ctx.bsp.ds_p->scale2;
	ctx.bsp.ds_p->scalestep = ctx.seg.rw_scalestep;

	// The light is stepped from the seg's own first column, not from start: start
	// is wherever the seg first shows in this slice, so it moves with the slice
	// bounds, and the stepped light would land on a different colormap.
	ctx.bsp.ds_p->lightstep = ctx.seg.rw_lightstep = ctx.seg.rw_scalestep * lightscalexmul;
	ctx.bsp.ds_p->light = ctx.seg.rw_light = (ctx.seg.rw_startscale * lightscalexmul) +
	                                          ((start - ctx.seg.rw_start) * ctx.seg.rw_lightstep);

	// calculate texture boundaries
	//	and decide if floor / ceiling marks are needed
	ctx.seg.maskedtexture = nullptr;
	ctx.bsp.ds_p->midposts = nullptr;
	ctx.bsp.ds_p->midscales = nullptr;

	if (not ctx.bsp.backsector)
	{
		// single sided line

		// a single sided line is terminal, so it must mark ends
		ctx.seg.markfloor = ctx.seg.markceiling = true;

		if (ctx.bsp.linedef->flags & ML_DONTPEGBOTTOM)
		{
			// bottom of texture at bottom
			if (ctx.seg.midtexture)
			{
				// world-space height of one tile: texel height divided by y-scale
				const fixed_t texheight = FixedDiv(ctx.seg.midtexture->mHeight << FRACBITS, ctx.seg.midtexture->mScaleY);
				ctx.seg.rw_midtexturemid = ctx.bsp.frontsector->floortexz - viewz + texheight;
			}
		}
		else
		{
			// top of texture at top
			const fixed_t fc = ctx.bsp.frontsector->ceilingtexz;
			ctx.seg.rw_midtexturemid = fc - viewz;
		}

		ctx.bsp.ds_p->silhouette = SIL_BOTH;
		ctx.bsp.ds_p->sprtopclip = viewheightarray;
		ctx.bsp.ds_p->sprbottomclip = negonearray;
	}
	else
	{
		// two sided line
		ctx.bsp.ds_p->sprtopclip = ctx.bsp.ds_p->sprbottomclip = nullptr;
		ctx.bsp.ds_p->silhouette = 0;

		if (ctx.bsp.doorclosed)
		{
			// clip all sprites behind this closed door (or otherwise solid line)
			ctx.bsp.ds_p->silhouette = SIL_BOTH;
			ctx.bsp.ds_p->sprtopclip = viewheightarray;
			ctx.bsp.ds_p->sprbottomclip = negonearray;
		}
		else
		{
			// determine sprite clipping for non-solid line segs
			if (ctx.seg.rw_frontfz1 > ctx.seg.rw_backfz1 or ctx.seg.rw_frontfz2 > ctx.seg.rw_backfz2 or
				ctx.seg.rw_backfz1 > viewz or ctx.seg.rw_backfz2 > viewz or
				not P_IsPlaneLevel(&ctx.bsp.backsector->floorplane))	// backside sloping?
				ctx.bsp.ds_p->silhouette |= SIL_BOTTOM;

			if (ctx.seg.rw_frontcz1 < ctx.seg.rw_backcz1 or ctx.seg.rw_frontcz2 < ctx.seg.rw_backcz2 or
				ctx.seg.rw_backcz1 < viewz or ctx.seg.rw_backcz2 < viewz or
				not P_IsPlaneLevel(&ctx.bsp.backsector->ceilingplane))	// backside sloping?
				ctx.bsp.ds_p->silhouette |= SIL_TOP;
		}

		if (ctx.bsp.doorclosed)
		{
			ctx.seg.markceiling = ctx.seg.markfloor = true;
		}
		else if (ctx.draw.spanfunc == R_FillSpan)
		{
			ctx.seg.markfloor = ctx.seg.markceiling = (ctx.bsp.frontsector != ctx.bsp.backsector);
		}
		else
		{
			ctx.seg.markfloor =
				  not P_IdenticalPlanes(&ctx.bsp.backsector->floorplane, &ctx.bsp.frontsector->floorplane)
				or ctx.bsp.backsector->lightlevel != ctx.bsp.frontsector->lightlevel
				or ctx.bsp.backsector->floor_res_id != ctx.bsp.frontsector->floor_res_id

				// killough 3/7/98: Add checks for (x,y) offsets
				or ctx.bsp.backsector->floor_xoffs != ctx.bsp.frontsector->floor_xoffs
				or (ctx.bsp.backsector->floor_yoffs + ctx.bsp.backsector->base_floor_yoffs) !=
				   (ctx.bsp.frontsector->floor_yoffs + ctx.bsp.frontsector->base_floor_yoffs)

				// killough 4/15/98: prevent 2s normals
				// from bleeding through deep water
				or ctx.bsp.frontsector->heightsec

				// killough 4/17/98: draw floors if different light levels
				or ctx.bsp.backsector->floorlightsec != ctx.bsp.frontsector->floorlightsec

				// [EB] check for special too for DSDA-compatibility on MBF21
				or (r_clipmaskedspecial and ctx.bsp.backsector->special != ctx.bsp.frontsector->special)

				// [RH] Add checks for colormaps
				or ctx.bsp.backsector->colormap != ctx.bsp.frontsector->colormap

				or ctx.bsp.backsector->floor_xscale != ctx.bsp.frontsector->floor_xscale
				or ctx.bsp.backsector->floor_yscale != ctx.bsp.frontsector->floor_yscale

				or (ctx.bsp.backsector->floor_angle + ctx.bsp.backsector->base_floor_angle) !=
				   (ctx.bsp.frontsector->floor_angle + ctx.bsp.frontsector->base_floor_angle)
				;

			// Sky hack
			// MBF sky transfers split the visplane in 2, so in order for sky
			// transfer skyhack to work, we need to identify both sectors' sky
			const bool ceilingskyhack =
				not R_ResourceIdIsSkyFlat(ctx.bsp.frontsector->ceiling_res_id) or not R_ResourceIdIsSkyFlat(ctx.bsp.backsector->ceiling_res_id);

			ctx.seg.markceiling =
				  (ceilingskyhack &&
				   not P_IdenticalPlanes(&ctx.bsp.backsector->ceilingplane, &ctx.bsp.frontsector->ceilingplane))
				or ctx.bsp.backsector->lightlevel != ctx.bsp.frontsector->lightlevel
				or ctx.bsp.backsector->ceiling_res_id != ctx.bsp.frontsector->ceiling_res_id

				// killough 3/7/98: Add checks for (x,y) offsets
				or ctx.bsp.backsector->ceiling_xoffs != ctx.bsp.frontsector->ceiling_xoffs
				or (ctx.bsp.backsector->ceiling_yoffs + ctx.bsp.backsector->base_ceiling_yoffs) !=
				   (ctx.bsp.frontsector->ceiling_yoffs + ctx.bsp.frontsector->base_ceiling_yoffs)

				// killough 4/15/98: prevent 2s normals
				// from bleeding through fake ceilings
				or (ctx.bsp.frontsector->heightsec and not R_ResourceIdIsSkyFlat(ctx.bsp.frontsector->ceiling_res_id))

				// killough 4/17/98: draw ceilings if different light levels
				or ctx.bsp.backsector->ceilinglightsec != ctx.bsp.frontsector->ceilinglightsec

				// [RH] Add check for colormaps
				or ctx.bsp.backsector->colormap != ctx.bsp.frontsector->colormap

				or ctx.bsp.backsector->ceiling_xscale != ctx.bsp.frontsector->ceiling_xscale
				or ctx.bsp.backsector->ceiling_yscale != ctx.bsp.frontsector->ceiling_yscale

				or (ctx.bsp.backsector->ceiling_angle + ctx.bsp.backsector->base_ceiling_angle) !=
				   (ctx.bsp.frontsector->ceiling_angle + ctx.bsp.frontsector->base_ceiling_angle)
				;
		}

		if (ctx.seg.rw_hashigh)
		{
			// top texture

			if (ctx.bsp.linedef->flags & ML_DONTPEGTOP)
			{
				// top of texture at top
				ctx.seg.rw_toptexturemid = ctx.bsp.frontsector->ceilingtexz - viewz;
			}
			else if (ctx.seg.toptexture)
			{
				// bottom of texture
				// world-space height of one tile: texel height divided by y-scale
				const fixed_t texheight = FixedDiv(ctx.seg.toptexture->mHeight << FRACBITS, ctx.seg.toptexture->mScaleY);
				ctx.seg.rw_toptexturemid = ctx.bsp.backsector->ceilingtexz - viewz + texheight;
			}
		}

		if (ctx.seg.rw_haslow)
		{
			// bottom texture

			if (ctx.bsp.linedef->flags & ML_DONTPEGBOTTOM)
			{
				// bottom of texture at bottom, top of texture at top
				ctx.seg.rw_bottomtexturemid = ctx.bsp.frontsector->ceilingtexz - viewz;
			}
			else
			{
				// top of texture at top
				ctx.seg.rw_bottomtexturemid = ctx.bsp.backsector->floortexz - viewz;
			}
		}

		// allocate space for masked texture tables
		ctx.seg.maskedtexture = Res_CacheTexture(Res_GetAnimatedTextureResourceId(ctx.bsp.sidedef->midtexture));
		if (ctx.seg.maskedtexture)
		{
			ctx.bsp.ds_p->midposts = ctx.seg.masked_midposts = ctx.seg.masked_midposts_pool.alloc(count) - start;

			// save the per-column scales, pre-scaled into the
			// midtexture's y-scale space, for the masked pass
			fixed_t* midscales = ctx.seg.midscales_pool.alloc(count) - start;
			if (ctx.seg.maskedtexture->mScaleY == FRACUNIT)
			{
				memcpy(midscales + start, ctx.seg.wallscalex.data() + start, count * sizeof(*midscales));
			}
			else
			{
				for (int x = start; x <= stop; x++)
					midscales[x] = FixedDiv(ctx.seg.wallscalex[x], ctx.seg.maskedtexture->mScaleY);
			}
			ctx.bsp.ds_p->midscales = midscales;
		}

		// [SL] additional fix for sky hack
		if (R_ResourceIdIsSkyFlat(ctx.bsp.frontsector->ceiling_res_id) and R_ResourceIdIsSkyFlat(ctx.bsp.backsector->ceiling_res_id))
			ctx.seg.toptexture = nullptr;
	}

	// [SL] 2012-01-24 - Horizon line extends to infinity by scaling the wall
	// height to 0

	if (ctx.bsp.curline->is_horizon)
	{
		ctx.seg.rw_scale = ctx.bsp.ds_p->scale1 = ctx.bsp.ds_p->scale2 = ctx.seg.rw_scalestep = ctx.bsp.ds_p->light = ctx.seg.rw_light = 0;
		ctx.bsp.ds_p->sortscale1 = ctx.bsp.ds_p->sortscale2 = 0;
		ctx.seg.midtexture = ctx.seg.toptexture = ctx.seg.bottomtexture = ctx.seg.maskedtexture = nullptr;

		for (int n = start; n <= stop; n++)
			ctx.seg.walltopf[n] = ctx.seg.wallbottomf[n] = FIXED2FLOAT(centeryfrac);
	}

	ctx.seg.segtextured = (static_cast<bool>(ctx.seg.midtexture) | static_cast<bool>(ctx.seg.toptexture)) |
	              (static_cast<bool>(ctx.seg.bottomtexture) | static_cast<bool>(ctx.seg.maskedtexture));

	// calculate light table
	//	use different light tables
	//	for horizontal / vertical / diagonal
	// OPTIMIZE: get rid of LIGHTSEGSHIFT globally
	if (ctx.seg.segtextured and not fixedcolormap.isValid())
	{
		int lightnum = (ctx.bsp.frontsector->lightlevel >> LIGHTSEGSHIFT)
				+ (ctx.bsp.foggy ? 0 : extralight);

		lightnum += R_OrthogonalLightnumAdjustment(ctx);

		lightnum = std::clamp(lightnum, 0, LIGHTLEVELS - 1);
		ctx.seg.walllights = scalelight[lightnum];
	}

	// if a floor / ceiling plane is on the wrong side
	//	of the view plane, it is definitely invisible
	//	and doesn't need to be marked.

	// killough 3/7/98: add deep water check
	if (ctx.bsp.frontsector->heightsec == nullptr or
		(ctx.bsp.frontsector->heightsec->MoreFlags & SECF_IGNOREHEIGHTSEC))
	{
		// above view plane?
		if (P_FloorHeight(viewx, viewy, ctx.bsp.frontsector) >= viewz)
			ctx.seg.markfloor = false;
		// below view plane?
		if (P_CeilingHeight(viewx, viewy, ctx.bsp.frontsector) <= viewz and not R_ResourceIdIsSkyFlat(ctx.bsp.frontsector->ceiling_res_id))
			ctx.seg.markceiling = false;	
	}

	// render it
	if (ctx.seg.markceiling and ctx.plane.ceilingplane)
		ctx.plane.ceilingplane = R_CheckPlane(ctx, ctx.plane.ceilingplane, start, stop);
	else
		ctx.seg.markceiling = false;

	if (ctx.seg.markfloor and ctx.plane.floorplane)
		ctx.plane.floorplane = R_CheckPlane(ctx, ctx.plane.floorplane, start, stop);
	else
		ctx.seg.markfloor = false;

	ctx.seg.didsolidcol = false;

	R_RenderSolidSegRange(ctx, start, stop);

	// [SL] save full clipping info for masked midtextures
	// cph - if a column was made solid by this wall, we _must_ save full clipping info
	if (ctx.seg.maskedtexture or (ctx.bsp.backsector and ctx.seg.didsolidcol))
		ctx.bsp.ds_p->silhouette = SIL_BOTH;

    // save sprite clipping info
	if ((ctx.bsp.ds_p->silhouette & SIL_TOP) and ctx.bsp.ds_p->sprtopclip == nullptr)
	{
		int* topclip = ctx.seg.sprclip_pool.alloc(count) - start;
		memcpy(topclip + start, ctx.plane.ceilingclip.data() + start, count * sizeof(*topclip));
		ctx.bsp.ds_p->sprtopclip = topclip;
	}

	if ((ctx.bsp.ds_p->silhouette & SIL_BOTTOM) and ctx.bsp.ds_p->sprbottomclip == nullptr)
	{
		int* bottomclip = ctx.seg.sprclip_pool.alloc(count) - start;
		memcpy(bottomclip + start, ctx.plane.floorclip.data() + start, count * sizeof(*bottomclip));
		ctx.bsp.ds_p->sprbottomclip = bottomclip;
	}

	ctx.bsp.ds_p++;
}


void R_ClearOpenings(rendercontext_t& ctx)
{
	ctx.seg.masked_midposts_pool.clear();
	ctx.seg.sprclip_pool.clear();
	ctx.seg.midscales_pool.clear();
}
