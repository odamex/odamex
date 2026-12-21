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
// Resource file locating functions
//
//-----------------------------------------------------------------------------

#include "odamex.h"

#include "resources/res_filelib.h"
#include "m_fileio.h"
#include "md5.h"
#include "cmdlib.h"

#include <string>
#include <vector>
#include <sstream>
#include <fstream>
#include <algorithm>
#include <iomanip>

#ifdef _WIN32
	#include "win32inc.h"
#endif
#include "crc32.h"


// denis - Standard MD5SUM
OMD5Hash Res_MD5(const std::string& filename)
{
	OMD5Hash rvo;

	const int file_chunk_size = 8192;
	const auto fp = uqFile(fopen(filename.c_str(), "rb"));

	if (not fp)
		return rvo;

	md5_state_t state;
	md5_init(&state);

	std::array<unsigned char, file_chunk_size> buf;

	// a short read is the end of the file, or an error
	size_t n = sizeof(buf);
	while (n == sizeof(buf) and not feof(fp.get()) and not ferror(fp.get()))
	{
		n = fread(buf.data(), 1, buf.size(), fp.get());
		if (n > 0)
			md5_append(&state, buf.data(), static_cast<int>(n));
	}

	std::array<md5_byte_t, 16> digest;
	md5_finish(&state, digest.data());

	std::stringstream hashStr;

	for (const unsigned char byte : digest)
		hashStr << std::setw(2) << std::setfill('0') << std::hex << std::uppercase << static_cast<int>(byte);

	OMD5Hash::makeFromHexStr(rvo, hashStr.str());
	return rvo;
}

/**
 * @brief Calculate a CRC32 hash from a file.
 *
 * @param filename Filename of file to hash.
 * @return Output hash, or blank if file could not be found.
 */
OCRC32Sum Res_CRC32(const std::string& filename)
{
	OCRC32Sum rvo;

	const int file_chunk_size = 8192;
	const auto fp = uqFile(fopen(filename.c_str(), "rb"));

	if (not fp)
		return rvo;

	std::array<unsigned char, file_chunk_size> buf;
	uint32_t crc = 0;

	// a short read is the end of the file, or an error
	size_t n = sizeof(buf);
	while (n == sizeof(buf) and not feof(fp.get()) and not ferror(fp.get()))
	{
		n = fread(buf.data(), 1, buf.size(), fp.get());
		if (n > 0)
			crc = crc32_fast(buf.data(), n, crc);
	}

	std::string hashStr;

	hashStr = fmt::sprintf("%08X", crc);

	OCRC32Sum::makeFromHexStr(rvo, hashStr);
	return rvo; // bubble up failure
}

//
// Res_CleanseFilename
//
// Strips a file name of path information and transforms it into uppercase.
//
std::string Res_CleanseFilename(const std::string& filename)
{
	std::string newname(filename);
	FixPathSeparator(newname);

	const size_t slash = newname.find_last_of(PATHSEPCHAR);
	if (slash != std::string::npos)
		newname = newname.substr(slash + 1, newname.length() - slash);

	std::ranges::transform(newname, newname.begin(), toupper);

	return newname;
}


namespace {

//
// Res_AddOneSearchDir
//
// Appends a single directory, honouring the missing-directory policy.
//
void Res_AddOneSearchDir(std::vector<std::string>& search_dirs, std::string dir,
                                missing_dir_policy_t policy)
{
	if (dir.empty())
		return;

	FixPathSeparator(dir);
	M_ExpandHomeDir(dir);
	dir = M_CleanPath(dir);

	if (not M_DirectoryExists(dir))
	{
		if (policy == missing_dir_policy_t::WARN or
		    (policy == missing_dir_policy_t::DEV_WARN and (::developer or ::devparm)))
		{
			PrintFmt(PRINT_WARNING, "{}: search directory \"{}\" not found\n",
			         __FUNCTION__, dir);
		}

		return;
	}

	if (dir[dir.length() - 1] != PATHSEPCHAR)
		dir += PATHSEPCHAR;

	search_dirs.push_back(dir);
}

} // namespace

//
// Res_AddSearchDir
//
void Res_AddSearchDir(std::vector<std::string>& search_dirs, const char* dir,
                      missing_dir_policy_t policy)
{
	if (not dir)
		return;

	Res_AddOneSearchDir(search_dirs, std::string(dir), policy);
}

void Res_AddSearchDir(std::vector<std::string>& search_dirs, std::string dir,
                      missing_dir_policy_t policy)
{
	Res_AddOneSearchDir(search_dirs, std::move(dir), policy);
}

//
// Res_AddSearchDirList
//
// denis - Split a new directory string using the separator and append results to the output
//
void Res_AddSearchDirList(std::vector<std::string>& search_dirs, const char* dirs,
                          missing_dir_policy_t policy)
{
	if (not dirs)
		return;

	Res_AddSearchDirList(search_dirs, std::string(dirs), policy);
}

void Res_AddSearchDirList(std::vector<std::string>& search_dirs, const std::string& dirs,
                          missing_dir_policy_t policy)
{
	if (dirs.empty())
		return;

	std::stringstream ss(dirs);
	std::string segment;

	while (not ss.eof())
	{
		std::getline(ss, segment, SEARCHPATHSEPCHAR);
		Res_AddOneSearchDir(search_dirs, segment, policy);
	}
}


#if defined(_WIN32) && !defined(_XBOX)

typedef struct
{
	HKEY root;
	const char* path;
	const char* value;
} registry_value_t;

static const char* uninstaller_string = "\\uninstl.exe /S ";

// Keys installed by the various CD editions.  These are actually the
// commands to invoke the uninstaller and look like this:
//
// C:\Program Files\Path\uninstl.exe /S C:\Program Files\Path
//
// With some munging we can find where Doom was installed.

// [AM] From the persepctive of a 64-bit executable, 32-bit registry keys are
//      located in a different spot.
#if _WIN64
#define SOFTWARE_KEY "Software\\Wow6432Node"
#else
#define SOFTWARE_KEY "Software"
#endif	// _WIN64

static registry_value_t uninstall_values[] =
{
	// Ultimate Doom, CD version (Depths of Doom trilogy)
	{
		HKEY_LOCAL_MACHINE,
		SOFTWARE_KEY "\\Microsoft\\Windows\\CurrentVersion\\"
			"Uninstall\\Ultimate Doom for Windows 95",
		"UninstallString",
	},

	// Doom II, CD version (Depths of Doom trilogy)
	{
		HKEY_LOCAL_MACHINE,
		SOFTWARE_KEY "\\Microsoft\\Windows\\CurrentVersion\\"
			"Uninstall\\Doom II for Windows 95",
		"UninstallString",
	},

	// Final Doom
	{
		HKEY_LOCAL_MACHINE,
		SOFTWARE_KEY "\\Microsoft\\Windows\\CurrentVersion\\"
			"Uninstall\\Final Doom for Windows 95",
		"UninstallString",
	},

	// Shareware version
	{
		HKEY_LOCAL_MACHINE,
		SOFTWARE_KEY "\\Microsoft\\Windows\\CurrentVersion\\"
			"Uninstall\\Doom Shareware for Windows 95",
		"UninstallString",
	},
};

// Value installed by the Collector's Edition when it is installed
static registry_value_t collectors_edition_value =
{
	HKEY_LOCAL_MACHINE,
	SOFTWARE_KEY "\\Activision\\DOOM Collector's Edition\\v1.0",
	"INSTALLPATH",
};

// Subdirectories of the above install path, where IWADs are installed.
static const char* collectors_edition_subdirs[] =
{
	"Doom2",
	"Final Doom",
	"Ultimate Doom",
};

// Location where Steam is installed
static registry_value_t steam_install_location =
{
	HKEY_LOCAL_MACHINE,
	SOFTWARE_KEY "\\Valve\\Steam",
	"InstallPath",
};

// Subdirs of the steam install directory where IWADs are found
static const char* steam_install_subdirs[] =
{
	"steamapps\\common\\doom 2\\base",
	"steamapps\\common\\Doom 2\\masterbase",
	"steamapps\\common\\final doom\\base",
	"steamapps\\common\\Doom 2\\finaldoombase",
	"steamapps\\common\\ultimate doom\\base",
	"steamapps\\common\\DOOM 3 BFG Edition\\base\\wads",
	"steamapps\\common\\master levels of doom\\master\\wads", //Let Odamex find the Master Levels pwads too
	"steamapps\\common\\ultimate doom\\base\\doom2", //2024 Steam re-release additions here and below
	"steamapps\\common\\ultimate doom\\base\\master\\wads",
	"steamapps\\common\\ultimate doom\\base\\plutonia",
	"steamapps\\common\\ultimate doom\\base\\tnt",
	"steamapps\\common\\ultimate doom\\rerelease",
};

static registry_value_t gog_doom_plus_doom2 =
{
	HKEY_LOCAL_MACHINE,
	SOFTWARE_KEY "\\GOG.com\\Games\\1413291984",
	"path",
};

static registry_value_t gog_doom =
{
	HKEY_LOCAL_MACHINE,
	SOFTWARE_KEY "\\GOG.com\\Games\\1435827232",
	"path",
};

static registry_value_t gog_doom2 =
{
	HKEY_LOCAL_MACHINE,
	SOFTWARE_KEY "\\GOG.com\\Games\\1435848814",
	"path",
};

static registry_value_t gog_final_doom =
{
	HKEY_LOCAL_MACHINE,
	SOFTWARE_KEY "\\GOG.com\\Games\\1435848742",
	"path",
};


static char* GetRegistryString(registry_value_t *reg_val)
{
	char* result = nullptr;
	HKEY key = nullptr;
	DWORD len = 0;
	DWORD valtype = 0;

	// Open the key (directory where the value is stored)
	if (RegOpenKeyEx(reg_val->root, reg_val->path, 0, KEY_READ, &key) != ERROR_SUCCESS)
		return nullptr;

	// Find the type and length of the string, and only accept strings.
	if (RegQueryValueEx(key, reg_val->value, nullptr, &valtype, nullptr, &len) == ERROR_SUCCESS and valtype == REG_SZ)
	{
		// Allocate a buffer for the value and read the value
		result = static_cast<char*>(malloc(len));

		if (RegQueryValueEx(key, reg_val->value, nullptr, &valtype, reinterpret_cast<unsigned char*>(result), &len) != ERROR_SUCCESS)
		{
			free(result);
			result = nullptr;
		}
	}

	RegCloseKey(key);	// Close the key
	return result;
}

#endif	// _WIN32 && !_XBOX


//
// Res_AddPlatformSearchDirs
//
// [AM] Add platform-sepcific search directories
//
void Res_AddPlatformSearchDirs(std::vector<std::string>& search_dirs)
{
#if defined(_WIN32) && !defined(_XBOX)
	#define arrlen(array) (sizeof(array) / sizeof(*array))

	// Doom 95
	{
		for (unsigned int i = 0; i < arrlen(uninstall_values); ++i)
		{
			char* val = GetRegistryString(&uninstall_values[i]);
			if (val == nullptr)
				continue;

			char* unstr = strstr(val, uninstaller_string);
			if (unstr == nullptr)
			{
				free(val);
			}
			else
			{
				char* path = unstr + strlen(uninstaller_string);
				Res_AddSearchDir(search_dirs, path);
			}
		}
	}

	// Doom Collectors Edition
	{
		char* install_path = GetRegistryString(&collectors_edition_value);
		if (install_path != nullptr)
		{
			for (unsigned int i = 0; i < arrlen(collectors_edition_subdirs); ++i)
			{
				char* subpath = static_cast<char*>(malloc(strlen(install_path)
				                             + strlen(collectors_edition_subdirs[i])
				                             + 5));
				sprintf(subpath, "%s\\%s", install_path, collectors_edition_subdirs[i]);
				Res_AddSearchDir(search_dirs, subpath);
				free(subpath);
			}

			free(install_path);
		}
	}

	// Doom on Steam
	{
		char* install_path = GetRegistryString(&steam_install_location);
		if (install_path != nullptr)
		{
			for (size_t i = 0; i < arrlen(steam_install_subdirs); ++i)
			{
				char* subpath = static_cast<char*>(malloc(strlen(install_path)
				                             + strlen(steam_install_subdirs[i]) + 5));
				sprintf(subpath, "%s\\%s", install_path, steam_install_subdirs[i]);
				Res_AddSearchDir(search_dirs, subpath);
				free(subpath);
			}

			free(install_path);
		}
	}

	// Doom on GOG
	{
		char* doom_plus_doom2_path = GetRegistryString(&gog_doom_plus_doom2);

		if (doom_plus_doom2_path != nullptr)
		{
			Res_AddSearchDir(search_dirs, doom_plus_doom2_path);
			free(doom_plus_doom2_path);
		}

		char* doom_path = GetRegistryString(&gog_doom);

		if (doom_path != nullptr)
		{
			Res_AddSearchDir(search_dirs, doom_path);
			free(doom_path);
		}

		char* doom2_path = GetRegistryString(&gog_doom2);

		if (doom2_path != nullptr)
		{
			Res_AddSearchDir(search_dirs, fmt::format("{}\\{}", doom2_path, "doom2"));
			Res_AddSearchDir(search_dirs, fmt::format("{}\\{}", doom2_path, "master\\wads"));
			free(doom2_path);
		}

		char* final_doom_path = GetRegistryString(&gog_final_doom);

		if (final_doom_path != nullptr)
		{
			Res_AddSearchDir(search_dirs, fmt::format("{}\\{}", final_doom_path, "Plutonia"));
			Res_AddSearchDir(search_dirs, fmt::format("{}\\{}", final_doom_path, "TNT"));
			free(final_doom_path);
		}
	}

	// DOS Doom via DEICE
	Res_AddSearchDir(search_dirs, "\\doom2");    // Doom II
	Res_AddSearchDir(search_dirs, "\\plutonia"); // Final Doom
	Res_AddSearchDir(search_dirs, "\\tnt");
	Res_AddSearchDir(search_dirs, "\\doom_se");  // Ultimate Doom
	Res_AddSearchDir(search_dirs, "\\doom");     // Shareware / Registered Doom
	Res_AddSearchDir(search_dirs, "\\dooms");    // Shareware versions
	Res_AddSearchDir(search_dirs, "\\doomsw");
#endif	// _WIN32 && !_XBOX

#ifdef UNIX
	#if defined(INSTALL_PREFIX) && defined(INSTALL_DATADIR)
	Res_AddSearchDir(search_dirs, INSTALL_PREFIX "/" INSTALL_DATADIR "/odamex",
	                 missing_dir_policy_t::DEV_WARN);
	Res_AddSearchDir(search_dirs, INSTALL_PREFIX "/" INSTALL_DATADIR "/games/odamex",
	                 missing_dir_policy_t::DEV_WARN);
	#endif
	// Search the maintainer-directed data directory for WADs
	#ifdef ODAMEX_INSTALL_DATADIR
	Res_AddSearchDir(search_dirs, ODAMEX_INSTALL_DATADIR, missing_dir_policy_t::DEV_WARN);
	#endif

	Res_AddSearchDir(search_dirs, "/usr/share/doom", missing_dir_policy_t::DEV_WARN);
	Res_AddSearchDir(search_dirs, "/usr/share/games/doom", missing_dir_policy_t::DEV_WARN);
	Res_AddSearchDir(search_dirs, "/usr/local/share/games/doom", missing_dir_policy_t::DEV_WARN);
	Res_AddSearchDir(search_dirs, "/usr/local/share/doom", missing_dir_policy_t::DEV_WARN);
	// Flatpak sandbox default directories
	// (Since you need to pass envvars to a Flatpak)
	Res_AddSearchDir(search_dirs, "/run/host/usr/share/doom", missing_dir_policy_t::DEV_WARN);
	Res_AddSearchDir(search_dirs, "/run/host/usr/share/games/doom",
	                 missing_dir_policy_t::DEV_WARN);
	Res_AddSearchDir(search_dirs, "/run/host/usr/local/share/games/doom",
	                 missing_dir_policy_t::DEV_WARN);
	Res_AddSearchDir(search_dirs, "/run/host/usr/local/share/doom",
	                 missing_dir_policy_t::DEV_WARN);
#endif	// UNIX
}
