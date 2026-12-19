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

#pragma once

#include <memory>

#include "resources/res_resourceid.h"
#include "resources/res_texture.h"

class RawResourceAccessor;


// ============================================================================
//
// ResourceLoader class interface
//
// ============================================================================
//

// ----------------------------------------------------------------------------
// ResourceLoader abstract base class interface
// ----------------------------------------------------------------------------

class ResourceLoader
{
public:
	ResourceLoader(const RawResourceAccessor* accessor) :
		mRawResourceAccessor(accessor)
	{}

	virtual ~ResourceLoader() = default;

	[[nodiscard]] virtual bool validate() const
	{
		return true;
	}

	[[nodiscard]] virtual uint32_t size() const = 0;
	virtual void load(uint8_t* data) const = 0;

protected:
	const RawResourceAccessor*		mRawResourceAccessor;
};


// ---------------------------------------------------------------------------
// GenericResourceLoader class interface
//
// Generic resource loading functionality. Simply reads raw data and returns
// a pointer to the cached data.
// ---------------------------------------------------------------------------

class GenericResourceLoader : public ResourceLoader
{
public:
	GenericResourceLoader(const RawResourceAccessor* accessor, const ResourceId res_id) :
		ResourceLoader(accessor),
		mResId(res_id)
	{}

	~GenericResourceLoader() override = default;
	[[nodiscard]] uint32_t size() const override;
	void load(uint8_t* data) const override;

protected:
	const ResourceId			mResId;
};



class BaseTextureLoader : public ResourceLoader
{
public:
	BaseTextureLoader(const RawResourceAccessor* accessor) :
		ResourceLoader(accessor)
	{}

	~BaseTextureLoader() override = default;

protected:
	// A masked texture has a mask plane, for images that can have transparent
	// pixels.
	static uint32_t calculateTextureSize(uint16_t width, uint16_t height, bool masked = false);
	static Texture* createTexture(uint8_t* data, uint16_t width, uint16_t height, bool masked = false);
};


//
// RowMajorTextureLoader
//
// Abstract base class for loading an image from a headerless row-major
// image resource and converting it to a Texture.
//
class RowMajorTextureLoader : public BaseTextureLoader
{
public:
	RowMajorTextureLoader(const RawResourceAccessor* accessor, const ResourceId res_id) :
		BaseTextureLoader(accessor),
		mResId(res_id)
	{}

	~RowMajorTextureLoader() override = default;
	[[nodiscard]] uint32_t size() const override;
	void load(uint8_t* data) const override;

protected:
	[[nodiscard]] virtual uint16_t getWidth() const = 0;
	[[nodiscard]] virtual uint16_t getHeight() const = 0;

	const ResourceId	mResId;
};


//
// FlatTextureLoader
//
// Loads a Flat image resource and converts it to a Texture.
// Flat image resources are expected to be square in dimensions and each
// dimension should be a power-of-two. Certain exceptions to this are
// also handled.
//
class FlatTextureLoader : public RowMajorTextureLoader
{
public:
	FlatTextureLoader(const RawResourceAccessor* accessor, const ResourceId res_id) :
		RowMajorTextureLoader(accessor, res_id)
	{}

	~FlatTextureLoader() override = default;

protected:
	[[nodiscard]] uint16_t getWidth() const override;
	[[nodiscard]] uint16_t getHeight() const override;
};


//
// RawTextureLoader
//
// Loads a raw full-screen (320x200) image resource and converts it to a Texture.
//
class RawTextureLoader : public RowMajorTextureLoader
{
public:
	RawTextureLoader(const RawResourceAccessor* accessor, const ResourceId res_id) :
		RowMajorTextureLoader(accessor, res_id)
	{}

	~RawTextureLoader() override = default;

protected:
	[[nodiscard]] uint16_t getWidth() const override;
	[[nodiscard]] uint16_t getHeight() const override;
};


//
// PatchTextureLoader
//
class PatchTextureLoader : public BaseTextureLoader
{
public:
	PatchTextureLoader(const RawResourceAccessor* accessor, const ResourceId res_id) :
		BaseTextureLoader(accessor),
		mResId(res_id)
	{}

	~PatchTextureLoader() override = default;
	[[nodiscard]] uint32_t size() const override;
	void load(uint8_t* data) const override;

protected:
	const ResourceId	mResId;
};


//
// CompositeTextureLoader
//
//
class CompositeTextureLoader : public BaseTextureLoader
{
public:
	CompositeTextureLoader(const RawResourceAccessor* accessor, const CompositeTextureDefinition& texdef) :
		BaseTextureLoader(accessor),
		mTexDef(texdef)
	{}

	~CompositeTextureLoader() override = default;

	[[nodiscard]] uint32_t size() const override;
	void load(uint8_t* data) const override;

protected:
	[[nodiscard]] bool hasPngPatch() const;

	const CompositeTextureDefinition	mTexDef;
};


//
// InMemoryTextureLoader
//
class InMemoryTextureLoader : public BaseTextureLoader
{
public:
	InMemoryTextureLoader(const palindex_t* source_data, int width, int height) :
		BaseTextureLoader(nullptr),
		mWidth(width), mHeight(height)
	{
		#if CLIENT_APP
		mSourceData = std::make_unique<palindex_t[]>(mWidth * mHeight);
		memcpy(mSourceData.get(), source_data, mWidth * mHeight * sizeof(palindex_t));
		#endif
	}

	~InMemoryTextureLoader() override = default;

	[[nodiscard]] uint32_t size() const override;
	void load(uint8_t* data) const override;

protected:
	std::unique_ptr<palindex_t[]>	mSourceData;
	uint16_t			mWidth;
	uint16_t			mHeight;
};


//
// PngTextureLoader
//
class PngTextureLoader : public BaseTextureLoader
{
public:
	PngTextureLoader(const RawResourceAccessor* accessor, const ResourceId res_id) :
		BaseTextureLoader(accessor),
		mResId(res_id),
		mWidth(0), mHeight(0),
		mBitDepth(0), mColorType(-1)
	{
		readHeader();
	}

	~PngTextureLoader() override = default;
	[[nodiscard]] uint32_t size() const override;
	void load(uint8_t* data) const override;

protected:
	void readHeader();

	const ResourceId	mResId;
	uint16_t			mWidth;
	uint16_t			mHeight;
	uint8_t				mBitDepth;
	int16_t				mColorType;
};
