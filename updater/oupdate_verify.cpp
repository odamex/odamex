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

#include "oupdate_verify.h"

#include <cstdio>
#include <cstring>
#include <string_view>

// SHA-256 as specified by FIPS 180-4.
//
// SHA256 hashing implementation cribbed from here: https://github.com/System-Glitch/SHA256
// 
// The round count, rotation amounts, byte offsets and padding positions are
// the specification itself, so they are spelled the way the standard spells
// them instead of being renamed.
// NOLINTBEGIN(readability-magic-numbers)

namespace
{

constexpr size_t SHA256_ROUNDS = 64;

// Byte offset of the length field within the final padded block.
constexpr size_t SHA256_LENGTH_POS = 56;

constexpr size_t SHA256_HEX_LENGTH = 64;

constexpr std::string_view HEX_DIGITS = "0123456789ABCDEF";

constexpr std::array<uint32_t, OSHA256Context::STATE_WORDS> SHA256_INIT = {
    0x6a09e667,
		0xbb67ae85,
		0x3c6ef372,
		0xa54ff53a,
    0x510e527f,
		0x9b05688c,
		0x1f83d9ab,
		0x5be0cd19
};

constexpr std::array<uint32_t, SHA256_ROUNDS> SHA256_K = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4,
    0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe,
    0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f,
    0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7,
    0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc,
    0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
    0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116,
    0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
    0xc67178f2
};

inline uint32_t Rotr32(const uint32_t x, const unsigned n)
{
	return (x >> n) | (x << (32 - n));
}

inline bool IsHexDigit(const char ch)
{
	return (ch >= '0' and ch <= '9') or (ch >= 'a' and ch <= 'f') or
	       (ch >= 'A' and ch <= 'F');
}

inline char ToUpperHex(const char ch)
{
	if (ch >= 'a' and ch <= 'f')
		return static_cast<char>(ch - 'a' + 'A');

	return ch;
}

} // namespace

void OSHA256Context::reset()
{
	m_state = SHA256_INIT;
	m_bytes = 0;
	m_blockLen = 0;
	m_block.fill(0);
}

void OSHA256Context::compress(const uint8_t* block)
{
	std::array<uint32_t, SHA256_ROUNDS> w{};

	for (size_t i = 0; i < 16; i++)
	{
		w[i] = (static_cast<uint32_t>(block[(i * 4) + 0]) << 24) |
		       (static_cast<uint32_t>(block[(i * 4) + 1]) << 16) |
		       (static_cast<uint32_t>(block[(i * 4) + 2]) << 8) |
		        static_cast<uint32_t>(block[(i * 4) + 3]);
	}

	for (size_t i = 16; i < SHA256_ROUNDS; i++)
	{
		const uint32_t s0 =
		    Rotr32(w[i - 15], 7) ^ Rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
		const uint32_t s1 =
		    Rotr32(w[i - 2], 17) ^ Rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
		w[i] = w[i - 16] + s0 + w[i - 7] + s1;
	}

	uint32_t a = m_state[0];
	uint32_t b = m_state[1];
	uint32_t c = m_state[2];
	uint32_t d = m_state[3];
	uint32_t e = m_state[4];
	uint32_t f = m_state[5];
	uint32_t g = m_state[6];
	uint32_t h = m_state[7];

	for (size_t i = 0; i < SHA256_ROUNDS; i++)
	{
		const uint32_t S1 = Rotr32(e, 6) ^ Rotr32(e, 11) ^ Rotr32(e, 25);
		const uint32_t ch = (e & f) ^ (~e & g);
		const uint32_t temp1 = h + S1 + ch + SHA256_K[i] + w[i];
		const uint32_t S0 = Rotr32(a, 2) ^ Rotr32(a, 13) ^ Rotr32(a, 22);
		const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
		const uint32_t temp2 = S0 + maj;

		h = g;
		g = f;
		f = e;
		e = d + temp1;
		d = c;
		c = b;
		b = a;
		a = temp1 + temp2;
	}

	m_state[0] += a;
	m_state[1] += b;
	m_state[2] += c;
	m_state[3] += d;
	m_state[4] += e;
	m_state[5] += f;
	m_state[6] += g;
	m_state[7] += h;
}

void OSHA256Context::update(const void* data, size_t len)
{
	const auto* bytes = static_cast<const uint8_t*>(data);
	m_bytes += len;

	// Top off a partially filled block first.
	if (m_blockLen > 0)
	{
		const size_t fill = BLOCK_BYTES - m_blockLen;
		const size_t take = (len < fill) ? len : fill;
		memcpy(m_block.data() + m_blockLen, bytes, take);
		m_blockLen += take;
		bytes += take;
		len -= take;

		if (m_blockLen < BLOCK_BYTES)
			return;

		compress(m_block.data());
		m_blockLen = 0;
	}

	while (len >= BLOCK_BYTES)
	{
		compress(bytes);
		bytes += BLOCK_BYTES;
		len -= BLOCK_BYTES;
	}

	if (len > 0)
	{
		memcpy(m_block.data(), bytes, len);
		m_blockLen = len;
	}
}

OSHA256Hash OSHA256Context::final()
{
	const uint64_t bits = m_bytes * 8;

	// Pad with 0x80, then zeroes, then the 64-bit big-endian bit count.
	const uint8_t padStart = 0x80;
	update(&padStart, 1);

	const uint8_t zero = 0x00;
	while (m_blockLen != SHA256_LENGTH_POS)
		update(&zero, 1);

	std::array<uint8_t, 8> lenBytes{};
	for (size_t i = 0; i < lenBytes.size(); i++)
		lenBytes[i] = static_cast<uint8_t>(bits >> (56 - (i * 8)));
	update(lenBytes.data(), lenBytes.size());

	OSHA256Hash out;
	out.m_hash.reserve(SHA256_HEX_LENGTH);
	for (const uint32_t word : m_state)
	{
		for (int shift = 28; shift >= 0; shift -= 4)
			out.m_hash.push_back(HEX_DIGITS[(word >> shift) & 0xf]);
	}

	return out;
}

// NOLINTEND(readability-magic-numbers)

/**
 * @brief Populate an OSHA256Hash from a 64-character hex string.
 *
 * @param out Hash to populate.
 * @param hash Hex string to populate with.
 * @return True if the hash was populated, otherwise false.
 */
bool OSHA256Hash::makeFromHexStr(OSHA256Hash& out, const std::string& hash)
{
	if (hash.length() != SHA256_HEX_LENGTH)
		return false;

	std::string upper;
	upper.reserve(hash.length());
	for (const char ch : hash)
	{
		if (not IsHexDigit(ch))
			return false;

		upper.push_back(ToUpperHex(ch));
	}

	out.m_hash = upper;
	return true;
}

OSHA256Hash OUpdate_SHA256File(const std::string& path)
{
	FILE* fh = fopen(path.c_str(), "rb");
	if (fh == nullptr)
		return {};

	OSHA256Context ctx;
	std::array<uint8_t, 16384> buf{};
	while (feof(fh) == 0 and ferror(fh) == 0)
	{
		const size_t got = fread(buf.data(), 1, buf.size(), fh);
		if (got > 0)
			ctx.update(buf.data(), got);
	}

	const bool failed = ferror(fh) != 0;
	fclose(fh);

	if (failed)
		return {};

	return ctx.final();
}

bool OUpdate_VerifySignature(const std::string& manifest, const std::string& signature,
                            std::string& outError)
{
	(void)manifest;
	(void)signature;

	// TODO: Ed25519 verification against the embedded public keys.
	outError = "Signature verification is not available in this build";
	return false;
}
