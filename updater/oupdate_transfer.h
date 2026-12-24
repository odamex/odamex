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

#pragma once

#include <cstddef>
#include <cstdio>
#include <string>

#include "oupdate_verify.h"

#ifndef CURL_STATICLIB
#define CURL_STATICLIB
#endif
#include "curl/curl.h"

/**
 * @brief Set the User-Agent sent with every transfer.
 *
 * Each application sets this once at startup; odaupdate has no access to the
 * engine's version header.
 */
void OUpdate_SetUserAgent(const std::string& agent);

/**
 * @brief The User-Agent set by the application.
 */
const char* OUpdate_UserAgent();

/**
 * @brief True if the linked libcurl can actually speak HTTPS.
 *
 * A libcurl built without a TLS backend still links and still reports success
 * for plain HTTP, so this is checked at runtime rather than trusted from the
 * build flags.
 */
[[nodiscard]] bool OUpdate_HasTLS();

struct OTransferProgress
{
	std::ptrdiff_t dltotal = 0;
	std::ptrdiff_t dlnow   = 0;
};

struct OTransferInfo
{
	int code         = 0;
	curl_off_t speed = 0;
	std::string url;
	std::string contentType;

	bool hydrate(CURL* curl);
};

using OTransferDoneProc  = void (*)(const OTransferInfo& info);
using OTransferErrorProc = void (*)(const char* msg);

/**
 * @brief Encapsulates an HTTP check to see if a specific remote file exists.
 */
class OTransferCheck
{
	OTransferDoneProc m_doneProc;
	OTransferErrorProc m_errorProc;
	CURLM* m_curlm = curl_multi_init();
	CURL* m_curl = curl_easy_init();

	static size_t curlWrite(void* data, size_t size, size_t nmemb, void* userp);

  public:
	OTransferCheck(OTransferDoneProc done, OTransferErrorProc err)
	    : m_doneProc(done), m_errorProc(err)
	{
	}

	OTransferCheck(const OTransferCheck&) = delete;
	OTransferCheck& operator=(const OTransferCheck&) = delete;

	~OTransferCheck()
	{
		curl_multi_remove_handle(m_curlm, m_curl);
		curl_easy_cleanup(m_curl);
		curl_multi_cleanup(m_curlm);
	}

	void setURL(const std::string& src);
	std::string escapeFileName(const std::string& filename);
	bool start();
	void stop();
	bool tick();
};

/**
 * @brief Encapsulates an HTTP transfer of a remote file to a local file.
 *
 * The body is written to a ".part" file beside the destination and moved into
 * place by finish(), which subclasses override to apply their own acceptance
 * rules.
 */
class OTransfer
{
	OTransferDoneProc m_doneProc;
	OTransferErrorProc m_errorProc;
	CURLM* m_curlm = curl_multi_init();
	CURL* m_curl = curl_easy_init();
	OTransferProgress m_progress;
	OSHA256Hash m_expectSHA256;
	bool m_hashing = false;

	static int curlProgress(void* clientp, curl_off_t dltotal, curl_off_t dlnow,
	                        curl_off_t ultotal, curl_off_t ulnow);
	static size_t curlWrite(void* data, size_t size, size_t nmemb, void* userp);

  protected:
	FILE* m_file = nullptr;
	std::string m_filename;
	std::string m_filePart;
	OSHA256Context m_sha256;
	bool m_shouldCheckAgain = true;

	/**
	 * @brief Accept or reject the finished ".part" file and move it into place.
	 *
	 * Called with the file already closed.  The default compares the streamed
	 * SHA-256 against the expected digest, if one was set, then renames.
	 *
	 * @param info Completed transfer info.
	 * @param outError Set to a display-ready reason on rejection.
	 * @return True if the download was accepted.
	 */
	virtual bool finish(const OTransferInfo& info, std::string& outError);

  public:
	OTransfer(OTransferDoneProc done, OTransferErrorProc err)
	    : m_doneProc(done), m_errorProc(err)
	{
	}

	OTransfer(const OTransfer&) = delete;
	OTransfer& operator=(const OTransfer&) = delete;

	virtual ~OTransfer()
	{
		if (m_file != nullptr)
			fclose(m_file);
		curl_multi_remove_handle(m_curlm, m_curl);
		curl_easy_cleanup(m_curl);
		curl_multi_cleanup(m_curlm);

		// Delete partial file if it exists.
		if (not m_filePart.empty())
			remove(m_filePart.c_str());
	}

	void setURL(const std::string& src);
	int setOutputFile(const std::string& dest);
	void setSHA256(const OSHA256Hash& hash);
	void enableSHA256();
	bool start();
	void stop();
	bool tick();
	[[nodiscard]] bool shouldCheckAgain() const;
	[[nodiscard]] std::string getFilename() const;
	[[nodiscard]] OTransferProgress getProgress() const;
};
