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
// Game resource file abstractions
//
//-----------------------------------------------------------------------------

#include "odamex.h"

#include <algorithm>
#include <array>
#include <memory>
#include <utility>
#include <vector>

#include "resources/res_container.h"
#include "m_ptrcast.h"
#include "resources/res_main.h"
#include "resources/res_fileaccessor.h"
#include "resources/res_filelib.h"
#include "resources/res_identifier.h"

#include "cmdlib.h"
#include "i_system.h"
#include "md5.h"

#include "zlib.h"


namespace {

// The smallest WAD worth reading: its header and one directory entry.
constexpr uint32_t MIN_WAD_LENGTH = 28;

//
// Res_NormalizeManifestPath
//
// Transforms a container-local file path into the canonical form used in
// content manifests, so that ZIP entries and filesystem paths describing the
// same file compare equal. Paths are separated by a /, no leading separator,
// uppercase.
//
std::string Res_NormalizeManifestPath(const std::string& path)
{
	std::string normalized(path);
	for (auto& c : normalized)
	{
		if (c == '\\')
			c = ResourcePath::DELIMINATOR;
	}

	const size_t start = normalized.find_first_not_of(ResourcePath::DELIMINATOR);
	if (start == std::string::npos)
		return {};

	return StdStringToUpper(normalized.substr(start));
}


//
// Res_ContentManifestDigest
//
// Computes an MD5 digest over a container's content manifest. The manifest
// is sorted into a canonical order first, so the digest is independent of
// the order entries were discovered in.
//
OMD5Hash Res_ContentManifestDigest(std::vector<ContentManifestEntry>& manifest)
{
	std::ranges::sort(manifest,
	          [](const ContentManifestEntry& a, const ContentManifestEntry& b) {
		          if (a.path != b.path)
			          return a.path < b.path;
		          if (a.crc32 != b.crc32)
			          return a.crc32 < b.crc32;
		          return a.length < b.length;
	          });

	md5_state_t state;
	md5_init(&state);
	for (const auto& entry : manifest)
	{
		// Include the path's NUL terminator as a field separator.
		md5_append(&state, ptr_cast<const md5_byte_t>(entry.path.c_str()),
		           entry.path.length() + 1);
		const std::string data = fmt::sprintf("%u:%s\n", entry.length, entry.crc32);
		md5_append(&state, ptr_cast<const md5_byte_t>(data.data()), data.length());
	}

	std::array<md5_byte_t, 16> digest;
	md5_finish(&state, digest.data());

	std::string hashStr;
	for (const unsigned char byte : digest)
		hashStr += fmt::sprintf("%02X", byte);

	OMD5Hash hash;
	OMD5Hash::makeFromHexStr(hash, hashStr);
	return hash;
}

} // namespace


constexpr const char* udmf_textmap_lump_name = "TEXTMAP";
constexpr const char* udmf_endmap_lump_name = "ENDMAP";


namespace {

//
// Res_IsMapLumpName
//
// Returns true if the given lump name is a name reserved for map lumps.
//
bool Res_IsMapLumpName(const OString& name)
{
	static const OString things_lump_name("THINGS");
	static const OString linedefs_lump_name("LINEDEFS");
	static const OString sidedefs_lump_name("SIDEDEFS");
	static const OString vertexes_lump_name("VERTEXES");
	static const OString segs_lump_name("SEGS");
	static const OString ssectors_lump_name("SSECTORS");
	static const OString nodes_lump_name("NODES");
	static const OString sectors_lump_name("SECTORS");
	static const OString reject_lump_name("REJECT");
	static const OString blockmap_lump_name("BLOCKMAP");
	static const OString behavior_lump_name("BEHAVIOR");

	const OString uname = OStringToUpper(name);

	return uname == things_lump_name or uname == linedefs_lump_name or uname == sidedefs_lump_name or
		uname == vertexes_lump_name or uname == segs_lump_name or uname == ssectors_lump_name or
		uname == nodes_lump_name or uname == sectors_lump_name or uname == reject_lump_name or
		uname == blockmap_lump_name or uname == behavior_lump_name;
}


//
// Res_TransformResourcePath
//
// Modifies a file path from a filesystem directory or an archive to meet
// the criteria used by ResourceManager. This includes normalizing
// path separators & truncating the lump name to 8 upper-case characters.
// Pass truncate_lump_name = false to keep the full-length lump name, used
// for the long-name aliases of files that don't fit in 8 characters.
//
ResourcePath Res_TransformResourcePath(const std::string& path,
                                              bool truncate_lump_name = true)
{
	std::string new_path(path);

	// Replace native filesystem path separator with the in-game path separator
	for (size_t i = 0; i < new_path.length(); i++)
		if (new_path[i] == '/' or new_path[i] == '\\')
			new_path[i] = ResourcePath::DELIMINATOR;

	// Add leading '/'
	if (new_path[0] != ResourcePath::DELIMINATOR)
		new_path = ResourcePath::DELIMINATOR + new_path;

	size_t end_of_directory = new_path.find(ResourcePath::DELIMINATOR, 1);
	if (end_of_directory == std::string::npos)
	{
		// Any files in the root directory should be considered as part of the global directory
		new_path = "/GLOBAL" + new_path;
		end_of_directory = new_path.find(ResourcePath::DELIMINATOR, 1);
	}

	// Transform the filename portion of the path into a well-formed lump name.
	// eg, 8 chars, no filename extension, all caps.
	//
	// Note that the "/SCRIPTS/" directory will need the full filename preserved,
	// including extension and > 8 chars
	if (not new_path.starts_with("/SCRIPTS/"))
	{
		const size_t last_deliminator = new_path.find_last_of(ResourcePath::DELIMINATOR);
		if (last_deliminator != std::string::npos)
		{
			const size_t start_of_lump_name = last_deliminator + 1;

			// Trim the filename extension
			const size_t extension_start = new_path.find_first_of('.', start_of_lump_name);
			if (extension_start != std::string::npos)
				new_path.erase(extension_start);

			// Capitalize the lump name
			std::ranges::transform(new_path, new_path.begin(), toupper);

			// Transform the name: truncate the lump name to 8 chars and move the lump to the first-level directory
			new_path = new_path.substr(0, end_of_directory) + ResourcePath::DELIMINATOR +
			           new_path.substr(start_of_lump_name,
			                           truncate_lump_name ? 8 : std::string::npos);

			// Handle a specific use-case where a sprite lump name should contain a backslash
			// character. See https://zdoom.org/wiki/Using_ZIPs_as_WAD_replacement.
			if (new_path.starts_with("/SPRITES/"))
				for (size_t i = start_of_lump_name; i < new_path.length(); i++)
					if (new_path[i] == '^')
						new_path[i] = '\\';
		}
	}
	return ResourcePath(new_path);
}


//
// Res_LongResourcePath
//
// Builds the full, untruncated resource path for a file from an archive or
// filesystem directory: / separated with a leading separator, uppercased,
// with subdirectories and the filename extension preserved. This is the
// "long name" of the resource, emulating the long file name support of the
// ZDoom family of ports.
//
ResourcePath Res_LongResourcePath(const std::string& path)
{
	std::string new_path(path);

	for (size_t i = 0; i < new_path.length(); i++)
		if (new_path[i] == '/' or new_path[i] == '\\')
			new_path[i] = ResourcePath::DELIMINATOR;

	if (new_path.empty() or new_path[0] != ResourcePath::DELIMINATOR)
		new_path = ResourcePath::DELIMINATOR + new_path;

	return ResourcePath(StdStringToUpper(new_path));
}


//
// Res_PathHasShortLumpName
//
// Returns true if the file name portion of the path fits in a classic
// 8-character lump name once the extension is stripped. Files with longer
// names are recorded under their full path, with their full and truncated
// lump names as aliases.
//
bool Res_PathHasShortLumpName(const std::string& path)
{
	size_t start = path.find_last_of("/\\");
	start = (start == std::string::npos) ? 0 : start + 1;

	size_t end = path.find_first_of('.', start);
	if (end == std::string::npos)
		end = path.length();

	return end - start <= 8;
}

} // namespace


// ============================================================================
//
// SingleLumpResourceContainer class implementation
//
// ============================================================================

//
// SingleLumpResourceContainer::SingleLumpResourceContainer
//
// Use the filename as the name of the lump and attempt to determine which
// directory to insert the lump into.
//
SingleLumpResourceContainer::SingleLumpResourceContainer(std::unique_ptr<FileAccessor> file)
{
	init(std::move(file));
}


//
// SingleLumpResourceContainer::SingleLumpResourceContainer
//
// Use the filename as the name of the lump and attempt to determine which
// directory to insert the lump into.
//
SingleLumpResourceContainer::SingleLumpResourceContainer(const OString& path)
{
	init(std::make_unique<DiskFileAccessor>(path));
}


//
// SingleLumpResourceContainer::~SingleLumpResourceContainer
//
SingleLumpResourceContainer::~SingleLumpResourceContainer() = default;


//
// SingleLumpResourceContainer::init
//
void SingleLumpResourceContainer::init(std::unique_ptr<FileAccessor> file)
{
	mFile = std::move(file);
	mResourceId = ResourceId::INVALID_ID;
}


//
// SingleLumpResourceContainer::getResourceCount
//
uint32_t SingleLumpResourceContainer::getResourceCount() const
{
	return mFile->valid() ? 1 : 0;
}


//
// SingleLumpResourceContainer::addResources
//
void SingleLumpResourceContainer::addResources(ResourceManager* manager)
{
	if (mFile->valid())
	{
		const OString& filename = mFile->getFileName();

		// the filename serves as the lump_name
		std::string base_filename;
		M_ExtractFileBase(filename, base_filename);
		OString lump_name = OStringToUpper(base_filename.c_str(), 8);

		// rename lump_name to DEHACKED if it's a DeHackEd file
		if (Res_IsDehackedFile(filename))
			lump_name = "DEHACKED";

		const ResourcePath path = Res_MakeResourcePath(lump_name, global_directory_name);
		mResourceId = manager->addResource(path, this);
	}
}


//
// SingleLumpResourceContainer::getResourceSize
//
uint32_t SingleLumpResourceContainer::getResourceSize(const ResourceId res_id) const
{
	if (res_id == mResourceId)
		return mFile->size();
	return 0;
}


//
// SingleLumpResourceContainer::loadResource
//
uint32_t SingleLumpResourceContainer::loadResource(uint8_t* data, const ResourceId res_id, uint32_t size) const
{
	size = std::min(size, getResourceSize(res_id));
	if (size > 0)
		return mFile->read(data, size); 
	return 0;
}


// ============================================================================
//
// WadResourceContainer class implementation
//
// ============================================================================

//
// WadResourceContainer::WadResourceContainer
//
// Reads the lump directory from the WAD file and registers all of the lumps
// with the ResourceManager. If the WAD file has an invalid directory, no lumps
// will be registered and getResourceCount() will return 0.
//
WadResourceContainer::WadResourceContainer(const OString& path)
{
	init(std::make_unique<DiskFileAccessor>(path));
}


//
// WadResourceContainer::WadResourceContainer
//
// Reads the lump directory from the WAD file and registers all of the lumps
// with the ResourceManager. If the WAD file has an invalid directory, no lumps
// will be registered and getResourceCount() will return 0.
//
// This constructor uses a FileAccessor, allowing the WAD to be read from
// memory or from disk. The WadResourceContainer owns the FileAccessor.
//
WadResourceContainer::WadResourceContainer(std::unique_ptr<FileAccessor> file)
{
	init(std::move(file));
}


//
// WadResourceContainer::~WadResourceContainer
//
WadResourceContainer::~WadResourceContainer() = default;


//
// WadResourceContainer::init
//
void WadResourceContainer::init(std::unique_ptr<FileAccessor> file)
{
	mFile = std::move(file);

	if (not readWadDirectory())
		mDirectory.clear();

	buildMarkerRecords();
}


//
// WadResourceContainer::readWadDirectory
//
// Reads the directory of a WAD file and returns false if there
// are errors parsing the WAD directory or populates the instance's
// ContainerDirectory if successful.
//
bool WadResourceContainer::readWadDirectory()
{
	// The layout for a WAD header is:
	//    uint32_t magic (IWAD/PWAD)
	//    int32_t  wad_lump_count
	//    int32_t  wad_table_offset
	const uint32_t wad_header_length = 4 + 4 + 4;

	// The layout for a lump entry is:
	//    int32_t offset
	//    int32_t length
	//    char    name[8]
	const uint32_t wad_lump_record_length = 4 + 4 + 8;

	std::array<uint8_t, wad_header_length> header;
	if (mFile->read(header.data(), wad_header_length) != wad_header_length)
		return false;

	if (not Res_ValidateWadData(header.data(), 4))
		return false;

	const int32_t wad_lump_count = LELONG(read_unaligned<int32_t>(header.data() + 4));
	const uint32_t wad_table_length = wad_lump_count * wad_lump_record_length;
	if (wad_lump_count < 1)
		return false;

	const int32_t wad_table_offset = LELONG(read_unaligned<int32_t>(header.data() + 8));
	if (std::cmp_less(wad_table_offset, wad_header_length) or wad_table_length + wad_table_offset > mFile->size())
		return false;

	// read the WAD lump directory
	std::vector<uint8_t> wad_directory(wad_table_length);

	mFile->seek(wad_table_offset);

	if (mFile->read(wad_directory.data(), wad_table_length) == wad_table_length)
	{
		mDirectory.reserve(wad_lump_count);

		const uint8_t* ptr = wad_directory.data();
		for (uint32_t wad_lump_num = 0; std::cmp_less(wad_lump_num, wad_lump_count); wad_lump_num++, ptr += wad_lump_record_length)
		{
			WadDirectoryEntry entry;
			entry.offset = LELONG(read_unaligned<int32_t>(ptr + 0));
			entry.length = LELONG(read_unaligned<int32_t>(ptr + 4));
			entry.path = OStringToUpper(ptr_cast<const char>(ptr + 8), 8);
			mDirectory.addEntry(entry);
		}

		return true;
	}

	return false;
}


//
// WadResourceContainer::buildMarkerRecords
//
void WadResourceContainer::buildMarkerRecords()
{
	OString last_marker_prefix;
	LumpId last_lump_id = ContainerDirectory<WadDirectoryEntry>::INVALID_LUMP_ID;

	for (const auto& waddir : mDirectory)
	{
		const WadDirectoryEntry& entry = waddir;
		if (isMarker(entry.path))
		{
			const OString current_marker_prefix(getMarkerPrefix(entry.path));
			const LumpId current_lump_id = mDirectory.getLumpId(&waddir);

			// TODO: attempt to repair broken WADs that have missing markers

			if (getMarkerType(entry.path) == END_MARKER)
			{
				mMarkers[current_marker_prefix] = MarkerRange{.start = last_lump_id, .end = current_lump_id};
			}
			last_marker_prefix = current_marker_prefix;
			last_lump_id = current_lump_id;
		}
	}
}


//
// WadResourceContainer::assignPathBasedOnMarkers
//
// Determines which markers a lump is between (if any) and assigns a
// path for the resource.
//
const ResourcePath& WadResourceContainer::assignPathBasedOnMarkers(LumpId lump_id) const
{
	for (const auto& marker : mMarkers)
	{
		const MarkerRange& range = marker.second;
		if (lump_id > range.start and lump_id < range.end)
		{
			const OString& prefix = marker.first;
			if (prefix == "F" or prefix == "FF")
				return flats_directory_name;
			if (prefix == "S" or prefix == "SS")
				return sprites_directory_name;
			if (prefix == "P" or prefix == "PP")
				return patches_directory_name;
			if (prefix == "C")
				return colormaps_directory_name;
			if (prefix == "TX")
				return textures_directory_name;
			if (prefix == "HI")
				return hires_directory_name;
			if (prefix == "VX")
				return voxels_directory_name;
		}
	}
	return global_directory_name;
}


//
// WadResourceContaer::isLumpMapMarker
//
// Returns true if the given lump is a map marker.
//
// The logic is as follows:
//   if the next lump has a map lump name (like SSECTORS or THINGS)
//   and the current lump does not have a map lump name, the
//   current lump is a map marker.
//
bool WadResourceContainer::isLumpMapMarker(LumpId lump_id) const
{
	if (mDirectory.validate(lump_id) and Res_IsMapLumpName(mDirectory.getEntry(lump_id)->path))
		return false;

	const LumpId next_lump_id = lump_id + 1;
	if (mDirectory.validate(next_lump_id))
		return Res_IsMapLumpName(mDirectory.getEntry(next_lump_id)->path);

	return false;
}


//
// WadResourceContainer::isLumpUDMFMapMarker
//
// Returns true if the given lump is the marker of a UDMF map, which is
// followed by a TEXTMAP lump. Its lumps run up to an ENDMAP lump.
//
bool WadResourceContainer::isLumpUDMFMapMarker(LumpId lump_id) const
{
	const LumpId next_lump_id = lump_id + 1;
	if (mDirectory.validate(lump_id) and mDirectory.validate(next_lump_id))
		return OStringToUpper(mDirectory.getEntry(next_lump_id)->path) == udmf_textmap_lump_name;

	return false;
}


//
// WadResourceContainer::getResourceCount
//
// Returns the number of lumps in the WAD file or returns 0 if
// the WAD file is invalid.
//
uint32_t WadResourceContainer::getResourceCount() const
{
	return mDirectory.size();
}


//
// WadResourceContainer::addResources
//
void WadResourceContainer::addResources(ResourceManager* manager)
{
	OString map_name;
	OString udmf_map_name;

	for (auto it = mDirectory.begin(); it != mDirectory.end(); ++it)
	{
		const WadDirectoryEntry& entry = *it;
		const LumpId lump_id = mDirectory.getLumpId(it);

		ResourcePath base_path = global_directory_name;

		// check that the lump doesn't extend past the end of the file
		if (entry.offset + entry.length <= mFile->size())
		{
			// A UDMF map's lumps, from its marker to ENDMAP, go into its own
			// directory away from the maps that can be loaded.
			if (udmf_map_name.empty() and isLumpUDMFMapMarker(lump_id))
			{
				udmf_map_name = entry.path;
				map_name.clear();
			}

			if (not udmf_map_name.empty())
			{
				base_path = Res_MakeResourcePath(udmf_map_name, udmf_maps_directory_name);
				if (OStringToUpper(entry.path) == udmf_endmap_lump_name)
					udmf_map_name.clear();
			}
			else
			{
				// [SL] Determine if this is a map marker (by checking if a map-related lump such as
				// SEGS follows this one). If so, move all of the subsequent map lumps into
				// this map's directory
				const bool is_map_marker = isLumpMapMarker(lump_id);
				const bool is_map_lump = Res_IsMapLumpName(entry.path);

				if (is_map_marker)
					map_name = entry.path;
				else if (not is_map_lump)
					map_name.clear();

				// add the lump to the appropriate namespace
				if (not map_name.empty())
					base_path = Res_MakeResourcePath(map_name, maps_directory_name);
				else
					base_path = assignPathBasedOnMarkers(lump_id);
			}

			if (base_path == global_directory_name)
			{
				// Examine the lump to identify its type
				std::vector<uint8_t> data(entry.length);
				mFile->seek(entry.offset);
				if (mFile->read(data.data(), entry.length) == entry.length)
				{
					base_path = WadResourceIdentifier::identifyByContents(ResourcePath(entry.path), data.data(), entry.length);
				}
			}
			
			const ResourcePath full_path = base_path + ResourcePath(entry.path);
			const ResourceId res_id = manager->addResource(full_path, this);
			mLumpIdLookup.insert(std::make_pair(res_id, lump_id));
		}
	}
}


//
// WadResourceContainer::getResourceSize
//
uint32_t WadResourceContainer::getResourceSize(const ResourceId res_id) const
{
	const LumpId lump_id = getLumpId(res_id);
	if (mDirectory.validate(lump_id))
		return mDirectory.getEntry(lump_id)->length;
	return 0;
}


//
// WadResourceContainer::loadResource
//
uint32_t WadResourceContainer::loadResource(uint8_t* data, const ResourceId res_id, uint32_t size) const
{
	const LumpId lump_id = getLumpId(res_id);
	if (mDirectory.validate(lump_id))
	{
		const WadDirectoryEntry* entry = mDirectory.getEntry(lump_id);
		size = std::min(size, entry->length);
		if (size > 0)
		{
			mFile->seek(entry->offset);
			return mFile->read(data, size); 
		}
	}
	return 0;
}


// ============================================================================
//
// SingleMapWadResourceContainer class implementation
//
// ============================================================================


//
// SignleMapWadResourceContainer::SingleMapWadResourceContainer
//
// Reads the lump directory from the WAD file and registers all of the lumps
// with the ResourceManager. If the WAD file has an invalid directory, no lumps
// will be registered and getResourceCount() will return 0.
//
SingleMapWadResourceContainer::SingleMapWadResourceContainer(const OString& path) :
		WadResourceContainer(path)
{ }


//
// SingleMapWadResourceContainer::SingleMapWadResourceContainer
//
// Reads the lump directory from the WAD file and registers all of the lumps
// with the ResourceManager. If the WAD file has an invalid directory, no lumps
// will be registered and getResourceCount() will return 0.
//
// This constructor uses a FileAccessor, allowing the WAD to be read from
// memory or from disk. The WadResourceContainer owns the FileAccessor.
//
SingleMapWadResourceContainer::SingleMapWadResourceContainer(std::unique_ptr<FileAccessor> file) :
		WadResourceContainer(std::move(file))
{ }


//
// SingleMapWadResourceContainer::addResources
//
void SingleMapWadResourceContainer::addResources(ResourceManager* manager)
{
	const ResourcePath base_path = Res_TransformResourcePath(mFile->getFileName());

	// A UDMF map can't be loaded yet, so its lumps are kept apart from the
	// maps directory, up to and including ENDMAP.
	if (isLumpUDMFMapMarker(0))
	{
		const OString& map_name = base_path.last();
		const ResourcePath udmf_path = Res_MakeResourcePath(map_name, udmf_maps_directory_name);

		for (auto it = mDirectory.begin(); it != mDirectory.end(); ++it)
		{
			const WadDirectoryEntry& entry = *it;
			const LumpId lump_id = mDirectory.getLumpId(it);

			const ResourcePath full_path = udmf_path + ResourcePath(lump_id == 0 ? map_name : entry.path);
			const ResourceId res_id = manager->addResource(full_path, this);
			mLumpIdLookup.insert(std::make_pair(res_id, lump_id));

			if (OStringToUpper(entry.path) == udmf_endmap_lump_name)
				return;
		}
		return;
	}

	for (auto it = mDirectory.begin(); it != mDirectory.end(); ++it)
	{
		const WadDirectoryEntry& entry = *it;
		const LumpId lump_id = mDirectory.getLumpId(it);

		if (lump_id == 0)
		{
			if (not isLumpMapMarker(lump_id))
				return;
			const ResourcePath full_path = base_path + ResourcePath(base_path.last());
			const ResourceId res_id = manager->addResource(full_path, this);
			mLumpIdLookup.insert(std::make_pair(res_id, lump_id));
		}
		else
		{
			if (not Res_IsMapLumpName(entry.path))
				return;
			const ResourcePath full_path = base_path + ResourcePath(entry.path);
			const ResourceId res_id = manager->addResource(full_path, this);
			mLumpIdLookup.insert(std::make_pair(res_id, lump_id));
		}
	}
}


// ============================================================================
//
// DirectoryResourceContainer class implementation
//
// ============================================================================

bool compare_filesystem_directory_entries(const FileSystemDirectoryEntry& entry1, const FileSystemDirectoryEntry& entry2)
{
	return entry1.path < entry2.path;
}

//
// DirectoryResourceContainer::DirectoryResourceContainer
//
//
DirectoryResourceContainer::DirectoryResourceContainer(const OString& path) :
		mPath(),
		mDirectory(256),
		mLumpIdLookup(256)
{
	// trim trailing path separators from the path
	size_t len = path.length();
	while (len != 0 and path[len - 1] == PATHSEPCHAR)
		--len;
	mPath = path.substr(0, len);

	addEntries();
}


//
// DirectoryResourceContainer::~DirectoryResourceContainer
//
DirectoryResourceContainer::~DirectoryResourceContainer() = default;


//
// DirectoryResourceContainer::getResourceCount
//
// Returns the number of lumps in the WAD file or returns 0 if
// the WAD file is invalid.
//
uint32_t DirectoryResourceContainer::getResourceCount() const
{
	return mDirectory.size();
}


//
// DirectoryResourceContainer::addResources
//
void DirectoryResourceContainer::addResources(ResourceManager* manager)
{
	for (const auto& entry : mDirectory)
	{
		if (isEmbeddedWadFile(entry))
		{
			// Add the WAD as a separate container
			const std::string full_path = std::string(mPath) + std::string(entry.path);
			manager->addResourceContainer(
			    std::make_unique<WadResourceContainer>(std::make_unique<DiskFileAccessor>(OString(full_path))),
			    this, global_directory_name, entry.path);
		}
		else if (isEmbeddedSingleMapWadFile(entry))
		{
			// A WAD in the maps/ directory contains a single map named
			// after the WAD file, add it as a separate container.
			const std::string full_path = std::string(mPath) + std::string(entry.path);
			manager->addResourceContainer(
			    std::make_unique<SingleMapWadResourceContainer>(
			        std::make_unique<DiskFileAccessor>(OString(full_path))),
			    this, global_directory_name, entry.path);
		}
		else if (not Res_PathHasShortLumpName(std::string(entry.path)))
		{
			// The file name does not fit in a classic 8-character lump name.
			// It is addressable by its full path, by its untruncated lump
			// name, and -- as in the ZDoom family, where a map's 8-character
			// sidedef names reach files like textures/longname.png -- by its
			// lump name truncated to 8 characters.
			const ResourceId res_id =
			    manager->addResource(Res_LongResourcePath(std::string(entry.path)), this);
			const LumpId lump_id = mDirectory.getLumpId(entry.path);
			mLumpIdLookup.insert(std::make_pair(res_id, lump_id));

			manager->addResourceAlias(Res_TransformResourcePath(std::string(entry.path)), res_id);
			manager->addResourceAlias(
			    Res_TransformResourcePath(std::string(entry.path), false), res_id);
		}
		else
		{
			// Transform the file path to fit with ResourceManager semantics
			ResourcePath resource_path = Res_TransformResourcePath(entry.path);

			// Use patch rules for global level resources
			// aka last one wins
			if (resource_path.first() == "GLOBAL" and resource_path.size() == 2 and entry.length > 0)
			{
				const std::string full_path = std::string(mPath) + std::string(entry.path);
				const OString full_path_os(full_path);
				const DiskFileAccessor file_accessor(full_path_os);
				std::vector<uint8_t> data(entry.length);
				if (file_accessor.read(data.data(), entry.length) == entry.length)
				{
					const ResourcePath& identified_path =
					    WadResourceIdentifier::identifyByContents(resource_path, data.data(), entry.length);
					if (not (identified_path == global_directory_name))
						resource_path = identified_path + ResourcePath(resource_path.last());
				}
			}

			const ResourceId res_id = manager->addResource(resource_path, this);
			const LumpId lump_id = mDirectory.getLumpId(entry.path);
			mLumpIdLookup.insert(std::make_pair(res_id, lump_id));

			// Also make the resource addressable by its full path.
			manager->addResourceAlias(Res_LongResourcePath(std::string(entry.path)), res_id);
		}
	}
}


//
// DirectoryResourceContainer::isEmbeddedWadFile
//
bool DirectoryResourceContainer::isEmbeddedWadFile(const FileSystemDirectoryEntry& entry)
{
	std::string ext;
	M_ExtractFileExtension(entry.path, ext);
	if (iequals(ext, ".WAD"))
	{
		// will not consider any lump less than 28 in size
		// (valid wad header, plus at least one lump in the directory)
		if (entry.length < MIN_WAD_LENGTH)
			return false;

		// only allow embedded WAD files in the root directory
		const size_t last_path_separator = entry.path.find_last_of(ResourcePath::DELIMINATOR);
		if (last_path_separator != 0 and last_path_separator != std::string::npos)
			return false;

		return true;
	}

	return false;
}


//
// DirectoryResourceContainer::isEmbeddedSingleMapWadFile
//
// Returns true for a WAD file in the maps/ directory, which by convention
// contains a single map whose name is the WAD's base filename.
//
bool DirectoryResourceContainer::isEmbeddedSingleMapWadFile(const FileSystemDirectoryEntry& entry)
{
	std::string ext;
	M_ExtractFileExtension(entry.path, ext);
	if (iequals(ext, ".WAD"))
	{
		// will not consider any lump less than 28 in size
		// (valid wad header, plus at least one lump in the directory)
		if (entry.length < MIN_WAD_LENGTH)
			return false;

		const ResourcePath path = Res_TransformResourcePath(entry.path);
		return path.first() == "MAPS" and path.size() == 2;
	}

	return false;
}


//
// DirectoryResourceContainer::getResourceSize
//
uint32_t DirectoryResourceContainer::getResourceSize(const ResourceId res_id) const
{
	const LumpId lump_id = getLumpId(res_id);
	if (mDirectory.validate(lump_id))
		return mDirectory.getEntry(lump_id)->length;
	return 0;
}


//
// DirectoryResourceContainer::loadResource
//
uint32_t DirectoryResourceContainer::loadResource(uint8_t* data, const ResourceId res_id, uint32_t size) const
{
	const LumpId lump_id = getLumpId(res_id);
	if (mDirectory.validate(lump_id))
	{
		size = std::min(size, getResourceSize(res_id));
		if (size > 0)
		{
			const FileSystemDirectoryEntry* entry = mDirectory.getEntry(lump_id);
			const std::string full_path = std::string(mPath) + std::string(entry->path);
			const OString full_path_os(full_path);
			const DiskFileAccessor file_accessor(full_path_os);
			return file_accessor.read(data, size);
		}
	}
	return 0;
}


//
// DirectoryResourceContainer::readEntries
//
void DirectoryResourceContainer::addEntries()
{
	std::vector<FileSystemDirectoryEntry> tmp_entries;

	const std::vector<std::string> files = M_ListDirectoryContents(mPath, 16);
	for (const auto& file : files)
	{
		tmp_entries.emplace_back();
		FileSystemDirectoryEntry& entry = tmp_entries.back();
		entry.path = file.substr(mPath.length());
		entry.length = M_FileLength(file);
	}

	// sort the directory entries by filename
	std::ranges::sort(tmp_entries, compare_filesystem_directory_entries);

	// add the directory entries to this container
	for (const auto& entry: tmp_entries)
		mDirectory.addEntry(entry);
}


//
// DirectoryResourceContainer::getContentDigest
//
// Builds a content manifest by CRC32-hashing every file in the directory
// tree and digests it. The result is cached, since computing it costs one
// full read of the directory's contents.
//
OMD5Hash DirectoryResourceContainer::getContentDigest() const
{
	if (mContentDigest.empty() and mDirectory.size() > 0)
	{
		std::vector<ContentManifestEntry> manifest;
		manifest.reserve(mDirectory.size());

		for (const auto& entry : mDirectory)
		{
			const std::string full_path = std::string(mPath) + std::string(entry.path);

			const OCRC32Sum crc = Res_CRC32(full_path);
			if (crc.empty())
			{
				// A file vanished or is unreadable; a partial digest would
				// misrepresent the content, so produce none at all.
				return {};
			}

			ContentManifestEntry manifest_entry;
			manifest_entry.path = Res_NormalizeManifestPath(std::string(entry.path));
			manifest_entry.length = entry.length;
			manifest_entry.crc32 = crc.getHexStr();
			manifest.push_back(manifest_entry);
		}

		mContentDigest = Res_ContentManifestDigest(manifest);
	}
	return mContentDigest;
}


// ============================================================================
//
// ZipResourceContainer class implementation
//
// ============================================================================

bool compare_zip_directory_entries(const ZipDirectoryEntry& entry1, const ZipDirectoryEntry& entry2)
{
	return entry1.path < entry2.path;
}


//
// ZipResourceContainer::ZipResourceContainer
//
ZipResourceContainer::ZipResourceContainer(const OString& path)
{
	init(std::make_unique<DiskFileAccessor>(path));
}


//
// ZipResourceContainer::ZipResourceContainer
//
ZipResourceContainer::ZipResourceContainer(std::unique_ptr<FileAccessor> file)
{
	init(std::move(file));
}


//
// ZipResourceContainer::~ZipResourceContainer
//
ZipResourceContainer::~ZipResourceContainer() = default;


//
// ZipResourceContainer::init
//
void ZipResourceContainer::init(std::unique_ptr<FileAccessor> file)
{
	mFile = std::move(file);

    readCentralDirectory();
}


//
// ZipResourceContainer::findEndOfCentralDirectory
//
// Derived from ZDoom, which derived it from Quake 3 unzip.c, where it is
// named unzlocal_SearchCentralDir and is derived from unzip.c by Gilles 
// Vollant, under the following BSD-style license (which ZDoom does NOT 
// properly preserve in its own code):
//
// unzip.h -- IO for uncompress .zip files using zlib
// Version 0.15 beta, Mar 19th, 1998,
//
// Copyright (C) 1998 Gilles Vollant
//
// I WAIT FEEDBACK at mail info@winimage.com
// Visit also http://www.winimage.com/zLibDll/unzip.htm for evolution
//
// This software is provided 'as-is', without any express or implied
// warranty. In no event will the authors be held liable for any damages
// arising from the use of this software.
// 
// Permission is granted to anyone to use this software for any purpose,
// including commercial applications, and to alter it and redistribute it
// freely, subject to the following restrictions:
// 
// 1. The origin of this software must not be misrepresented; you must not
//    claim that you wrote the original software. If you use this software
//    in a product, an acknowledgment in the product documentation would be
//    appreciated but is not required.
// 2. Altered source versions must be plainly marked as such, and must not be
//    misrepresented as being the original software.
// 3. This notice may not be removed or altered from any source distribution.
//
size_t ZipResourceContainer::findEndOfCentralDirectory() const
{
	const uint32_t BUFREADCOMMENT = 0x400;
	std::array<uint8_t, BUFREADCOMMENT + 4> buf;
	size_t position_found = 0;
	const size_t file_size = mFile->size();
	const size_t max_back = std::min<uint32_t>(0xFFFF, file_size);
	size_t back_read = 4;

	mFile->seek(0);

	while (back_read < max_back)
	{
		if (back_read + BUFREADCOMMENT > max_back)
			back_read = max_back;
		else
			back_read += BUFREADCOMMENT;

		const size_t read_position = file_size - back_read;
		const size_t read_size = std::min<size_t>(BUFREADCOMMENT + 4, file_size - read_position);

		if (not mFile->seek(read_position))
			break;

		if (mFile->read(buf.data(), read_size) != read_size)
			break;

		for (size_t i = read_size - 3; (i--) > 0; )
		{
			if (memcmp(buf.data() + i, "PK\x05\x06", 4) == 0)
			{
				position_found = read_position + i;
				break;
			}
		}

		if (position_found != 0)
			break;
	}

	return position_found;
}


//
// ZipResourceContainer::readCentralDirectory
//
// Read the end-of-central-directory data structure, which indicates where
// the central directory starts and how many entries it contains.
//
bool ZipResourceContainer::readCentralDirectory()
{
    // Locate the central directory
    const size_t central_dir_end = findEndOfCentralDirectory();
    if (central_dir_end == 0)
		return false; 

	std::vector<uint8_t> storage(ZIP_END_OF_DIR_SIZE);
	uint8_t* const buffer = storage.data();

    // Read the central directory contents
	if (not mFile->seek(central_dir_end) or mFile->read(buffer, ZIP_END_OF_DIR_SIZE) != ZIP_END_OF_DIR_SIZE)
		return false;

	const uint16_t disk_num = LESHORT(read_unaligned<uint16_t>(buffer + 4));
	const uint16_t central_directory_disk_num = LESHORT(read_unaligned<uint16_t>(buffer + 6));
	const uint16_t num_entries_on_disk = LESHORT(read_unaligned<uint16_t>(buffer + 8));
	const uint16_t num_entries_total = LESHORT(read_unaligned<uint16_t>(buffer + 10));
	const uint32_t dir_size = LELONG(read_unaligned<uint32_t>(buffer + 12));
	const uint32_t dir_offset = LELONG(read_unaligned<uint32_t>(buffer + 16));

    // Basic sanity checks
    // Multi-disk zips aren't supported
	if (num_entries_on_disk != num_entries_total or disk_num != 0 or central_directory_disk_num != 0)
        return false;

	addDirectoryEntries(dir_offset, dir_size, num_entries_total);

    return true;
}


//
// ZipResourceContainer::addEntries
//
// Reads the entries in the central directory and addes them to ResourceManager.
//
void ZipResourceContainer::addDirectoryEntries(uint32_t offset, uint32_t length, uint16_t num_entries)
{
	static const uint32_t ZF_ENCRYPTED = 0x01;

	std::vector<ZipDirectoryEntry> tmp_entries;
	tmp_entries.reserve(num_entries);
	mDirectory.reserve(num_entries);

	std::vector<uint8_t> storage(length);
	uint8_t* const buffer = storage.data();
	if (not mFile->seek(offset) or mFile->read(buffer, length) != length)
		return;

	const uint8_t* ptr = buffer;
	for (uint16_t i = 0; i < num_entries; i++)
	{
		if (ptr + ZIP_CENTRAL_DIR_SIZE - buffer > length)
			break;

		// check for valid entry header
		if (memcmp(ptr + 0, "PK\x01\x02", 4) != 0)
			break;

		const uint16_t flags = LESHORT(read_unaligned<uint16_t>(ptr + 8));
		const uint16_t method = LESHORT(read_unaligned<uint16_t>(ptr + 10));
		const uint32_t crc32 = LELONG(read_unaligned<uint32_t>(ptr + 16));
		const uint32_t compressed_length = LELONG(read_unaligned<uint32_t>(ptr + 20));
		const uint32_t uncompressed_length = LELONG(read_unaligned<uint32_t>(ptr + 24));
		const uint16_t name_length = LESHORT(read_unaligned<uint16_t>(ptr + 28));
		const uint16_t extra_length = LESHORT(read_unaligned<uint16_t>(ptr + 30));
		const uint16_t comment_length = LESHORT(read_unaligned<uint16_t>(ptr + 32));
		const uint32_t local_offset = LELONG(read_unaligned<uint32_t>(ptr + 42));
	
		if (ptr + ZIP_CENTRAL_DIR_SIZE + name_length - buffer > length)
			break;

		std::string name(ptr_cast<const char>(ptr + ZIP_CENTRAL_DIR_SIZE + 0), name_length);

		// Convert path separators to '/'
		for (size_t j = 0; j < name.length(); j++)
			if (name[j] == '\\' or name[j] == '/')
				name[j] = ResourcePath::DELIMINATOR;

		ptr += ZIP_CENTRAL_DIR_SIZE + name_length + extra_length + comment_length;

		// skip directories
		if (name[name_length - 1] == ResourcePath::DELIMINATOR and uncompressed_length == 0)
			continue;

		// Record every file entry in the content manifest, even ones the
		// loader skips below - the manifest describes the archive's content.
		ContentManifestEntry manifest_entry;
		manifest_entry.path = Res_NormalizeManifestPath(name);
		manifest_entry.length = uncompressed_length;
		manifest_entry.crc32 = fmt::sprintf("%08X", crc32);
		mManifest.push_back(manifest_entry);

		// skip unsupported compression methods
		if (method != METHOD_DEFLATE and method != METHOD_STORED)
			continue;

		// skip encrypted entries
		if (flags & ZF_ENCRYPTED)
			continue;

		ZipDirectoryEntry entry;
		entry.path = name;
		entry.length = uncompressed_length;
		entry.compression_method = method;
		entry.compressed_length = compressed_length;
		entry.local_offset = local_offset;

		tmp_entries.push_back(entry);
	}

	// sort the central directory entries by filename
	std::ranges::sort(tmp_entries, compare_zip_directory_entries);

	for (const ZipDirectoryEntry& entry : tmp_entries)
		mDirectory.addEntry(entry);
}


//
// ZipResourceContainer::getContentDigest
//
// Digests the content manifest recorded while parsing the central
// directory. The ZIP format already stores the CRC32 of each entry's
// uncompressed data, and we simply reuse this for ZIP archive WADs.
//
OMD5Hash ZipResourceContainer::getContentDigest() const
{
	if (mContentDigest.empty() and not mManifest.empty())
	{
		std::vector<ContentManifestEntry> manifest(mManifest);
		mContentDigest = Res_ContentManifestDigest(manifest);
	}
	return mContentDigest;
}


//
// ZipResourceContainer::calculateEntryOffset
//
// Determines the offset into the zipfile for the start of the
// compressed data for the given entry.
//
uint32_t ZipResourceContainer::calculateEntryOffset(const ZipDirectoryEntry* entry) const
{
    uint32_t offset = INVALID_OFFSET;
    std::array<uint8_t, ZIP_LOCAL_FILE_SIZE> buffer;

    if (mFile->seek(entry->local_offset) and mFile->read(buffer.data(), ZIP_LOCAL_FILE_SIZE) == ZIP_LOCAL_FILE_SIZE and
        memcmp(buffer.data(), "PK\x03\x04", 4) == 0)
    {
        const uint16_t name_length = LESHORT(read_unaligned<uint16_t>(buffer.data() + 26));
        const uint16_t extra_length = LESHORT(read_unaligned<uint16_t>(buffer.data() + 28));
        offset = entry->local_offset + ZIP_LOCAL_FILE_SIZE + name_length + extra_length;
    }

    return offset;
}


//
// ZipResourceContainer::addResources
//
void ZipResourceContainer::addResources(ResourceManager* manager)
{
	for (const auto& entry : mDirectory)
	{
		if (isEmbeddedWadFile(entry))
		{
			// Load the WAD into memory and add it as a separate container,
			// which owns the copy.
			std::vector<uint8_t> data(entry.length);
			loadEntryData(&entry, data.data(), entry.length);

			manager->addResourceContainer(
			    std::make_unique<WadResourceContainer>(
			        std::make_unique<MemoryFileAccessor>(entry.path, std::move(data))),
			    this, global_directory_name, entry.path);
		}
		else if (isEmbeddedSingleMapWadFile(entry))
		{
			// Load the WAD into memory and add it as a separate container,
			// which owns the copy.
			std::vector<uint8_t> data(entry.length);
			loadEntryData(&entry, data.data(), entry.length);

			manager->addResourceContainer(
			    std::make_unique<SingleMapWadResourceContainer>(
			        std::make_unique<MemoryFileAccessor>(entry.path, std::move(data))),
			    this, global_directory_name, entry.path);
		}
		else if (not Res_PathHasShortLumpName(std::string(entry.path)))
		{
			// The file name does not fit in a classic 8-character lump name.
			// It is addressable by its full path, by its untruncated lump
			// name, and -- as in the ZDoom family, where a map's 8-character
			// sidedef names reach files like textures/longname.png -- by its
			// lump name truncated to 8 characters.
			const ResourceId res_id =
			    manager->addResource(Res_LongResourcePath(std::string(entry.path)), this);
			const LumpId lump_id = mDirectory.getLumpId(entry.path);
			mLumpIdLookup.insert(std::make_pair(res_id, lump_id));

			manager->addResourceAlias(Res_TransformResourcePath(std::string(entry.path)), res_id);
			manager->addResourceAlias(
			    Res_TransformResourcePath(std::string(entry.path), false), res_id);
		}
		else
		{
			ResourcePath resource_path = Res_TransformResourcePath(entry.path);

			if (resource_path.first() == "GLOBAL" and resource_path.size() == 2 and entry.length > 0)
			{
				std::vector<uint8_t> data(entry.length);
				if (loadEntryData(&entry, data.data(), entry.length) == entry.length)
				{
					const ResourcePath& identified_path =
					    WadResourceIdentifier::identifyByContents(resource_path, data.data(), entry.length);
					if (not (identified_path == global_directory_name))
						resource_path = identified_path + ResourcePath(resource_path.last());
				}
			}

			const ResourceId res_id = manager->addResource(resource_path, this);
			const LumpId lump_id = mDirectory.getLumpId(entry.path);
			mLumpIdLookup.insert(std::make_pair(res_id, lump_id));

			// Also make the resource addressable by its full path.
			manager->addResourceAlias(Res_LongResourcePath(std::string(entry.path)), res_id);
		}
	}
}


//
// ZipResourceContainer::isEmbeddedWadFile
//
bool ZipResourceContainer::isEmbeddedWadFile(const ZipDirectoryEntry& entry)
{
	std::string ext;
	M_ExtractFileExtension(entry.path, ext);
	if (iequals(ext, ".WAD"))
	{
		// will not consider any lump less than 28 in size 
		// (valid wad header, plus at least one lump in the directory)
		if (entry.length < MIN_WAD_LENGTH)
			return false;

		// only allow embedded WAD files in the root directory
		const size_t last_path_separator = entry.path.find_last_of(ResourcePath::DELIMINATOR);
		if (last_path_separator != 0 and last_path_separator != std::string::npos)
			return false;

		return true;
	}

	return false;
}


bool ZipResourceContainer::isEmbeddedSingleMapWadFile(const ZipDirectoryEntry& entry)
{
	std::string ext;
	M_ExtractFileExtension(entry.path, ext);
	if (iequals(ext, ".WAD"))
	{
		// will not consider any lump less than 28 in size 
		// (valid wad header, plus at least one lump in the directory)
		if (entry.length < MIN_WAD_LENGTH)
			return false;

		const ResourcePath path = Res_TransformResourcePath(entry.path);
		return path.first() == "MAPS" and path.size() == 2;
	}

	return false;
}


//
// ZipResourceContainer::getResourceCount
//
uint32_t ZipResourceContainer::getResourceCount() const
{
	return mDirectory.size();
}


//
// ZipResourceContainer::getResourceSize
//
uint32_t ZipResourceContainer::getResourceSize(const ResourceId res_id) const
{
	const LumpId lump_id = getLumpId(res_id);
	if (mDirectory.validate(lump_id))
		return mDirectory.getEntry(lump_id)->length;
	return 0;
}


//
// ZipResourceContainer::loadResource
//
uint32_t ZipResourceContainer::loadResource(uint8_t* data, const ResourceId res_id, uint32_t size) const
{
	const LumpId lump_id = getLumpId(res_id);
	if (mDirectory.validate(lump_id))
	{
		const ZipDirectoryEntry* entry = mDirectory.getEntry(lump_id);
		size = std::min(size, entry->length);
		if (size > 0)
			return loadEntryData(entry, data, size);
	}
	return 0;
}


//
// ZipResourceContainer::loadEntryData
//
uint32_t ZipResourceContainer::loadEntryData(const ZipDirectoryEntry* entry, uint8_t* data, uint32_t size) const
{
	const uint32_t offset = calculateEntryOffset(entry);
	if (mFile->seek(offset))
	{
		if (entry->compression_method == METHOD_STORED)
			return mFile->read(data, size);

		if (entry->compression_method == METHOD_DEFLATE)
		{
			size_t total_bytes_read = 0;
			int status_code;
			z_stream mStream;
			mStream.zalloc = nullptr;
			mStream.zfree  = nullptr;

			status_code = inflateInit2(&mStream, -MAX_WBITS);
			if (status_code != Z_OK)
				I_Error("ZIPDeflateReader: inflateInit2 failed with code {}", status_code); 

			mStream.next_out  = static_cast<Bytef*>(data);
			mStream.avail_out = static_cast<uInt>(size);

			const size_t BUFF_SIZE = 4096;
			std::array<uint8_t, BUFF_SIZE> buf;

			while (mStream.avail_out and not mFile->eof())
			{
				const size_t bytes_read = mFile->read(buf.data(), BUFF_SIZE);
				mStream.next_in  = buf.data();
				mStream.avail_in = bytes_read;
				status_code = inflate(&mStream, Z_SYNC_FLUSH);
				if (status_code != Z_OK and status_code != Z_STREAM_END)
					I_Error("ZIPDeflateReader::read: invalid deflate stream");
				total_bytes_read += bytes_read;
			}

			return total_bytes_read;
		}
	}
	return 0;
}
