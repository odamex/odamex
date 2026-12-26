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
// Typed views of raw memory.
// Pixel buffers, SIMD vectors, text bytes and lump data are read through
// several element types (uint8_t, argb_t, __m128i, etc) which needs a reinterpret_cast.
// These helpers keep that cast in one place instead of at every call site.
//
//-----------------------------------------------------------------------------

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

/**
 * @brief View the memory at ptr as elements of type T.
 *
 * The result is const when ptr points to const, so the cast can't drop
 * constness. T must be trivially copyable, since the bytes are reused as is.
 */
template <typename T, typename U>
[[nodiscard]] auto* ptr_cast(U* ptr) noexcept
{
	static_assert(std::is_trivially_copyable_v<std::remove_cv_t<T>>,
	              "ptr_cast only views raw memory as trivially copyable types");
	using Target = std::conditional_t<std::is_const_v<U>, const T, T>;
	// NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) - the single cast site
	return reinterpret_cast<Target*>(ptr);
}

/**
 * @brief Read a T from memory that may not be aligned for it, such as a field
 * inside a lump.
 * Copies the bytes rather than dereferencing a cast pointer.
 */
template <typename T>
[[nodiscard]] T read_unaligned(const void* ptr) noexcept
{
	static_assert(std::is_trivially_copyable_v<T>,
	              "read_unaligned only copies trivially copyable types");
	T value{};
	std::memcpy(&value, ptr, sizeof(T));
	return value;
}

/**
 * @brief Number of bytes to add to ptr to reach the next ALIGN-byte boundary.
 */
template <std::size_t ALIGN>
[[nodiscard]] std::size_t bytes_to_align(const void* ptr) noexcept
{
	static_assert(ALIGN != 0 and (ALIGN & (ALIGN - 1)) == 0,
	              "ALIGN must be a power of two");
	// NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) - reads the address
	const auto addr = reinterpret_cast<std::uintptr_t>(ptr);
	return (ALIGN - (addr & (ALIGN - 1))) & (ALIGN - 1);
}

/**
 * @brief Check whether ptr sits on an ALIGN-byte boundary.
 */
template <std::size_t ALIGN>
[[nodiscard]] bool is_aligned(const void* ptr) noexcept
{
	return bytes_to_align<ALIGN>(ptr) == 0;
}
