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
// Mapping of resource paths to resource IDs
//
//-----------------------------------------------------------------------------

#pragma once

#include <vector>

#include "resources/res_resourceid.h"
#include "resources/res_resourcepath.h"


enum ResourceNamespace
{
	NS_HIDDEN = -1,
	NS_GLOBAL = 0,
	NS_SPRITES,
	NS_FLATS,
	NS_COLORMAPS,
	NS_ACSLIBRARY,
	NS_NEWTEXTURES,
	NS_HIRES,
	NS_VOXELS,

	// These namespaces are only used to mark lumps in special subdirectories
	// so that their contents doesn't interfere with the global namespace.
	// searching for data in these namespaces works differently for lumps coming
	// from Zips or other files.
	NS_SPECIALZIPDIRECTORY,
	NS_SOUNDS,
	NS_PATCHES,
	NS_GRAPHICS,
	NS_MUSIC,
};


struct NamespacedResourceName
{
	OString			name;
	ResourceNamespace	ns{};

	bool operator!=(const NamespacedResourceName& other) const
	{	return name != other.name or ns != other.ns;	}
};


// ----------------------------------------------------------------------------
// hash function for OHashTable class
// ----------------------------------------------------------------------------

template <> struct std::hash<NamespacedResourceName>
{
	size_t operator()(const NamespacedResourceName& namespaced_resource_name) const
	{
		// moves the namespace hash into the high bits, clear of most of the name hash
		constexpr int NAMESPACE_SHIFT = 26;
		const std::hash<int> ns_hashfunc;
		const std::hash<OString> name_hashfunc;
		return (ns_hashfunc(1 + namespaced_resource_name.ns) << NAMESPACE_SHIFT)
		       ^ name_hashfunc(namespaced_resource_name.name);
	}
};


// ============================================================================
//
// ResourceNameTranslator
//
// Provides translation from ResourcePaths to ResourceIds
//
// ============================================================================

class ResourceNameTranslator
{
public:
	ResourceNameTranslator();
	virtual ~ResourceNameTranslator() = default;

	virtual void clear()
	{
		mResourceIdLookup.clear();
		mNamespacedResourceIdLookup.clear();
		mResourceIdByPathLookup.clear();
	}

	virtual void addTranslation(const ResourcePath& path, const ResourceId res_id);

	[[nodiscard]] virtual ResourceId translate(const ResourcePath& path) const;

	[[nodiscard]] virtual ResourceId translate(const OString& resource_name, ResourceNamespace ns, bool exact_ns_match) const;

	[[nodiscard]] virtual ResourceIdList getAllTranslations(const ResourcePath& path) const;

	[[nodiscard]] virtual bool checkNameVisibility(const ResourcePath& path, const ResourceId res_id) const;

private:
	using ResourceIdLookupTable = OHashTable<OString, ResourceId>;
	ResourceIdLookupTable	mResourceIdLookup;

	using NamespacedResourceIdLookupTable = OHashTable<NamespacedResourceName, ResourceId>;
	NamespacedResourceIdLookupTable	mNamespacedResourceIdLookup;

	using ResourceIdByPathLookupTable = OHashTable<ResourcePath, ResourceIdList>;
	ResourceIdByPathLookupTable		mResourceIdByPathLookup;
};
