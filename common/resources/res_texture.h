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
// Manager for texture resource loading and converting.
//
//-----------------------------------------------------------------------------

#pragma once

#include <memory>
#include <vector>

#include "doomtype.h"
#include "m_fixed.h"
#include "z_zone.h"

#include "oscanner.h"
#include "olumpname.h"

#include "resources/res_container.h"
#include "resources/res_main.h"

class ResourceLoader;
class ResourceManager;
class RawResourceAccessor;
class Texture;

enum TextureSearchOrdering {
	ANY,
	WALL,
	FLOOR,
	SPRITE,
	PATCH,
	GRAPHICS,
};


//
// Res_FindTextureMissingPatch
//
// The name of the first composite texture referencing a patch that does not
// resolve, or an empty string when they all do. Used to judge whether a WAD
// can stand on its own as an IWAD.
//
std::string Res_FindTextureMissingPatch();


//
// Res_GetTextureResourceId
//
ResourceId Res_GetTextureResourceId(const OString& name, TextureSearchOrdering ordering, bool use_placeholder = true);

inline ResourceId Res_GetTextureResourceId(const char* name, TextureSearchOrdering ordering, bool use_placeholder = true)
{
	return Res_GetTextureResourceId(OStringToUpper(name), ordering, use_placeholder);
}

inline ResourceId Res_GetTextureResourceId(const OLumpName& name, TextureSearchOrdering ordering, bool use_placeholder = true)
{
	return Res_GetTextureResourceId(OStringToUpper(name.c_str()), ordering, use_placeholder);
}


//
// Texture Animations
//
void Res_ReadAnimationDefinitions();
void Res_UpdateTextureAnimations();
ResourceId Res_GetAnimatedTextureResourceId(const ResourceId res_id);


//
// Res_IsTextureResource
//
// Returns true if the ResourceId refers to a resource registered by the
// TextureManager and can therefore be safely cached as a Texture.
//
bool Res_IsTextureResource(const ResourceId res_id);


//
// Res_CacheTexture
//
const Texture* Res_CacheTexture(ResourceId res_id, zoneTag_e tag = PU_CACHE);
const Texture* Res_CacheTexture(const OString& lump_name, TextureSearchOrdering ordering, zoneTag_e tag = PU_CACHE);

inline const Texture* Res_CacheTexture(const char* lump_name, TextureSearchOrdering ordering, zoneTag_e tag = PU_CACHE)
{
	return Res_CacheTexture(OString(lump_name), ordering, tag);
}

inline const Texture* Res_CacheTexture(const OLumpName& lump_name, TextureSearchOrdering ordering, zoneTag_e tag = PU_CACHE)
{
	return Res_CacheTexture(OString(lump_name.c_str()), ordering, tag);
}


//
// Res_PlaneTexture
//
// Returns a texture safe for the floor/ceiling span drawers to sample.
//
// Those drawers address texels with power-of-two masks and a column stride of
// 1 << mHeightBits, while a Texture's columns are really mHeight apart. The two
// agree only when both dimensions are powers of two, which is always true of
// flats but not of the wall textures the unified texture system lets a map put
// on a plane. A texture that does not qualify is sampled from a copy resized to
// the nearest power-of-two dimensions, built on first use and cached until the
// resource files are closed.
//
// Pass the already-cached source texture: a qualifying one is handed straight
// back, so the caller's zone bookkeeping for it is unchanged.
//
const Texture* Res_PlaneTexture(const ResourceId res_id, const Texture* source);


//
// Res_CopySubimage
//
// Copies the [sx1,sy1]-[sx2,sy2] region of source_texture into the
// [dx1,dy1]-[dx2,dy2] region of dest_texture, scaling the source region to
// fit the destination region.
//
// Transparency travels with the pixels: where both textures have a mask
// plane, the mask is copied along with them.
//
// Warning: no clipping is performed, so it is possible to read past the end of
// the source texture.
//
void Res_CopySubimage(Texture* dest_texture, const Texture* source_texture,
		int dx1, int dy1, int dx2, int dy2,
		int sx1, int sy1, int sx2, int sy2);


// ============================================================================
//
// Transitional patch-handle API
//
// ============================================================================
//
// Maps the old lump/patch caching interface onto the resource manager so
// UI code written against W_CachePatchHandle/W_ResolvePatchHandle works
// with ResourceIds and cached Textures. A ResourceId remains valid across
// resource file reloads the same way the generation-tagged lump handles did:
// resolving simply produces the current texture (or the not-found
// placeholder).
//
using lumpHandle_t = ResourceId;

inline lumpHandle_t W_CachePatchHandle(const char* name, zoneTag_e /*tag*/ = PU_CACHE,
                                       TextureSearchOrdering ordering = PATCH)
{
	return Res_GetTextureResourceId(OStringToUpper(name), ordering);
}

inline lumpHandle_t W_CachePatchHandle(const OString& name, zoneTag_e tag = PU_CACHE,
                                       TextureSearchOrdering ordering = PATCH)
{
	return W_CachePatchHandle(name.c_str(), tag, ordering);
}

inline lumpHandle_t W_CachePatchHandle(const OLumpName& name, zoneTag_e tag = PU_CACHE,
                                       TextureSearchOrdering ordering = PATCH)
{
	return W_CachePatchHandle(name.c_str(), tag, ordering);
}

inline const Texture* W_ResolvePatchHandle(const lumpHandle_t handle)
{
	return Res_CacheTexture(handle);
}

// Looks like you already resolved the texture.
inline const Texture* W_ResolvePatchHandle(const Texture* texture)
{
	return texture;
}

inline const Texture* W_CachePatch(const char* name, zoneTag_e tag = PU_CACHE)
{
	return Res_CacheTexture(OStringToUpper(name), PATCH, tag);
}

inline const Texture* W_CachePatch(const OString& name, zoneTag_e tag = PU_CACHE)
{
	return W_CachePatch(name.c_str(), tag);
}

inline const Texture* W_CachePatch(const OLumpName& name, zoneTag_e tag = PU_CACHE)
{
	return W_CachePatch(name.c_str(), tag);
}

inline const Texture* W_CachePatch(const lumpHandle_t handle, zoneTag_e tag = PU_CACHE)
{
	return Res_CacheTexture(handle, tag);
}

//
// W_CheckWidescreenPatch
//
// A widescreen variant of a patch is the same name with the first two
// characters replaced by "W_", so STBAR has W_STBAR. Returns the widescreen
// name when a resource file supplies one, otherwise the name it was given.
//
inline OLumpName W_CheckWidescreenPatch(const OLumpName& lump_main)
{
	OLumpName lump_wide = "W_";
	static constexpr int max_lump_name_length = 8;
	strncpy(&lump_wide[2], lump_main.data(), max_lump_name_length - 2);

	if (Res_CheckResource(Res_GetTextureResourceId(OStringToUpper(lump_wide.c_str()), PATCH, false)))
		return lump_wide;

	return lump_main;
}


// ============================================================================
//
// Texture
//
// ============================================================================
//
// Texture is a straight-forward abstraction of Doom's various graphic formats.
// The image is stored in column-major format as a set of 8-bit palettized
// pixels, with a mask plane marking which are drawn for a texture that can
// have transparent pixels. Every palette index is an ordinary color.
//
// A Texture is allocated and initialized by TextureManager so that all memory
// used by a Texture can freed at the same time when the Zone heap needs to
// free memory.
//
class Texture
{
public:
	static constexpr unsigned int MAX_TEXTURE_WIDTH		= 2048;
	static constexpr unsigned int MAX_TEXTURE_HEIGHT	= 2048;

	Texture()
	{
		init(0, 0);
	}

	void init(int width, int height);
	static uint32_t calculateSize(int width, int height);

	// A native ARGB plane, where a texture has one, follows the palettized
	// plane inside the same allocation, aligned to the pixel size. The
	// allocation adds calculateARGBPlaneSize; placeARGBPlane points mARGBData
	// at the plane.
	static uint32_t calculateARGBPlaneSize(int width, int height);
	void placeARGBPlane();

	// A transparency mask plane, where a texture has one, follows the
	// palettized plane: one byte per pixel, non-zero where the pixel is drawn.
	// A texture without one is drawn everywhere.
	static uint32_t calculateMaskPlaneSize(int width, int height);
	void placeMaskPlane();

	[[nodiscard]] fixed_t getScaledHeight() const
	{
		return FixedMul(mHeight << FRACBITS, mScaleY);
	}

	[[nodiscard]] fixed_t getScaledWidth() const
	{
		return FixedMul(mWidth << FRACBITS, mScaleX);
	}

	// Accessors mirroring the old patch_t interface, so code written
	// against patches can work with cached textures unmodified.
	[[nodiscard]] int16_t width() const { return mWidth; }
	[[nodiscard]] int16_t height() const { return mHeight; }
	[[nodiscard]] int16_t leftoffset() const { return mOffsetX; }
	[[nodiscard]] int16_t topoffset() const { return mOffsetY; }

	[[nodiscard]] const palindex_t* getColumn(int col) const
	{
		return mData + (static_cast<ptrdiff_t>(mHeight) * col);
	}

	// Wraps a column index into the texture's width. mWidthMask only tiles
	// correctly for power-of-two widths; non-power-of-two textures need a
	// true modulo, matching ZDoom.
	[[nodiscard]] int wrapColumn(int col) const
	{
		if (mWidthMask + 1 == mWidth)
			return col & mWidthMask;
		col %= mWidth;
		return col < 0 ? col + mWidth : col;
	}

	// True color ARGB color plane.
	[[nodiscard]] const argb_t* getARGBColumn(int col) const
	{
		return mARGBData ? mARGBData + (static_cast<ptrdiff_t>(mHeight) * col) : nullptr;
	}

	// Transparency mask plane, or nullptr when every pixel is drawn.
	[[nodiscard]] const uint8_t* getMaskColumn(int col) const
	{
		return mMask ? mMask + (static_cast<ptrdiff_t>(mHeight) * col) : nullptr;
	}

	fixed_t				mScaleX{};
	fixed_t				mScaleY{};

	uint16_t			mWidth{};
	uint16_t			mHeight{};
	
	int16_t				mOffsetX{};
	int16_t				mOffsetY{};

	byte				mWidthBits{};
	byte				mHeightBits{};

	uint16_t			mWidthMask{};
	uint16_t			mHeightMask{};

	palindex_t*			mData{};
	uint8_t*			mMask{};
	argb_t*				mARGBData{};

private:
	static constexpr uint32_t calculateHeaderSize(int /*width*/, int /*height*/)
	{
		return sizeof(Texture);
	}

	static constexpr uint32_t calculateDataSize(int width, int height)
	{
		return sizeof(palindex_t) * width * height;
	}
};


//
// TextureBuffer
//
// Owns a Texture laid out at the start of the byte buffer holding its planes,
// for the textures kept outside the resource cache.
//
struct TextureBufferDeleter
{
	void operator()(Texture* texture) const
	{
		delete[] ptr_cast<uint8_t>(texture);
	}
};

using TextureBuffer = std::unique_ptr<Texture, TextureBufferDeleter>;

// Allocates the buffer for a Texture of the given total size, left
// uninitialised for the caller to fill.
[[nodiscard]] inline TextureBuffer Res_AllocateTextureBuffer(const size_t size)
{
	return TextureBuffer(ptr_cast<Texture>(new uint8_t[size]));
}


// ============================================================================
//
// CompositeTextureDefinition
//
// ============================================================================
//
// A structure to contain the data for a composite texture definition, which
// are defined in the TEXTURE1 and TEXTURE2 lumps.
//
struct CompositeTextureDefinition
{
	int16_t			mWidth = 0;
	int16_t			mHeight = 0;
	uint8_t			mScaleX = 0;
	uint8_t			mScaleY = 0;

	struct PatchDef
	{
		int 		mOriginX = 0;
		int 		mOriginY = 0;
		ResourceId	mResId;
	};

	using PatchDefList = std::vector<PatchDef>;
	PatchDefList mPatchDefs;
};


// ============================================================================
//
// TextureManager
//
// ============================================================================
//
// TextureManager provides a unified interface for loading and accessing the
// various types of graphic formats needed by Doom's renderer and interface.
// Its goal is to simplify loading graphic lumps and allow the different
// format graphic lumps to be used interchangeably, for example, allowing
// flats to be used as wall textures.
//
// The TextureManager will create a TextureLoader instance for each graphic
// lump in the loaded resource files as well as any composite graphics defined
// in TEXTURE1 and TEXTURE2. The mLumpId field of a ResourceId identifies the
// index into the mTextures and mTextureLoaders arrays for the cached texture
// and its TextureLoader instance.
//
//
// TODO: properly load Heretic skies where the texture definition reports
// the sky texture is 128 pixels high but uses a 200 pixel high patch.
// The texture height should be adjusted to the height of the tallest
// patch in the texture.
//
class TextureManager : public ResourceContainer
{
public:
	explicit TextureManager(ResourceManager* manager);

	~TextureManager() override;

	[[nodiscard]] uint32_t getResourceCount() const override
	{
		return mResourceLoaderLookup.size();
	}

	void addResources(ResourceManager* manager) override;

	[[nodiscard]] uint32_t getResourceSize(const ResourceId res_id) const override;
	uint32_t loadResource(uint8_t* data, const ResourceId res_id, uint32_t size) const override;

	// Returns true if the given ResourceId is one of the texture resources
	// registered by this TextureManager (as opposed to a raw file/lump
	// resource that no TextureLoader claimed).
	[[nodiscard]] bool ownsResource(const ResourceId res_id) const
	{
		return mResourceLoaderLookup.find(res_id) != mResourceLoaderLookup.end();
	}

	void updateAnimatedTextures();


private:
	// initialization routines
	void clear();

	[[nodiscard]] const ResourceLoader* getResourceLoader(const ResourceId res_id) const;

	void addResourceToManagerByDir(ResourceManager* manager, const ResourcePath& dir);

	static ResourceIdList buildPNamesLookup(ResourceManager* manager, const OString& lump_name);
	void addCompositeTextureResources(ResourceManager* manager, const ResourceIdList& pnames_lookup, const OString& lump_name);
	static CompositeTextureDefinition buildCompositeTextureDefinition(const uint8_t* data, const ResourceIdList& pnames_lookup);
	ResourceId addMissingTexturePlaceholder(ResourceManager* manager);

	using ResourceLoaderLookupTable = OHashTable<ResourceId, std::unique_ptr<ResourceLoader>>;
	ResourceLoaderLookupTable		mResourceLoaderLookup;
};


//
// AnimatedTextureManager
//
// Handles animation frames for animated flat and wall textures, translating
// between ResourceIds based on the current animation frame.
//
class AnimatedTextureManager
{
public:
	AnimatedTextureManager() = default;

	~AnimatedTextureManager()
	{
		clear();
	}

	AnimatedTextureManager(const AnimatedTextureManager&) = delete;
	AnimatedTextureManager& operator=(const AnimatedTextureManager&) = delete;

	void readAnimationDefinitions();

	void updateAnimatedTextures();

	[[nodiscard]] ResourceId getResourceId(const ResourceId res_id) const;

	// True for a texture whose pixels this manager rewrites in place every tic.
	[[nodiscard]] bool isWarped(const ResourceId res_id) const;

	// Moves on every tic that rewrites warped pixels.
	[[nodiscard]] uint32_t warpGeneration() const
	{
		return mWarpGeneration;
	}

private:
	void clear();
	void loadAnimationsFromAnimatedLump();
	void loadAnimationsFromAnimDefLump();

	void addWarpedTexture(const ResourceId res_id);
	static void copyTexture(Texture* destination_texture, const Texture* source_texture);
	void parseAnim(OScanner& os, TextureSearchOrdering search_ordering);

	using ResourceIdMap = OHashTable<ResourceId, ResourceId>;
	ResourceIdMap		mTextureTranslation;

	// animated textures
	struct anim_t
	{
		static constexpr unsigned int MAX_ANIM_FRAMES = 256;

		// The order the frames play in. Oscillating animations turn around
		// at either end, and random ones pick any frame but the current one.
		enum anim_type_t : uint8_t
		{
			ANIM_FORWARD,
			ANIM_OSCILLATE_UP,
			ANIM_OSCILLATE_DOWN,
			ANIM_RANDOM,
		};

		ResourceId basepic;
		int16_t numframes;
		bool uniqueframes;
		anim_type_t type = ANIM_FORWARD;
		byte countdown;
		byte curframe;
		std::array<byte, MAX_ANIM_FRAMES> speedmin;
		std::array<byte, MAX_ANIM_FRAMES> speedmax;
		std::array<ResourceId, MAX_ANIM_FRAMES> framepic;
	};

	std::vector<AnimatedTextureManager::anim_t> mAnimDefs;

	struct warp_t
	{
		ResourceId res_id;
		TextureBuffer original_texture; // the pixels before warping
		Texture* working_texture;       // the cached texture, warped in place
	};

	std::vector<AnimatedTextureManager::warp_t> mWarpedTextures;
	uint32_t mWarpGeneration = 1;
};
