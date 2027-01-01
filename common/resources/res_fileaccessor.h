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
// Abstraction for reading data from files stored on disk, in memory buffers,
// or compressed.
//
//-----------------------------------------------------------------------------

#pragma once

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include <cstdint>
#include <type_traits>
#include <vector>

#include "m_ostring.h"
#include "m_fileio.h"
#include "m_ptrcast.h"

// ============================================================================
//
// FileAccessor abstract base class interface
//
// ============================================================================
//
// Abstraction for reading from a file. The functions for reading a single
// integer value handle endian conversion from the file's endian format to
// the native format for the system.
//
class FileAccessor
{
public:
	virtual ~FileAccessor() = default;

	[[nodiscard]] virtual bool valid() const = 0;

	[[nodiscard]] virtual const OString& getFileName() const = 0;

	[[nodiscard]] virtual size_t size() const = 0;

	virtual bool seek(size_t pos) = 0;

	[[nodiscard]] virtual size_t getSeekPosition() const = 0;

	[[nodiscard]] virtual bool eof() const = 0;

	virtual size_t read(uint8_t* data, size_t length) const = 0;

	template <typename T>
	requires std::is_integral_v<T>
	bool read(T* value) const
	{
		return read(ptr_cast<uint8_t>(value), sizeof(*value)) == sizeof(*value);
	}
};


// ============================================================================
//
// DiskFileAccessor class interface & implementation
//
// ============================================================================
//
// Abstraction for reading from a file located on the disk.
//

class DiskFileAccessor : public FileAccessor
{
public:
	explicit DiskFileAccessor(const OString& filename) :
		mFileName(filename)
	{
		mFileHandle = fopen(mFileName.c_str(), "rb");
		if (mFileHandle)
			mFileSize = M_FileLength(mFileHandle);
	}

	~DiskFileAccessor() override
	{
		if (mFileHandle)
			fclose(mFileHandle);
	}

	// A copy would close the file twice.
	DiskFileAccessor(const DiskFileAccessor&) = delete;
	DiskFileAccessor& operator=(const DiskFileAccessor&) = delete;

	[[nodiscard]] bool valid() const override
	{
		return mFileHandle != nullptr;
	}

	[[nodiscard]] const OString& getFileName() const override
	{
		return mFileName;
	}

	[[nodiscard]] size_t size() const override
	{
		return mFileSize;
	}

	bool seek(size_t pos) override
	{
		if (mFileHandle)
			return fseek(mFileHandle, pos, SEEK_SET) == 0;
		return false;
	}

	[[nodiscard]] size_t getSeekPosition() const override
	{
		if (mFileHandle)
			return ftell(mFileHandle);
		return -1;
	}

	[[nodiscard]] bool eof() const override
	{
		return feof(mFileHandle);
	}

	size_t read(uint8_t* data, size_t length) const override
	{
		if (mFileHandle)
			return fread(data, 1, length, mFileHandle);
		return 0;
	}

private:
	FILE*				mFileHandle;
	const OString		mFileName;
	size_t				mFileSize{0};
};


// ============================================================================
//
// MemoryFileAccessor class interface & implementation
//
// ============================================================================
//
// Abstraction for reading from a file located in a memory buffer, which the
// accessor owns.
//

class MemoryFileAccessor : public FileAccessor
{
public:
	MemoryFileAccessor(const OString& filename, std::vector<uint8_t> buffer) :
		mBuffer(std::move(buffer)),
		mLength(mBuffer.size()), mFileName(filename)
	{ }

	~MemoryFileAccessor() override = default;

	bool valid() const override
	{
		return true;
	}

	const OString& getFileName() const override
	{
		return mFileName;
	}

	size_t size() const override
	{
		return mLength;
	}

	bool seek(size_t pos) override
	{
		mSeekPos = pos;
		return mSeekPos < mLength;
	}

	size_t getSeekPosition() const override
	{
		if (not eof())
			return mSeekPos;
		return -1;
	}

	bool eof() const override
	{
		return mSeekPos >= mLength;
	}

	size_t read(uint8_t* data, size_t length) const override
	{
		if (not eof())
		{
			const size_t read_cnt = std::min(mSeekPos + length, mLength) - mSeekPos;
			memcpy(data, mBuffer.data() + mSeekPos, read_cnt);
			mSeekPos += read_cnt;
			return read_cnt;
		}
		return 0;
	}

private:
	std::vector<uint8_t>	mBuffer;
	size_t				mLength;
	mutable size_t		mSeekPos{0};
	const OString		mFileName;
};
