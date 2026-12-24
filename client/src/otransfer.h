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

#pragma once

#include "ohash.h"
#include "oupdate_transfer.h"

/**
 * @brief An HTTP transfer of a WAD file.
 *
 * Adds the rules that only apply to WADs: the file must match the MD5 the
 * server asked for, must not turn out to be a renamed commercial IWAD, and
 * falls back to a hash-suffixed name when the destination can't be written.
 */
class OWadTransfer : public OTransfer
{
	OMD5Hash m_expectHash;

  protected:
	bool finish(const OTransferInfo& info, std::string& outError) override;

  public:
	OWadTransfer(OTransferDoneProc done, OTransferErrorProc err) : OTransfer(done, err)
	{
	}

	void setMD5(const OMD5Hash& hash);
};
