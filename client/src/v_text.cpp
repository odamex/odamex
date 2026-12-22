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
//	V_TEXT
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include <algorithm>

#include <ctype.h>
#include <map>

#include "v_text.h"
#include "m_ptrcast.h"

#include "i_video.h"
#include "v_video.h"
#include "v_font.h"
#include "hu_stuff.h"
#include "resources/res_main.h"
#include "resources/res_texture.h"

#include "hashtable.h"
#include "cmdlib.h"

EXTERN_CVAR(msg0color)
EXTERN_CVAR(msg1color)
EXTERN_CVAR(msg2color)
EXTERN_CVAR(msg3color)
EXTERN_CVAR(msg4color)

EXTERN_CVAR(hud_scaletext)
EXTERN_CVAR(hud_transparency)

EXTERN_CVAR(ui_font_menu)
EXTERN_CVAR(ui_font_hud)


std::vector<byte> ConChars;
extern byte *Ranges;

OFont* menu_font = nullptr;
OFont* hud_font = nullptr;

constexpr const char* TTF_LUMP_NAME = "FONT_SM";

namespace {
// Fonts need the resource system and the palette, neither of which exists
// during early startup -- and the console prints long before then.
bool fonts_ready = false;

// Don't signal font ready until all font build calls have returned.
int font_build_depth = 0;
} // namespace

struct FontBuildScope
{
	FontBuildScope() { font_build_depth++; }
	~FontBuildScope() { font_build_depth--; }
	FontBuildScope(const FontBuildScope&) = delete;
	FontBuildScope& operator=(const FontBuildScope&) = delete;
};

bool V_FontsReady()
{
	return fonts_ready and font_build_depth == 0;
}

namespace {

//
// V_CreateFont
//
// Builds a TrueType font, falling back to the equivalent bitmap font if the
// TrueType lump is missing or unusable -- text disappearing entirely is a far
// worse failure mode than text in the wrong typeface.
//
OFont* V_CreateFont(unsigned int stylemask, OFont::ScaleFunc scale_func, bool bitmap)
{
	const FontBuildScope building;

	if (not bitmap)
	{
		OFont* font = new TrueTypeFont(TTF_LUMP_NAME, 8, stylemask, scale_func);
		if (font->isUsable())
			return font;

		PrintFmt(PRINT_HIGH, "TrueType font {} unusable, falling back to the bitmap font.\n",
		         TTF_LUMP_NAME);

		delete font;
	}
	return new SmallDoomFont(scale_func);
}

//
// V_FontLumpExists
//
// Optional faces are looked up quietly -- TrueTypeFont complains when it
// cannot find its lump, and a face that is simply not shipped should not
// report that on every font rebuild.
//
bool V_FontLumpExists(const char* lumpname)
{
	return Res_CheckResource(Res_GetResourceId(lumpname, global_directory_name));
}


//
// V_CreateFontAtSize
//
// As V_CreateFont, but pinned to an absolute pixel size and a named face
// rather than following a scale provider.
//
OFont* V_CreateFontAtSize(unsigned int stylemask, int size, const char* lumpname)
{
	const FontBuildScope building;

	if (not V_FontLumpExists(lumpname))
		lumpname = TTF_LUMP_NAME;

	OFont* font = new TrueTypeFont(lumpname, size, stylemask);
	if (font->isUsable())
		return font;

	delete font;
	return new SmallDoomFont(std::max(1, size / 8) * FRACUNIT);
}

} // namespace


//
// V_GetFont
//
OFont* V_GetFont(const char* lumpname, int pixel_size)
{
	using FontCache = std::map<std::string, OFont*>;
	static FontCache cache;

	pixel_size = std::clamp(pixel_size, 4, 128);

	const std::string key = fmt::format("{}:{}", lumpname, pixel_size);

	const auto it = cache.find(key);
	if (it != cache.end())
		return it->second;

	OFont* font = V_CreateFontAtSize(TrueTypeFont::TTF_TEXTURE, pixel_size, lumpname);
	cache[key] = font;
	return font;
}


//
// V_GetHudFontSized
//
OFont* V_GetHudFontSized(int pixel_size)
{
	if (ui_font_hud.asInt() == FONT_BITMAP)
		return V_GetBitmapFont(TTF_LUMP_NAME, pixel_size);
	return V_GetShadowFont(TTF_LUMP_NAME, pixel_size);
}


//
// V_GetBannerFont
//
OFont* V_GetBannerFont(const char* lumpname, int pixel_scale)
{
	pixel_scale = std::max(1, pixel_scale);
	if (ui_font_hud.asInt() == FONT_BITMAP)
		return V_GetBitmapFontScaled("FONT_BIG", pixel_scale);
	const int banner_size = 12; // pixels at a pixel_scale of 1
	return V_GetShadowFont(lumpname, banner_size * pixel_scale);
}


//
// V_GetBitmapFontScaled
//
OFont* V_GetBitmapFontScaled(const char* lumpname, int scale)
{
	using FontCache = std::map<std::string, OFont*>;
	static FontCache cache;

	scale = std::clamp(scale, 1, 16);
	const std::string key = fmt::format("{}:{}", lumpname, scale);

	const auto it = cache.find(key);
	if (it != cache.end())
		return it->second;

	const FontBuildScope building;

	OFont* font;
	if (not strnicmp(lumpname, "FONT_BIG", 8))
		font = new LargeDoomFont(scale * FRACUNIT);
	else if (not strnicmp(lumpname, "FONT_CON", 8))
		font = new ConCharsFont(scale * FRACUNIT);
	else
		font = new SmallDoomFont(scale * FRACUNIT);

	cache[key] = font;
	return font;
}


//
// V_GetBitmapFont
//
OFont* V_GetBitmapFont(const char* lumpname, int pixel_size)
{
	pixel_size = std::clamp(pixel_size, 4, 128);

	// The menu asks for the large red font 16 pixels a step.
	const int base = not strnicmp(lumpname, "FONT_BIG", 8) ? 16 : 8;
	return V_GetBitmapFontScaled(lumpname, std::max(1, pixel_size / base));
}


//
// V_GetStyledFont
//
// Like V_GetFont, but with an explicit style mask (TTF_TEXTURE / TTF_GRADIENT /
// TTF_OUTLINE / TTF_SHADOW) rather than the default TTF_TEXTURE. TTF_GRADIENT
// here uses the translation ramp, so it takes on whatever color it is drawn in.
//
OFont* V_GetStyledFont(const char* lumpname, int pixel_size, unsigned int stylemask)
{
	using FontCache = std::map<std::string, OFont*>;
	static FontCache cache;

	pixel_size = std::clamp(pixel_size, 4, 128);
	const std::string key = fmt::format("{}:{}:{}", lumpname, pixel_size, stylemask);

	const auto it = cache.find(key);
	if (it != cache.end())
		return it->second;

	OFont* font = V_CreateFontAtSize(stylemask, pixel_size, lumpname);
	cache[key] = font;
	return font;
}


//
// V_GetCellFont
//
OFont* V_GetCellFont(const char* lumpname, int pixel_size, int cell_width,
                     unsigned int stylemask)
{
	using FontCache = std::map<std::string, OFont*>;
	static FontCache cache;

	pixel_size = std::clamp(pixel_size, 4, 128);
	cell_width = std::clamp(cell_width, 1, 128);
	const std::string key = fmt::format("{}:{}:{}:{}", lumpname, pixel_size, cell_width, stylemask);

	const auto it = cache.find(key);
	if (it != cache.end())
		return it->second;

	const FontBuildScope building;

	if (not V_FontLumpExists(lumpname))
		lumpname = TTF_LUMP_NAME;

	auto* ttf = new TrueTypeFont(lumpname, pixel_size, stylemask);
	ttf->setCellWidth(cell_width);

	OFont* font = ttf;
	if (not font->isUsable())
	{
		delete font;
		font = new SmallDoomFont(std::max(1, pixel_size / 8) * FRACUNIT);
	}

	cache[key] = font;
	return font;
}


//
// V_GetShadowFont
//
OFont* V_GetShadowFont(const char* lumpname, int pixel_size)
{
	return V_GetStyledFont(lumpname, pixel_size,
	                       TrueTypeFont::TTF_TEXTURE | TrueTypeFont::TTF_SHADOW);
}


//
// V_GetGradientFont
//
// A TTF_GRADIENT font whose fill runs between two fixed colors (top to bottom).
// The colors are baked in as literal palette indices (outside the 0xB0-0xBF
// translation range), so draw it in any normal text color range to show them.
//
OFont* V_GetGradientFont(const char* lumpname, int pixel_size, argb_t top, argb_t bottom)
{
	using FontCache = std::map<std::string, OFont*>;
	static FontCache cache;

	pixel_size = std::clamp(pixel_size, 4, 128);
	const std::string key = fmt::format("{}:{}:{:08x}:{:08x}", lumpname, pixel_size,
	                                    static_cast<uint32_t>(top), static_cast<uint32_t>(bottom));

	const auto it = cache.find(key);
	if (it != cache.end())
		return it->second;

	const FontBuildScope building;

	const char* lump = V_FontLumpExists(lumpname) ? lumpname : TTF_LUMP_NAME;
	OFont* font = new TrueTypeFont(lump, pixel_size, TrueTypeFont::TTF_GRADIENT, top, bottom);
	if (not font->isUsable())
	{
		delete font;
		font = new SmallDoomFont(std::max(1, pixel_size / 8) * FRACUNIT);
	}
	cache[key] = font;
	return font;
}


//
// V_GetVariableFont
//
OFont* V_GetVariableFont(const char* lumpname, int pixel_size, unsigned int stylemask,
                         const std::vector<OFontVariation>& variations)
{
	using FontCache = std::map<std::string, OFont*>;
	static FontCache cache;

	pixel_size = std::clamp(pixel_size, 4, 128);

	// key on the lump, size, style, and every axis setting so that each
	// distinct instance is cached separately
	std::string key = fmt::format("{}:{}:{}", lumpname, pixel_size, stylemask);
	for (const OFontVariation& v : variations)
		key += fmt::format(":{:08x}={}", v.tag, v.value);

	const auto it = cache.find(key);
	if (it != cache.end())
		return it->second;

	const FontBuildScope building;

	const char* lump = V_FontLumpExists(lumpname) ? lumpname : TTF_LUMP_NAME;
	OFont* font = new TrueTypeFont(lump, pixel_size, stylemask, variations);
	if (not font->isUsable())
	{
		delete font;
		font = new SmallDoomFont(std::max(1, pixel_size / 8) * FRACUNIT);
	}
	cache[key] = font;
	return font;
}


//
// What each named face is made of. Indexed by fontface_t.
//
struct hudfacedef_t
{
	const char*	lumpname;
	int			base_size;
};

constexpr auto hud_faces = std::to_array<hudfacedef_t>({
	{ .lumpname = "FONT_SM",  .base_size = 8 },   // FACE_SMALL
	{ .lumpname = "FONT_BIG", .base_size = 12 },  // FACE_BIG
	{ .lumpname = "FONT_DIG", .base_size = 8 },   // FACE_DIGITS
	{ .lumpname = "FONT_SM",  .base_size = 8 },   // FACE_SCOREBOARD
});


namespace {
// The face each face is currently drawn as -- see V_FaceSubstitution.
std::array<fontface_t, 4> face_substitutes = { FACE_SMALL, FACE_BIG, FACE_DIGITS, FACE_SCOREBOARD };
} // namespace

V_FaceSubstitution::V_FaceSubstitution(fontface_t from, fontface_t to) :
	mFrom(from), mPrevious(face_substitutes[from])
{
	face_substitutes[from] = to;
}

V_FaceSubstitution::~V_FaceSubstitution()
{
	face_substitutes[mFrom] = mPrevious;
}


namespace {

//
// V_GetScoreboardFont
//
// The scoreboard's TrueType face. Its rows are eight units apart, laid out
// for the bitmap font's seven-unit capitals, so the face is built at
// whatever size gives it capitals that tall -- larger than the HUD face,
// whose capitals are only six pixels at its smallest, too few to keep the
// openings of S and 3. It is then narrowed until its 0 is as wide as the
// HUD face's, so the scoreboard's text takes the room it always has.
//
OFont* V_GetScoreboardFont(int pixel_scale)
{
	using FontCache = std::map<int, OFont*>;
	static FontCache cache;

	const auto it = cache.find(pixel_scale);
	if (it != cache.end())
		return it->second;

	const hudfacedef_t& def = hud_faces[FACE_SCOREBOARD];
	const unsigned int style = TrueTypeFont::TTF_TEXTURE | TrueTypeFont::TTF_SHADOW;
	const OFont* hud = V_GetShadowFont(def.lumpname, def.base_size * pixel_scale);
	const int cap_height = (def.base_size - 1) * pixel_scale;
	const int digit_width = hud->getTextWidth('0');

	const FontBuildScope building;
	const char* lump = V_FontLumpExists(def.lumpname) ? def.lumpname : TTF_LUMP_NAME;

	// Capitals grow with the size, so step up from the HUD face's size to
	// the first one tall enough.
	int size = def.base_size * pixel_scale;
	for (; size < 2 * def.base_size * pixel_scale; size++)
	{
		const TrueTypeFont probe(lump, size, style);
		if (not probe.isUsable() or probe.getCapHeight() >= cap_height)
			break;
	}

	auto* ttf = new TrueTypeFont(lump, size, style);
	ttf->setDigitWidth(digit_width);

	OFont* font = ttf;
	if (not font->isUsable())
	{
		delete font;
		font = V_GetShadowFont(def.lumpname, def.base_size * pixel_scale);
	}

	cache[pixel_scale] = font;
	return font;
}

} // namespace


//
// V_GetFaceFont
//
OFont* V_GetFaceFont(fontface_t face, int pixel_scale)
{
	// The bitmap HUD font is 8 pixels tall, so a scale factor of N matches a
	// face built at N times its base size.
	pixel_scale = std::max(1, pixel_scale);

	face = face_substitutes[face];

	const hudfacedef_t& def = hud_faces[face];
	const int size = def.base_size * pixel_scale;
	if (ui_font_hud.asInt() == FONT_BITMAP)
		return V_GetBitmapFontScaled(def.lumpname, pixel_scale);
	if (face == FACE_SCOREBOARD)
		return V_GetScoreboardFont(pixel_scale);
	return V_GetShadowFont(def.lumpname, size);
}


//
// V_GetHudFont
//
OFont* V_GetHudFont(int pixel_scale)
{
	return V_GetFaceFont(FACE_SMALL, pixel_scale);
}


namespace {

//
// V_BuildGlobalFonts
//
// Recreates the global menu_font and hud_font, choosing the bitmap or
// TrueType typeface for each from its ui_font_* cvar.
//
void V_BuildGlobalFonts()
{
	const bool menu_bitmap = ui_font_menu.asInt() == FONT_BITMAP;
	const bool hud_bitmap = ui_font_hud.asInt() == FONT_BITMAP;

	delete ::menu_font;
	::menu_font = V_CreateFont(TrueTypeFont::TTF_GRADIENT | TrueTypeFont::TTF_SHADOW,
	                           V_FontScaleClean, menu_bitmap);

	delete ::hud_font;
	::hud_font = V_CreateFont(TrueTypeFont::TTF_TEXTURE, V_FontScaleHudText, hud_bitmap);
}

} // namespace

//
// V_FontApplyPreferences
//
void V_FontApplyPreferences()
{
	if (not V_FontsReady())
		return;

	V_BuildGlobalFonts();
}

/**
 * @brief Initialize fonts.
 */
void V_TextInit()
{
	V_BuildGlobalFonts();

	::fonts_ready = true;
}

CVAR_FUNC_IMPL(ui_font_menu)  // NOLINT(misc-const-correctness) - cvar callback signature is fixed
{
	V_FontApplyPreferences();
}

CVAR_FUNC_IMPL(ui_font_hud)  // NOLINT(misc-const-correctness) - cvar callback signature is fixed
{
	V_FontApplyPreferences();
}

/**
 * @brief Shut down and free fonts.
 */
void V_TextShutdown()
{
	::fonts_ready = false;
}

int V_TextScaleXAmount()
{
	int ret = hud_scaletext.asInt();

	if (!ret)
		return CleanXfac;

	return ret;
}

int V_TextScaleYAmount()
{
	int ret = hud_scaletext.asInt();

	if (!ret)
		return CleanYfac;

	return ret;
}


//
// V_GetTextColor
//
// Decodes a \c escape sequence and returns the index of the appropriate
// color translation to use. This assumes that str is at least three characters
// in length.
//
int V_GetTextColor(std::string_view str)
{
	static constexpr std::array<int, 128> table = []{
        std::array<int, 128> t{};
        t.fill(-1);

        auto set = [&](char ch, char ch2, int color){
            t[static_cast<unsigned char>(ch)] = color;
            t[static_cast<unsigned char>(ch2)] = color;
        };

        set('A', 'a', CR_BRICK);
        set('B', 'b', CR_TAN);
        set('C', 'c', CR_GRAY);
        set('D', 'd', CR_GREEN);
        set('E', 'e', CR_BROWN);
        set('F', 'f', CR_GOLD);
        set('G', 'g', CR_RED);
        set('H', 'h', CR_BLUE);
        set('I', 'i', CR_ORANGE);
        set('J', 'j', CR_WHITE);
        set('K', 'k', CR_YELLOW);
        set('M', 'm', CR_BLACK);
        set('N', 'n', CR_LIGHTBLUE);
        set('O', 'o', CR_CREAM);
        set('P', 'p', CR_OLIVE);
        set('Q', 'q', CR_DARKGREEN);
        set('R', 'r', CR_DARKRED);
        set('S', 's', CR_DARKBROWN);
        set('T', 't', CR_PURPLE);
        set('U', 'u', CR_DARKGRAY);
        set('V', 'v', CR_CYAN);

        return t;
    }();

	if (str.size() >= 2 and str[0] == TEXTCOLOR_ESCAPE and static_cast<unsigned char>(str[1]) < 128)
	{
		switch (const int c = static_cast<unsigned char>(str[1]))
		{
			case '-':
				return msg2color; // use print color
			case '+':
				return CR_GREEN;  // use print bold color
			case '*':
				return msg3color; // use chat color
			case '!':
				return msg4color; // use team chat color
			default:
				return table[c];
		}
	}
	return -1;
}

//
// V_PrintStr
// Print a line of text using the console font
//
void DCanvas::PrintStr(int x, int y, const char* str, int default_color, bool use_color_codes, int scale) const
{
	// Don't try and print a string without conchars loaded.
	if (::ConChars.empty())
		return;

	const int char_size = 8 * scale;

	if (default_color < 0)
		default_color = CR_GRAY;

	translationref_t trans = translationref_t(Ranges + default_color * 256);

	int surface_width = mSurface->getWidth(), surface_height = mSurface->getHeight();
	const int surface_pitch = mSurface->getRowStepInBytes();
	const int colstep = mSurface->getColStepInPixels();

	if (y > (surface_height - char_size) || y < 0)
		return;

	if (x < 0)
	{
		int skip = -(x - (char_size - 1)) / char_size;
		x += skip * char_size;
		if (static_cast<int>(strlen(str)) <= skip)
			return;

		str += skip;
	}

	x = x / char_size * char_size;
	byte* destline = mSurface->getBuffer() + (static_cast<ptrdiff_t>(y) * surface_pitch);

	while (*str && x <= (surface_width - char_size))
	{
	    // john - tab 4 spaces
	    if (*str == '\t')
	    {
	        str++;
	        x += char_size * 4;
	        continue;
	    }

		// [SL] parse color escape codes (\cX)
		if (use_color_codes && str[0] == TEXTCOLOR_ESCAPE && str[1] != '\0')
		{
			int new_color = V_GetTextColor(str);
			if (new_color == -1)
				new_color = default_color;

			trans = translationref_t(Ranges + new_color * 256);

			str += 2;
			continue;
		}

		int c = static_cast<byte>(*str);

		if (mSurface->getBitsPerPixel() == 8)
		{
			const byte* source = &ConChars[c * 128];
			palindex_t* dest = static_cast<palindex_t*>(destline) + (static_cast<ptrdiff_t>(x) * colstep);
			for (int z = 0; z < 8; z++)
			{
				// repeat each scanline based on scale
				for (int sy = 0; sy < scale; ++sy)
				{
					for (int a = 0; a < 8; a++)
					{
						const palindex_t mask = source[a+8];
						palindex_t color = trans.tlate(source[a]);

						// repeat each pixel based on scale
						for (int sx = 0; sx < scale; ++sx)
						{
							palindex_t* pixel = dest + (static_cast<ptrdiff_t>((a*scale) + sx) * colstep);
							*pixel = (*pixel & mask) ^ color;
						}
					}
					dest += surface_pitch;
				}
				source += 16;
			}
		}
		else
		{
			byte* source = &ConChars[c * 128];
			argb_t* dest = ptr_cast<argb_t>(destline) + (static_cast<ptrdiff_t>(x) * colstep);
			for (int z = 0; z < 8; z++)
			{
				// repeat each scanline based on scale
				for (int sy = 0; sy < scale; ++sy)
				{
					for (int a = 0; a < 8; a++)
					{
						const argb_t mask = (source[a+8] << 24) | (source[a+8] << 16)
											| (source[a+8] << 8) | source[a+8];

						argb_t color = V_Palette.shade(trans.tlate(source[a])) & ~mask;
						// repeat each pixel based on scale
						for (int sx = 0; sx < scale; ++sx)
						{
							argb_t* pixel = dest + (static_cast<ptrdiff_t>((a*scale) + sx) * colstep);
							*pixel = (*pixel & mask) ^ color;
						}
					}
					dest += surface_pitch >> 2;
				}
				source += 16;
			}
		}

		str++;
		x += char_size;
	}
}

// ----------------------------------------------------------------------------
//
// OFont-backed text
//
// ----------------------------------------------------------------------------

namespace {

//
// V_DrawRuleChar
//
// Characters 0x1D-0x1F are the console's horizontal rule -- a left cap, a
// middle run and a right cap that CONCHARS draws as a solid coloured bar.
// No TrueType face carries them, so reproduce the bar directly.
//
bool V_DrawRuleChar(const DCanvas* canvas, byte c, int x, int y,
		int advance, int line_height)
{
	if (c < RULE_CHAR_FIRST or c > RULE_CHAR_LAST or ::ConChars.empty() or advance <= 0)
		return false;

	// Each CONCHARS glyph is 8 rows of 8 colour bytes followed by 8 mask
	// bytes, where a mask byte of 0 means the pixel is drawn.
	const byte* glyph = ::ConChars.data() + (static_cast<ptrdiff_t>(c) * 128);

	int first_row = -1;
	int last_row = -1;
	palindex_t color_index = 0;

	for (int row = 0; row < 8; row++)
	{
		const byte* colors = glyph + (static_cast<ptrdiff_t>(row) * 16);
		const byte* mask = colors + 8;

		for (int col = 0; col < 8; col++)
		{
			if (mask[col] == 0)
			{
				if (first_row < 0)
					first_row = row;
				last_row = row;
				color_index = colors[col];
				break;
			}
		}
	}

	// A rule character with no opaque pixel is still consumed (it advances the
	// pen) but draws nothing.
	if (first_row < 0)
		return true;

	// scale the bar's rows up to the line the text is being drawn on
	int left = x;
	int right = x + advance;
	int top = y + ((first_row * line_height) / 8);
	int bottom = std::max(y + (((last_row + 1) * line_height) / 8), top + 1);

	// Clear does no bounds checking, so clip the bar to the surface before
	// handing it over -- console text can be positioned partly off-screen.
	const IWindowSurface* surface = canvas->getSurface();
	left = std::max(left, 0);
	top = std::max(top, 0);
	right = std::min(right, static_cast<int>(surface->getWidth()));
	bottom = std::min(bottom, static_cast<int>(surface->getHeight()));

	if (left < right and top < bottom)
	{
		canvas->Clear(left, top, right, bottom,
		              V_GetDefaultPalette()->basecolors[color_index]);
	}
	return true;
}

} // namespace


//
// DCanvas::DrawFontTextRaw
//
// Shared core of the OFont drawing entry points. Coordinates are real screen
// pixels and glyphs are blitted at their built size -- the font already
// carries its scale, so scaling here would apply it twice.
//
void DCanvas::DrawFontTextRaw(const OFont* font, EWrapperCode drawer,
		int normalcolor, int x, int y, const char* string) const
{
	if (not font or not string)
		return;

	if (normalcolor < 0 || normalcolor > NUM_TEXT_COLORS)
		normalcolor = CR_RED;

	V_ColorMap = translationref_t(Ranges + normalcolor * 256);

	const int startx = x;
	const int ascent = font->getAscent();

	const bool blend = (mSurface->getBitsPerPixel() == 32);
	int blend_level = 255;

	if (drawer == EWrapper_Lucent or drawer == EWrapper_TlatedLucent)
		blend_level = std::clamp(static_cast<int>(hud_transparency * 255), 0, 255);

	for (const char* str = string; str[0] != '\0'; )
	{
		if (str[0] == TEXTCOLOR_ESCAPE && str[1] != '\0')
		{
			const int new_color = V_GetTextColor(str);
			V_ColorMap = translationref_t(Ranges + new_color * 256);
			str += 2;
			continue;
		}

		if (str[0] == '\n')
		{
			x = startx;
			y += font->getHeight();
			str++;
			continue;
		}

		const char c = str[0];
		str++;

		const int advance = font->getTextWidth(c);

		if (V_DrawRuleChar(this, static_cast<byte>(c), x, y, advance, font->getHeight()))
		{
			x += advance;
			continue;
		}

		const Texture* glyph = font->getGlyph(c);
		if (glyph and glyph->mWidth > 0 and glyph->mHeight > 0)
		{
			// glyph bearings are relative to the baseline, which sits
			// getAscent() below the top of the line
			const int glyph_x = x - glyph->mOffsetX;
			const int glyph_y = y + ascent - glyph->mOffsetY;

			const byte* coverage = font->getGlyphCoverage(c);
			const palindex_t* fill = font->getGlyphFill(c);

			if (blend and coverage and fill)
			{
				// clips to the surface, so a drop shadow or outline that
				// overhangs the edge is trimmed rather than dropping the glyph
				DrawGlyphBlended(fill, coverage, glyph->mWidth, glyph->mHeight,
				                 glyph_x, glyph_y, blend_level);
			}
			else
			{
				// the rest of the line is past the right edge
				if (std::cmp_greater_equal(glyph_x, mSurface->getWidth()))
					break;

				// clipped like the blended path, so a descender that hangs
				// past the bottom of the screen doesn't drop the character
				DrawGlyphClipped(drawer, glyph, glyph_x, glyph_y);
			}
		}

		x += font->getTextWidth(c);
	}
}


//
// DCanvas::DrawFontTextCleanMove
//
// Takes 320x200 virtual coordinates, transformed the same way
// DrawTextCleanMove does.
//
void DCanvas::DrawFontTextCleanMove(const OFont* font, int normalcolor, int x, int y,
		const char* string) const
{
	DrawFontTextRaw(font, EWrapper_Translated, normalcolor,
	                getCleanX(x), getCleanY(y), string);
}


//
// DCanvas::DrawFontText
//
// Takes real screen coordinates, for callers that have already done their own
// positioning. Translucent unless the caller forces otherwise, matching the
// HUD's existing text drawing.
//
void DCanvas::DrawFontText(const OFont* font, int normalcolor, int x, int y,
		const char* string, bool force_opaque) const
{
	DrawFontTextRaw(font, force_opaque ? EWrapper_Translated : EWrapper_TlatedLucent,
	                normalcolor, x, y, string);
}


//
// V_FontStringWidthClean
//
int V_FontStringWidthClean(const OFont* font, const char* str)
{
	if (not font or not str)
		return 0;

	return font->getTextWidth(str) / std::max(1, CleanXfac);
}

//
// V_FontLineHeightClean
//
int V_FontLineHeightClean(const OFont* font)
{
	if (not font)
		return 0;

	return font->getHeight() / std::max(1, CleanYfac);
}


namespace {

//
// breakitFont
//
// The same as breakit, but measures with an OFont. Reported widths are in virtual
// units so that callers can keep centering in 320x200 space.
//
void breakitFont(const OFont* font, brokenlines_t* line, const byte* start,
		const byte* string, const char* prefix = nullptr)
{
	// Leave out trailing white space
	while (string > start && isspace(*(string - 1)))
		string--;

	const size_t prefix_len = prefix ? strlen(prefix) : 0;

	line->string = new char[string - start + 1 + prefix_len];

	if (prefix_len)
		strncpy(line->string + 0, prefix, prefix_len);

	strncpy(line->string + prefix_len, reinterpret_cast<const char*>(start), string - start);
	line->string[string - start + prefix_len] = 0;
	line->width = V_FontStringWidthClean(font, line->string);
}

} // namespace


//
// V_BreakLinesFont
//
brokenlines_t* V_BreakLinesFont(const OFont* font, int maxwidth, const byte* str)
{
	return V_BreakLinesFontPixels(font, maxwidth * std::max(1, CleanXfac), str);
}


//
// V_BreakLinesFontPixels
//
// The same as V_BreakLinesFont, but the width is already in real pixels.
// Callers that lay out in their own coordinate system -- the HUD, at its
// own scale -- use this so the wrap width matches the font the text is
// actually drawn with.
//
brokenlines_t* V_BreakLinesFontPixels(const OFont* font, int maxwidth_px, const byte* str)
{
	if (not font or not str)
		return NULL;

	brokenlines_t lines[128];	// Support up to 128 lines (should be plenty)

	const byte* space = NULL;
	const byte* start = str;
	bool lastWasSpace = false;
	int i = 0;
	int w = 0;
	int nw = 0;

	char color_code_str[4] = { 0 };

	while (*str)
	{
		if (str[0] == TEXTCOLOR_ESCAPE && str[1] != '\0')
		{
			snprintf(color_code_str, 4, "\034%c", str[1]);
			str += 2;
			continue;
		}

		// no case folding here: unlike the Doom bitmap fonts, a TrueType
		// face has real lowercase glyphs
		const int c = *str++;

		if (isspace(c))
		{
			if (!lastWasSpace)
			{
				space = str - 1;
				lastWasSpace = true;
			}
		}
		else
		{
			lastWasSpace = false;
		}

		nw = font->getTextWidth(static_cast<char>(c));

		if (w + nw > maxwidth_px or c == '\n')
		{
			// Time to break the line
			if (!space)
				space = str - 1;

			breakitFont(font, &lines[i], start, space, color_code_str);

			i++;
			w = 0;
			lastWasSpace = false;
			start = space;
			space = NULL;

			while (*start && isspace(*start) && *start != '\n')
				start++;

			if (*start == '\n')
				start++;
			else
				while (*start && isspace(*start))
					start++;

			str = start;
		}
		else
		{
			w += nw;
		}
	}

	if (str - start > 1)
	{
		const byte* s = start;

		while (s < str)
		{
			if (not isspace(*s++))
			{
				breakitFont(font, &lines[i++], start, str, color_code_str);
				break;
			}
		}
	}

	// Make a copy of the broken lines and return them
	auto* broken = new brokenlines_t[i + 1];

	memcpy(broken, lines, sizeof(brokenlines_t) * i);
	broken[i].string = nullptr;
	broken[i].width = -1;

	return broken;
}


void V_FreeBrokenLines(brokenlines_t* lines)
{
	if (lines)
	{
		for (int i = 0; lines[i].width != -1; i++)
		{
			delete [] lines[i].string;
			lines[i].string = NULL;
		}

		delete [] lines;
	}
}

