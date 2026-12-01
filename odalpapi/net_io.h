// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// $Id$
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
//  Low-level socket and buffer class
//
// AUTHORS:
//  Russell Rice (russell at odamex dot net)
//  Michael Wood (mwoodj at knology dot net)
//
//-----------------------------------------------------------------------------

#ifndef NET_IO_H
#define NET_IO_H

#include <string>
#include <stdint.h>

#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#include <ws2tcpip.h>
#else
#include <sys/socket.h>
#include <sys/types.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/wait.h>
#include <netdb.h>
#endif

/**
 * odalpapi namespace.
 *
 * All code for the odamex launcher api is contained within the odalpapi
 * namespace.
 */
namespace odalpapi
{

// Detect an IPv6-only host when no usable global IPv6 route is available.
bool IsIPv6OnlyWithoutRoute(const std::string& Host);

// User-facing text for an IPv6-only host this computer can't reach. Must stay
// identical to NET_IPv6RequiredMessage() in common/i_net.cpp (the launcher API
// can't link against common).
std::string IPv6RequiredMessage(const std::string& Host);

#ifndef _WIN32
typedef int SOCKET;
#endif

// Max packet size to send and receive, in bytes
const size_t MAX_PAYLOAD = 8192;

typedef unsigned char byte;

class BufferedSocket
{
public:
	BufferedSocket(); // Constructor

	virtual ~BufferedSocket(); // "Choose! Choose the form of the destructor!"

	// Used for platforms such as windows (where you must initialize WSA before
	// using the sockets api)
	static bool InitializeSocketAPI();
	static void ShutdownSocketAPI();

	// Set network-wide broadcast ability
	void SetBroadcast(bool enabled);

	// Set the outgoing address
	void SetRemoteAddress(const std::string& Address, const uint16_t& Port);
	// Set the outgoing address in "address:port" format
	bool SetRemoteAddress(const std::string& Address);
	// Gets the outgoing address
	void GetRemoteAddress(std::string& Address, uint16_t& Port) const;
	// Gets the outgoing address in "address:port" format
	std::string GetRemoteAddress() const;

	// Send/receive data
	int32_t SendData(const int32_t& Timeout);
	int32_t GetData(const int32_t& Timeout);

	// a method for a round-trip time in milliseconds
	uint64_t GetPing()
	{
		return (m_ReceivePing - m_SendPing);
	}

	// Read values
	bool ReadString(std::string&);
	bool ReadHexString(std::string&);
	bool ReadBool(bool&);
	// Signed reads
	bool Read32(int32_t&);
	bool Read16(int16_t&);
	bool Read8(int8_t&);
	// Unsigned reads
	bool Read32(uint32_t&);
	bool Read16(uint16_t&);
	bool Read8(uint8_t&);

	bool BadRead()
	{
		return m_BadRead;
	}

	// Write values
	bool WriteString(const std::string&);
	bool WriteBool(const bool&);
	// Signed writes
	bool Write32(const int32_t&);
	bool Write16(const int16_t&);
	bool Write8(const int8_t&);
	// Unsigned writes
	bool Write32(const uint32_t&);
	bool Write16(const uint16_t&);
	bool Write8(const uint8_t&);

	bool BadWrite()
	{
		return m_BadWrite;
	}

	// Can read or write X bytes to a buffer
	bool CanRead(const size_t&);
	bool CanWrite(const size_t&);

	// Reset Buffer
	inline void ResetBuffer()
	{
		m_BufferPos = 0;
	}
	inline void ResetSize()
	{
		m_BufferSize = 0;
	}

	// Clear buffer
	void ClearBuffer();

private:
	bool CreateSocket();
	void DestroySocket();

	void SetSendPing(const uint32_t& i)
	{
		m_SendPing = i;
	}
	void SetRecvPing(const uint32_t& i)
	{
		m_ReceivePing = i;
	}

	// the socket buffer
	byte*   m_SocketBuffer;
	size_t  m_BufferSize;
	size_t  m_BufferPos;

	bool    m_BadRead;
	bool    m_BadWrite;

	// the socket
	SOCKET  m_Socket;

	// broadcast mode
	bool m_Broadcast;

	// Local and remote socket addresses. The family is selected from the
	// resolved remote address, allowing the launcher API to use IPv4 or IPv6.
	struct sockaddr_storage m_RemoteAddress;
	int m_RemoteAddressLength;

	uint64_t m_SendPing, m_ReceivePing;
};

} // namespace

#endif
