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
// Resource file identification
//
//-----------------------------------------------------------------------------

#pragma once


#include "m_ostring.h"
#include "m_resfile.h"

struct FileIdentifier
{
	OString mIdName;
	std::string mNiceName;
	OString mFilename;
	OCRC32Sum mCRC32Sum;
	OMD5Hash mMd5Sum;
	OString mGroupName;
	bool mIsCommercial;
	bool mIsIWAD;
	bool mIsDeprecated;
	int weight;
};

// [RH] Compare wad header as ints instead of chars
constexpr unsigned IWAD_ID = 'I' | ('W' << 8) | ('A' << 16) | ('D' << 24);
constexpr unsigned PWAD_ID = 'P' | ('W' << 8) | ('A' << 16) | ('D' << 24);

//
// WADFILE I/O related stuff.
//
struct wadinfo_t
{
    // Should be "IWAD" or "PWAD".
    unsigned    identification;
    int         numlumps;
    int         infotableofs;
};


struct filelump_t
{
    int         filepos;
    int         size;
    std::array<char, 8>        name; // denis - todo - string
};


void W_ConfigureGameInfo(const std::string& iwad_filename);
bool W_IsIWAD(const std::string& filename);
bool W_IsIWADDeprecated(const std::string& filename);
bool W_IsIWADShareware(const std::string& filename);

const FileIdentifier* W_GameInfo(const OCRC32Sum& crc32);
const FileIdentifier* W_GameInfo(const OMD5Hash& md5);
bool W_IsKnownIWAD(const OWantFile& file);
bool W_IsIWAD(const OResFile& file);
bool W_IsUnofficialIWAD(const OResFile& file);
bool W_IsFilenameCommercialWAD(const std::string& filename);
bool W_IsFilehashCommercialWAD(const OMD5Hash& fileHash);
bool W_IsFileCommercialWAD(const std::string& filename);
bool W_IsIWADDeprecated(const OResFile& file);
std::vector<OString> W_GetIWADFilenames();
