// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// Copyright (C) 1993-1996 by id Software, Inc.
// Copyright (C) 2006-2015 by The Odamex Team.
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
// Loads a resource from a ResourceContainer, performing any necessary data
// conversion and caching the resulting instance in the Zone memory system.
//
//-----------------------------------------------------------------------------

#include "odamex.h"

#include <algorithm>

#include <cmath>
#include <utility>
#include <vector>

#include "resources/res_main.h"
#include "m_ptrcast.h"
#include "resources/res_texture.h"

#include "resources/res_resourceloader.h"
#include "resources/res_identifier.h"

#include "v_palette.h"
#include "v_video.h"

#ifdef USE_PNG
	#define PNG_SKIP_SETJMP_CHECK
	#include <setjmp.h>		// used for error handling by libpng

	#include <zlib.h>
	#include <png.h>
	#include "m_memio.h"		// used for MEMFILE
#endif	// USE_PNG

#if CLIENT_APP

namespace {

//
// Res_TransposeImage
//
// Converts an image buffer from row-major format to column-major format.
// TODO: Use cache-blocking to optimize
//
void Res_TransposeImage(palindex_t* dest, const palindex_t* source, int width, int height)
{
	for (int x = 0; x < width; x++)
	{
		const palindex_t* source_column = source + x;
		
		for (int y = 0; y < height; y++)
		{
			*dest = *source_column;
			source_column += width;
			dest++;
		}
	}
}


//
// Res_DrawPatchIntoTexture
//
// Draws a lump in patch_t format into a Texture at the given offset, marking
// the pixels its posts cover in the texture's mask plane. A texture with an
// ARGB plane gets the patch's palette colors there too.
//
void Res_DrawPatchIntoTexture(
		Texture* texture,  // NOLINT(misc-const-correctness) - writes the texture's pixels
		const uint8_t* lump_data, uint32_t lump_length,
		int xoffs, int yoffs)
{
	if (lump_length < 8)		// long enough for header data?
		return;

	const palette_t* palette = V_GetDefaultPalette();

	const int texwidth = texture->mWidth;
	const int texheight = texture->mHeight;
	const int16_t patchwidth = LESHORT(read_unaligned<int16_t>(lump_data + 0));
	const int16_t patchheight = LESHORT(read_unaligned<int16_t>(lump_data + 2));

	const auto* colofs = ptr_cast<const int32_t>(lump_data + 8);

	if (patchwidth <= 0 or patchheight <= 0 or
		lump_length < 8 + (patchwidth * sizeof(*colofs)))		// long enough for column offset table?
		return;

	const int x1 = std::max(xoffs, 0);
	const int x2 = std::min(xoffs + patchwidth - 1, texwidth - 1);

	for (int x = x1; x <= x2; x++)
	{
		int abstopdelta = 0;

		const int32_t offset = LELONG(colofs[x - xoffs]);
		if (offset < 0 or lump_length < static_cast<uint32_t>(offset) + 1)		// long enough for this post's topdelta? 
			return;

		const uint8_t* post = lump_data + offset; 
		while (*post != 0xFF)
		{
			if (lump_length < static_cast<uint32_t>((post - lump_data)) + 2)		// long enough for this post's header?
				return;

			const int posttopdelta = *(post + 0);
			const int postlength = *(post + 1);

			if (postlength < 0 or lump_length < static_cast<uint32_t>((post - lump_data)) + 4 + postlength)
				return;

			// [SL] Handle DeePsea tall patches: topdelta is treated as a relative
			// offset instead of an absolute offset.
			// See: http://doomwiki.org/wiki/Picture_format#Tall_patches
			if (posttopdelta <= abstopdelta)
				abstopdelta += posttopdelta;
			else
				abstopdelta = posttopdelta;

			const int topoffset = yoffs + abstopdelta;
			const int y1 = std::max(topoffset, 0);
			const int y2 = std::min(topoffset + postlength - 1, texheight - 1);

			if (y1 <= y2)
			{
				palindex_t* dest = texture->mData + (static_cast<ptrdiff_t>(texheight) * x) + y1;
				const palindex_t* source = post + 3;
				memcpy(dest, source, y2 - y1 + 1);

				if (texture->mMask)
					memset(texture->mMask + (static_cast<ptrdiff_t>(texheight) * x) + y1, 1, y2 - y1 + 1);

				if (texture->mARGBData)
				{
					argb_t* argb_dest = texture->mARGBData + (static_cast<ptrdiff_t>(texheight) * x) + y1;
					for (int i = 0; i < y2 - y1 + 1; i++)
						argb_dest[i] = argb_t(static_cast<uint32_t>(palette->basecolors[dest[i]]) | argb_t::alphaMask());
				}
			}
			
			post += postlength + 4;
		}
	}
}

} // namespace

#endif	// CLIENT_APP

//
// BaseTextureLoader::calculateTextureSize
//
uint32_t BaseTextureLoader::calculateTextureSize(uint16_t width, uint16_t height, [[maybe_unused]] bool masked)
{
	// NOLINTNEXTLINE(misc-const-correctness) - client builds add to it
	uint32_t size = Texture::calculateSize(width, height);
	#if CLIENT_APP
	if (masked)
		size += Texture::calculateMaskPlaneSize(width, height);
	#endif
	return size;
}


//
// BaseTextureLoader::createTexture
//
// A masked texture starts out transparent everywhere.
//
Texture* BaseTextureLoader::createTexture(uint8_t* data, uint16_t width, uint16_t height, [[maybe_unused]] bool masked)
{
	auto* texture = ptr_cast<Texture>(data);
	texture->init(width, height);
	#if CLIENT_APP
	if (masked)
		texture->placeMaskPlane();
	#endif
	return texture;
}


//
// RowMajorTextureLoader::size
//
uint32_t RowMajorTextureLoader::size() const
{
	return calculateTextureSize(getWidth(), getHeight());
}


//
// RowMajorTextureLoader::load
//
// Loads a raw image resource in row-major format and transposes it to
// column-major format.
//
void RowMajorTextureLoader::load(uint8_t* data) const
{
	const uint16_t width = getWidth();
	const uint16_t height = getHeight();
	[[maybe_unused]] const Texture* texture = createTexture(data, width, height);	// read by clients only

	#if CLIENT_APP
	if (width > 0 and height > 0)
	{
		const uint32_t raw_size = mRawResourceAccessor->getResourceSize(mResId);
		std::vector<uint8_t> raw_data(raw_size);
		mRawResourceAccessor->loadResource(mResId, raw_data.data(), raw_size);

		// convert the row-major raw data to into column-major
		Res_TransposeImage(texture->mData, raw_data.data(), width, height);
	}
	#endif
}


//
// FlatTextureLoader::getWidth
//
// Returns the width of the FLAT texture. There is no header and the texture is
// assumed to be a square.
//
// From http://zdoom.org/wiki/Flat:
// Heretic features a few 64x65 flats, and Hexen a few 64x128 flats. Those
// were used to "cheat" with the implementation of scrolling effects. ZDoom
// does not need the same hacks to make flats scroll properly, and therefore
// ignores the excess pixels in these flats.
//
uint16_t FlatTextureLoader::getWidth() const
{
	const uint32_t size = mRawResourceAccessor->getResourceSize(mResId);

	if (size == sizeof(palindex_t) * 64 * 64 or
	    // NOLINTNEXTLINE(readability-magic-numbers) - the flat's size
	    size == sizeof(palindex_t) * 64 * 65 or		// Hexen scrolling flat
	    size == sizeof(palindex_t) * 64 * 128)		// Hexen scrolling flat
		return 64;
	if (size == sizeof(palindex_t) * 128 * 128)
		return 128;
	if (size == sizeof(palindex_t) * 256 * 256)
		return 256;
	if (size == sizeof(palindex_t) * 8 * 8)
		return 8;
	if (size == sizeof(palindex_t) * 16 * 16)
		return 16;
	if (size == sizeof(palindex_t) * 32 * 32)
		return 32;
	if (size > 0)
		return static_cast<uint16_t>(sqrt(static_cast<double>(size)) / sizeof(palindex_t));
	return 0;
}


//
// FlatTextureLoader::getHeight
//
// See the comment for FlatTextureLoader::getWidth
//
uint16_t FlatTextureLoader::getHeight() const
{
	return getWidth();
}


// The size of every raw image resource.
constexpr uint16_t RAW_WIDTH = 320;
constexpr uint16_t RAW_HEIGHT = 200;

//
// RawTextureLoader::getWidth
//
// All raw image resources should be 320x200. If the resource appears
// to be non-conformant, return 0.
//
uint16_t RawTextureLoader::getWidth() const
{
	const uint32_t size = mRawResourceAccessor->getResourceSize(mResId);
	if (size == sizeof(palindex_t) * RAW_WIDTH * RAW_HEIGHT)
		return RAW_WIDTH;
	return 0;
}


//
// RawTextureLoader::getHeight
//
// All raw image resources should be 320x200. If the resource appears
// to be non-conformant, return 0.
//
uint16_t RawTextureLoader::getHeight() const
{
	const uint32_t size = mRawResourceAccessor->getResourceSize(mResId);
	if (size == sizeof(palindex_t) * RAW_WIDTH * RAW_HEIGHT)
		return RAW_HEIGHT;
	return 0;
}


//
// PatchTextureLoader::size
//
uint32_t PatchTextureLoader::size() const
{
	std::array<uint8_t, 4> raw_data;
	if (mRawResourceAccessor->getResourceSize(mResId) < sizeof(raw_data))
		return calculateTextureSize(0, 0, true);

	// read the patch_t header to extract width & height
	mRawResourceAccessor->loadResource(mResId, raw_data.data(), 4);
	const int16_t width = LESHORT(read_unaligned<int16_t>(raw_data.data() + 0));
	const int16_t height = LESHORT(read_unaligned<int16_t>(raw_data.data() + 2));

	// nonsense dimensions mean load() will reject the patch data and create
	// an empty texture, so don't let them inflate the allocation either
	if (width < 0 or height < 0)
		return calculateTextureSize(0, 0, true);

	return calculateTextureSize(width, height, true);
}


//
// PatchTextureLoader::load
//
void PatchTextureLoader::load(uint8_t* data) const
{
	const uint32_t patch_size = mRawResourceAccessor->getResourceSize(mResId);
	std::vector<uint8_t> patch_buffer(patch_size);
	mRawResourceAccessor->loadResource(mResId, patch_buffer.data(), patch_size);
	const uint8_t* patch_data = patch_buffer.data();

	int16_t width = 0;
	int16_t height = 0;

	int16_t offsetx = 0;
	int16_t offsety = 0;
	if (Res_ValidatePatchData(patch_data, patch_size))
	{
		// The patch header's fields, by their byte offset.
		constexpr int WIDTH = 0;
		constexpr int HEIGHT = 2;
		constexpr int LEFTOFFSET = 4;
		constexpr int TOPOFFSET = 6;
		width = LESHORT(read_unaligned<int16_t>(patch_data + WIDTH));
		height = LESHORT(read_unaligned<int16_t>(patch_data + HEIGHT));
		offsetx = LESHORT(read_unaligned<int16_t>(patch_data + LEFTOFFSET));
		offsety = LESHORT(read_unaligned<int16_t>(patch_data + TOPOFFSET));
	}

	Texture* texture = createTexture(data, width, height, true);
	texture->mOffsetX = offsetx;
	texture->mOffsetY = offsety;

	#if CLIENT_APP
	if (width > 0 and height > 0)
	{
		Res_DrawPatchIntoTexture(texture, patch_data, patch_size, 0, 0);
	}
	#endif
}


//
// Res_DrawPngIntoTexture
//
// Draws a PNG patch into a composite Texture at the given offset.
//
#if CLIENT_APP
void Res_DrawPngIntoTexture(
    // NOLINTNEXTLINE(misc-const-correctness) - writes the texture's pixels
    Texture* texture, const RawResourceAccessor* accessor,
    const ResourceId res_id, int xoffs, int yoffs)
{
#ifdef USE_PNG
	const PngTextureLoader loader(accessor, res_id);

	std::vector<uint8_t> buffer(loader.size());
	loader.load(buffer.data());
	const auto* patch = ptr_cast<const Texture>(buffer.data());

	const int x1 = std::max(xoffs, 0);
	const int x2 = std::min(xoffs + patch->mWidth - 1, texture->mWidth - 1);
	const int y1 = std::max(yoffs, 0);
	const int y2 = std::min(yoffs + patch->mHeight - 1, texture->mHeight - 1);

	for (int x = x1; x <= x2; x++)
	{
		const int source_offset = (patch->mHeight * (x - xoffs)) + (y1 - yoffs);
		const int dest_offset = (texture->mHeight * x) + y1;

		for (int y = 0; y <= y2 - y1; y++)
		{
			if (patch->mMask[source_offset + y])
			{
				texture->mData[dest_offset + y] = patch->mData[source_offset + y];
				texture->mMask[dest_offset + y] = 1;
			}
		}

		if (texture->mARGBData and patch->mARGBData)
		{
			const argb_t* argb_source = patch->mARGBData + (static_cast<ptrdiff_t>(patch->mHeight) * (x - xoffs)) + (y1 - yoffs);
			argb_t* argb_dest = texture->mARGBData + (static_cast<ptrdiff_t>(texture->mHeight) * x) + y1;

			for (int y = y1; y <= y2; y++, argb_source++, argb_dest++)
			{
				const int a = argb_source->geta();
				if (a == 255 or (a > 0 and argb_dest->geta() == 0))
					*argb_dest = *argb_source;
				else if (a > 0)
					*argb_dest = alphablend2a(*argb_dest, 255 - a, *argb_source, a);
			}
		}
	}
#endif
}
#endif


//
// CompositeTextureLoader::hasPngPatch
//
// True when one of the patches is a PNG, which gives the composite an ARGB
// plane for its true colors.
// A composite of Doom patches alone keeps none, and with it the colormap path.
// Reads only each patch's header.
//
// NOLINTNEXTLINE(readability-convert-member-functions-to-static) - it reads mTexDef in PNG builds
bool CompositeTextureLoader::hasPngPatch() const
{
#if defined(USE_PNG) && defined(CLIENT_APP)
	for (const CompositeTextureDefinition::PatchDef& patch_def : mTexDef.mPatchDefs)
	{
		if (not Res_CheckResource(patch_def.mResId))
			continue;

		std::array<uint8_t, 16> header;
		if (mRawResourceAccessor->getResourceSize(patch_def.mResId) < sizeof(header))
			continue;

		mRawResourceAccessor->loadResource(patch_def.mResId, header.data(), header.size());
		if (Res_ValidatePngData(header.data(), header.size()))
			return true;
	}
#endif
	return false;
}


//
// CompositeTextureLoader::size
//
uint32_t CompositeTextureLoader::size() const
{
	uint32_t total = calculateTextureSize(mTexDef.mWidth, mTexDef.mHeight, true);
	if (hasPngPatch())
		total += Texture::calculateARGBPlaneSize(mTexDef.mWidth, mTexDef.mHeight);
	return total;
}


//
// CompositeTextureLoader::load
//
// Composes a texture from one or more patch image resources.
//
void CompositeTextureLoader::load(uint8_t* data) const
{
	Texture* texture = createTexture(data, mTexDef.mWidth, mTexDef.mHeight, true);

	// Handle ZDoom scaling extensions
	if (mTexDef.mScaleX > 0)
		texture->mScaleX = mTexDef.mScaleX << (FRACBITS - 3);
	if (mTexDef.mScaleY > 0)
		texture->mScaleY = mTexDef.mScaleY << (FRACBITS - 3);

	#if CLIENT_APP
	// Transparent until a patch covers it, as the mask plane is until drawn
	// on.
	if (hasPngPatch())
	{
		texture->placeARGBPlane();
		std::fill_n(texture->mARGBData, static_cast<size_t>(mTexDef.mWidth) * mTexDef.mHeight, argb_t(0u));
	}

	for (const auto& patch_def : mTexDef.mPatchDefs)
	{
		if (Res_CheckResource(patch_def.mResId))
		{

			const uint32_t patch_size = mRawResourceAccessor->getResourceSize(patch_def.mResId);
			std::vector<uint8_t> patch_buffer(patch_size);
			mRawResourceAccessor->loadResource(patch_def.mResId, patch_buffer.data(), patch_size);
			const uint8_t* patch_data = patch_buffer.data();

			if (Res_ValidatePatchData(patch_data, patch_size))
			{
				Res_DrawPatchIntoTexture(texture, patch_data, patch_size, patch_def.mOriginX, patch_def.mOriginY);
			}
			else if (Res_ValidatePngData(patch_data, patch_size))
			{
				Res_DrawPngIntoTexture(texture, mRawResourceAccessor, patch_def.mResId,
				                       patch_def.mOriginX, patch_def.mOriginY);
			}
		}
	}
	#endif
}


//
// InMemoryTextureLoader::size
//
uint32_t InMemoryTextureLoader::size() const
{
	return calculateTextureSize(mWidth, mHeight);
}


//
// InMemoryTextureLoader::load
//
void InMemoryTextureLoader::load(uint8_t* data) const
{
	[[maybe_unused]] const Texture* texture = createTexture(data, mWidth, mHeight);	// read by clients only
	#if CLIENT_APP
	memcpy(texture->mData, mSourceData.get(), static_cast<size_t>(mWidth) * mHeight * sizeof(palindex_t));
	#endif
}





// ----------------------------------------------------------------------------
// PngTextureLoader class implementation
//
// ----------------------------------------------------------------------------

//
// Res_ReadPNGCallback
//
// Callback function required for reading PNG format images stored in
// a memory buffer.
//
#ifdef USE_PNG
namespace {

// NOLINTNEXTLINE(misc-const-correctness) - libpng read callback signature is fixed
void Res_ReadPNGCallback(png_struct* png_ptr, png_byte* dest, png_size_t length)
{
	auto* mfp = static_cast<MEMFILE*>(png_get_io_ptr(png_ptr));
	mem_fread(dest, sizeof(byte), length, mfp);
}

} // namespace
#endif


#if defined(USE_PNG) && defined(CLIENT_APP)
namespace {

//
// PngReader
//
// Owns libpng's read state and the memory file it reads from, freeing them
// however reading the image ends.
//
struct PngReader
{
	png_struct* png = nullptr;
	png_info* info = nullptr;
	MEMFILE* file = nullptr;

	PngReader() = default;
	PngReader(const PngReader&) = delete;
	PngReader& operator=(const PngReader&) = delete;

	~PngReader()
	{
		png_destroy_read_struct(&png, &info, nullptr);
		if (file)
			mem_fclose(file);
	}
};

//
// Res_PreparePngRead
//
// Reads the PNG header and sets up the transforms to a palettized or an RGBA
// image. libpng reports an error by a longjmp back to the setjmp here, so
// this frame must hold nothing that needs destroying.
//
bool Res_PreparePngRead(png_struct* png_ptr, png_info* info_ptr, png_uint_32& width,
                        png_uint_32& height, bool& palettized, const char* resource_name)
{
	// NOLINTNEXTLINE(modernize-avoid-setjmp-longjmp,cert-err52-cpp) - libpng's error path
	if (setjmp(png_jmpbuf(png_ptr)))
	{
		PrintFmt(PRINT_HIGH, "Error reading PNG header in {}.\n", resource_name);
		return false;
	}

	png_read_info(png_ptr, info_ptr);

	// read the png header
	int bitsperpixel = 0;
	int colortype = -1;
	const png_uint_32 ret = png_get_IHDR(png_ptr, info_ptr, &width, &height, &bitsperpixel, &colortype, nullptr, nullptr, nullptr);

	if (ret != 1)
	{
		PrintFmt(PRINT_HIGH, "Bad PNG header in {}.\n", resource_name);
		return false;
	}

	palettized = (colortype == PNG_COLOR_TYPE_PALETTE);

	// handle 16 bpp images
	if (bitsperpixel == 16)
		png_set_strip_16(png_ptr);

	if (palettized)
	{
		// unpack 1/2/4-bit palette indices to one index per byte,
		// but keep the image palettized.
		if (bitsperpixel < 8)
			png_set_packing(png_ptr);
	}
	else
	{
		// convert transparency to full alpha
		if (png_get_valid(png_ptr, info_ptr, PNG_INFO_tRNS))
			png_set_tRNS_to_alpha(png_ptr);

		// convert grayscale, if needed.
		if (colortype == PNG_COLOR_TYPE_GRAY and bitsperpixel < 8)
			png_set_expand_gray_1_2_4_to_8(png_ptr);
		if (colortype == PNG_COLOR_TYPE_GRAY or colortype == PNG_COLOR_TYPE_GRAY_ALPHA)
			png_set_gray_to_rgb(png_ptr);

		// convert from RGB to ARGB
		if (colortype == PNG_COLOR_TYPE_RGB or colortype == PNG_COLOR_TYPE_GRAY)
			png_set_add_alpha(png_ptr, 0xFF, PNG_FILLER_AFTER);
	}

	// process the above transformations
	png_read_update_info(png_ptr, info_ptr);

	const png_byte final_colortype = png_get_color_type(png_ptr, info_ptr);
	if (final_colortype != PNG_COLOR_TYPE_RGBA and final_colortype != PNG_COLOR_TYPE_PALETTE)
	{
		PrintFmt(PRINT_HIGH, "Invalid PNG color type in {}.\n", resource_name);
		return false;
	}

	return true;
}

//
// Res_ReadPngRows
//
// Decodes the image into the given rows. As in Res_PreparePngRead, libpng
// reports an error by a longjmp back here.
//
bool Res_ReadPngRows(png_struct* png_ptr, png_byte** rows, const char* resource_name)
{
	// NOLINTNEXTLINE(modernize-avoid-setjmp-longjmp,cert-err52-cpp) - libpng's error path
	if (setjmp(png_jmpbuf(png_ptr)))
	{
		PrintFmt(PRINT_HIGH, "Error reading PNG image data in {}.\n", resource_name);
		return false;
	}

	png_read_image(png_ptr, rows);
	return true;
}

} // namespace
#endif


//
// Res_ReadPNGGrabChunk
//
// Scans the raw PNG data for a "grAb" chunk (the ZDoom extension storing a
// graphic's patch offsets) and writes the offsets when found. The chunk is
// required to appear before the image data.
//
#if defined(USE_PNG) && defined(CLIENT_APP)
namespace {

bool Res_ReadPNGGrabChunk(const uint8_t* data, uint32_t size, int16_t& xoffs, int16_t& yoffs)
{
	// walk the chunk list: 8-byte signature, then chunks laid out as
	// [4-byte length][4-byte type][data][4-byte CRC]
	uint32_t pos = 8;
	while (pos + 8 <= size)
	{
		const uint32_t length = BELONG(read_unaligned<uint32_t>(data + pos));
		const uint8_t* chunk_type = data + pos + 4;

		if (memcmp(chunk_type, "IDAT", 4) == 0 or memcmp(chunk_type, "IEND", 4) == 0)
			break;

		// A grAb chunk's data is the x and then the y offset.
		constexpr uint32_t GRAB_X = 8;
		constexpr uint32_t GRAB_Y = 12;
		constexpr uint32_t CHUNK_OVERHEAD = 12; // length, type and CRC

		if (memcmp(chunk_type, "grAb", 4) == 0 and length == 8 and pos + 16 <= size)
		{
			xoffs = static_cast<int16_t>(static_cast<int32_t>(BELONG(read_unaligned<uint32_t>(data + pos + GRAB_X))));
			yoffs = static_cast<int16_t>(static_cast<int32_t>(BELONG(read_unaligned<uint32_t>(data + pos + GRAB_Y))));
			return true;
		}

		pos += CHUNK_OVERHEAD + length;
	}
	return false;
}

} // namespace
#endif	// USE_PNG && CLIENT_APP


//
// PngTextureLoader::readHeader
//
// Loads the PNG header to read the width, height, and color type.
//
void PngTextureLoader::readHeader()
{
	#ifdef USE_PNG
	// 8-byte signature + IHDR chunk header (8) + width (4) + height (4)
	// + bit depth (1) + color type (1)
	const uint32_t data_size = 26;
	if (mRawResourceAccessor->getResourceSize(mResId) >= data_size)
	{
		std::array<uint8_t, data_size> data;
		mRawResourceAccessor->loadResource(mResId, data.data(), data_size);
		constexpr int IHDR_WIDTH = 16;
		constexpr int IHDR_HEIGHT = 20;
		constexpr int IHDR_BIT_DEPTH = 24;
		constexpr int IHDR_COLOR_TYPE = 25;
		mWidth = BELONG(read_unaligned<uint32_t>(data.data() + IHDR_WIDTH));
		mHeight = BELONG(read_unaligned<uint32_t>(data.data() + IHDR_HEIGHT));
		mBitDepth = data[IHDR_BIT_DEPTH];
		mColorType = data[IHDR_COLOR_TYPE];
	}
	#endif	// USE_PNG
}


//
// PngTextureLoader::size
//
uint32_t PngTextureLoader::size() const
{
	// NOLINTNEXTLINE(misc-const-correctness) - client builds add to it
	uint32_t total = calculateTextureSize(mWidth, mHeight, true);

	#if defined(USE_PNG) && defined(CLIENT_APP)
	// Every PNG carries its image natively in an additional ARGB plane
	// (aligned to the pixel size) for the 32bpp renderer, the palettized
	// plane holds the 8bpp renderer's down-converted approximation.
	total += Texture::calculateARGBPlaneSize(mWidth, mHeight);
	#endif

	return total;
}


#if defined(USE_PNG) && defined(CLIENT_APP)

namespace {

//
// Res_DitherAlphaThreshold
//
// The 8bpp renderer cannot blend, so a texel's partial alpha is
// knocked down to either opaque or transparent with no in between.
// A flat threshold makes subtle translucency (alpha below the cutoff)
// vanish entirely, so instead the cutoff is a 4x4 Bayer dithering
// matrix over the texel position -- partial alpha get a screen door look,
// with the fraction of opaque texels tracking the alpha value.
//
forceinline int Res_DitherAlphaThreshold(int x, int y)
{
	static constexpr auto bayer4x4 = std::to_array<std::array<uint8_t, 4>>({
		{  0,  8,  2, 10 },
		{ 12,  4, 14,  6 },
		{  3, 11,  1,  9 },
		{ 15,  7, 13,  5 },
	});

	// spread the 16 dither levels across 8..248 so alpha 0 is always
	// transparent and alpha 255 is always opaque
	return (bayer4x4[y & 3][x & 3] * 16) + 8;
}

} // namespace

#endif	// USE_PNG && CLIENT_APP


//
// PngTextureLoader::load
//
// Converts the given graphic lump in PNG format to a Texture instance.
// The image is decoded natively into the texture's ARGB plane for the
// 32bpp renderer, alongside an 8bpp approximation (converted using the
// default game palette) for the 8bpp renderer.
//
void PngTextureLoader::load(uint8_t* data) const
{
#if defined(USE_PNG) && defined(CLIENT_APP)
	Texture* texture = createTexture(data, mWidth, mHeight, true);
	const palette_t* palette = V_GetDefaultPalette();

	const char* resource_name = mRawResourceAccessor->getResourcePath(mResId).c_str();
	const uint32_t raw_size = mRawResourceAccessor->getResourceSize(mResId);
	std::vector<uint8_t> raw_data(raw_size);

	mRawResourceAccessor->loadResource(mResId, raw_data.data(), raw_size);

	constexpr size_t PNG_SIGNATURE_SIZE = 8;
	if (raw_size < PNG_SIGNATURE_SIZE or png_sig_cmp(raw_data.data(), 0, PNG_SIGNATURE_SIZE) != 0)
	{
		PrintFmt(PRINT_HIGH, "Bad PNG header in {}.\n", resource_name);
		return;
	}

	// Doom engines store patch offsets for PNG graphics in a grAb chunk.
	int16_t grab_xoffs;
	int16_t grab_yoffs;
	if (Res_ReadPNGGrabChunk(raw_data.data(), raw_size, grab_xoffs, grab_yoffs))
	{
		texture->mOffsetX = grab_xoffs;
		texture->mOffsetY = grab_yoffs;
	}

	PngReader reader;
	reader.png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
	if (not reader.png)
	{
		PrintFmt(PRINT_HIGH, "PNG out of memory reading {}.\n", resource_name);
		return;
	}

	reader.info = png_create_info_struct(reader.png);
	if (not reader.info)
	{
		PrintFmt(PRINT_HIGH, "PNG out of memory reading {}.\n", resource_name);
		return;
	}

	// tell libpng to retrieve image data from memory buffer instead of a disk file
	reader.file = mem_fopen_read(raw_data.data(), raw_size);
	png_set_read_fn(reader.png, reader.file, Res_ReadPNGCallback);

	png_uint_32 width = 0;
	png_uint_32 height = 0;
	bool palettized = false;
	if (not Res_PreparePngRead(reader.png, reader.info, width, height, palettized, resource_name))
		return;

	// The texture was sized from the same header; rows for any other size
	// would overrun it.
	if (width != mWidth or height != mHeight)
	{
		PrintFmt(PRINT_HIGH, "Bad PNG header in {}.\n", resource_name);
		return;
	}

	png_struct* const png_ptr = reader.png;
	png_info* const info_ptr = reader.info;

	// create row pointers for reading the image
	const size_t row_bytes = png_get_rowbytes(png_ptr, info_ptr);
	std::vector<png_byte> pixels(row_bytes * mHeight);
	std::vector<png_byte*> row_pointers(mHeight);
	for (uint16_t y = 0; y < mHeight; y++)
		row_pointers[y] = pixels.data() + (row_bytes * y);

	if (not Res_ReadPngRows(png_ptr, row_pointers.data(), resource_name))
		return;

	// The native ARGB plane follows the palettized image plane
	// inside this texture's allocation, aligned to the pixel size.
	texture->placeARGBPlane();
	argb_t* argb_plane = texture->mARGBData;

	if (palettized)
	{
		// Build lookup tables translating the PNG's palette entries to
		// their native color and to game palette indices. Entries with
		// partial tRNS alpha are dithered in the mask plane for the 8bpp
		// renderer, while the ARGB plane keeps their true alpha.
		png_color* png_palette = nullptr;
		int num_palette = 0;
		png_get_PLTE(png_ptr, info_ptr, &png_palette, &num_palette);

		png_byte* trans_alpha = nullptr;
		int num_trans = 0;
		png_get_tRNS(png_ptr, info_ptr, &trans_alpha, &num_trans, nullptr);

		std::array<palindex_t, 256> lut;
		std::array<argb_t, 256> argb_lut;
		for (int i = 0; i < 256; i++)
		{
			const int alpha = (i < num_trans and trans_alpha) ? trans_alpha[i] : 255;

			if (i < num_palette)
			{
				argb_lut[i] = argb_t(alpha, png_palette[i].red, png_palette[i].green,
				                     png_palette[i].blue);
				lut[i] = V_BestColor(palette->basecolors, argb_lut[i]);
			}
			else
			{
				// not in the palette, so never drawn
				argb_lut[i] = argb_t(0, 0, 0, 0);
				lut[i] = 0;
			}
		}

		// write the image into the Texture in column-major form
		for (uint16_t y = 0; y < mHeight; y++)
		{
			const png_byte* row = row_pointers[y];

			for (int x = 0; std::cmp_less(x, mWidth); x++)
			{
				const int i = (mHeight * x) + y;
				const argb_t color = argb_lut[row[x]];
				texture->mData[i] = lut[row[x]];
				texture->mMask[i] = color.geta() >= Res_DitherAlphaThreshold(x, y);
				argb_plane[i] = color;
			}
		}
	}
	else
	{
		// Cache color matches so large images don't take excessive time.
		// We've got a container to load!
		const size_t pixel_count = static_cast<size_t>(mWidth) * mHeight;
		size_t cache_bits = 8;
		while (cache_bits < 16 and (static_cast<size_t>(1) << cache_bits) < pixel_count)
			cache_bits++;
		// Each entry holds a valid flag, the palette index and the color.
		std::vector<uint64_t> best_color_cache(static_cast<size_t>(1) << cache_bits, 0);
		static constexpr uint64_t CACHE_VALID = static_cast<uint64_t>(1) << 32;
		static constexpr int INDEX_SHIFT = 24;
		static constexpr uint32_t RGB_MASK = 0xFFFFFF;
		static constexpr uint32_t KNUTH_MULTIPLIER = 2654435761u; // Knuth's multiplicative hash

		const auto best_color = [&](const argb_t color) {
			const uint32_t rgb = (static_cast<uint32_t>(color.getr()) << 16) |
			                     (static_cast<uint32_t>(color.getg()) << 8) |
			                     color.getb();
			uint64_t& entry = best_color_cache[(rgb * KNUTH_MULTIPLIER) >> (32 - cache_bits)];
			if ((entry & CACHE_VALID) and (entry & RGB_MASK) == rgb)
				return static_cast<palindex_t>((entry >> INDEX_SHIFT) & 0xFF);

			const palindex_t index = V_BestColor(palette->basecolors, color);
			entry = CACHE_VALID | (static_cast<uint64_t>(index) << INDEX_SHIFT) | rgb;
			return index;
		};

		// write the image in the Texture, converting to column-major form
		// and converting pixels to 8bpp palettized using nearest-color matching.
		for (uint16_t y = 0; y < mHeight; y++)
		{
			const png_byte* row = row_pointers[y];

			for (int x = 0; std::cmp_less(x, mWidth); x++)
			{
				const int i = (mHeight * x) + y;
				const png_byte* ptr = &row[x << 2];
				const argb_t color(ptr[3], ptr[0], ptr[1], ptr[2]);
				const bool drawn = color.geta() >= Res_DitherAlphaThreshold(x, y);
				texture->mData[i] = drawn ? best_color(color) : 0;
				texture->mMask[i] = drawn;
				argb_plane[i] = color;
			}
		}
	}
#endif	// USE_PNG && CLIENT_APP
}
