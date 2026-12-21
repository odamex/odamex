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

#ifdef __SSE2__

#include <assert.h>
#include <algorithm>
#include <emmintrin.h>

#ifdef _MSC_VER
#define SSE2_ALIGNED(x) _CRT_ALIGN(16) x
#else
#define SSE2_ALIGNED(x) x __attribute__((aligned(16)))
#endif

#include "i_system.h"
#include "r_defs.h"
#include "r_draw.h"
#include "r_draw_argb.h"
#include "r_main.h"
#include "i_video.h"

// Direct rendering (32-bit) functions for SSE2 optimization:

//
// R_GetBytesUntilAligned
//
inline uintptr_t R_GetBytesUntilAligned(const void* data, uintptr_t alignment)
{
	uintptr_t mask = alignment - 1;
	return (alignment - (reinterpret_cast<uintptr_t>(data) & mask)) & mask;
}

// ============================================================================
//
// Four-pixel column drawing
//
// Four vertically adjacent 32bpp pixels are 16 contiguous bytes, so one loadu and
// one storeu cover them.
//
// The scalar drawers these replace are already tight -- 8.6 instructions per pixel
// for an opaque wall, 12 for a sprite -- so the win is narrower than it was for
// flats. The translucent drawer has the room: 32 per pixel, four of them imuls
// this does four at a time.
//
// R_DrawColumnGeneric is deliberately NOT touched: it carries ten instantiations
// shared by every opaque drawer, and a template parameter there would move all of
// their codegen for the sake of two.
//
// ============================================================================

//
// QuadColormapFunc
//
// Opaque: shade four texels and store them. Nothing is read back from the
// framebuffer unless the column is masked, where the transparent lanes have to
// keep what was already there.
//
class QuadColormapFunc
{
public:
	// By value. shaderef_t::m_shademap is mutable, so reading it through the
	// reference costs a reload every pixel -- visible in the listing as a
	// `mov rax, QWORD PTR [rip+...]` inside the loop -- and would be a data race
	// the moment two workers share a dcol.
	explicit QuadColormapFunc(const drawcolumn_t& d) : shademap(d.colormap.m_shademap) { }

	template<bool MASKED>
	forceinline void quad(uint32_t i0, uint32_t i1, uint32_t i2, uint32_t i3,
	    argb_t* dest, const __m128i keep) const
	{
		const __m128i fg = _mm_setr_epi32(shademap[i0], shademap[i1],
		              shademap[i2], shademap[i3]);

		if (not MASKED)
		{
			_mm_storeu_si128(reinterpret_cast<__m128i*>(dest), fg);
			return;
		}

		const __m128i bg = _mm_loadu_si128(reinterpret_cast<const __m128i*>(dest));

		_mm_storeu_si128(reinterpret_cast<__m128i*>(dest),
		    _mm_or_si128(_mm_and_si128(keep, bg), _mm_andnot_si128(keep, fg)));
	}

	forceinline void operator()(palindex_t c, argb_t* dest) const
	{
		*dest = shademap[c];
	}

private:
	const argb_t* shademap;
};


//
// QuadTranslucentFunc
//
// Blends four pixels against the framebuffer. This is the one that pays: the
// scalar form is four imuls, and here four lanes share them.
//
class QuadTranslucentFunc
{
public:
	explicit QuadTranslucentFunc(const drawcolumn_t& d) :
			shademap(d.colormap.m_shademap),
			fga(std::clamp((d.translevel & ~0x03FF) >> 8, 0, 255)),
			bga(255 - fga),
			mfga(_mm_set1_epi16(static_cast<int16_t>(fga))),
			mbga(_mm_set1_epi16(static_cast<int16_t>(bga))),
			mamask(_mm_set1_epi32(argb_t::alphaMask()))
	{
	}

	template<bool MASKED>
	forceinline void quad(uint32_t i0, uint32_t i1, uint32_t i2, uint32_t i3,
			argb_t* dest, const __m128i keep) const
	{
		const __m128i zero = _mm_setzero_si128();

		const __m128i fg = _mm_setr_epi32(shademap[i0], shademap[i1],
										shademap[i2], shademap[i3]);
		const __m128i bg = _mm_loadu_si128(reinterpret_cast<const __m128i*>(dest));

		// bga + fga == 255 and bytes are at most 255, so a 16-bit lane holds at
		// most 65025: mullo is exact and paddw cannot carry into its neighbour.
		// After the shift the maximum is 254, so packus never saturates -- load
		// bearing, because packus CLAMPS above 255 where argb_t's uint8_t
		// parameters TRUNCATE. The constructor's clamp is what keeps the two
		// paths agreeing.
		const __m128i lo = _mm_srli_epi16(_mm_add_epi16(
		    _mm_mullo_epi16(_mm_unpacklo_epi8(bg, zero), mbga),
		    _mm_mullo_epi16(_mm_unpacklo_epi8(fg, zero), mfga)), 8);
		const __m128i hi = _mm_srli_epi16(_mm_add_epi16(
		    _mm_mullo_epi16(_mm_unpackhi_epi8(bg, zero), mbga),
		    _mm_mullo_epi16(_mm_unpackhi_epi8(fg, zero), mfga)), 8);

		// Alpha is forced BEFORE the select, not after. The scalar drawer never
		// writes a transparent pixel at all, so those lanes must keep whatever
		// alpha the framebuffer held; only blended lanes get 255.
		const __m128i res = _mm_or_si128(_mm_packus_epi16(lo, hi), mamask);

		if (not MASKED)
		{
			_mm_storeu_si128(reinterpret_cast<__m128i*>(dest), res);
			return;
		}

		_mm_storeu_si128(reinterpret_cast<__m128i*>(dest),
		    _mm_or_si128(_mm_and_si128(keep, bg), _mm_andnot_si128(keep, res)));
	}

	forceinline void operator()(palindex_t c, argb_t* dest) const
	{
		*dest = alphablend2a(*dest, bga, shademap[c], fga);
	}

private:
	const argb_t*	shademap;
	int           fga;
	int           bga;
	__m128i       mfga;
	__m128i       mbga;
	__m128i       mamask;
};


//
// R_DrawColumnQuadGeneric
//
// MASKED mirrors R_DrawColumnGeneric's masked arm: the texel index is used raw
// and a texel the mask plane leaves undrawn leaves the destination alone.
// Otherwise it mirrors the power-of-two arm, masking the index and writing
// every pixel.
//
// EARLYOUT skips a quad whose four texels are all transparent, which also skips
// the framebuffer read-modify-write behind it. The top and bottom of a masked
// column are transparent-dominated by construction, so this usually pays; it
// costs a few percent on a column with no holes at all.
//
template<typename QUADFUNC, bool MASKED, bool EARLYOUT>
forceinline void R_DrawColumnQuadGeneric(argb_t* dest, const drawcolumn_t& d)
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

	// `count >= 4` is a CORRECTNESS bound, not a tuning threshold: it keeps all
	// sixteen bytes of the store inside [yl, yh] of this column. A column's pixels
	// are one contiguous run, so four pixels starting inside it cannot leave it.
	// Under a column-sliced renderer a store past yh is another worker's memory.
	while (count >= 4)
	{
		// The texel OFFSETS, then the palette indices they name. The drawers shade
		// the palette value and look the offset up in the mask.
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
			f.template quad<false>(i0, i1, i2, i3, dest, _mm_setzero_si128());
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
				const __m128i keep = _mm_cmpeq_epi32(
				    _mm_setr_epi32(static_cast<int>(m0), static_cast<int>(m1), static_cast<int>(m2),
				                   static_cast<int>(m3)),
				    _mm_setzero_si128());

				f.template quad<true>(i0, i1, i2, i3, dest, keep);
			}
		}

		dest += 4;
		frac += fracstep * 4;
		count -= 4;
	}

	// The tail stays scalar. Positioning one final overlapping vector at end-4
	// is the usual trick and is illegal here: it would re-blend up to three
	// pixels, and a blend is not idempotent.
	while (count--)
	{
		const int offset = MASKED ? static_cast<int>(frac >> FRACBITS) : ((frac >> FRACBITS) & mask);
		if (not drawn or drawn[offset])
			f(source[offset], dest);
		dest++;
		frac += fracstep;
	}
}


//
// The entry points. dest is computed as FB_COLDEST_D does in r_draw.cpp: the
// column step times x, plus the first row.
//
forceinline argb_t* R_QuadColumnDest(const drawcolumn_t& dcol)
{
	return reinterpret_cast<argb_t*>(dcol.destination) +
			(static_cast<ptrdiff_t>(dcol.x) * dcol.colstep) + dcol.yl;
}

// NOLINTNEXTLINE(misc-const-correctness) - drawer signature is fixed by its function pointer
void R_DrawColumnD_SSE2(rendercontext_t& ctx)
{
	const drawcolumn_t& dcol = ctx.draw.dcol;

	if (dcol.masked)
		R_DrawColumnQuadGeneric<QuadColormapFunc, true, true>(R_QuadColumnDest(dcol), dcol);
	else
		R_DrawColumnQuadGeneric<QuadColormapFunc, false, false>(R_QuadColumnDest(dcol), dcol);
}

// NOLINTNEXTLINE(misc-const-correctness) - drawer signature is fixed by its function pointer
void R_DrawTranslucentColumnD_SSE2(rendercontext_t& ctx)
{
	const drawcolumn_t& dcol = ctx.draw.dcol;

	if (dcol.masked)
		R_DrawColumnQuadGeneric<QuadTranslucentFunc, true, true>(R_QuadColumnDest(dcol), dcol);
	else
		R_DrawColumnQuadGeneric<QuadTranslucentFunc, false, false>(R_QuadColumnDest(dcol), dcol);
}


//
// R_DrawLevelGroupD_SSE2
//
// Four screen rows in the four lanes, marching in x. See drawplanegroup_t for
// why this is the form that vectorizes: the per-lane yslope makes the mapping an
// integer DDA again (one paddd for u, one for v) and folds per-y lighting into
// four loop-invariant pointers.
//
// Storeu, not store: one row down is one pixel, so the base is only 4-byte
// aligned at 32bpp for an arbitrary y. The pitch is a multiple of 64, so the phase
// is constant down a run -- all-or-nothing, never fixable by a prologue.
//
// NOLINTNEXTLINE(misc-const-correctness) - drawer signature is fixed by its function pointer
void R_DrawLevelGroupD_SSE2(rendercontext_t& ctx)
{
	const drawplanegroup_t& dpgroup = ctx.draw.dpgroup;

	const drawplanegroup_t& g = dpgroup;

	const palindex_t* const source = g.source;
	const argb_t* const s0 = g.shade[0];
	const argb_t* const s1 = g.shade[1];
	const argb_t* const s2 = g.shade[2];
	const argb_t* const s3 = g.shade[3];

	__m128i mu = _mm_loadu_si128(reinterpret_cast<const __m128i*>(g.ufrac));
	__m128i mv = _mm_loadu_si128(reinterpret_cast<const __m128i*>(g.vfrac));
	const __m128i mus = _mm_loadu_si128(reinterpret_cast<const __m128i*>(g.ustep));
	const __m128i mvs = _mm_loadu_si128(reinterpret_cast<const __m128i*>(g.vstep));

	const __m128i mumask = _mm_set1_epi32(g.umask);
	const __m128i mvmask = _mm_set1_epi32(g.vmask);

	// psrld takes its count in an xmm register, so both hoist out of the loop. The
	// scalar drawer pays two `mov rcx, <shift>` per pixel, since x86 variable
	// shifts route through CL.
	const __m128i cu = _mm_cvtsi32_si128(g.ushift);
	const __m128i cv = _mm_cvtsi32_si128(g.vshift);

	argb_t* dest = reinterpret_cast<argb_t*>(g.destination) +
	    (static_cast<ptrdiff_t>(g.xa) * g.colstep) + g.y0;
	const int colstep = g.colstep;

	for (int n = g.xb - g.xa + 1; n; --n)
	{
		const __m128i mspots = _mm_or_si128(
		    _mm_and_si128(_mm_srl_epi32(mu, cu), mumask),
		    _mm_and_si128(_mm_srl_epi32(mv, cv), mvmask));

		const auto spots = std::bit_cast<std::array<uint32_t, 4>>(mspots);

		_mm_storeu_si128(reinterpret_cast<__m128i*>(dest), _mm_setr_epi32(
		    s0[source[spots[0]]], s1[source[spots[1]]],
		    s2[source[spots[2]]], s3[source[spots[3]]]));

		mu = _mm_add_epi32(mu, mus);
		mv = _mm_add_epi32(mv, mvs);

		dest += colstep;
	}
}


// ============================================================================
//
// Native ARGB textures
//
// The shade itself stays scalar -- three byte table lookups per texel, and SSE2
// has no gather -- so the vector part is everything around it: the alpha test,
// which the scalar functors branch on three ways per pixel, the per-texel blend,
// and the store.
//
// Every result matches the scalar functors in r_draw_argb.h bit for bit:
//
//   - The blend is alphablend2a channel by channel.
//   - Alpha 255 must SELECT the shaded texel rather than blend it, because a full
//     blend gives 255 * c >> 8, one short of c.
//   - The shader keeps the texel's alpha bits, so the alpha is read from the
//     shaded value rather than reloaded.
//
// ============================================================================

//
// R_ARGBQuadAlpha
//
// Each lane's alpha, 0 to 255, in the low byte of its 32 bits.
//
forceinline __m128i R_ARGBQuadAlpha(const __m128i px, const __m128i ashift)
{
	return _mm_and_si128(_mm_srl_epi32(px, ashift), _mm_set1_epi32(0xFF));
}

//
// R_ARGBQuadBlend
//
// alphablend2a(bg, 255 - a, fg, a) in each lane, with a per lane.
//
forceinline __m128i R_ARGBQuadBlend(const __m128i bg, const __m128i fg,
		const __m128i a, const __m128i amask)
{
	const __m128i zero = _mm_setzero_si128();
	const __m128i c255 = _mm_set1_epi16(255);

	// Each lane's alpha into all four 16-bit channels of its unpacked pixel.
	const __m128i a2 = _mm_or_si128(a, _mm_slli_epi32(a, 16));
	const __m128i alo = _mm_unpacklo_epi32(a2, a2);
	const __m128i ahi = _mm_unpackhi_epi32(a2, a2);

	const __m128i lo = _mm_srli_epi16(_mm_add_epi16(
			_mm_mullo_epi16(_mm_unpacklo_epi8(bg, zero), _mm_sub_epi16(c255, alo)),
			_mm_mullo_epi16(_mm_unpacklo_epi8(fg, zero), alo)), 8);
	const __m128i hi = _mm_srli_epi16(_mm_add_epi16(
			_mm_mullo_epi16(_mm_unpackhi_epi8(bg, zero), _mm_sub_epi16(c255, ahi)),
			_mm_mullo_epi16(_mm_unpackhi_epi8(fg, zero), ahi)), 8);

	return _mm_or_si128(_mm_packus_epi16(lo, hi), amask);
}

forceinline __m128i R_SelectQuad(const __m128i take, const __m128i a, const __m128i b)
{
	return _mm_or_si128(_mm_and_si128(take, a), _mm_andnot_si128(take, b));
}

forceinline __m128i R_ARGBQuad(const argb_t p0, const argb_t p1, const argb_t p2, const argb_t p3)
{
	return _mm_setr_epi32(static_cast<int32_t>(R_ARGBBits(p0)), static_cast<int32_t>(R_ARGBBits(p1)),
	                      static_cast<int32_t>(R_ARGBBits(p2)), static_cast<int32_t>(R_ARGBBits(p3)));
}

//
// R_ShadeOpaqueARGBQuad
//
// DirectARGBColormapFunc on four shaded texels: alpha 255 is the texel, partial
// alpha blends over bg, and alpha 0 is bg when BLEND_TO_DEST:
// if true, the scalar functor writes nothing, if false, it colors the texels black.
//
// Without a backdrop bg is zero, not black: the blend never carries between
// channels and ORs the alpha in afterwards, so the alpha bits black has cannot
// matter, and an alpha 0 lane blends to black by itself.
//
template<bool BLEND_TO_DEST>
forceinline __m128i R_ShadeOpaqueARGBQuad(const __m128i fg, const __m128i bg,
		const __m128i ashift, const __m128i amask)
{
	const __m128i a = R_ARGBQuadAlpha(fg, ashift);

	__m128i res = R_SelectQuad(_mm_cmpeq_epi32(a, _mm_set1_epi32(255)), fg,
			R_ARGBQuadBlend(bg, fg, a, amask));

	if (BLEND_TO_DEST)
		res = R_SelectQuad(_mm_cmpeq_epi32(a, _mm_setzero_si128()), bg, res);

	return res;
}

//
// QuadARGBColormapFunc
//
// DirectARGBColormapFunc four texels at a time. MASKED is drawcolumn.masked, which
// for a true-color column means the translucent texels blend with the scene
// behind rather than with black.
//
template<bool MASKED>
class QuadARGBColormapFunc
{
public:
	explicit QuadARGBColormapFunc(const drawcolumn_t& d) :
			shader(d.colormap), scalar(d), amaskbits(argb_t::alphaMask()),
			amask(_mm_set1_epi32(static_cast<int32_t>(argb_t::alphaMask()))),
			ashift(_mm_cvtsi32_si128(argb_t::alphaShift())) { }

	forceinline void quad(argb_t t0, argb_t t1, argb_t t2, argb_t t3, argb_t* dest) const
	{
		// All four transparent over a backdrop: the scalar functor writes nothing,
		// so skip the shading and the framebuffer read too.
		// The edges of a masked column are mostly this.
		if (MASKED and not R_ARGBAnyAlpha(t0, t1, t2, t3, amaskbits))
			return;

		const __m128i fg = R_ARGBQuad(shader.shade(t0), shader.shade(t1),
		                              shader.shade(t2), shader.shade(t3));

		// All four opaque, the common case for most of a texture: a plain store.
		if (R_ARGBAllOpaque(t0, t1, t2, t3, amaskbits))
		{
			_mm_storeu_si128(reinterpret_cast<__m128i*>(dest), fg);
			return;
		}

		const __m128i bg = MASKED ? _mm_loadu_si128(reinterpret_cast<const __m128i*>(dest))
		                          : _mm_setzero_si128();

		_mm_storeu_si128(reinterpret_cast<__m128i*>(dest),
		    R_ShadeOpaqueARGBQuad<MASKED>(fg, bg, ashift, amask));
	}

	forceinline void operator()(argb_t c, argb_t* dest) const
	{
		scalar(c, dest);
	}

private:
	const ARGBShader              shader;
	const DirectARGBColormapFunc  scalar;
	const uint32_t                amaskbits;
	const __m128i                 amask;
	const __m128i                 ashift;
};

//
// QuadARGBTranslucentFunc
//
// DirectARGBTranslucentColormapFunc four texels at a time: the surface's
// translucency scales each texel's alpha, and an alpha that comes out 0 leaves
// the framebuffer alone.
//
class QuadARGBTranslucentFunc
{
public:
	explicit QuadARGBTranslucentFunc(const drawcolumn_t& d) :
			shader(d.colormap), scalar(d), amaskbits(argb_t::alphaMask()),
			amask(_mm_set1_epi32(static_cast<int32_t>(argb_t::alphaMask()))),
			ashift(_mm_cvtsi32_si128(argb_t::alphaShift())),
			fga(_mm_set1_epi32(scalar.surfaceAlpha())) { }

	forceinline void quad(argb_t t0, argb_t t1, argb_t t2, argb_t t3, argb_t* dest) const
	{
		if (not R_ARGBAnyAlpha(t0, t1, t2, t3, amaskbits))
			return;

		const __m128i fg = R_ARGBQuad(shader.shade(t0), shader.shade(t1),
		                              shader.shade(t2), shader.shade(t3));
		const __m128i bg = _mm_loadu_si128(reinterpret_cast<const __m128i*>(dest));

		// alpha * fga / 255.
		const __m128i prod = _mm_mullo_epi16(R_ARGBQuadAlpha(fg, ashift), fga);
		const __m128i a = _mm_srli_epi16(_mm_mulhi_epu16(prod, _mm_set1_epi16(static_cast<int16_t>(0x8081))), 7);

		_mm_storeu_si128(reinterpret_cast<__m128i*>(dest),
		    R_SelectQuad(_mm_cmpeq_epi32(a, _mm_setzero_si128()), bg,
		        R_ARGBQuadBlend(bg, fg, a, amask)));
	}

	forceinline void operator()(argb_t c, argb_t* dest) const
	{
		scalar(c, dest);
	}

private:
	const ARGBShader              shader;
	const DirectARGBTranslucentColormapFunc  scalar;
	const uint32_t                amaskbits;
	const __m128i                 amask;
	const __m128i                 ashift;
	const __m128i                 fga;
};

// NOLINTNEXTLINE(misc-const-correctness) - drawer signature is fixed by its function pointer
void R_DrawARGBColumnD_SSE2(rendercontext_t& ctx)
{
	const drawcolumn_t& dcol = ctx.draw.dcol;

	if (dcol.masked)
		R_DrawARGBColumnQuadGeneric<QuadARGBColormapFunc<true>, true>(R_QuadColumnDest(dcol), dcol);
	else
		R_DrawARGBColumnQuadGeneric<QuadARGBColormapFunc<false>, false>(R_QuadColumnDest(dcol), dcol);
}

// NOLINTNEXTLINE(misc-const-correctness) - drawer signature is fixed by its function pointer
void R_DrawARGBTranslucentColumnD_SSE2(rendercontext_t& ctx)
{
	const drawcolumn_t& dcol = ctx.draw.dcol;

	if (dcol.masked)
		R_DrawARGBColumnQuadGeneric<QuadARGBTranslucentFunc, true>(R_QuadColumnDest(dcol), dcol);
	else
		R_DrawARGBColumnQuadGeneric<QuadARGBTranslucentFunc, false>(R_QuadColumnDest(dcol), dcol);
}

//
// R_DrawLevelGroupARGBD_SSE2
//
// R_DrawLevelGroupD_SSE2 for a true-color flat: the same DDA, four texels from
// the ARGB plane shaded by their rows' band shaders, and R_ShadeOpaqueARGB's
// composite onto black done four lanes at once.
//
// NOLINTNEXTLINE(misc-const-correctness) - drawer signature is fixed by its function pointer
void R_DrawLevelGroupARGBD_SSE2(rendercontext_t& ctx)
{
	const drawplanegroup_t& g = ctx.draw.dpgroup;

	const argb_t* const source = g.argbsource;

	const ARGBShader s0 = g.argbshade[g.argbband[0]];
	const ARGBShader s1 = g.argbshade[g.argbband[1]];
	const ARGBShader s2 = g.argbshade[g.argbband[2]];
	const ARGBShader s3 = g.argbshade[g.argbband[3]];

	const uint32_t amaskbits = argb_t::alphaMask();
	const __m128i amask = _mm_set1_epi32(static_cast<int32_t>(amaskbits));
	const __m128i ashift = _mm_cvtsi32_si128(argb_t::alphaShift());

	__m128i mu = _mm_loadu_si128(reinterpret_cast<const __m128i*>(g.ufrac));
	__m128i mv = _mm_loadu_si128(reinterpret_cast<const __m128i*>(g.vfrac));
	const __m128i mus = _mm_loadu_si128(reinterpret_cast<const __m128i*>(g.ustep));
	const __m128i mvs = _mm_loadu_si128(reinterpret_cast<const __m128i*>(g.vstep));

	const __m128i mumask = _mm_set1_epi32(g.umask);
	const __m128i mvmask = _mm_set1_epi32(g.vmask);

	const __m128i cu = _mm_cvtsi32_si128(g.ushift);
	const __m128i cv = _mm_cvtsi32_si128(g.vshift);

	argb_t* dest = reinterpret_cast<argb_t*>(g.destination) +
	    (static_cast<ptrdiff_t>(g.xa) * g.colstep) + g.y0;
	const int colstep = g.colstep;

	for (int n = g.xb - g.xa + 1; n; --n)
	{
		const __m128i mspots = _mm_or_si128(
		    _mm_and_si128(_mm_srl_epi32(mu, cu), mumask),
		    _mm_and_si128(_mm_srl_epi32(mv, cv), mvmask));

		const auto spots = std::bit_cast<std::array<uint32_t, 4>>(mspots);

		const argb_t t0 = source[spots[0]];
		const argb_t t1 = source[spots[1]];
		const argb_t t2 = source[spots[2]];
		const argb_t t3 = source[spots[3]];

		const __m128i fg = R_ARGBQuad(s0.shade(t0), s1.shade(t1), s2.shade(t2), s3.shade(t3));

		if (R_ARGBAllOpaque(t0, t1, t2, t3, amaskbits))
			_mm_storeu_si128(reinterpret_cast<__m128i*>(dest), fg);
		else
			_mm_storeu_si128(reinterpret_cast<__m128i*>(dest),
			    R_ShadeOpaqueARGBQuad<false>(fg, _mm_setzero_si128(), ashift, amask));

		mu = _mm_add_epi32(mu, mus);
		mv = _mm_add_epi32(mv, mvs);

		dest += colstep;
	}
}


void r_dimpatchD_SSE2(IWindowSurface* surface, argb_t color, int alpha, int x1, int y1, int w, int h)
{
	// A screen column is the contiguous run, so the vectorized walk goes DOWN a
	// column and the outer loop steps across them.
	const int rowstep = surface->getRowStepInPixels();
	const int colstep = surface->getColStepInPixels();

	const int run = h;
	const int count = w;
	const int stride = colstep;

	const int line_inc = stride - run;

	// SSE2 temporaries:
	const __m128i vec_color			= _mm_unpacklo_epi8(_mm_set1_epi32(color), _mm_setzero_si128());
	const __m128i vec_alphacolor	= _mm_mullo_epi16(vec_color, _mm_set1_epi16(alpha));
	const __m128i vec_invalpha		= _mm_set1_epi16(256 - alpha);

	argb_t* dest = reinterpret_cast<argb_t*>(surface->getBuffer()) + (y1 * rowstep) + (static_cast<ptrdiff_t>(x1) * colstep);

	for (int rowcount = count; rowcount > 0; --rowcount)
	{
		// [SL] Calculate how many pixels of each run need to be drawn before dest is
		// aligned to a 128-bit boundary.
		int align = R_GetBytesUntilAligned(dest, 128/8) / sizeof(argb_t);
		align = std::min(align, run);

		const int batch_size = 8;
		int batches = (run - align) / batch_size;
		int remainder = (run - align) & (batch_size - 1);

		// align the destination buffer to 128-bit boundary
		while (align--)
		{
			*dest = alphablend1a(*dest, color, alpha);
			dest++;
		}

		// SSE2 optimize the bulk in batches of 8 pixels:
		while (batches--)
		{
			// Load 4 pixels into input0 and 4 pixels into input1
			const __m128i vec_input0 = _mm_load_si128(reinterpret_cast<__m128i*>(dest + 0));
			const __m128i vec_input1 = _mm_load_si128(reinterpret_cast<__m128i*>(dest + 4));

			// Expand the width of each color channel from 8-bits to 16-bits
			// by splitting each input vector into two 128-bit variables, each
			// containing 2 ARGB values. 16-bit color channels are needed to
			// accomodate multiplication.
			__m128i vec_lower0 = _mm_unpacklo_epi8(vec_input0, _mm_setzero_si128());
			__m128i vec_upper0 = _mm_unpackhi_epi8(vec_input0, _mm_setzero_si128());
			__m128i vec_lower1 = _mm_unpacklo_epi8(vec_input1, _mm_setzero_si128());
			__m128i vec_upper1 = _mm_unpackhi_epi8(vec_input1, _mm_setzero_si128());

			// ((input * invAlpha) + (color * Alpha)) >> 8
			vec_lower0 = _mm_srli_epi16(_mm_add_epi16(_mm_mullo_epi16(vec_lower0, vec_invalpha), vec_alphacolor), 8);
			vec_upper0 = _mm_srli_epi16(_mm_add_epi16(_mm_mullo_epi16(vec_upper0, vec_invalpha), vec_alphacolor), 8);
			vec_lower1 = _mm_srli_epi16(_mm_add_epi16(_mm_mullo_epi16(vec_lower1, vec_invalpha), vec_alphacolor), 8);
			vec_upper1 = _mm_srli_epi16(_mm_add_epi16(_mm_mullo_epi16(vec_upper1, vec_invalpha), vec_alphacolor), 8);

			// Compress the width of each color channel to 8-bits again and store in dest
			_mm_store_si128(reinterpret_cast<__m128i*>(dest + 0), _mm_packus_epi16(vec_lower0, vec_upper0));
			_mm_store_si128(reinterpret_cast<__m128i*>(dest + 4), _mm_packus_epi16(vec_lower1, vec_upper1));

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
}

// ============================================================================
//
// The texture upload
//
// ============================================================================

//
// R_StreamStoredLines8_SSE2
//
// Converts 8bpp stored lines through the palette into a 16-byte aligned
// destination, four pixels at a time. Streaming stores don't read the
// destination's lines in first.
//
void R_StreamStoredLines8_SSE2(argb_t* dest, const palindex_t* source, int destpitchpixels,
                               int srcpitchpixels, int line_length, int line_count, const argb_t* palette)
{
	for (int line = 0; line < line_count; line++)
	{
		auto* out = reinterpret_cast<__m128i*>(dest);  // NOLINT(misc-const-correctness) - written by _mm_stream_si128
		int i = 0;

		for (; i + 4 <= line_length; i += 4)
			_mm_stream_si128(out++, _mm_setr_epi32(palette[source[i]], palette[source[i + 1]],
			                                       palette[source[i + 2]], palette[source[i + 3]]));

		for (; i < line_length; i++)
			dest[i] = palette[source[i]];

		dest += destpitchpixels;
		source += srcpitchpixels;
	}

	// Drain the stores after we finish, very important for multithreaded contexts
	// as the GPU may upload stale data without it.
	_mm_sfence();
}

//
// R_StreamStoredLines32_SSE2
//
// Copies 32bpp stored lines into a 16-byte aligned destination with streaming
// stores, four pixels at a time.
//
void R_StreamStoredLines32_SSE2(argb_t* dest, const argb_t* source, int destpitchpixels,
                                int srcpitchpixels, int line_length, int line_count)
{
	for (int line = 0; line < line_count; line++)
	{
		auto* out = reinterpret_cast<__m128i*>(dest);  // NOLINT(misc-const-correctness) - written by _mm_stream_si128
		int i = 0;

		for (; i + 4 <= line_length; i += 4)
			_mm_stream_si128(out++, _mm_loadu_si128(reinterpret_cast<const __m128i*>(source + i)));

		for (; i < line_length; i++)
			dest[i] = source[i];

		dest += destpitchpixels;
		source += srcpitchpixels;
	}

	// Drain the stores after we finish, very important for multithreaded contexts
	// as the GPU may upload stale data without it.
	_mm_sfence();
}

#endif
