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
//	WAD-specific rules layered onto an HTTP transfer.
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include "otransfer.h"

#include "cmdlib.h"
#include "i_system.h"
#include "m_fileio.h"
#include "w_ident.h"
#include "w_wad.h"

// Enough of the hash to tell two same-named WADs apart.
static constexpr size_t HASH_SUFFIX_CHARS = 6;

/**
 * Assert a specific file hash for this file.
 *
 * @param hash Hash string.
 */
void OWadTransfer::setMD5(const OMD5Hash& hash)
{
	m_expectHash = hash;
}

bool OWadTransfer::finish(const OTransferInfo& info, std::string& outError)
{
	(void)info;

	// Verify that the file is what the server wants and is not a renamed
	// commercial WAD.
	const OMD5Hash actualHash = W_MD5(m_filePart);
	if (W_IsFilehashCommercialWAD(actualHash))
	{
		remove(m_filePart.c_str());
		outError = "Accidentally downloaded a commercial WAD - file removed";
		return false;
	}

	if (not m_expectHash.empty() and m_expectHash != actualHash)
	{
		remove(m_filePart.c_str());
		outError = "Downloaded file is not the same as the server's file - file removed";
		return false;
	}

	int ok = rename(m_filePart.c_str(), m_filename.c_str());
	if (ok != 0)
	{
		// See if we can write a file with a partial hash.
		std::string path;
		std::string base;
		std::string ext;
		M_ExtractFilePath(m_filename, path);
		M_ExtractFileBase(m_filename, base);
		M_ExtractFileExtension(m_filename, ext);

		const std::string fallback =
		    fmt::sprintf("%s%s%s.%s%s", path, PATHSEP, base,
		                 actualHash.getHexStr().substr(0, HASH_SUFFIX_CHARS), ext);

		// Try one more time.
		ok = rename(m_filePart.c_str(), fallback.c_str());
		if (ok != 0)
		{
			// Something is seriously wrong with our writable directory.
			m_shouldCheckAgain = false;

			outError = fmt::sprintf("File %s could not be renamed to %s - %s", m_filePart,
			                        m_filename, strerror(errno));
			return false;
		}

		PrintFmt("Saved to fallback location \"{}\".\n", fallback);
	}
	else
	{
		PrintFmt("Saved to location \"{}\".\n", m_filename);
	}

	return true;
}
