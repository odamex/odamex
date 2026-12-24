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
//	Integrity checks for downloaded updates.
//
//-----------------------------------------------------------------------------

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

/**
 * @brief A SHA-256 digest, stored as an uppercase hex string.
 *
 * This mirrors OMD5Hash in common/ohash.h but does not derive from OHash:
 * odaupdate is linked by odalaunch, which cannot pull in odacommon.
 */
class OSHA256Hash
{
	std::string m_hash;

  public:
	static bool makeFromHexStr(OSHA256Hash& out, const std::string& hash);

	[[nodiscard]] bool operator==(const OSHA256Hash& other) const
	{
		return m_hash == other.m_hash;
	}
	[[nodiscard]] bool operator!=(const OSHA256Hash& other) const
	{
		return m_hash != other.m_hash;
	}
	[[nodiscard]] const std::string& getHexStr() const { return m_hash; }
	[[nodiscard]] const char* getHexCStr() const { return m_hash.c_str(); }
	[[nodiscard]] bool empty() const { return m_hash.empty(); }

	friend class OSHA256Context;
};

/**
 * @brief Streaming SHA-256, so a digest can be computed as bytes arrive
 *        instead of in a second pass over the finished file.
 *
 * Feed with update(), then read the digest once with final().
 *
 * The context is reusable after reset().
 */
class OSHA256Context
{
  public:
	static constexpr size_t BLOCK_BYTES = 64;
	static constexpr size_t STATE_WORDS = 8;

  private:
	std::array<uint32_t, STATE_WORDS> m_state{};
	uint64_t m_bytes = 0;
	std::array<uint8_t, BLOCK_BYTES> m_block{};
	size_t m_blockLen = 0;

	void compress(const uint8_t* block);

  public:
	OSHA256Context() { reset(); }

	void reset();
	void update(const void* data, size_t len);
	[[nodiscard]] OSHA256Hash final();
};

/**
 * @brief Hash a whole file.
 *
 * @param path Path to read.
 * @return The digest, or an empty hash if the file could not be read.
 */
[[nodiscard]] OSHA256Hash OUpdate_SHA256File(const std::string& path);

/**
 * @brief Verify a detached minisign signature over a manifest.
 * TODO: This may need reworking depending on what I decide
 * to use to validate signatures.
 *
 * @param manifest Manifest bytes, exactly as they were fetched.
 * @param signature Contents of the accompanying .minisig file.
 * @param outError Set to a display-ready reason when verification fails.
 * @return True only if the signature was made by one of the embedded keys.
 */
[[nodiscard]] bool OUpdate_VerifySignature(const std::string& manifest,
                                           const std::string& signature,
                                           std::string& outError);
