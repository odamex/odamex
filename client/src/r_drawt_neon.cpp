// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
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
//	NEON drawers for ARM: the four-pixel columns, the level-plane row groups
//	and the dim patch of r_drawt_sse2.cpp, for AArch64 and for 32-bit ARM
//	built with NEON.
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include "r_context.h"

#include "i_sdl.h"
#include "r_intrin.h"

#ifdef __ARM_NEON

#include <algorithm>
#include <arm_neon.h>

#include "r_draw.h"
#include "r_draw_argb.h"
#include "r_main.h"
#include "i_video.h"

// ============================================================================
//
// Four-pixel column drawing
//
// The SSE2 quads of r_drawt_sse2.cpp: the same four pixels per iteration, the
// same masking and the same blend, so every comment there about why holds here.
// NEON loads and stores unaligned, so the quads start wherever the column does.
//
// ============================================================================

//
// R_NeonGather
//
// Four shaded texels in one vector. NEON has no gather, so each texel loads
// straight into its lane.
//
forceinline uint32x4_t R_NeonGather(const argb_t* shademap,
    uint32_t i0, uint32_t i1, uint32_t i2, uint32_t i3)
{
	const uint32_t* const s = reinterpret_cast<const uint32_t*>(shademap);

	uint32x4_t v = vld1q_dup_u32(s + i0);
	v = vld1q_lane_u32(s + i1, v, 1);
	v = vld1q_lane_u32(s + i2, v, 2);
	return vld1q_lane_u32(s + i3, v, 3);
}

//
// R_NeonLanes
//
// Four values already in registers as one vector, for the same reason.
//
forceinline uint32x4_t R_NeonLanes(uint32_t i0, uint32_t i1, uint32_t i2, uint32_t i3)
{
	uint32x4_t v = vdupq_n_u32(i0);
	v = vsetq_lane_u32(i1, v, 1);
	v = vsetq_lane_u32(i2, v, 2);
	return vsetq_lane_u32(i3, v, 3);
}

//
// QuadColormapFuncNEON
//
// Opaque: shade four texels and store them. A masked column reads the
// framebuffer back so its transparent lanes keep what was there.
//
class QuadColormapFuncNEON
{
public:
	// By value, as QuadColormapFunc takes it.
	QuadColormapFuncNEON(const drawcolumn_t& d) : shademap(d.colormap.m_shademap) { }

	template<bool MASKED>
	forceinline void quad(uint32_t i0, uint32_t i1, uint32_t i2, uint32_t i3,
			argb_t* dest, const uint32x4_t keep) const
	{
		uint32_t* const d = reinterpret_cast<uint32_t*>(dest);
		const uint32x4_t fg = R_NeonGather(shademap, i0, i1, i2, i3);

		if (not MASKED)
		{
			vst1q_u32(d, fg);
			return;
		}

		vst1q_u32(d, vbslq_u32(keep, vld1q_u32(d), fg));
	}

	forceinline void operator()(palindex_t c, argb_t* dest) const
	{
		*dest = shademap[c];
	}

private:
	const argb_t* shademap;
};


//
// QuadTranslucentFuncNEON
//
// Blends four pixels against the framebuffer.
//
class QuadTranslucentFuncNEON
{
public:
	QuadTranslucentFuncNEON(const drawcolumn_t& d) : shademap(d.colormap.m_shademap)
	{
		fga = std::clamp(static_cast<int>((d.translevel & ~0x03FF) >> 8), 0, 255);
		bga = 255 - fga;

		mfga = vdup_n_u8(static_cast<uint8_t>(fga));
		mbga = vdup_n_u8(static_cast<uint8_t>(bga));
		mamask = vdupq_n_u32(argb_t::alphaMask());
	}

	template<bool MASKED>
	forceinline void quad(uint32_t i0, uint32_t i1, uint32_t i2, uint32_t i3,
			argb_t* dest, const uint32x4_t keep) const
	{
		uint32_t* const d = reinterpret_cast<uint32_t*>(dest);
		const uint32x4_t fg = R_NeonGather(shademap, i0, i1, i2, i3);
		const uint32x4_t bg = vld1q_u32(d);

		const uint8x16_t fg8 = vreinterpretq_u8_u32(fg);
		const uint8x16_t bg8 = vreinterpretq_u8_u32(bg);

		const uint16x8_t lo = vmlal_u8(vmull_u8(vget_low_u8(bg8), mbga), vget_low_u8(fg8), mfga);
		const uint16x8_t hi = vmlal_u8(vmull_u8(vget_high_u8(bg8), mbga), vget_high_u8(fg8), mfga);

		// Alpha before the select, as in QuadTranslucentFunc.
		const uint32x4_t res = vorrq_u32(
				vreinterpretq_u32_u8(vcombine_u8(vshrn_n_u16(lo, 8), vshrn_n_u16(hi, 8))), mamask);

		if (not MASKED)
		{
			vst1q_u32(d, res);
			return;
		}

		vst1q_u32(d, vbslq_u32(keep, bg, res));
	}

	forceinline void operator()(palindex_t c, argb_t* dest) const
	{
		*dest = alphablend2a(*dest, bga, shademap[c], fga);
	}

private:
	const argb_t* shademap;
	uint8x8_t     mfga;
	uint8x8_t     mbga;
	uint32x4_t    mamask;
	int           fga;
	int           bga;
};


//
// R_DrawColumnQuadGenericNEON
//
// R_DrawColumnQuadGeneric for NEON.
//
template<typename QUADFUNC, bool MASKED, bool EARLYOUT>
forceinline void R_DrawColumnQuadGenericNEON(argb_t* dest, const drawcolumn_t& d)
{
	int count = d.yh - d.yl + 1;
	if (count <= 0)
		return;

	const palindex_t* const source = d.source;
	// which texels are drawn, for a masked column whose texture has holes
	const uint8_t* const drawn = MASKED ? R_ColumnMask(d) : nullptr;
	const fixed_t fracstep = d.iscale;
	fixed_t frac = d.texturefrac;

	const int mask = (d.textureheight >> FRACBITS) - 1;

	const QUADFUNC f(d);

	while (count >= 4)
	{
		// Texel offsets, then the palette indices they name.
		const int o0 = MASKED ? int( frac                   >> FRACBITS)
		          : int((frac                    >> FRACBITS) & mask);
		const int o1 = MASKED ? int((frac + fracstep)       >> FRACBITS)
		          : int(((frac + fracstep)       >> FRACBITS) & mask);
		const int o2 = MASKED ? int((frac + fracstep * 2)   >> FRACBITS)
		          : int(((frac + fracstep * 2)   >> FRACBITS) & mask);
		const int o3 = MASKED ? int((frac + fracstep * 3)   >> FRACBITS)
		          : int(((frac + fracstep * 3)   >> FRACBITS) & mask);

		const uint32_t i0 = source[o0];
		const uint32_t i1 = source[o1];
		const uint32_t i2 = source[o2];
		const uint32_t i3 = source[o3];

		if (not MASKED or not drawn)
		{
			f.template quad<false>(i0, i1, i2, i3, dest, vdupq_n_u32(0));
		}
		else
		{
			const uint32_t m0 = drawn[o0];
			const uint32_t m1 = drawn[o1];
			const uint32_t m2 = drawn[o2];
			const uint32_t m3 = drawn[o3];

			if (not EARLYOUT or (m0 | m1 | m2 | m3))
			{
				// All ones in the lanes the scalar drawer would not have written.
				f.template quad<true>(i0, i1, i2, i3, dest,
				    vceqq_u32(R_NeonLanes(m0, m1, m2, m3), vdupq_n_u32(0)));
			}
		}

		dest += 4;
		frac += fracstep * 4;
		count -= 4;
	}

	while (count--)
	{
		const int offset = MASKED ? int(frac >> FRACBITS) : int((frac >> FRACBITS) & mask);
		if (not drawn or drawn[offset])
			f(source[offset], dest);
		dest++;
		frac += fracstep;
	}
}


//
// The entry points, addressed as FB_COLDEST_D.
//
forceinline argb_t* R_QuadColumnDestNEON(const drawcolumn_t& dcol)
{
	return reinterpret_cast<argb_t*>(dcol.destination) +
			ptrdiff_t(dcol.x) * dcol.colstep + dcol.yl;
}

void R_DrawColumnD_NEON(rendercontext_t& ctx)
{
	drawcolumn_t& dcol = ctx.draw.dcol;

	if (dcol.masked)
		R_DrawColumnQuadGenericNEON<QuadColormapFuncNEON, true, true>(R_QuadColumnDestNEON(dcol), dcol);
	else
		R_DrawColumnQuadGenericNEON<QuadColormapFuncNEON, false, false>(R_QuadColumnDestNEON(dcol), dcol);
}

void R_DrawTranslucentColumnD_NEON(rendercontext_t& ctx)
{
	drawcolumn_t& dcol = ctx.draw.dcol;

	if (dcol.masked)
		R_DrawColumnQuadGenericNEON<QuadTranslucentFuncNEON, true, true>(R_QuadColumnDestNEON(dcol), dcol);
	else
		R_DrawColumnQuadGenericNEON<QuadTranslucentFuncNEON, false, false>(R_QuadColumnDestNEON(dcol), dcol);
}


//
// R_DrawLevelGroupD_NEON
//
// R_DrawLevelGroupD_SSE2 ported to NEON
//
void R_DrawLevelGroupD_NEON(rendercontext_t& ctx)
{
	const drawplanegroup_t& g = ctx.draw.dpgroup;

	const palindex_t* const source = g.source;
	const uint32_t* const s0 = reinterpret_cast<const uint32_t*>(g.shade[0]);
	const uint32_t* const s1 = reinterpret_cast<const uint32_t*>(g.shade[1]);
	const uint32_t* const s2 = reinterpret_cast<const uint32_t*>(g.shade[2]);
	const uint32_t* const s3 = reinterpret_cast<const uint32_t*>(g.shade[3]);

	uint32x4_t mu = vld1q_u32(g.ufrac.data());
	uint32x4_t mv = vld1q_u32(g.vfrac.data());
	const uint32x4_t mus = vld1q_u32(g.ustep.data());
	const uint32x4_t mvs = vld1q_u32(g.vstep.data());

	const uint32x4_t mumask = vdupq_n_u32(static_cast<uint32_t>(g.umask));
	const uint32x4_t mvmask = vdupq_n_u32(static_cast<uint32_t>(g.vmask));

	// A negative count shifts right; logical, as the lanes are unsigned.
	const int32x4_t cu = vdupq_n_s32(-g.ushift);
	const int32x4_t cv = vdupq_n_s32(-g.vshift);

	argb_t* dest = reinterpret_cast<argb_t*>(g.destination) +
			ptrdiff_t(g.xa) * g.colstep + g.y0;
	const int colstep = g.colstep;

	for (int n = g.xb - g.xa + 1; n; --n)
	{
		const uint32x4_t spots = vorrq_u32(
		    vandq_u32(vshlq_u32(mu, cu), mumask),
		    vandq_u32(vshlq_u32(mv, cv), mvmask));

		uint32x4_t texels = vld1q_dup_u32(s0 + source[vgetq_lane_u32(spots, 0)]);
		texels = vld1q_lane_u32(s1 + source[vgetq_lane_u32(spots, 1)], texels, 1);
		texels = vld1q_lane_u32(s2 + source[vgetq_lane_u32(spots, 2)], texels, 2);
		texels = vld1q_lane_u32(s3 + source[vgetq_lane_u32(spots, 3)], texels, 3);
		vst1q_u32(reinterpret_cast<uint32_t*>(dest), texels);

		mu = vaddq_u32(mu, mus);
		mv = vaddq_u32(mv, mvs);

		dest += colstep;
	}
}


// ============================================================================
//
// Native ARGB textures
//
// The SSE2 ARGB drawers of SSE2, whose comments explain why each
// step matches the scalar functors bit for bit. NEON differs in two places:
//
//   - The blend widens bytes with vmull_u8 against a weight per byte, so each
//     lane's alpha is spread to its four bytes by one multiply by 0x01010101,
//     and 255 - alpha is its complement.
//   - alpha * fga / 255 is one 32-bit multiply, by fga * 0x8081, and a shift by
//     23: the product peaks at 255 * 255 * 0x8081 which should never overflow.
//
// ============================================================================

forceinline uint32x4_t R_ARGBQuadNEON(const argb_t p0, const argb_t p1, const argb_t p2,
    const argb_t p3)
{
	return R_NeonLanes(R_ARGBBits(p0), R_ARGBBits(p1), R_ARGBBits(p2), R_ARGBBits(p3));
}

//
// R_ARGBQuadAlphaNEON
//
// Each lane's alpha, 0 to 255. ashift is negated, which vshlq takes as a right
// shift.
//
forceinline uint32x4_t R_ARGBQuadAlphaNEON(const uint32x4_t px, const int32x4_t ashift)
{
	return vandq_u32(vshlq_u32(px, ashift), vdupq_n_u32(0xFF));
}

//
// R_ARGBQuadBlendNEON
//
// alphablend2a(bg, 255 - a, fg, a) in each lane, with a per lane.
//
forceinline uint32x4_t R_ARGBQuadBlendNEON(const uint32x4_t bg, const uint32x4_t fg,
    const uint32x4_t a, const uint32x4_t amask)
{
	const uint8x16_t w = vreinterpretq_u8_u32(vmulq_n_u32(a, 0x01010101u));
	const uint8x16_t iw = vmvnq_u8(w);

	const uint8x16_t bg8 = vreinterpretq_u8_u32(bg);
	const uint8x16_t fg8 = vreinterpretq_u8_u32(fg);

	const uint16x8_t lo = vmlal_u8(vmull_u8(vget_low_u8(bg8), vget_low_u8(iw)),
	                               vget_low_u8(fg8), vget_low_u8(w));
	const uint16x8_t hi = vmlal_u8(vmull_u8(vget_high_u8(bg8), vget_high_u8(iw)),
	                               vget_high_u8(fg8), vget_high_u8(w));

	return vorrq_u32(vreinterpretq_u32_u8(vcombine_u8(vshrn_n_u16(lo, 8), vshrn_n_u16(hi, 8))), amask);
}

//
// R_ShadeOpaqueARGBQuadNEON
//
// R_ShadeOpaqueARGBQuad: alpha 255 is the texel, partial alpha blends over bg,
// and alpha 0 is bg when BLEND_TO_DEST or black (when bg is 0) when not.
//
template<bool BLEND_TO_DEST>
forceinline uint32x4_t R_ShadeOpaqueARGBQuadNEON(const uint32x4_t fg, const uint32x4_t bg,
    const int32x4_t ashift, const uint32x4_t amask)
{
	const uint32x4_t a = R_ARGBQuadAlphaNEON(fg, ashift);

	uint32x4_t res = vbslq_u32(vceqq_u32(a, vdupq_n_u32(255)), fg,
	    R_ARGBQuadBlendNEON(bg, fg, a, amask));

	if (BLEND_TO_DEST)
		res = vbslq_u32(vceqq_u32(a, vdupq_n_u32(0)), bg, res);

	return res;
}

//
// QuadARGBColormapFuncNEON
//
// DirectARGBColormapFunc four texels at a time.
//
template<bool MASKED>
class QuadARGBColormapFuncNEON
{
public:
	QuadARGBColormapFuncNEON(const drawcolumn_t& d) :
	    shader(d.colormap), scalar(d), amaskbits(argb_t::alphaMask()),
	    amask(vdupq_n_u32(argb_t::alphaMask())),
	    ashift(vdupq_n_s32(-argb_t::alphaShift())) { }

	forceinline void quad(argb_t t0, argb_t t1, argb_t t2, argb_t t3, argb_t* dest) const
	{
		if (MASKED and not R_ARGBAnyAlpha(t0, t1, t2, t3, amaskbits))
			return;

		uint32_t* const d = reinterpret_cast<uint32_t*>(dest);
		const uint32x4_t fg = R_ARGBQuadNEON(shader.shade(t0), shader.shade(t1),
		                                     shader.shade(t2), shader.shade(t3));

		if (R_ARGBAllOpaque(t0, t1, t2, t3, amaskbits))
		{
			vst1q_u32(d, fg);
			return;
		}

		const uint32x4_t bg = MASKED ? vld1q_u32(d) : vdupq_n_u32(0);
		vst1q_u32(d, R_ShadeOpaqueARGBQuadNEON<MASKED>(fg, bg, ashift, amask));
	}

	forceinline void operator()(argb_t c, argb_t* dest) const
	{
		scalar(c, dest);
	}

private:
	const ARGBShader             shader;
	const DirectARGBColormapFunc scalar;
	const uint32_t               amaskbits;
	const uint32x4_t             amask;
	const int32x4_t              ashift;
};

//
// QuadARGBTranslucentFuncNEON
//
// DirectARGBTranslucentColormapFunc four texels at a time.
//
class QuadARGBTranslucentFuncNEON
{
public:
	QuadARGBTranslucentFuncNEON(const drawcolumn_t& d) :
	    shader(d.colormap), scalar(d), amaskbits(argb_t::alphaMask()),
	    amask(vdupq_n_u32(argb_t::alphaMask())),
	    ashift(vdupq_n_s32(-argb_t::alphaShift())),
	    fga(static_cast<uint32_t>(scalar.surfaceAlpha()) * 0x8081u) { }

	forceinline void quad(argb_t t0, argb_t t1, argb_t t2, argb_t t3, argb_t* dest) const
	{
		if (not R_ARGBAnyAlpha(t0, t1, t2, t3, amaskbits))
			return;

		uint32_t* const d = reinterpret_cast<uint32_t*>(dest);
		const uint32x4_t fg = R_ARGBQuadNEON(shader.shade(t0), shader.shade(t1),
		                                     shader.shade(t2), shader.shade(t3));
		const uint32x4_t bg = vld1q_u32(d);

		const uint32x4_t a = vshrq_n_u32(vmulq_n_u32(R_ARGBQuadAlphaNEON(fg, ashift), fga), 23);

		vst1q_u32(d, vbslq_u32(vceqq_u32(a, vdupq_n_u32(0)), bg,
		    R_ARGBQuadBlendNEON(bg, fg, a, amask)));
	}

	forceinline void operator()(argb_t c, argb_t* dest) const
	{
		scalar(c, dest);
	}

private:
	const ARGBShader                        shader;
	const DirectARGBTranslucentColormapFunc scalar;
	const uint32_t                          amaskbits;
	const uint32x4_t                        amask;
	const int32x4_t                         ashift;
	const uint32_t                          fga; // the surface's alpha times 0x8081
};

void R_DrawARGBColumnD_NEON(rendercontext_t& ctx)
{
	const drawcolumn_t& dcol = ctx.draw.dcol;

	if (dcol.masked)
		R_DrawARGBColumnQuadGeneric<QuadARGBColormapFuncNEON<true>, true>(R_QuadColumnDestNEON(dcol), dcol);
	else
		R_DrawARGBColumnQuadGeneric<QuadARGBColormapFuncNEON<false>, false>(R_QuadColumnDestNEON(dcol), dcol);
}

void R_DrawARGBTranslucentColumnD_NEON(rendercontext_t& ctx)
{
	const drawcolumn_t& dcol = ctx.draw.dcol;

	if (dcol.masked)
		R_DrawARGBColumnQuadGeneric<QuadARGBTranslucentFuncNEON, true>(R_QuadColumnDestNEON(dcol), dcol);
	else
		R_DrawARGBColumnQuadGeneric<QuadARGBTranslucentFuncNEON, false>(R_QuadColumnDestNEON(dcol), dcol);
}

//
// R_DrawLevelGroupARGBD_NEON
//
// R_DrawLevelGroupD_NEON for a true-color flat, as R_DrawLevelGroupARGBD_SSE2.
//
void R_DrawLevelGroupARGBD_NEON(rendercontext_t& ctx)
{
	const drawplanegroup_t& g = ctx.draw.dpgroup;

	const argb_t* const source = g.argbsource;

	// By value, as in R_DrawLevelGroupARGBD_c.
	const ARGBShader s0 = g.argbshade[g.argbband[0]];
	const ARGBShader s1 = g.argbshade[g.argbband[1]];
	const ARGBShader s2 = g.argbshade[g.argbband[2]];
	const ARGBShader s3 = g.argbshade[g.argbband[3]];

	const uint32_t amaskbits = argb_t::alphaMask();
	const uint32x4_t amask = vdupq_n_u32(amaskbits);
	const int32x4_t ashift = vdupq_n_s32(-argb_t::alphaShift());

	uint32x4_t mu = vld1q_u32(g.ufrac.data());
	uint32x4_t mv = vld1q_u32(g.vfrac.data());
	const uint32x4_t mus = vld1q_u32(g.ustep.data());
	const uint32x4_t mvs = vld1q_u32(g.vstep.data());

	const uint32x4_t mumask = vdupq_n_u32(static_cast<uint32_t>(g.umask));
	const uint32x4_t mvmask = vdupq_n_u32(static_cast<uint32_t>(g.vmask));

	const int32x4_t cu = vdupq_n_s32(-g.ushift);
	const int32x4_t cv = vdupq_n_s32(-g.vshift);

	argb_t* dest = reinterpret_cast<argb_t*>(g.destination) +
	    (static_cast<ptrdiff_t>(g.xa) * g.colstep) + g.y0;
	const int colstep = g.colstep;

	for (int n = g.xb - g.xa + 1; n; --n)
	{
		const uint32x4_t spots = vorrq_u32(
		    vandq_u32(vshlq_u32(mu, cu), mumask),
		    vandq_u32(vshlq_u32(mv, cv), mvmask));

		const argb_t t0 = source[vgetq_lane_u32(spots, 0)];
		const argb_t t1 = source[vgetq_lane_u32(spots, 1)];
		const argb_t t2 = source[vgetq_lane_u32(spots, 2)];
		const argb_t t3 = source[vgetq_lane_u32(spots, 3)];

		uint32_t* const d = reinterpret_cast<uint32_t*>(dest);
		const uint32x4_t fg = R_ARGBQuadNEON(s0.shade(t0), s1.shade(t1), s2.shade(t2), s3.shade(t3));

		if (R_ARGBAllOpaque(t0, t1, t2, t3, amaskbits))
			vst1q_u32(d, fg);
		else
			vst1q_u32(d, R_ShadeOpaqueARGBQuadNEON<false>(fg, vdupq_n_u32(0), ashift, amask));

		mu = vaddq_u32(mu, mus);
		mv = vaddq_u32(mv, mvs);

		dest += colstep;
	}
}


//
// r_dimpatchD_NEON
//
// NEON port of r_dimpatchD_SSE2's blend
//
void r_dimpatchD_NEON(IWindowSurface* surface, argb_t color, int alpha, int x1, int y1, int w, int h)
{
	const int rowstep = surface->getRowStepInPixels();
	const int colstep = surface->getColStepInPixels();

	const uint16x8_t vec_color = vmovl_u8(vreinterpret_u8_u32(vdup_n_u32(color)));
	const uint16x8_t vec_alphacolor = vmulq_n_u16(vec_color, static_cast<uint16_t>(alpha));
	const uint16_t invalpha = static_cast<uint16_t>(256 - alpha);

	argb_t* column = reinterpret_cast<argb_t*>(surface->getBuffer()) + y1 * rowstep + x1 * colstep;

	for (int x = 0; x < w; x++, column += colstep)
	{
		argb_t* dest = column;
		int run = h;

		for (; run >= 4; run -= 4, dest += 4)
		{
			uint32_t* const d = reinterpret_cast<uint32_t*>(dest);
			const uint8x16_t in = vreinterpretq_u8_u32(vld1q_u32(d));

			const uint16x8_t lo = vmlaq_n_u16(vec_alphacolor, vmovl_u8(vget_low_u8(in)), invalpha);
			const uint16x8_t hi = vmlaq_n_u16(vec_alphacolor, vmovl_u8(vget_high_u8(in)), invalpha);

			vst1q_u32(d, vreinterpretq_u32_u8(vcombine_u8(vshrn_n_u16(lo, 8), vshrn_n_u16(hi, 8))));
		}

		for (; run > 0; run--, dest++)
			*dest = alphablend1a(*dest, color, alpha);
	}
}

// ============================================================================
//
// The texture upload
//
// ============================================================================

//
// R_NeonStream
//
// Stores eight pixels to a 16-byte aligned dest with a non-temporal hint, as
// one STNP of two q registers.
//
// That needs inline asm: clang's __builtin_nontemporal_store splits each vector
// into a d register pair.
// 
// ARMv7 has no such store and MSVC has no intrinsic for it, so those get plain
// stores.
//
// Unlike SSE2 there is no fence at the end: the non-temporal stores are
// ordered like any other, so R_RunSlices handing the finished job back to the
// main thread publishes them.
//
static forceinline void R_NeonStream(argb_t* dest, uint32x4_t lo, uint32x4_t hi)
{
	uint32_t* const out = reinterpret_cast<uint32_t*>(dest);

#if defined(__aarch64__) && defined(__GNUC__)
	asm("stnp %q1, %q2, %0" : "=Q"(*reinterpret_cast<uint32x4x2_t*>(out)) : "w"(lo), "w"(hi));
#else
	vst1q_u32(out, lo);
	vst1q_u32(out + 4, hi);
#endif
}

//
// R_StreamStoredLines8_NEON
//
// Converts 8bpp stored lines through the palette into a 16-byte aligned
// destination, eight pixels at a time.
//
void R_StreamStoredLines8_NEON(argb_t* dest, const palindex_t* source, int destpitchpixels,
                               int srcpitchpixels, int line_length, int line_count, const argb_t* palette)
{
	for (int line = 0; line < line_count; line++)
	{
		int i = 0;

		for (; i + 8 <= line_length; i += 8)
		{
			const palindex_t* const s = source + i;
			R_NeonStream(dest + i, R_NeonGather(palette, s[0], s[1], s[2], s[3]),
			                       R_NeonGather(palette, s[4], s[5], s[6], s[7]));
		}

		for (; i < line_length; i++)
			dest[i] = palette[source[i]];

		dest += destpitchpixels;
		source += srcpitchpixels;
	}
}

//
// R_StreamStoredLines32_NEON
//
// Copies 32bpp stored lines into a 16-byte aligned destination, eight pixels at
// a time.
//
void R_StreamStoredLines32_NEON(argb_t* dest, const argb_t* source, int destpitchpixels,
                                int srcpitchpixels, int line_length, int line_count)
{
	for (int line = 0; line < line_count; line++)
	{
		const uint32_t* const in = reinterpret_cast<const uint32_t*>(source);
		int i = 0;

		for (; i + 8 <= line_length; i += 8)
			R_NeonStream(dest + i, vld1q_u32(in + i), vld1q_u32(in + i + 4));

		for (; i < line_length; i++)
			dest[i] = source[i];

		dest += destpitchpixels;
		source += srcpitchpixels;
	}
}


#endif
