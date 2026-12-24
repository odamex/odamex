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
//	Encapsulates an HTTP transfer.
//
//-----------------------------------------------------------------------------

#include "oupdate_transfer.h"

#include <array>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace
{

// curl_easy_setopt reads CURLOPT_CONNECTTIMEOUT as a long through varargs, so
// the width is fixed by curl's API.
constexpr long CONNECT_TIMEOUT_SECONDS = 5; // NOLINT(google-runtime-int)

// odaupdate is linked by odalaunch, which cannot see odacommon, so the few
// string helpers this file needs are local.

std::string LowerStr(const std::string& src)
{
	std::string out = src;
	for (char& ch : out)
	{
		if (ch >= 'A' and ch <= 'Z')
			ch = static_cast<char>(ch - 'A' + 'a');
	}
	return out;
}

std::string_view TrimView(std::string_view src)
{
	const std::string_view WHITESPACE = " \t\r\n";
	const size_t first = src.find_first_not_of(WHITESPACE);
	if (first == std::string_view::npos)
		return {};
	const size_t last = src.find_last_not_of(WHITESPACE);
	return src.substr(first, last - first + 1);
}

bool EqualsNoCase(std::string_view lhs, std::string_view rhs)
{
	if (lhs.length() != rhs.length())
		return false;

	for (size_t i = 0; i < lhs.length(); i++)
	{
		char a = lhs[i];
		char b = rhs[i];
		if (a >= 'A' and a <= 'Z')
			a = static_cast<char>(a - 'A' + 'a');
		if (b >= 'A' and b <= 'Z')
			b = static_cast<char>(b - 'A' + 'a');
		if (a != b)
			return false;
	}

	return true;
}

std::string& UserAgentRef()
{
	static std::string agent = "Odamex";
	return agent;
}

// // Common callbacks // //

//
// https://curl.haxx.se/libcurl/c/CURLOPT_HEADERFUNCTION.html
//
size_t curlHeader(char* buffer, size_t /*size*/, size_t nitems, void* /*userdata*/)
{
	constexpr std::string_view CONTENT_TYPE = "content-type: ";
	constexpr std::array<std::string_view, 3> WANTED_TYPES = {
	    "content-type: application/octet-stream", // Generic binary file.
	    "content-type: application/x-doom",       // Doom WAD MIME type.
	    "content-type: text/html"                 // Used for redirect pages.
	};

	if (nitems < 2)
		return nitems;

	// Ensure we're only grabbing binary content types.
	const std::string str = LowerStr(std::string(buffer, nitems - 2));
	if (str.starts_with(CONTENT_TYPE))
	{
		// Found Content-Type, see if it's the correct one.
		for (const auto& wantedtype : WANTED_TYPES)
		{
			if (str.starts_with(wantedtype))
			{
				// Ding, right answer.
				return nitems;
			}
		}

		// Bzzt, wrong answer.
		return 0;
	}

	return nitems;
}

} // namespace

// // User agent // //

void OUpdate_SetUserAgent(const std::string& agent)
{
	if (not agent.empty())
		UserAgentRef() = agent;
}

const char* OUpdate_UserAgent()
{
	return UserAgentRef().c_str();
}

bool OUpdate_HasTLS()
{
	const curl_version_info_data* info = curl_version_info(CURLVERSION_NOW);
	if (info == nullptr)
		return false;

	return (info->features & CURL_VERSION_SSL) != 0;
}

// // OTransferInfo // //

bool OTransferInfo::hydrate(CURL* curl)
{
	// curl_easy_getinfo writes a long for CURLINFO_RESPONSE_CODE; the width is
	// fixed by curl's API, not ours.
	long resCode; // NOLINT(google-runtime-int)
	if (curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &resCode) != CURLE_OK)
		return false;

	curl_off_t speed;
	if (curl_easy_getinfo(curl, CURLINFO_SPEED_DOWNLOAD_T, &speed) != CURLE_OK)
		return false;

	const char* url;
	if (curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &url) != CURLE_OK)
		return false;

	const char* contentType;
	if (curl_easy_getinfo(curl, CURLINFO_CONTENT_TYPE, &contentType) != CURLE_OK)
		return false;

	this->code = static_cast<int>(resCode);
	this->speed = speed;
	this->url = (url != nullptr) ? url : "";
	this->contentType = (contentType != nullptr) ? contentType : "";

	return true;
}

// // OTransferCheck // //

// PRIVATE //

//
// https://curl.haxx.se/libcurl/c/CURLOPT_WRITEFUNCTION.html
//
size_t OTransferCheck::curlWrite(void* /*data*/, size_t size, size_t nmemb,
                                 void* /*userp*/)
{
	// A HEAD request should never write anything.
	return size * nmemb;
}

// PUBLIC //

/**
 * @brief Set the source URL of the check.
 *
 * @param src Source URL, complete with protocol.
 */
void OTransferCheck::setURL(const std::string& src)
{
	curl_easy_setopt(m_curl, CURLOPT_URL, src.c_str());
}

/**
 * @brief Escapes a filename and encodes it to be a legal URI
 *
 * @param filename Complete filename
 */
std::string OTransferCheck::escapeFileName(const std::string& filename)
{
	// Let's escape the filename so we have a legal url to try.  The buffer
	// curl hands back belongs to the caller.
	char* escaped =
	    curl_easy_escape(m_curl, filename.c_str(), static_cast<int>(filename.length()));
	if (escaped == nullptr)
		return {};

	std::string out = escaped;
	curl_free(escaped);
	return out;
}

/**
 * @brief Start the checking transfer.
 *
 * @return True if the transfer started properly.
 */
bool OTransferCheck::start()
{
	curl_easy_setopt(m_curl, CURLOPT_FAILONERROR, 1L);
	curl_easy_setopt(m_curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(m_curl, CURLOPT_CONNECTTIMEOUT, CONNECT_TIMEOUT_SECONDS);
	curl_easy_setopt(m_curl, CURLOPT_HEADERFUNCTION, curlHeader);
	curl_easy_setopt(m_curl, CURLOPT_USERAGENT, OUpdate_UserAgent());
	curl_easy_setopt(m_curl, CURLOPT_NOBODY, 1L);
	curl_easy_setopt(m_curl, CURLOPT_WRITEFUNCTION, OTransferCheck::curlWrite);
	curl_multi_add_handle(m_curlm, m_curl);

	int running;
	curl_multi_perform(m_curlm, &running);
	if (running < 1)
	{
		// Transfer isn't running right after we enabled it, error out.
		int queuelen;
		const CURLMsg* msg = curl_multi_info_read(m_curlm, &queuelen);
		if (msg == nullptr)
		{
			m_errorProc("CURL reports no info");
			return false;
		}

		const CURLcode code = msg->data.result;
		if (code != CURLE_OK)
		{
			m_errorProc(curl_easy_strerror(code));
			return false;
		}

		m_errorProc("CURL isn't running the transfer with no error");
		return false;
	}

	return true;
}

/**
 * @brief Cancel the transfer.
 */
void OTransferCheck::stop()
{
	curl_multi_remove_handle(m_curlm, m_curl);
}

/**
 * @brief Run one tic of the transfer.
 *
 * @return True if the transfer is ongoing, false if it's done and the object
 *         should be deleted.
 */
bool OTransferCheck::tick()
{
	int running;
	curl_multi_perform(m_curlm, &running);
	if (running > 0)
		return true;

	// We're done.  Was the transfer successful, or an error?
	int queuelen;
	const CURLMsg* msg = curl_multi_info_read(m_curlm, &queuelen);
	if (msg == nullptr)
	{
		m_errorProc("CURL reports no info");
		return false;
	}

	const CURLcode code = msg->data.result;
	if (code != CURLE_OK)
	{
		m_errorProc(curl_easy_strerror(code));
		return false;
	}

	// A successful transfer.  Populate the info struct.
	OTransferInfo info = OTransferInfo();
	if (not info.hydrate(m_curl))
	{
		m_errorProc("Info struct could not be populated");
		return false;
	}

	// Make sure we didn't find an HTML file - those are only okay on redirects.
	std::string_view contentType = info.contentType;
	const auto semiPos = contentType.find(';');
	if (semiPos != std::string_view::npos)
		contentType = contentType.substr(0, semiPos);
	contentType = TrimView(contentType);
	if (EqualsNoCase(contentType, "text/html"))
	{
		m_errorProc("Only found an HTML file");
		return false;
	}

	m_doneProc(info);
	return false;
}

// // OTransfer // //

// PRIVATE //

//
// https://curl.haxx.se/libcurl/c/CURLOPT_PROGRESSFUNCTION.html
//
int OTransfer::curlProgress(void* clientp, curl_off_t dltotal, curl_off_t dlnow,
                            curl_off_t /*ultotal*/, curl_off_t /*ulnow*/)
{
	auto* self = static_cast<OTransfer*>(clientp);
	self->m_progress.dltotal = static_cast<std::ptrdiff_t>(dltotal);
	self->m_progress.dlnow = static_cast<std::ptrdiff_t>(dlnow);
	return 0;
}

//
// https://curl.haxx.se/libcurl/c/CURLOPT_WRITEFUNCTION.html
//
// Writes straight through to the part file, hashing on the way past when a
// digest was asked for.
//
size_t OTransfer::curlWrite(void* data, size_t size, size_t nmemb, void* userp)
{
	auto* self = static_cast<OTransfer*>(userp);
	if (self->m_file == nullptr)
		return 0;

	const size_t written = fwrite(data, size, nmemb, self->m_file);
	if (self->m_hashing and written > 0)
		self->m_sha256.update(data, written * size);

	return written * size;
}

// PROTECTED //

bool OTransfer::finish(const OTransferInfo& info, std::string& outError)
{
	(void)info;

	if (not m_expectSHA256.empty())
	{
		const OSHA256Hash actual = m_sha256.final();
		if (actual != m_expectSHA256)
		{
			remove(m_filePart.c_str());
			outError = "Downloaded file does not match the expected hash - file removed";
			return false;
		}
	}

	if (rename(m_filePart.c_str(), m_filename.c_str()) != 0)
	{
		outError = "File " + m_filePart + " could not be renamed to " + m_filename +
		           " - " + strerror(errno);
		m_shouldCheckAgain = false;
		return false;
	}

	return true;
}

// PUBLIC //

/**
 * @brief Set the source URL of the transfer.
 *
 * @param src Source URL, complete with protocol.
 */
void OTransfer::setURL(const std::string& src)
{
	curl_easy_setopt(m_curl, CURLOPT_URL, src.c_str());
}

/**
 * @brief Set the destination file of the transfer.
 *
 * @param dest Destination file path, passed to fopen.
 * @return 0 on success, or the value of errno after the failed fopen on failure.
 */
int OTransfer::setOutputFile(const std::string& dest)
{
	// We download to the partial file and move it later.
	m_filename = dest;
	m_filePart = dest + ".part";

	m_file = fopen(m_filePart.c_str(), "wb+");
	if (m_file == nullptr)
		return errno;

	return 0;
}

/**
 * @brief Assert a specific SHA-256 digest for this file.
 *
 * @param hash Expected digest.
 */
void OTransfer::setSHA256(const OSHA256Hash& hash)
{
	m_expectSHA256 = hash;
	m_hashing = true;
}

/**
 * @brief Hash the transfer without asserting a digest, so finish() can read it.
 */
void OTransfer::enableSHA256()
{
	m_hashing = true;
}

/**
 * @brief Start the transfer.
 *
 * @return True if the transfer started properly.
 */
bool OTransfer::start()
{
	curl_easy_setopt(m_curl, CURLOPT_FAILONERROR, 1L);
	curl_easy_setopt(m_curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(m_curl, CURLOPT_CONNECTTIMEOUT, CONNECT_TIMEOUT_SECONDS);
	curl_easy_setopt(m_curl, CURLOPT_NOPROGRESS, 0L); // turns on xferinfo
	curl_easy_setopt(m_curl, CURLOPT_XFERINFOFUNCTION, OTransfer::curlProgress);
	curl_easy_setopt(m_curl, CURLOPT_PROGRESSDATA, this);
	curl_easy_setopt(m_curl, CURLOPT_HEADERFUNCTION, curlHeader);
	curl_easy_setopt(m_curl, CURLOPT_USERAGENT, OUpdate_UserAgent());
	curl_easy_setopt(m_curl, CURLOPT_WRITEFUNCTION, OTransfer::curlWrite);
	curl_easy_setopt(m_curl, CURLOPT_WRITEDATA, this);
	curl_multi_add_handle(m_curlm, m_curl);

	int running;
	curl_multi_perform(m_curlm, &running);
	if (running < 1)
	{
		// Transfer isn't running right after we enabled it, error out.
		int queuelen;
		const CURLMsg* msg = curl_multi_info_read(m_curlm, &queuelen);
		if (msg == nullptr)
		{
			m_errorProc("CURL reports no info");
			return false;
		}

		const CURLcode code = msg->data.result;
		if (code != CURLE_OK)
		{
			m_errorProc(curl_easy_strerror(code));
			return false;
		}

		m_errorProc("CURL isn't running the transfer with no error");
		return false;
	}

	return true;
}

/**
 * @brief Cancel the transfer.
 */
void OTransfer::stop()
{
	curl_multi_remove_handle(m_curlm, m_curl);
}

/**
 * @brief Run one tic of the transfer.
 *
 * @return True if the transfer is ongoing, false if it's done and the object
 *         should be deleted.
 */
bool OTransfer::tick()
{
	int running;
	curl_multi_perform(m_curlm, &running);
	if (running > 0)
		return true;

	// We're done.  Was the transfer successful, or an error?
	int queuelen;
	const CURLMsg* msg = curl_multi_info_read(m_curlm, &queuelen);
	if (msg == nullptr)
	{
		m_errorProc("CURL reports no info");
		return false;
	}

	const CURLcode code = msg->data.result;
	if (code != CURLE_OK)
	{
		m_errorProc(curl_easy_strerror(code));
		return false;
	}

	// A successful transfer.  Populate the info struct.
	OTransferInfo info = OTransferInfo();
	if (not info.hydrate(m_curl))
	{
		m_errorProc("Info struct could not be populated");
		return false;
	}

	// Make sure we didn't download an HTML file - those are only okay on redirects.
	if (EqualsNoCase(info.contentType, "text/html"))
	{
		m_errorProc("Accidentally downloaded an HTML file");
		return false;
	}

	// Close the file so we can rename it.
	fclose(m_file);
	m_file = nullptr;

	std::string error;
	if (not finish(info, error))
	{
		m_errorProc(error.c_str());
		return false;
	}

	m_shouldCheckAgain = false;
	m_doneProc(info);
	return false;
}

bool OTransfer::shouldCheckAgain() const
{
	return m_shouldCheckAgain;
}

std::string OTransfer::getFilename() const
{
	return m_filename;
}

OTransferProgress OTransfer::getProgress() const
{
	return m_progress;
}
