// Emacs style mode select   -*- C++ -*- 
//-----------------------------------------------------------------------------
//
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
// Game resource file management, including WAD files.
//
//-----------------------------------------------------------------------------

#pragma once

#include <mutex>
#include <optional>

#include <vector>
#include <string>

#include "ohash.h"

#include "resources/res_nametranslator.h"

#include "z_zone.h"

// Forward class declarations
class ResourceManager;
class ResourceContainer;
class FileAccessor;
class ResourceCache;
class ResourceLoader;
class RawResourceAccessor;


// Default directory names for ZDoom zipped resource files.
// See: http://zdoom.org/wiki/Using_ZIPs_as_WAD_replacement
//
// Parsed paths, so they allocate -- a failure this early can't be handled.
// NOLINTBEGIN(bugprone-throwing-static-initialization)
inline const ResourcePath global_directory_name("/GLOBAL/");
inline const ResourcePath patches_directory_name("/PATCHES/");
inline const ResourcePath graphics_directory_name("/GRAPHICS/");
inline const ResourcePath sounds_directory_name("/SOUNDS/");
inline const ResourcePath music_directory_name("/MUSIC/");
inline const ResourcePath maps_directory_name("/MAPS/");
inline const ResourcePath flats_directory_name("/FLATS/");
inline const ResourcePath sprites_directory_name("/SPRITES/");
inline const ResourcePath textures_directory_name("/TEXTURES/");
inline const ResourcePath hires_directory_name("/HIRES/");
inline const ResourcePath colormaps_directory_name("/COLORMAPS/");
inline const ResourcePath acs_directory_name("/ACS/");
inline const ResourcePath scripts_directory_name("/SCRIPTS/");
inline const ResourcePath voices_directory_name("/VOICES/");
inline const ResourcePath voxels_directory_name("/VOXELS/");

// UDMF maps can't be loaded yet. Their lumps are kept here, away from the
// maps directory, so that a map command can say why the map is unavailable.

// TODO: When we support UDMF maps, move them to the maps directory and remove this.
inline const ResourcePath udmf_maps_directory_name("/UDMFMAPS/");
// NOLINTEND(bugprone-throwing-static-initialization)

bool Res_IsWadFile(const OString& filename);
bool Res_IsZipFile(const OString& filename);
bool Res_IsDehackedFile(const OString& filename);


// ============================================================================
//
// RawResourceAccessor class interface
//
// ============================================================================
//
// Provides access to the resources without post-processing. Instances of
// this class are typically used by the ResourceLoader hierarchy to read the
// raw resource data and then perform their own post-processing.
//

class RawResourceAccessor
{
public:
	explicit RawResourceAccessor(const ResourceManager* manager) :
		mResourceManager(manager)
	{ }

	[[nodiscard]] const ResourcePath& getResourcePath(const ResourceId res_id) const;

	[[nodiscard]] uint32_t getResourceSize(const ResourceId res_id) const;

	void loadResource(const ResourceId res_id, uint8_t* data, uint32_t size) const;

private:
	const ResourceManager*		mResourceManager;
};



// ============================================================================
//
// ResourceManager class interface
//
// ============================================================================
//
// Manages a collection of ResourceFiles.
//

class ResourceManager
{
public:
	ResourceManager();
	~ResourceManager();

	const std::vector<std::string>& getResourceFileNames() const
	{
		return mResourceFileNames;
	}

	const std::vector<OMD5Hash>& getResourceFileHashes() const;

	void addResourceContainer(
				ResourceContainer* container,
				ResourceContainer* parent,
				const ResourcePath& base_path,
				const std::string& filename);

	void openResourceFiles(const std::vector<std::string>& filenames);

	void closeAllResourceContainers();

	ResourceId addResource(const ResourcePath& path, const ResourceContainer* container, const ResourceLoader* loader=nullptr);

	void addResourceAlias(const ResourcePath& path, const ResourceId res_id);

	bool validateResourceId(const ResourceId res_id) const
	{
		return static_cast<uint32_t>(res_id) < mResources.size();
	}

	ResourceId getResourceId(const OString& name, ResourceNamespace ns, bool exact_ns_match = false) const
	{
		return mNameTranslator.translate(OStringToUpper(name), ns, exact_ns_match);
	}

	ResourceId getResourceId(const ResourcePath& path) const
	{
		return mNameTranslator.translate(path);
	}

	ResourceIdList getAllResourceIds(const ResourcePath& path) const
	{
		return mNameTranslator.getAllTranslations(path);
	}

	ResourceKey getResourceKey(const ResourceId res_id) const
	{
		const ResourceRecord* res_rec = getResourceRecord(res_id);
		return res_rec ? res_rec->mKey : 0;
	}

	// The most recently loaded resource with the key, as a path lookup gives.
	ResourceId getResourceIdByKey(const ResourceKey key) const
	{
		const auto it = mResourceIdByKey.find(key);
		return (it != mResourceIdByKey.end()) ? it->second : ResourceId::INVALID_ID;
	}

	ResourceIdList getAllResourceIds() const;

	ResourcePathList listResourceDirectory(const ResourcePath& directory) const;

	const ResourcePath& getResourcePath(const ResourceId res_id) const
	{
		const ResourceRecord* res_rec = getResourceRecord(res_id);
		if (res_rec)
			return res_rec->mPath;
		return ResourcePath::getEmptyResourcePath();
	}

	const std::string& getResourceContainerFileName(const ResourceId res_id) const;

	// The index of the resource file a resource came from, in the order the
	// files were opened, or nothing at all for resources the engine generated
	// (the unified texture system) rather than read from a file.
	std::optional<size_t> getResourceContainerIndex(const ResourceId res_id) const;

	uint32_t getResourceSize(const ResourceId res_id) const;

	const uint8_t* loadResourceData(const ResourceId res_id, zoneTag_e tag = PU_CACHE);

	void releaseResourceData(const ResourceId res_id);

	void releaseLevelResourceData();

	void dump() const;

	const RawResourceAccessor* getRawResourceAccessor() const
	{
		return &mRawResourceAccessor;
	}

	bool checkForSameContainer(const ResourceId res_id1, const ResourceId res_id2) const
	{
		return validateResourceId(res_id1) and validateResourceId(res_id2) and
				getResourceContainer(res_id1) == getResourceContainer(res_id2);
	}

	friend uint32_t Res_GetResourceSize(const ResourceId res_id);

private:
	struct ResourceRecord
	{
		ResourceRecord& operator=(const ResourceRecord& other)
		{
			if (&other != this)
			{
				mPath = other.mPath;
				mKey = other.mKey;
				mResourceContainer = other.mResourceContainer;
				mResourceLoader = other.mResourceLoader;
			}
			return *this;
		}

		ResourcePath				mPath;
		ResourceKey					mKey = 0;
		const ResourceContainer*	mResourceContainer;
		const ResourceLoader*		mResourceLoader;
	};

	using ResourceRecordTable = std::vector<ResourceRecord>;
	ResourceRecordTable			mResources;

	OHashTable<ResourceKey, ResourceId>	mResourceIdByKey;

	// ---------------------------------------------------------------------------
	// Private helper functions
	// ---------------------------------------------------------------------------

	const ResourceRecord* getResourceRecord(const ResourceId res_id) const
	{
		if (validateResourceId(res_id))
		{
			const ResourceRecord* res_rec = &mResources[static_cast<uint32_t>(res_id)];
			assert(res_rec != NULL);
			assert(res_rec->mResourceContainer != NULL);
			return res_rec;
		}
		return nullptr;
	}

	ResourceRecord* getResourceRecord(const ResourceId res_id)
	{
		// NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast) - non-const overload of the const lookup
		return const_cast<ResourceRecord*>(static_cast<const ResourceManager&>(*this).getResourceRecord(res_id));
	}

	ResourceId getResourceId(const ResourceRecord* res_rec) const
	{
		return ResourceId(static_cast<uint32_t>(res_rec - mResources.data()));
	}

	const ResourceContainer* getResourceContainer(const ResourceId res_id) const
	{
		const ResourceRecord* res_rec = getResourceRecord(res_id);
		if (res_rec)
			return res_rec->mResourceContainer;
		return nullptr;
	}

	struct ResourceContainerRecord
	{
		ResourceContainerRecord& operator=(const ResourceContainerRecord& other)
		{
			if (&other != this)
			{
				mResourceContainer = other.mResourceContainer;
				mParent = other.mParent;
				mBasePath = other.mBasePath;
				mFileName = other.mFileName;
			}
			return *this;
		}

		ResourceContainer*		mResourceContainer;
		ResourceContainer*		mParent;
		ResourcePath			mBasePath;
		std::string				mFileName;
	};
	using ResourceContainerRecordTable = std::vector<ResourceContainerRecord>;
	ResourceContainerRecordTable		mResourceContainers;

	const ResourceContainerRecord* getResourceContainerRecord(const ResourceContainer* container) const
	{
		// Linear search for now
		for (auto& rescontainer: mResourceContainers)
			if (rescontainer.mResourceContainer == container)
				return &rescontainer;
		return nullptr;
	}

	void openResourceFile(const OString& path);

	std::vector<std::string>			mResourceFileNames;
	mutable std::vector<OMD5Hash>	mResourceFileHashes;

	using ResourceContainerFileNameLookup = OHashTable<size_t, OString>;
	ResourceContainerFileNameLookup		mResourceContainerFileNames;

	ResourceNameTranslator			mNameTranslator;

	friend class RawResourceAccessor;
	RawResourceAccessor				mRawResourceAccessor;

	ResourceCache*					mCache;

	bool							mLoadingResource = false;

	// Resources being loaded on the loading thread, innermost last.
	std::vector<ResourceId>			mLoadsInProgress;

};


// ============================================================================
//
// Externally visible functions
//
// ============================================================================

//
// Res_GetEngineResourceFileName
//
// Returns the file name for the engine's resource file. Use this function
// rather than hard-coding the file name.
//
static inline const OString& Res_GetEngineResourceFileName()
{
	static const OString filename("ODAMEX.WAD");
	return filename;
}

void Res_OpenResourceFiles(const std::vector<std::string>& filename);
void Res_CloseAllResourceFiles();

const std::vector<std::string>& Res_GetResourceFileNames();
const std::vector<OMD5Hash>& Res_GetResourceFileHashes();
OMD5Hash Res_ContentDigest(const std::string& path);


ResourcePathList Res_ListResourceDirectory(const ResourcePath& path);

ResourceId Res_GetResourceId(const ResourcePath& path);

ResourceId Res_GetResourceId(const OString& name, const ResourcePath& directory);

ResourceId Res_GetResourceId(const OString& name, ResourceNamespace ns, bool exact_ns_match = false);

// OString's constructors are explicit; forward const char* names for convenience.
static inline ResourceId Res_GetResourceId(const char* name, const ResourcePath& directory)
{
	return Res_GetResourceId(OString(name), directory);
}

static inline ResourceId Res_GetResourceId(const char* name, ResourceNamespace ns)
{
	return Res_GetResourceId(OString(name), ns);
}

static inline ResourceId Res_GetResourceId(const std::string& name, ResourceNamespace ns)
{
	return Res_GetResourceId(OString(name), ns);
}

ResourceIdList Res_GetAllResourceIds(const ResourcePath& path);

const OString& Res_GetResourceName(const ResourceId res_id);

const ResourcePath& Res_GetResourcePath(const ResourceId res_id);

ResourceKey Res_GetResourceKey(const ResourceId res_id);

ResourceId Res_GetResourceIdByKey(const ResourceKey key);

// ----------------------------------------------------------------------------
// Res_CheckResource
// ----------------------------------------------------------------------------

bool Res_CheckResource(const ResourceId res_id);


// ----------------------------------------------------------------------------
// Res_GetResourceSize
// ----------------------------------------------------------------------------

uint32_t Res_GetResourceSize(const ResourceId res_id);

static inline uint32_t Res_GetResourceSize(const OString& name, const ResourcePath& directory)
{
	return Res_GetResourceSize(Res_GetResourceId(name, directory));
}


// ----------------------------------------------------------------------------
// Res_LoadResource
// ----------------------------------------------------------------------------

const uint8_t* Res_LoadResource(const ResourceId res_id, zoneTag_e tag = PU_CACHE);

// Handles the serialization of resource loading.
std::recursive_mutex& Res_LoadMutex();

static inline const uint8_t* Res_LoadResource(const OString& name, zoneTag_e tag = PU_CACHE)
{
	return Res_LoadResource(Res_GetResourceId(name, global_directory_name), tag);
}

static inline const uint8_t* Res_LoadResource(const char* name, zoneTag_e tag = PU_CACHE)
{
	return Res_LoadResource(OString(name), tag);
}

//
// Res_LoadResource
//
// Typed versions that return a pointer to the resource data cast to the
// requested type, in the style of Z_Malloc<T>. Prefer these over casting
// the untyped versions at the call site.
//
template <typename T>
requires std::is_object_v<T>
const T* Res_LoadResource(const ResourceId res_id, zoneTag_e tag = PU_CACHE)
{
	return reinterpret_cast<const T*>(Res_LoadResource(res_id, tag));
}

template <typename T>
requires std::is_object_v<T>
const T* Res_LoadResource(const OString& name, zoneTag_e tag = PU_CACHE)
{
	return Res_LoadResource<T>(Res_GetResourceId(name, global_directory_name), tag);
}

template <typename T>
requires std::is_object_v<T>
const T* Res_LoadResource(const char* name, zoneTag_e tag = PU_CACHE)
{
	return Res_LoadResource<T>(OString(name), tag);
}


// ----------------------------------------------------------------------------
// Res_ReleaseResource
// ----------------------------------------------------------------------------

void Res_ReleaseResource(const ResourceId res_id);

static inline void Res_ReleaseResource(const OString& name)
{
	Res_ReleaseResource(Res_GetResourceId(name, global_directory_name));
}

void Res_ReleaseLevelResources();


// ----------------------------------------------------------------------------
// Res_GetResourceContainerFileName
// ----------------------------------------------------------------------------

const std::string& Res_GetResourceContainerFileName(const ResourceId res_id);

// Resource files are opened in load order with the engine's own file first and
// the IWAD second, so anything past those came from a PWAD.
constexpr size_t RESOURCE_FILE_FIRSTPWAD = 2;

// True when a resource was supplied by a PWAD rather than by the IWAD,
// odamex.wad, or the engine itself.
bool Res_IsResourceFromPWAD(const ResourceId res_id);

// True when a PWAD covers up a resource of the same path from an earlier file,
// as opposed to contributing one the game did not already have.
bool Res_IsResourceReplaced(const ResourcePath& path);


bool Res_CheckMap(const OString& mapname);
bool Res_IsUDMFMap(const OString& mapname);
bool Res_FindHiddenUDMFMap(const OString& mapname, std::string& udmf_file, std::string& map_file);
bool Res_IsMapFromPWAD(const OString& mapname);
ResourceId Res_GetMapResourceId(const OString& lump_name, const OString& mapname);

static inline ResourceId Res_GetMapResourceId(const char* lump_name, const OString& mapname)
{
	return Res_GetMapResourceId(OString(lump_name), mapname);
}
