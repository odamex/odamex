// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// Copyright (C) 1998-2006 by Randy Heit (ZDoom).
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
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include "r_context.h"

#include "i_sdl.h"
#include "r_intrin.h"

#ifdef __MMX__

// NOTE(jsd): Do not consider MMX deprecated so lightly. The XBOX and other older systems still make use of it.

#include <mmintrin.h>

#ifdef _MSC_VER
#define MMX_ALIGNED(x) _CRT_ALIGN(8) x
#else
#define MMX_ALIGNED(x) x __attribute__((aligned(8)))
#endif

#include <algorithm>

#include "r_draw.h"
#include "r_draw_argb.h"
#include "r_main.h"
#include "i_video.h"


// Direct rendering (32-bit) functions for MMX optimization:

//
// R_GetBytesUntilAligned
//
inline uintptr_t R_GetBytesUntilAligned(const void* data, uintptr_t alignment)
{
	uintptr_t mask = alignment - 1;
	return (alignment - (reinterpret_cast<uintptr_t>(data) & mask)) & mask;
}


void r_dimpatchD_MMX(IWindowSurface* surface, argb_t color, int alpha, int x1, int y1, int w, int h)
{
	// A screen column is the contiguous run, so the vectorized walk goes DOWN a
	// column and the outer loop steps across them. The vector body below is
	// unchanged: it only needs the run to be contiguous, not to be a screen row.
	//
	// A column starts at x * pitch + y1, and the pitch is a multiple of a cache
	// line, so the alignment phase is a function of y1 alone -- the same for every
	// column. The prologue below therefore does equal work per run rather than
	// thrashing between aligned and unaligned columns.
	const int rowstep = surface->getRowStepInPixels();
	const int colstep = surface->getColStepInPixels();

	const int run = h;
	const int count = w;
	const int stride = colstep;

	const int line_inc = stride - run;

	// MMX temp:
	const __m64 vec_color		= _mm_unpacklo_pi8(_mm_set1_pi32(color), _mm_setzero_si64());
	const __m64 vec_alphacolor	= _mm_mullo_pi16(vec_color, _mm_set1_pi16(alpha));
	const __m64 vec_invalpha	= _mm_set1_pi16(256 - alpha);

	argb_t* dest = reinterpret_cast<argb_t*>(surface->getBuffer()) + (y1 * rowstep) + (static_cast<ptrdiff_t>(x1) * colstep);

	for (int rowcount = count; rowcount > 0; --rowcount)
	{
		// [SL] Calculate how many pixels of each run need to be drawn before dest is
		// aligned to a 64-bit boundary.
		int align = R_GetBytesUntilAligned(dest, 64/8) / sizeof(argb_t);
		align = std::min(align, run);

		const int batch_size = 4;
		int batches = (run - align) / batch_size;
		int remainder = (run - align) & (batch_size - 1);

		// align the destination buffer to 64-bit boundary
		while (align--)
		{
			*dest = alphablend1a(*dest, color, alpha);
			dest++;
		}

		// MMX optimize the bulk in batches of 4 pixels:
		while (batches--)
		{
			// Load 2 pixels into input0 and 2 pixels into input1
			const __m64 vec_input0 = *(reinterpret_cast<__m64*>(dest + 0));
			const __m64 vec_input1 = *(reinterpret_cast<__m64*>(dest + 2));

			// Expand the width of each color channel from 8-bits to 16-bits
			// by splitting each input vector into two 64-bit variables, each
			// containing 1 ARGB value. 16-bit color channels are needed to
			// accomodate multiplication.
			__m64 vec_lower0 = _mm_unpacklo_pi8(vec_input0, _mm_setzero_si64());
			__m64 vec_upper0 = _mm_unpackhi_pi8(vec_input0, _mm_setzero_si64());
			__m64 vec_lower1 = _mm_unpacklo_pi8(vec_input1, _mm_setzero_si64());
			__m64 vec_upper1 = _mm_unpackhi_pi8(vec_input1, _mm_setzero_si64());

			// ((input * invAlpha) + (color * Alpha)) >> 8
			vec_lower0 = _mm_srli_pi16(_mm_add_pi16(_mm_mullo_pi16(vec_lower0, vec_invalpha), vec_alphacolor), 8);
			vec_upper0 = _mm_srli_pi16(_mm_add_pi16(_mm_mullo_pi16(vec_upper0, vec_invalpha), vec_alphacolor), 8);
			vec_lower1 = _mm_srli_pi16(_mm_add_pi16(_mm_mullo_pi16(vec_lower1, vec_invalpha), vec_alphacolor), 8);
			vec_upper1 = _mm_srli_pi16(_mm_add_pi16(_mm_mullo_pi16(vec_upper1, vec_invalpha), vec_alphacolor), 8);

			// Compress the width of each color channel to 8-bits again and store in dest
			*(reinterpret_cast<__m64*>(dest + 0)) = _mm_packs_pu16(vec_lower0, vec_upper0);
			*(reinterpret_cast<__m64*>(dest + 2)) = _mm_packs_pu16(vec_lower1, vec_upper1);

			dest += batch_size;
		}

		// Pick up the remainder:
		while (remainder--)
		{
			*dest = alphablend1a(*dest, color, alpha);
			dest++;
		}

		dest += line_inc;
	}

	// Required to reset FP:
	_mm_empty();
}

// ============================================================================
//
// Four-pixel column drawing
//
// ============================================================================

// The helpers leave the MMX state set for their entry point to clear, which MSVC
// warns about in each one (C4799) even where it inlines them.
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4799)
#endif

//
// QuadColormapFuncMMX
//
// Opaque: shade two texels and store them. A masked column reads the
// framebuffer back so its transparent lanes keep what was there.
//
class QuadColormapFuncMMX
{
public:
	// By value, as QuadColormapFunc takes it.
	explicit QuadColormapFuncMMX(const drawcolumn_t& d) : shademap(d.colormap.m_shademap) { }

	template<bool MASKED>
	forceinline void half(uint32_t i0, uint32_t i1, argb_t* dest, const __m64 keep) const
	{
		auto* const d = reinterpret_cast<__m64*>(dest);
		const __m64 fg = _mm_setr_pi32(shademap[i0], shademap[i1]);

		if (not MASKED)
		{
			*d = fg;
			return;
		}

		*d = _mm_or_si64(_mm_and_si64(keep, *d), _mm_andnot_si64(keep, fg));
	}

	forceinline void operator()(palindex_t c, argb_t* dest) const
	{
		*dest = shademap[c];
	}

private:
	const argb_t* shademap;
};


//
// QuadTranslucentFuncMMX
//
// Blends two pixels against the framebuffer, a channel per 16-bit lane. The
// bounds argued in QuadTranslucentFunc hold lane for lane: no product or sum
// overflows a lane, and packuswb never saturates.
//
class QuadTranslucentFuncMMX
{
public:
	explicit QuadTranslucentFuncMMX(const drawcolumn_t& d) :
			shademap(d.colormap.m_shademap),
			fga(std::clamp((d.translevel & ~0x03FF) >> 8, 0, 255)),
			bga(255 - fga),
			mfga(_mm_set1_pi16(static_cast<int16_t>(fga))),
			mbga(_mm_set1_pi16(static_cast<int16_t>(bga))),
			mamask(_mm_set1_pi32(static_cast<int>(argb_t::alphaMask())))
	{
	}

	template<bool MASKED>
	forceinline void half(uint32_t i0, uint32_t i1, argb_t* dest, const __m64 keep) const
	{
		const __m64 zero = _mm_setzero_si64();

		auto* const d = reinterpret_cast<__m64*>(dest);
		const __m64 fg = _mm_setr_pi32(shademap[i0], shademap[i1]);
		const __m64 bg = *d;

		const __m64 lo = _mm_srli_pi16(_mm_add_pi16(
		    _mm_mullo_pi16(_mm_unpacklo_pi8(bg, zero), mbga),
		    _mm_mullo_pi16(_mm_unpacklo_pi8(fg, zero), mfga)), 8);
		const __m64 hi = _mm_srli_pi16(_mm_add_pi16(
		    _mm_mullo_pi16(_mm_unpackhi_pi8(bg, zero), mbga),
		    _mm_mullo_pi16(_mm_unpackhi_pi8(fg, zero), mfga)), 8);

		// Alpha before the select, as in QuadTranslucentFunc.
		const __m64 res = _mm_or_si64(_mm_packs_pu16(lo, hi), mamask);

		if (not MASKED)
		{
			*d = res;
			return;
		}

		*d = _mm_or_si64(_mm_and_si64(keep, bg), _mm_andnot_si64(keep, res));
	}

	forceinline void operator()(palindex_t c, argb_t* dest) const
	{
		*dest = alphablend2a(*dest, bga, shademap[c], fga);
	}

private:
	const argb_t* shademap;
	int           fga;
	int           bga;
	__m64         mfga;
	__m64         mbga;
	__m64         mamask;
};


//
// R_DrawColumnQuadGenericMMX
//
// R_DrawColumnQuadGeneric with each quad as two halves. count >= 4 is a
// correctness bound.
//
template<typename QUADFUNC, bool MASKED, bool EARLYOUT>
forceinline void R_DrawColumnQuadGenericMMX(argb_t* dest, const drawcolumn_t& d)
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
		const int o0 = MASKED ? frac                      >> FRACBITS
		           : (frac                      >> FRACBITS) & mask;
		const int o1 = MASKED ? (frac + fracstep)         >> FRACBITS
		           : ((frac + fracstep)         >> FRACBITS) & mask;
		const int o2 = MASKED ? (frac + (fracstep * 2))   >> FRACBITS
		           : ((frac + (fracstep * 2))   >> FRACBITS) & mask;
		const int o3 = MASKED ? (frac + (fracstep * 3))   >> FRACBITS
		           : ((frac + (fracstep * 3))   >> FRACBITS) & mask;

		const uint32_t i0 = source[o0];
		const uint32_t i1 = source[o1];
		const uint32_t i2 = source[o2];
		const uint32_t i3 = source[o3];

		if (not MASKED or not drawn)
		{
			f.template half<false>(i0, i1, dest, _mm_setzero_si64());
			f.template half<false>(i2, i3, dest + 2, _mm_setzero_si64());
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
				const __m64 zero = _mm_setzero_si64();
				f.template half<true>(i0, i1, dest,
				    _mm_cmpeq_pi32(_mm_setr_pi32(static_cast<int>(m0), static_cast<int>(m1)), zero));
				f.template half<true>(i2, i3, dest + 2,
				    _mm_cmpeq_pi32(_mm_setr_pi32(static_cast<int>(m2), static_cast<int>(m3)), zero));
			}
		}

		dest += 4;
		frac += fracstep * 4;
		count -= 4;
	}

	// Scalar tail, for the reason R_DrawColumnQuadGeneric gives.
	while (count--)
	{
		const int offset = MASKED ? static_cast<int>(frac >> FRACBITS) : ((frac >> FRACBITS) & mask);
		if (not drawn or drawn[offset])
			f(source[offset], dest);
		dest++;
		frac += fracstep;
	}
}


#ifdef _MSC_VER
#pragma warning(pop)
#endif

//
// The entry points, addressed as FB_COLDEST_D does in r_draw.cpp.
//
forceinline argb_t* R_QuadColumnDestMMX(const drawcolumn_t& dcol)
{
	return reinterpret_cast<argb_t*>(dcol.destination) +
			(static_cast<ptrdiff_t>(dcol.x) * dcol.colstep) + dcol.yl;
}

// NOLINTNEXTLINE(misc-const-correctness) - drawer signature is fixed by its function pointer
void R_DrawColumnD_MMX(rendercontext_t& ctx)
{
	const drawcolumn_t& dcol = ctx.draw.dcol;

	if (dcol.masked)
		R_DrawColumnQuadGenericMMX<QuadColormapFuncMMX, true, true>(R_QuadColumnDestMMX(dcol), dcol);
	else
		R_DrawColumnQuadGenericMMX<QuadColormapFuncMMX, false, false>(R_QuadColumnDestMMX(dcol), dcol);

	_mm_empty();
}

// NOLINTNEXTLINE(misc-const-correctness) - drawer signature is fixed by its function pointer
void R_DrawTranslucentColumnD_MMX(rendercontext_t& ctx)
{
	const drawcolumn_t& dcol = ctx.draw.dcol;

	if (dcol.masked)
		R_DrawColumnQuadGenericMMX<QuadTranslucentFuncMMX, true, true>(R_QuadColumnDestMMX(dcol), dcol);
	else
		R_DrawColumnQuadGenericMMX<QuadTranslucentFuncMMX, false, false>(R_QuadColumnDestMMX(dcol), dcol);

	_mm_empty();
}


//
// R_DrawLevelGroupD_MMX
//
// R_DrawLevelGroupD_SSE2 with the four lanes in two registers: rows y0, y0 + 1
// in one and y0 + 2, y0 + 3 in the other. The DDA, the shifts and the masks are
// vector work; the four lookups are not, as in every form of this drawer.
//
// NOLINTNEXTLINE(misc-const-correctness) - drawer signature is fixed by its function pointer
void R_DrawLevelGroupD_MMX(rendercontext_t& ctx)
{
	const drawplanegroup_t& g = ctx.draw.dpgroup;

	const palindex_t* const source = g.source;
	const argb_t* const s0 = g.shade[0];
	const argb_t* const s1 = g.shade[1];
	const argb_t* const s2 = g.shade[2];
	const argb_t* const s3 = g.shade[3];

	__m64 mu01 = _mm_setr_pi32(static_cast<int>(g.ufrac[0]), static_cast<int>(g.ufrac[1]));
	__m64 mu23 = _mm_setr_pi32(static_cast<int>(g.ufrac[2]), static_cast<int>(g.ufrac[3]));
	__m64 mv01 = _mm_setr_pi32(static_cast<int>(g.vfrac[0]), static_cast<int>(g.vfrac[1]));
	__m64 mv23 = _mm_setr_pi32(static_cast<int>(g.vfrac[2]), static_cast<int>(g.vfrac[3]));
	const __m64 mus01 = _mm_setr_pi32(static_cast<int>(g.ustep[0]), static_cast<int>(g.ustep[1]));
	const __m64 mus23 = _mm_setr_pi32(static_cast<int>(g.ustep[2]), static_cast<int>(g.ustep[3]));
	const __m64 mvs01 = _mm_setr_pi32(static_cast<int>(g.vstep[0]), static_cast<int>(g.vstep[1]));
	const __m64 mvs23 = _mm_setr_pi32(static_cast<int>(g.vstep[2]), static_cast<int>(g.vstep[3]));

	const __m64 mumask = _mm_set1_pi32(g.umask);
	const __m64 mvmask = _mm_set1_pi32(g.vmask);

	// psrld takes its count in a register, so both hoist out of the loop.
	const __m64 cu = _mm_cvtsi32_si64(g.ushift);
	const __m64 cv = _mm_cvtsi32_si64(g.vshift);

	argb_t* dest = reinterpret_cast<argb_t*>(g.destination) +
			(static_cast<ptrdiff_t>(g.xa) * g.colstep) + g.y0;
	const int colstep = g.colstep;

	for (int n = g.xb - g.xa + 1; n; --n)
	{
		const __m64 spots01 = _mm_or_si64(
		    _mm_and_si64(_mm_srl_pi32(mu01, cu), mumask),
		    _mm_and_si64(_mm_srl_pi32(mv01, cv), mvmask));
		const __m64 spots23 = _mm_or_si64(
		    _mm_and_si64(_mm_srl_pi32(mu23, cu), mumask),
		    _mm_and_si64(_mm_srl_pi32(mv23, cv), mvmask));

		const auto spot0 = static_cast<uint32_t>(_mm_cvtsi64_si32(spots01));
		const auto spot1 = static_cast<uint32_t>(_mm_cvtsi64_si32(_mm_srli_si64(spots01, 32)));
		const auto spot2 = static_cast<uint32_t>(_mm_cvtsi64_si32(spots23));
		const auto spot3 = static_cast<uint32_t>(_mm_cvtsi64_si32(_mm_srli_si64(spots23, 32)));

		auto* const d = reinterpret_cast<__m64*>(dest);
		d[0] = _mm_setr_pi32(s0[source[spot0]], s1[source[spot1]]);
		d[1] = _mm_setr_pi32(s2[source[spot2]], s3[source[spot3]]);

		mu01 = _mm_add_pi32(mu01, mus01);
		mu23 = _mm_add_pi32(mu23, mus23);
		mv01 = _mm_add_pi32(mv01, mvs01);
		mv23 = _mm_add_pi32(mv23, mvs23);

		dest += colstep;
	}

	_mm_empty();
}


// ============================================================================
//
// Native ARGB textures
//
// The SSE2 ARGB drawers, whose comments explain why each step matches the scalar
// functors bit for bit, with each quad as two halves of two pixels.
// 
// MMX has no unsigned pmulhuw, so alpha * fga / 255 is
// (x + 1 + (x >> 8)) >> 8 instead, exact for every x up to 65535 -- 
// so it still fits into its 16-bit lane.
//
// ============================================================================

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4799)
#endif

forceinline __m64 R_ARGBHalfMMX(const argb_t p0, const argb_t p1)
{
	return _mm_setr_pi32(static_cast<int>(R_ARGBBits(p0)), static_cast<int>(R_ARGBBits(p1)));
}

forceinline __m64 R_SelectHalfMMX(const __m64 take, const __m64 a, const __m64 b)
{
	return _mm_or_si64(_mm_and_si64(take, a), _mm_andnot_si64(take, b));
}

// Each lane's alpha, 0 to 255.
forceinline __m64 R_ARGBHalfAlphaMMX(const __m64 px, const __m64 ashift)
{
	return _mm_and_si64(_mm_srl_pi32(px, ashift), _mm_set1_pi32(0xFF));
}

//
// R_ARGBHalfBlendMMX
//
// alphablend2a(bg, 255 - a, fg, a) in each lane, with a per lane.
//
forceinline __m64 R_ARGBHalfBlendMMX(const __m64 bg, const __m64 fg, const __m64 a,
    const __m64 amask)
{
	const __m64 zero = _mm_setzero_si64();
	const __m64 c255 = _mm_set1_pi16(255);

	// Each lane's alpha into all four 16-bit channels of its unpacked pixel.
	const __m64 a2 = _mm_or_si64(a, _mm_slli_pi32(a, 16));
	const __m64 alo = _mm_unpacklo_pi32(a2, a2);
	const __m64 ahi = _mm_unpackhi_pi32(a2, a2);

	const __m64 lo = _mm_srli_pi16(_mm_add_pi16(
	    _mm_mullo_pi16(_mm_unpacklo_pi8(bg, zero), _mm_sub_pi16(c255, alo)),
	    _mm_mullo_pi16(_mm_unpacklo_pi8(fg, zero), alo)), 8);
	const __m64 hi = _mm_srli_pi16(_mm_add_pi16(
	    _mm_mullo_pi16(_mm_unpackhi_pi8(bg, zero), _mm_sub_pi16(c255, ahi)),
	    _mm_mullo_pi16(_mm_unpackhi_pi8(fg, zero), ahi)), 8);

	return _mm_or_si64(_mm_packs_pu16(lo, hi), amask);
}

//
// R_ShadeOpaqueARGBHalfMMX
//
// R_ShadeOpaqueARGBQuad on two lanes.
//
template<bool BLEND_TO_DEST>
forceinline __m64 R_ShadeOpaqueARGBHalfMMX(const __m64 fg, const __m64 bg,
    const __m64 ashift, const __m64 amask)
{
	const __m64 a = R_ARGBHalfAlphaMMX(fg, ashift);

	__m64 res = R_SelectHalfMMX(_mm_cmpeq_pi32(a, _mm_set1_pi32(255)), fg,
	    R_ARGBHalfBlendMMX(bg, fg, a, amask));

	if (BLEND_TO_DEST)
		res = R_SelectHalfMMX(_mm_cmpeq_pi32(a, _mm_setzero_si64()), bg, res);

	return res;
}

//
// QuadARGBColormapFuncMMX
//
// DirectARGBColormapFunc four texels at a time.
//
template<bool MASKED>
class QuadARGBColormapFuncMMX
{
public:
	explicit QuadARGBColormapFuncMMX(const drawcolumn_t& d) :
	    shader(d.colormap), scalar(d), amaskbits(argb_t::alphaMask()),
	    amask(_mm_set1_pi32(static_cast<int>(argb_t::alphaMask()))),
	    ashift(_mm_cvtsi32_si64(argb_t::alphaShift())) { }

	forceinline void quad(argb_t t0, argb_t t1, argb_t t2, argb_t t3, argb_t* dest) const
	{
		if (MASKED and not R_ARGBAnyAlpha(t0, t1, t2, t3, amaskbits))
			return;

		auto* const d = reinterpret_cast<__m64*>(dest);
		const __m64 fg01 = R_ARGBHalfMMX(shader.shade(t0), shader.shade(t1));
		const __m64 fg23 = R_ARGBHalfMMX(shader.shade(t2), shader.shade(t3));

		if (R_ARGBAllOpaque(t0, t1, t2, t3, amaskbits))
		{
			d[0] = fg01;
			d[1] = fg23;
			return;
		}

		const __m64 bg01 = MASKED ? d[0] : _mm_setzero_si64();
		const __m64 bg23 = MASKED ? d[1] : _mm_setzero_si64();

		d[0] = R_ShadeOpaqueARGBHalfMMX<MASKED>(fg01, bg01, ashift, amask);
		d[1] = R_ShadeOpaqueARGBHalfMMX<MASKED>(fg23, bg23, ashift, amask);
	}

	forceinline void operator()(argb_t c, argb_t* dest) const
	{
		scalar(c, dest);
	}

private:
	const ARGBShader             shader;
	const DirectARGBColormapFunc scalar;
	const uint32_t               amaskbits;
	const __m64                  amask;
	const __m64                  ashift;
};

//
// QuadARGBTranslucentFuncMMX
//
// DirectARGBTranslucentColormapFunc four texels at a time.
//
class QuadARGBTranslucentFuncMMX
{
public:
	explicit QuadARGBTranslucentFuncMMX(const drawcolumn_t& d) :
	    shader(d.colormap), scalar(d), amaskbits(argb_t::alphaMask()),
	    amask(_mm_set1_pi32(static_cast<int>(argb_t::alphaMask()))),
	    ashift(_mm_cvtsi32_si64(argb_t::alphaShift())),
	    fga(_mm_set1_pi32(scalar.surfaceAlpha())) { }

	forceinline void quad(argb_t t0, argb_t t1, argb_t t2, argb_t t3, argb_t* dest) const
	{
		if (not R_ARGBAnyAlpha(t0, t1, t2, t3, amaskbits))
			return;

		auto* const d = reinterpret_cast<__m64*>(dest);
		d[0] = half(R_ARGBHalfMMX(shader.shade(t0), shader.shade(t1)), d[0]);
		d[1] = half(R_ARGBHalfMMX(shader.shade(t2), shader.shade(t3)), d[1]);
	}

	forceinline void operator()(argb_t c, argb_t* dest) const
	{
		scalar(c, dest);
	}

private:
	[[nodiscard]] forceinline __m64 half(const __m64 fg, const __m64 bg) const
	{
		// alpha * fga fits the low 16 bits of each lane; the high halves stay 0 * 0
		// and divide to 0.
		const __m64 x = _mm_mullo_pi16(R_ARGBHalfAlphaMMX(fg, ashift), fga);
		const __m64 a = _mm_srli_pi16(_mm_add_pi16(_mm_add_pi16(x, _mm_set1_pi16(1)),
		    _mm_srli_pi16(x, 8)), 8);

		return R_SelectHalfMMX(_mm_cmpeq_pi32(a, _mm_setzero_si64()), bg,
		    R_ARGBHalfBlendMMX(bg, fg, a, amask));
	}

	const ARGBShader                        shader;
	const DirectARGBTranslucentColormapFunc scalar;
	const uint32_t                          amaskbits;
	const __m64                             amask;
	const __m64                             ashift;
	const __m64                             fga;
};

#ifdef _MSC_VER
#pragma warning(pop)
#endif

// NOLINTNEXTLINE(misc-const-correctness) - drawer signature is fixed by its function pointer
void R_DrawARGBColumnD_MMX(rendercontext_t& ctx)
{
	const drawcolumn_t& dcol = ctx.draw.dcol;

	if (dcol.masked)
		R_DrawARGBColumnQuadGeneric<QuadARGBColormapFuncMMX<true>, true>(R_QuadColumnDestMMX(dcol), dcol);
	else
		R_DrawARGBColumnQuadGeneric<QuadARGBColormapFuncMMX<false>, false>(R_QuadColumnDestMMX(dcol), dcol);

	_mm_empty();
}

// NOLINTNEXTLINE(misc-const-correctness) - drawer signature is fixed by its function pointer
void R_DrawARGBTranslucentColumnD_MMX(rendercontext_t& ctx)
{
	const drawcolumn_t& dcol = ctx.draw.dcol;

	if (dcol.masked)
		R_DrawARGBColumnQuadGeneric<QuadARGBTranslucentFuncMMX, true>(R_QuadColumnDestMMX(dcol), dcol);
	else
		R_DrawARGBColumnQuadGeneric<QuadARGBTranslucentFuncMMX, false>(R_QuadColumnDestMMX(dcol), dcol);

	_mm_empty();
}

//
// R_DrawLevelGroupARGBD_MMX
//
// R_DrawLevelGroupD_MMX for a true-color flat, ported from R_DrawLevelGroupARGBD_SSE2.
//
// NOLINTNEXTLINE(misc-const-correctness) - drawer signature is fixed by its function pointer
void R_DrawLevelGroupARGBD_MMX(rendercontext_t& ctx)
{
	const drawplanegroup_t& g = ctx.draw.dpgroup;

	const argb_t* const source = g.argbsource;

	// By value, as in R_DrawLevelGroupARGBD_c.
	const ARGBShader s0 = g.argbshade[g.argbband[0]];
	const ARGBShader s1 = g.argbshade[g.argbband[1]];
	const ARGBShader s2 = g.argbshade[g.argbband[2]];
	const ARGBShader s3 = g.argbshade[g.argbband[3]];

	const uint32_t amaskbits = argb_t::alphaMask();
	const __m64 amask = _mm_set1_pi32(static_cast<int>(amaskbits));
	const __m64 ashift = _mm_cvtsi32_si64(argb_t::alphaShift());

	__m64 mu01 = _mm_setr_pi32(static_cast<int>(g.ufrac[0]), static_cast<int>(g.ufrac[1]));
	__m64 mu23 = _mm_setr_pi32(static_cast<int>(g.ufrac[2]), static_cast<int>(g.ufrac[3]));
	__m64 mv01 = _mm_setr_pi32(static_cast<int>(g.vfrac[0]), static_cast<int>(g.vfrac[1]));
	__m64 mv23 = _mm_setr_pi32(static_cast<int>(g.vfrac[2]), static_cast<int>(g.vfrac[3]));
	const __m64 mus01 = _mm_setr_pi32(static_cast<int>(g.ustep[0]), static_cast<int>(g.ustep[1]));
	const __m64 mus23 = _mm_setr_pi32(static_cast<int>(g.ustep[2]), static_cast<int>(g.ustep[3]));
	const __m64 mvs01 = _mm_setr_pi32(static_cast<int>(g.vstep[0]), static_cast<int>(g.vstep[1]));
	const __m64 mvs23 = _mm_setr_pi32(static_cast<int>(g.vstep[2]), static_cast<int>(g.vstep[3]));

	const __m64 mumask = _mm_set1_pi32(g.umask);
	const __m64 mvmask = _mm_set1_pi32(g.vmask);

	const __m64 cu = _mm_cvtsi32_si64(g.ushift);
	const __m64 cv = _mm_cvtsi32_si64(g.vshift);

	argb_t* dest = reinterpret_cast<argb_t*>(g.destination) +
			(static_cast<ptrdiff_t>(g.xa) * g.colstep) + g.y0;
	const int colstep = g.colstep;

	for (int n = g.xb - g.xa + 1; n; --n)
	{
		const __m64 spots01 = _mm_or_si64(
		    _mm_and_si64(_mm_srl_pi32(mu01, cu), mumask),
		    _mm_and_si64(_mm_srl_pi32(mv01, cv), mvmask));
		const __m64 spots23 = _mm_or_si64(
		    _mm_and_si64(_mm_srl_pi32(mu23, cu), mumask),
		    _mm_and_si64(_mm_srl_pi32(mv23, cv), mvmask));

		const argb_t t0 = source[static_cast<uint32_t>(_mm_cvtsi64_si32(spots01))];
		const argb_t t1 = source[static_cast<uint32_t>(_mm_cvtsi64_si32(_mm_srli_si64(spots01, 32)))];
		const argb_t t2 = source[static_cast<uint32_t>(_mm_cvtsi64_si32(spots23))];
		const argb_t t3 = source[static_cast<uint32_t>(_mm_cvtsi64_si32(_mm_srli_si64(spots23, 32)))];

		auto* const d = reinterpret_cast<__m64*>(dest);
		const __m64 fg01 = R_ARGBHalfMMX(s0.shade(t0), s1.shade(t1));
		const __m64 fg23 = R_ARGBHalfMMX(s2.shade(t2), s3.shade(t3));

		if (R_ARGBAllOpaque(t0, t1, t2, t3, amaskbits))
		{
			d[0] = fg01;
			d[1] = fg23;
		}
		else
		{
			d[0] = R_ShadeOpaqueARGBHalfMMX<false>(fg01, _mm_setzero_si64(), ashift, amask);
			d[1] = R_ShadeOpaqueARGBHalfMMX<false>(fg23, _mm_setzero_si64(), ashift, amask);
		}

		mu01 = _mm_add_pi32(mu01, mus01);
		mu23 = _mm_add_pi32(mu23, mus23);
		mv01 = _mm_add_pi32(mv01, mvs01);
		mv23 = _mm_add_pi32(mv23, mvs23);

		dest += colstep;
	}

	_mm_empty();
}



#endif
