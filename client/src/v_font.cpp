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
//
// Bitmapped font routines
//
//-----------------------------------------------------------------------------

#include "odamex.h"

#include <algorithm>
#include <utility>
#include <vector>

#include "i_system.h"
#include "m_ptrcast.h"
#include "c_cvars.h"
#include "doomfunc.h"
#include "v_video.h"
#include "v_palette.h"
#include "v_text.h"
#include "resources/res_main.h"
#include "resources/res_texture.h"
#include "z_zone.h"
#include "m_random.h"

#include "v_font.h"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_IMAGE_H
#include FT_MULTIPLE_MASTERS_H

extern byte* Ranges;

EXTERN_CVAR(developer)

// Doom's font glyphs are recolored into the translation range so that
// V_ColorMap can tint them to any text color at draw time.
static const palindex_t TRANSLATION_RANGE_START	= 0xB0;
static const palindex_t TRANSLATION_RANGE_END	= 0xBF;

// the palette range the stock Doom font graphics actually use
static const palindex_t DOOM_FONT_RANGE_START	= 0x50;
static const palindex_t DOOM_FONT_RANGE_END		= 0x5F;


namespace {

// FreeType's FT_Fixed values are 16.16 and its FT_Pos metrics are 26.6.
constexpr float FT_FIXED_ONE = 65536.0f;
constexpr int FT_POS_SHIFT = 6;

//
// V_FindDecorationColor
//
// Picks the darkest palette entry usable for an outline or drop shadow,
// avoiding translation colors.
//
palindex_t V_FindDecorationColor()
{
	const palette_t* palette = V_GetDefaultPalette();

	int best_index = 0;
	int best_distance = (256 * 256 * 3) + 1;

	for (int i = 0; i < 256; i++)
	{
		if (std::cmp_greater_equal(i, TRANSLATION_RANGE_START) and std::cmp_less_equal(i, TRANSLATION_RANGE_END))
			continue;

		const argb_t color = palette->basecolors[i];
		const int distance = (color.getr() * color.getr()) +
		                     (color.getg() * color.getg()) +
		                     (color.getb() * color.getb());

		if (distance < best_distance)
		{
			best_distance = distance;
			best_index = i;
		}
	}

	return static_cast<palindex_t>(best_index);
}


//
// V_TranslateFontChar
//
// Shifts a glyph's pixels from the palette range the stock Doom font
// graphics uses into the translation range, so that the glyph can be
// recolored when it is drawn.
//
// NOLINTNEXTLINE(misc-const-correctness) - writes the texture's pixels
void V_TranslateFontChar(Texture* texture)
{
	palindex_t* data = texture->mData;
	const int count = texture->mWidth * texture->mHeight;

	for (int i = 0; i < count; i++)
	{
		if (data[i] >= DOOM_FONT_RANGE_START and data[i] <= DOOM_FONT_RANGE_END)
			data[i] += (TRANSLATION_RANGE_START - DOOM_FONT_RANGE_START);
	}
}


//
// V_FillTexture
//
// Fills dest_texture with source_texture, starting from a random x and y
// offset and tiling.
//
void V_FillTexture(Texture* dest_texture, const Texture* source_texture)
{
	if (not source_texture or source_texture->mWidth == 0 or source_texture->mHeight == 0)
		return;

	int bgx = M_Random() % source_texture->mWidth;
	int bgy = M_Random() % source_texture->mHeight;

	for (int ty = 0; std::cmp_less(ty, dest_texture->mHeight); )
	{
		const int block_height = std::min(dest_texture->mHeight - ty, source_texture->mHeight - bgy);

		for (int tx = 0; std::cmp_less(tx, dest_texture->mWidth); )
		{
			const int block_width = std::min(dest_texture->mWidth - tx, source_texture->mWidth - bgx);

			Res_CopySubimage(dest_texture, source_texture,
				tx, ty, tx + block_width - 1, ty + block_height - 1,
				bgx, bgy, bgx + block_width - 1, bgy + block_height - 1);

			tx += block_width;
			bgx = (bgx + block_width) % source_texture->mWidth;
		}

		ty += block_height;
		bgy = (bgy + block_height) % source_texture->mHeight;
	}
}


//
// V_FillGradient
//
// Fills a texture's color plane with a vertical gradient running from
// start_color at the top to end_color at the bottom over dist rows.
//
// NOLINTNEXTLINE(misc-const-correctness) - writes the texture's pixels
void V_FillGradient(Texture* dest_texture, palindex_t start_color, palindex_t end_color, int dist)
{
	palindex_t* dest = dest_texture->mData;
	memset(dest, end_color, static_cast<size_t>(dest_texture->mWidth) * dest_texture->mHeight * sizeof(palindex_t));

	if (dist > 0)
	{
		const int color_count = end_color - start_color + 1;
		const fixed_t frac = FixedDiv(color_count * FRACUNIT, dist * FRACUNIT);

		// the color plane is column-major, so the inner loop walks a column
		for (int x = 0; std::cmp_less(x, dest_texture->mWidth); x++)
		{
			for (int y = 0; std::cmp_less(y, dest_texture->mHeight); y++)
			{
				int color = start_color + ((y * frac) >> FRACBITS);
				color = std::max(color, static_cast<int>(start_color));
				color = std::min(color, static_cast<int>(end_color));
				*dest++ = static_cast<palindex_t>(color);
			}
		}
	}
}


//
// V_FillGradientRGB
//
// Fills a texture's color plane with a vertical gradient interpolated in RGB
// from top_color (row 0) to bottom_color (row dist) and matched to the nearest
// palette entry per row. Unlike V_FillGradient these indices are literal
// colors, not the translation ramp, so the glyph keeps them at draw time.
//
// NOLINTNEXTLINE(misc-const-correctness) - writes the texture's pixels
void V_FillGradientRGB(Texture* dest_texture, argb_t top, argb_t bottom, int dist)
{
	const int w = dest_texture->mWidth;
	const int h = dest_texture->mHeight;
	const argb_t* palette = V_GetDefaultPalette()->basecolors;
	const int span = std::max(1, dist - 1);

	// One matched palette index per row (V_BestColor is expensive, so cache it).
	std::vector<palindex_t> rowcolor(h);
	for (int y = 0; y < h; y++)
	{
		const int t = std::min(y, span);
		const int r = top.getr() + ((bottom.getr() - top.getr()) * t / span);
		const int g = top.getg() + ((bottom.getg() - top.getg()) * t / span);
		const int b = top.getb() + ((bottom.getb() - top.getb()) * t / span);
		rowcolor[y] = V_BestColor(palette, r, g, b);
	}

	// column-major: the inner loop walks a column
	palindex_t* dest = dest_texture->mData;
	for (int x = 0; x < w; x++)
		dest = std::ranges::copy(rowcolor, dest).out;
}


// ----------------------------------------------------------------------------
//
// OFont base class implementation
//
// ----------------------------------------------------------------------------

//
// The set of live fonts. Kept in a function-local static so that a font
// constructed during static initialization still finds a valid list.
//
std::vector<OFont*>& V_FontRegistry()
{
	static std::vector<OFont*> registry;
	return registry;
}

} // namespace

//
// Stock scale providers
//
fixed_t V_FontScaleHudText()
{
	return V_TextScaleXAmount() * FRACUNIT;
}

fixed_t V_FontScaleClean()
{
	return std::min(CleanXfac, CleanYfac) * FRACUNIT;
}


OFont::OFont() :
	mMissingGlyphWidth(0), mLoaded(false), mScale(FRACUNIT), mScaleFunc(nullptr)
{
	for (int i = 0; i < 256; i++)
	{
		mCharacters[i] = nullptr;
		mCharacterCoverage[i] = nullptr;
		mCharacterFill[i] = nullptr;
	}

	V_FontRegistry().push_back(this);
}

OFont::~OFont()
{
	unload();

	std::vector<OFont*>& registry = V_FontRegistry();
	std::erase(registry, this);
}

void OFont::setScale(fixed_t scale)
{
	mScale = scale;
	mScaleFunc = nullptr;
}

void OFont::setScale(ScaleFunc scale_func)
{
	mScaleFunc = scale_func;
}

fixed_t OFont::getScale() const
{
	// resolved on every load so that a rebuild picks up the current value
	return mScaleFunc ? mScaleFunc() : mScale;
}

bool OFont::isUsable() const
{
	// a font with no letterforms is one whose source resource was missing
	const Texture* texture = mCharacters[static_cast<byte>('T')];
	return texture != nullptr and texture->mWidth > 0 and texture->mHeight > 0;
}

void OFont::load()
{
	unload();
	buildGlyphs();
	mLoaded = true;
}

void OFont::unload()
{
	for (Texture* texture : mOwnedTextures)
		Z_Free(texture);

	mOwnedTextures.clear();

	// hand the source graphics back so that a resource reload can free them
	for (const ResourceId res_id : mCachedResources)
		Res_ReleaseResource(res_id);

	mCachedResources.clear();

	for (int i = 0; i < 256; i++)
	{
		mCharacters[i] = nullptr;
		mCharacterCoverage[i] = nullptr;
		mCharacterFill[i] = nullptr;
	}

	mMissingGlyphWidth = 0;
	mLoaded = false;
}


//
// V_FontInit
//
void V_FontInit()
{
	std::vector<OFont*>& registry = V_FontRegistry();
	for (OFont* font : registry)
		font->load();
}


//
// V_FontShutdown
//
void V_FontShutdown()
{
	std::vector<OFont*>& registry = V_FontRegistry();
	for (OFont* font : registry)
		font->unload();
}


//
// V_FontRebuild
//
void V_FontRebuild()
{
	std::vector<OFont*>& registry = V_FontRegistry();
	for (OFont* font : registry)
	{
		if (font->isLoaded())
			font->load();
	}
}


//
// Rebuild scaled fonts when the text scale cvar changes.
//
// NOLINTNEXTLINE(misc-const-correctness) - cvar callback signature is fixed
CVAR_FUNC_IMPL(hud_scaletext)
{
	V_FontRebuild();
}

const Texture* OFont::cacheSourceTexture(const char* name)
{
	const ResourceId res_id = Res_GetTextureResourceId(name, GRAPHICS);
	if (not Res_CheckResource(res_id))
		return nullptr;

	const Texture* texture = Res_CacheTexture(res_id, PU_STATIC);
	if (not texture or texture->mWidth == 0 or texture->mHeight == 0)
	{
		Res_ReleaseResource(res_id);
		return nullptr;
	}

	mCachedResources.push_back(res_id);
	return texture;
}

Texture* OFont::createGlyph(int width, int height,
		byte** coverage_plane, palindex_t** fill_plane)
{
	const bool with_planes = (coverage_plane != nullptr and fill_plane != nullptr);
	const uint32_t pixels = width * height;
	const uint32_t base_size = Texture::calculateSize(width, height) +
	                           Texture::calculateMaskPlaneSize(width, height);
	const uint32_t size = base_size + (with_planes ? 2 * pixels : 0);

	// transparent until drawn on
	auto* texture = static_cast<Texture*>(Z_Malloc(size, PU_STATIC, nullptr));
	texture->init(width, height);
	texture->placeMaskPlane();

	if (with_planes)
	{
		// the planes follow the texture, inside the same allocation
		byte* extra = ptr_cast<byte>(texture) + base_size;
		memset(extra, 0, size_t{2} * pixels);

		*coverage_plane = extra;
		*fill_plane = extra + pixels;
	}

	mOwnedTextures.push_back(texture);
	return texture;
}

int OFont::getAdvanceX(char /*c*/) const
{
	return 0;
}

int OFont::getAdvanceY(char /*c*/) const
{
	return 0;
}

void OFont::printCharacter(const DCanvas* canvas, int& x, int& y, char c) const
{
	if (c == ' ' or c == '\t')
	{
		x += getTextWidth(c);
	}
	else if (c == '\r' or c == '\n')
	{
		return;
	}
	else
	{
		const Texture* texture = mCharacters[static_cast<byte>(c)];
		if (texture)
		{
			// glyph bearings are relative to the baseline, which sits
			// getAscent() below the top of the line
			canvas->DrawTranslatedTexture(texture, x, y + getAscent());
		}
		x += getTextWidth(c);
	}
}

void OFont::printText(const DCanvas* canvas, int x, int y, int color, const char* str) const
{
	V_ColorMap = translationref_t(Ranges + (static_cast<ptrdiff_t>(color) * 256));

	while (*str)
	{
		printCharacter(canvas, x, y, *str);
		str++;
	}
}

int OFont::getGlyphAdvance(char c) const
{
	// A bitmap font's glyph is its own metric: step by the drawn width.
	const Texture* texture = mCharacters[static_cast<byte>(c)];
	return texture ? texture->mWidth - texture->mOffsetX : 0;
}

int OFont::getTextWidth(char c) const
{
	if (c == '\t')
		return 4 * getTextWidth(' ');

	if (c >= RULE_CHAR_FIRST and c <= RULE_CHAR_LAST)
		return getHeight();

	const Texture* texture = mCharacters[static_cast<byte>(c)];
	if (not texture)
	{
		// a character the font has no glyph for: draw nothing, but leave a
		// gap so words do not run together
		return mMissingGlyphWidth;
	}

	const int advance = getGlyphAdvance(c);
	if (advance > 0)
		return advance;

	// no advance and nothing drawn -- a bitmap font's blank space glyph
	if (c == ' ')
		return getTextWidth('T') / 2;

	return 0;
}

int OFont::getTextWidth(const char* str) const
{
	int width = 0;

	while (*str)
	{
		if (str[0] == TEXTCOLOR_ESCAPE and str[1] != '\0')
		{
			str += 2;
			continue;
		}

		width += getTextWidth(*str);
		str++;
	}

	return width;
}

int OFont::getTextHeight(char c) const
{
	const Texture* texture = mCharacters[static_cast<byte>(c)];

	if (c == '\t')
		return 4 * getTextHeight(' ');

	if (c == ' ' and (not texture or texture->mHeight == 0))
		return getTextHeight('T');

	if (texture)
		return texture->mHeight - texture->mOffsetY + getAdvanceY(c);
	return 0;
}

int OFont::getTextHeight(const char* str) const
{
	int height = 0;

	while (*str)
	{
		height = std::max(height, getTextHeight(*str));
		str++;
	}

	return height;
}


// ----------------------------------------------------------------------------
//
// ConCharsFont implementation
//
// ----------------------------------------------------------------------------

ConCharsFont::ConCharsFont(fixed_t scale) :
	mHeight(0)
{
	setScale(scale);
	load();
}

ConCharsFont::ConCharsFont(ScaleFunc scale_func) :
	mHeight(0)
{
	setScale(scale_func);
	load();
}

void ConCharsFont::buildGlyphs()
{
	const fixed_t scale = getScale();
	constexpr const char* lumpname = "CONCHARS";
	const Texture* conchars_texture = cacheSourceTexture(lumpname);
	if (not conchars_texture)
		I_Error("Unable to load {} lump.", lumpname);

	const int numcolumns = conchars_texture->mWidth / charwidth;
	const int numrows = conchars_texture->mHeight / charheight;

	// scaled size of characters
	const int dest_charwidth = (charwidth * scale) >> FRACBITS;
	const int dest_charheight = (charheight * scale) >> FRACBITS;

	for (int row = 0; row < numrows; row++)
	{
		for (int column = 0; column < numcolumns; column++)
		{
			const int charnum = (row * numcolumns) + column;
			if (charnum >= 256)
				continue;

			Texture* texture = createGlyph(dest_charwidth, dest_charheight);
			mCharacters[charnum] = texture;

			const int x1 = column * charwidth;
			const int x2 = x1 + charwidth - 1;
			const int y1 = row * charheight;
			const int y2 = y1 + charheight - 1;

			Res_CopySubimage(texture, conchars_texture,
					0, 0, dest_charwidth - 1, dest_charheight - 1,
					x1, y1, x2, y2);

			V_TranslateFontChar(texture);
		}
	}

	// base font height on the letter T
	mHeight = mCharacters['T'] ? mCharacters['T']->mHeight : dest_charheight;
}


// ----------------------------------------------------------------------------
//
// SmallDoomFont implementation
//
// ----------------------------------------------------------------------------

SmallDoomFont::SmallDoomFont(fixed_t scale) :
	mHeight(0)
{
	setScale(scale);
	load();
}

SmallDoomFont::SmallDoomFont(ScaleFunc scale_func) :
	mHeight(0)
{
	setScale(scale_func);
	load();
}

void SmallDoomFont::buildGlyphs()
{
	const fixed_t scale = getScale();

	// load the glyphs
	for (int charnum = '!'; charnum <= '_'; charnum++)
	{
		const std::string name = fmt::format("STCFN{:03d}", charnum);

		const Texture* source_texture = cacheSourceTexture(name.c_str());
		if (not source_texture)
			continue;

		const int dest_charwidth = (source_texture->mWidth * scale) >> FRACBITS;
		const int dest_charheight = (source_texture->mHeight * scale) >> FRACBITS;

		Texture* texture = createGlyph(dest_charwidth, dest_charheight);
		Res_CopySubimage(texture, source_texture,
				0, 0, dest_charwidth - 1, dest_charheight - 1,
				0, 0, source_texture->mWidth - 1, source_texture->mHeight - 1);

		V_TranslateFontChar(texture);
		mCharacters[charnum] = texture;
	}

	// lowercase glyphs are the same as uppercase
	for (int charnum = 'a'; charnum <= 'z'; charnum++)
		mCharacters[charnum] = mCharacters[charnum - 32];

	// add blank glyphs for any not present in the font
	const int blank_width = (4 * scale) >> FRACBITS;
	const int blank_height = (7 * scale) >> FRACBITS;
	const Texture* blank_texture = createGlyph(blank_width, blank_height);

	for (const Texture*& character : mCharacters)
	{
		if (character == nullptr)
			character = blank_texture;
	}

	mHeight = mCharacters['T']->mHeight + (scale >> FRACBITS);
}


// ----------------------------------------------------------------------------
//
// LargeDoomFont implementation
//
// ----------------------------------------------------------------------------

LargeDoomFont::LargeDoomFont(fixed_t scale) :
	mHeight(0)
{
	setScale(scale);
	load();
}

LargeDoomFont::LargeDoomFont(ScaleFunc scale_func) :
	mHeight(0)
{
	setScale(scale_func);
	load();
}

void LargeDoomFont::buildGlyphs()
{
	const fixed_t scale = getScale();

	// load the glyphs
	for (int charnum = '!'; charnum <= 'Z'; charnum++)
	{
		const std::string name = fmt::format("FONTB{:02d}", charnum - 32);

		const Texture* source_texture = cacheSourceTexture(name.c_str());
		if (not source_texture)
			continue;

		const int dest_charwidth = (source_texture->mWidth * scale) >> FRACBITS;
		const int dest_charheight = (source_texture->mHeight * scale) >> FRACBITS;

		Texture* texture = createGlyph(dest_charwidth, dest_charheight);
		Res_CopySubimage(texture, source_texture,
				0, 0, dest_charwidth - 1, dest_charheight - 1,
				0, 0, source_texture->mWidth - 1, source_texture->mHeight - 1);

		V_TranslateFontChar(texture);
		mCharacters[charnum] = texture;
	}

	// lowercase glyphs are the same as uppercase
	for (int charnum = 'a'; charnum <= 'z'; charnum++)
		mCharacters[charnum] = mCharacters[charnum - 32];

	// add blank glyphs for any not present in the font
	const int blank_size = (12 * scale) >> FRACBITS;
	const Texture* blank_texture = createGlyph(blank_size, blank_size);

	for (const Texture*& character : mCharacters)
	{
		if (character == nullptr)
			character = blank_texture;
	}

	mHeight = mCharacters['T']->mHeight + (scale >> FRACBITS);
}


// ----------------------------------------------------------------------------
//
// TrueTypeFont implementation
//
// ----------------------------------------------------------------------------

TrueTypeFont::TrueTypeFont(const char* lumpname, int size, unsigned int stylemask,
		const std::vector<OFontVariation>& variations) :
	mLumpName(lumpname), mBaseSize(size), mStyleMask(stylemask), mHeight(0), mAscent(0), mCapTop(0),
	mCapHeight(0), mCellWidth(0), mDigitWidth(0),
	mHasGradientColors(false), mVariations(variations)
{
	load();
}

TrueTypeFont::TrueTypeFont(const char* lumpname, int size, unsigned int stylemask,
		ScaleFunc scale_func, const std::vector<OFontVariation>& variations) :
	mLumpName(lumpname), mBaseSize(size), mStyleMask(stylemask), mHeight(0), mAscent(0), mCapTop(0),
	mCapHeight(0), mCellWidth(0), mDigitWidth(0),
	mHasGradientColors(false), mVariations(variations)
{
	setScale(scale_func);
	load();
}

TrueTypeFont::TrueTypeFont(const char* lumpname, int size, unsigned int stylemask,
		argb_t grad_top, argb_t grad_bottom, const std::vector<OFontVariation>& variations) :
	mLumpName(lumpname), mBaseSize(size), mStyleMask(stylemask), mHeight(0), mAscent(0), mCapTop(0),
	mCapHeight(0), mCellWidth(0), mDigitWidth(0),
	mHasGradientColors(true), mGradTop(grad_top), mGradBottom(grad_bottom),
	mVariations(variations)
{
	load();
}

void TrueTypeFont::setVariations(const std::vector<OFontVariation>& variations)
{
	mVariations = variations;
	if (isLoaded())
		load();
}

void TrueTypeFont::setCellWidth(int cell_width)
{
	mCellWidth = std::max(0, cell_width);
	if (isLoaded())
		load();
}

void TrueTypeFont::setDigitWidth(int digit_width)
{
	mDigitWidth = std::max(0, digit_width);
	if (isLoaded())
		load();
}

//
// V_FontAxisTag
//
// Packs a four-character axis tag into the big-endian integer form FreeType
// stores in FT_Var_Axis::tag. Short tags are padded with spaces.
//
uint32_t V_FontAxisTag(const char* tag)
{
	std::array<byte, 4> c = { ' ', ' ', ' ', ' ' };
	for (int i = 0; i < 4 and tag and tag[i]; i++)
		c[i] = static_cast<byte>(tag[i]);
	uint32_t value = 0;
	for (const byte b : c)
		value = (value << 8) | b;
	return value;
}

namespace {

//
// V_ApplyFontVariations
//
// Sets a variable font's design-axis coordinates on an open FreeType face.
// Unspecified axes keep their default, requested values are clamped to each
// axis's range. Non-variable faces are left untouched.
//
void V_ApplyFontVariations(FT_Library library, FT_Face face,
		const char* lumpname, const std::vector<OFontVariation>& variations)
{
	if (not (face->face_flags & FT_FACE_FLAG_MULTIPLE_MASTERS))
		return;

	FT_MM_Var* mmvar = nullptr;
	if (FT_Get_MM_Var(face, &mmvar) != 0 or mmvar == nullptr)
		return;

	std::vector<FT_Fixed> coords(mmvar->num_axis);
	for (FT_UInt i = 0; i < mmvar->num_axis; i++)
	{
		const FT_Var_Axis& axis = mmvar->axis[i];
		coords[i] = axis.def;

		for (const OFontVariation& v : variations)
		{
			if (v.tag == static_cast<uint32_t>(axis.tag))
			{
				const auto value = static_cast<FT_Fixed>(v.value * 65536.0f);
				coords[i] = std::clamp(value, axis.minimum, axis.maximum);
				break;
			}
		}

		if (developer)
		{
			const std::array<char, 5> tag = {
				static_cast<char>((axis.tag >> 24) & 0xFF), static_cast<char>((axis.tag >> 16) & 0xFF),
				static_cast<char>((axis.tag >> 8) & 0xFF),  static_cast<char>(axis.tag & 0xFF), '\0',
			};
			PrintFmt(PRINT_HIGH, "font {} axis '{}': min={:.1f} def={:.1f} max={:.1f} -> {:.1f}\n",
			         lumpname, tag.data(), axis.minimum / FT_FIXED_ONE, axis.def / FT_FIXED_ONE,
			         axis.maximum / FT_FIXED_ONE, coords[i] / FT_FIXED_ONE);
		}
	}

	FT_Set_Var_Design_Coordinates(face, mmvar->num_axis, coords.data());
	FT_Done_MM_Var(library, mmvar);
}

} // namespace

void TrueTypeFont::buildGlyphs()
{
	const char* lumpname = mLumpName.c_str();
	const unsigned int stylemask = mStyleMask;

	// the requested pixel size is the base size taken at the current scale
	const int size = std::max(1, (mBaseSize * getScale()) >> FRACBITS);

	mHeight = 0;
	mAscent = 0;
	mCapTop = 0;
	mCapHeight = 0;
	mAdvanceX.fill(0);
	mAdvanceY.fill(0);

	// read the TTF out of the engine resource file
	const ResourceId res_id = Res_GetResourceId(lumpname, global_directory_name);
	if (not Res_CheckResource(res_id))
	{
		PrintFmt(PRINT_HIGH, "Unable to locate TrueType font {}!\n", lumpname);
		return;
	}

	// FreeType reads from this buffer for the lifetime of the face, so keep
	// our own copy rather than relying on the resource cache holding it.
	const uint32_t lumplen = Res_GetResourceSize(res_id);
	const uint8_t* lumpdata = Res_LoadResource(res_id, PU_STATIC);
	if (lumplen == 0 or lumpdata == nullptr)
	{
		PrintFmt(PRINT_HIGH, "Unable to read TrueType font {}!\n", lumpname);
		return;
	}

	std::vector<byte> rawlumpdata(lumplen);
	memcpy(rawlumpdata.data(), lumpdata, lumplen);
	Res_ReleaseResource(res_id);

	// Initialize FreeType 2
	FT_Library ftlibrary;
	int error = FT_Init_FreeType(&ftlibrary);
	if (error)
	{
		PrintFmt(PRINT_HIGH, "Error initializing FreeType 2 library: {}\n", error);
		return;
	}

	// open the TTF for usage
	FT_Face face;
	error = FT_New_Memory_Face(ftlibrary, rawlumpdata.data(), lumplen, 0, &face);
	if (error)
	{
		PrintFmt(PRINT_HIGH, "Error loading TrueType font {}: {}\n", lumpname, error);
		FT_Done_FreeType(ftlibrary);
		return;
	}

	// set the size of the font
	error = FT_Set_Pixel_Sizes(face, 0, size);
	if (error)
	{
		PrintFmt(PRINT_HIGH, "Error resizing TrueType font {}: {}\n", lumpname, error);
		FT_Done_Face(face);
		FT_Done_FreeType(ftlibrary);
		return;
	}

	// Variable font: dial in the requested design-axis coordinates (weight,
	// width, optical size, etc.) before any glyphs are loaded.
	// No-op for a static face.
	V_ApplyFontVariations(ftlibrary, face, lumpname, mVariations);

	// At small sizes a stroke is only a pixel or two wide, and anti-aliasing
	// smears it into its grey edges. Hint and rasterize those sizes for a
	// monochrome grid instead to maximize legibility.
	const bool monochrome = size < 13;

	// Monochrome stems are a pixel wide, lighter than the bitmap fonts.
	// Thicken them by smearing each glyph a pixel to the right, which doubles
	// every vertical stroke alike and leaves the horizontal ones be.
	const int bold = monochrome ? 1 : 0;

	// A cell font, a digit-width font and a bold one are all scaled narrower
	// or wider than they are tall, which the face's own hints are not written
	// for: they round some stems to one pixel and others to two. FreeType's
	// autohinter snaps them all alike.
	const bool rescaled = (mCellWidth > 0 or mDigitWidth > 0 or bold > 0);
	const FT_Int32 load_flags = (monochrome ? FT_LOAD_TARGET_MONO : FT_LOAD_DEFAULT) |
	                            (rescaled ? FT_LOAD_FORCE_AUTOHINT : 0);
	const FT_Render_Mode render_mode = monochrome ? FT_RENDER_MODE_MONO : FT_RENDER_MODE_NORMAL;

	// Scale the face horizontally until the digit 0 advances fit_width:
	// - A cell font fills all but the cell's last column, which stays clear
	//   for the drop shadow so that neighbouring glyphs never run together.
	// - A digit-width font has its 0 as wide as asked.
	// - Otherwise the face keeps its own width.
	// A bold font is then narrowed by the column its smear adds, so that bold
	// text takes the room the plain face would, and layouts that place text
	// in fixed columns still fit it.
	// Hinting rounds advances, so this converges in steps.
	if (rescaled and FT_Load_Char(face, '0', load_flags) == 0)
	{
		int fit_width = (face->glyph->advance.x >> FT_POS_SHIFT) - bold;
		if (mCellWidth > 0)
			fit_width = mCellWidth - std::max(1, mCellWidth / 8) - bold;
		else if (mDigitWidth > 0)
			fit_width = mDigitWidth - bold;

		int x_size = size;
		for (int attempt = 0; attempt < 4 and fit_width > 0; attempt++)
		{
			if (FT_Load_Char(face, '0', load_flags) != 0)
				break;

			const int advance = face->glyph->advance.x >> FT_POS_SHIFT;
			if (advance <= 0 or advance == fit_width)
				break;

			x_size = std::max(1, ((x_size * fit_width) + (advance / 2)) / advance);
			if (FT_Set_Pixel_Sizes(face, x_size, size) != 0)
				break;
		}
	}

	const Texture* background_texture = nullptr;
	if (stylemask & TTF_TEXTURE)
		background_texture = cacheSourceTexture("FONTBACK");

	const int outline_size = (stylemask & TTF_OUTLINE) ? std::max(1, size / 16) : 0;
	const int shadow_size = (stylemask & TTF_SHADOW) ? std::max(1, size / 8) : 0;

	const int pad_left = outline_size;
	const int pad_top = outline_size;
	const int pad_right = std::max(outline_size, shadow_size);
	const int pad_bottom = std::max(outline_size, shadow_size);

	const bool decorated = (outline_size > 0 or shadow_size > 0);
	const palindex_t decoration_color = decorated ? V_FindDecorationColor() : 0;

	// coverage masks, reused across glyphs to avoid churning allocations
	std::vector<byte> body;
	std::vector<byte> deco;
	std::vector<byte> coverage;

	// how far the top of a capital rises above the baseline
	int cap_bitmap_top = -1;

	// how far any glyph reaches above and below the baseline
	int ink_above = -1;
	int ink_below = 0;

	for (int charnum = ' '; charnum <= '~'; charnum++)
	{
		if (FT_Get_Char_Index(face, charnum) == 0)
			continue;

		error = FT_Load_Char(face, charnum, load_flags);
		if (error)
		{
			PrintFmt(PRINT_HIGH, "Error loading TrueType font {} glyph {}: {}\n", lumpname, charnum, error);
			continue;
		}

		error = FT_Render_Glyph(face->glyph, render_mode);
		if (error)
		{
			PrintFmt(PRINT_HIGH, "Error rendering TrueType font {} glyph {}: {}\n", lumpname, charnum, error);
			continue;
		}

		const int bitmap_width = face->glyph->bitmap.width;
		const int width = (bitmap_width > 0) ? bitmap_width + bold : 0;
		const int height = face->glyph->bitmap.rows;
		const int pitch = face->glyph->bitmap.pitch;

		if (charnum == 'T')
			cap_bitmap_top = face->glyph->bitmap_top;

		if (width > 0 and height > 0)
		{
			ink_above = std::max(ink_above, face->glyph->bitmap_top + pad_top);
			ink_below = std::max(ink_below, height - face->glyph->bitmap_top + pad_bottom);
		}

		mAdvanceX[charnum] = (mCellWidth > 0) ? mCellWidth : (face->glyph->advance.x >> FT_POS_SHIFT) + bold;
		mAdvanceY[charnum] = face->glyph->advance.y >> FT_POS_SHIFT;

		const int tex_width = (width > 0) ? width + pad_left + pad_right : 0;
		const int tex_height = (height > 0) ? height + pad_top + pad_bottom : 0;

		byte* coverage_plane = nullptr;
		palindex_t* fill_plane = nullptr;
		Texture* texture = createGlyph(tex_width, tex_height, &coverage_plane, &fill_plane);

		mCharacters[charnum] = texture;
		mCharacterCoverage[charnum] = coverage_plane;
		mCharacterFill[charnum] = fill_plane;

		if (tex_width == 0 or tex_height == 0)
			continue;

		if (background_texture)
		{
			// tile a texture behind the glyph
			V_FillTexture(texture, background_texture);
		}
		else if ((stylemask & TTF_GRADIENT) and mHasGradientColors)
		{
			// gradient between two fixed colors (baked as literal palette
			// indices, so the draw-time color does not recolor it)
			V_FillGradientRGB(texture, mGradTop, mGradBottom, size);
		}
		else if (stylemask & TTF_GRADIENT)
		{
			// gradient from light (top) to dark (bottom), recolored at draw time
			V_FillGradient(texture, TRANSLATION_RANGE_START, TRANSLATION_RANGE_END, size);
		}
		else
		{
			// set the color plane to a solid
			memset(texture->mData, TRANSLATION_RANGE_START,
			       static_cast<size_t>(tex_width) * tex_height * sizeof(palindex_t));
		}

		// Set the glyph's bearing only after the fill: filling from a
		// background graphic goes through Res_CopySubimage, which copies the
		// source's offsets onto the destination and would otherwise wipe
		// these out.
		// DrawWrapper places a texture at (x - mOffsetX, y - mOffsetY), and
		// we hand it the pen position on the baseline. FreeType's bearings
		// put the glyph at (pen + bitmap_left, baseline - bitmap_top), so
		// the offsets are the negation of one and the plain value of the
		// other. Getting mOffsetY's sign wrong makes every glyph deflect
		// the wrong way from the baseline.
		texture->mOffsetX = -(face->glyph->bitmap_left - pad_left);
		texture->mOffsetY = face->glyph->bitmap_top + pad_top;


		// Resolve the glyph into the color and mask planes. Coverage is
		// thresholded to a hard edge, the body keeps the fill laid down above,
		// decoration gets a fixed dark color, and everything else becomes
		// transparent. The body is drawn whatever a background graphic's own
		// mask says, so its holes cannot punch through the glyph.
		const byte* source = face->glyph->bitmap.buffer;

		if (fill_plane)
			memcpy(fill_plane, texture->mData, static_cast<size_t>(tex_width) * tex_height * sizeof(palindex_t));

		// coverage masks, in the texture's column-major layout
		body.assign(static_cast<size_t>(tex_width) * tex_height, 0);
		coverage.assign(static_cast<size_t>(tex_width) * tex_height, 0);

		// coverage of one bitmap pixel, 0 outside the bitmap
		const auto sample = [&](int gx, int gy) -> byte {
			if (gx < 0 or gx >= bitmap_width)
				return 0;
			const byte* row = source + (static_cast<ptrdiff_t>(pitch) * gy);
			if (face->glyph->bitmap.pixel_mode == FT_PIXEL_MODE_MONO)
				return (row[gx / 8] & (0x80 >> (gx % 8))) ? 255 : 0;	// 1 bit per pixel, MSB first
			return row[gx];
		};

		for (int gx = 0; gx < width; gx++)
		{
			for (int gy = 0; gy < height; gy++)
			{
				byte pixel = sample(gx, gy);
				if (bold > 0 and pixel == 0 and sample(gx - 1, gy) > 0 and sample(gx + 1, gy) == 0)
					pixel = 255;
				const int index = ((gx + pad_left) * tex_height) + (gy + pad_top);

				coverage[index] = pixel;
				constexpr byte HALF_COVERED = 127; // above this the pixel is in the body
				if (pixel > HALF_COVERED)
					body[index] = 1;
			}
		}

		if (decorated)
		{
			deco.assign(static_cast<size_t>(tex_width) * tex_height, 0);

			for (int x = 0; x < tex_width; x++)
			{
				for (int y = 0; y < tex_height; y++)
				{
					if (not body[(x * tex_height) + y])
						continue;

					// drop shadow: the body offset down and to the right
					if (shadow_size > 0)
					{
						const int sx = x + shadow_size;
						const int sy = y + shadow_size;
						if (sx < tex_width and sy < tex_height)
							deco[(sx * tex_height) + sy] = 1;
					}

					// outline: the body dilated in every direction
					if (outline_size > 0)
					{
						for (int ox = -outline_size; ox <= outline_size; ox++)
						{
							for (int oy = -outline_size; oy <= outline_size; oy++)
							{
								const int nx = x + ox;
								const int ny = y + oy;
								if (nx >= 0 and nx < tex_width and ny >= 0 and ny < tex_height)
									deco[(nx * tex_height) + ny] = 1;
							}
						}
					}
				}
			}
		}

		palindex_t* dest = texture->mData;
		uint8_t* mask = texture->mMask;

		for (int x = 0; x < tex_width; x++)
		{
			for (int y = 0; y < tex_height; y++)
			{
				const int index = (x * tex_height) + y;

				if (body[index])
				{
					*mask = 1;
				}
				else if (decorated and deco[index])
				{
					*dest = decoration_color;
					*mask = 1;
				}
				else
				{
					// the fill may have come from a background graphic's drawn
					// pixels
					*mask = 0;
				}

				if (coverage_plane)
				{
					if (coverage[index] > 0)
					{
						coverage_plane[index] = coverage[index];
					}
					else if (decorated and deco[index])
					{
						coverage_plane[index] = 0xFF;
						fill_plane[index] = decoration_color;
					}
					else
					{
						coverage_plane[index] = 0;
					}
				}

				dest++;
				mask++;
			}
		}
	}

	mAscent = face->size->metrics.ascender >> FT_POS_SHIFT;
	mHeight = face->size->metrics.height >> FT_POS_SHIFT;

	if (mHeight <= 0)
		mHeight = mAscent - (face->size->metrics.descender >> FT_POS_SHIFT);

	if (cap_bitmap_top >= 0)
	{
		mCapTop = std::max(0, mAscent - cap_bitmap_top);
		mCapHeight = cap_bitmap_top;
	}
	else
	{
		mCapHeight = mAscent;
	}

	// A cell font lays out like a bitmap one: its line is exactly as tall as
	// its glyphs reach, from the top of the tallest (a bracket or ascender,
	// a little above the capitals) to the bottom of the deepest descender and
	// its decoration, with none of the face's spare ascent space. Lines then
	// stack without one's glyphs reaching into the next.
	if (mCellWidth > 0 and ink_above > 0)
	{
		mAscent = ink_above;
		mHeight = ink_above + ink_below;
		mCapTop = std::max(0, mAscent - mCapHeight);
	}

	FT_Done_Face(face);
	FT_Done_FreeType(ftlibrary);

	mMissingGlyphWidth = std::max(1, size / 2);
}

int TrueTypeFont::getGlyphAdvance(char c) const
{
	return mAdvanceX[static_cast<byte>(c)];
}

int TrueTypeFont::getAdvanceX(char c) const
{
	return mAdvanceX[static_cast<byte>(c)];
}

int TrueTypeFont::getAdvanceY(char c) const
{
	return mAdvanceY[static_cast<byte>(c)];
}
