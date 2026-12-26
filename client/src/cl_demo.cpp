// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// Copyright (C) 1998-2006 by Randy Heit (ZDoom).
// Copyright (C) 2000-2006 by Sergey Makovkin (CSDoom .62).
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
//	Functions for recording and playing back recordings of network games
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include "cl_main.h"
#include "cl_parse.h"
#include "p_ctf.h"
#include "d_player.h"
#include "m_argv.h"
#include "c_console.h"
#include "m_fileio.h"
#include "cl_demo.h"
#include "p_saveg.h"
#include "r_main.h"
#include "st_stuff.h"
#include "p_mobj.h"
#include "clc_message.h"
#include "msg_message.h"
#include "svc_message.h"
#include "g_gametype.h"
#include "g_level.h"
#include "resources/res_main.h"
#include "resources/res_filelib.h"
#include "g_game.h"
#include "g_spree.h"

#include "PacketHeaderType.h"
#include "f_wipe.h"

EXTERN_CVAR(sv_maxclients)
EXTERN_CVAR(sv_maxplayers)

// Want to press your luck loading previous-versioned netdemos?  Press this button!  Don't get a whammy!
constexpr bool TRY_LOADING_OLD_NETDEMOS = false;

extern std::string server_host;
extern std::string digest;

extern bool hasReceivedFullUpdate;
extern int  last_svgametic;
extern int  lastEchoedClientTic;
extern int  world_index;

/**
 * @brief Map demo versions to the latest Odamex version that can read them.
 *
 * @param version Demo version to check.
 * @return Latest Odamex version for that demo in packed format, or 0 if
 *         the demo version is unknown to us.
 */
int LatestDemoVersion(const int version)
{
	switch (version)
	{
	case 4:
		return GAMEVER;
	// NOLINTBEGIN(readability-magic-numbers) - the versions that wrote each format
	case 3:
		return MAKEVER(12, 2, 1);
	case 2:
		return MAKEVER(0, 6, 0);
	case 1:
		return MAKEVER(0, 5, 3);
	// NOLINTEND(readability-magic-numbers)
	default:
		return 0;
	}
}

const std::string NetDemo::thisBuildDescription { std::string(NiceVersion()) + ":" +  GitHash() };

NetDemo::~NetDemo()
{
	cleanUp();
}

void NetDemo::reset()
{
	cleanUp();

	filename = "";
	streamHeader = netdemo_stream_header4_t{};
	captured.Clear();
}

//
// cleanUp
//
//   Attempts to close any open files and generally exit gracefully.
//

void NetDemo::cleanUp()
{
	if (isRecording())
	{
		stopRecording();    // Try to write any unwritten data
	}

	// close all files
	demofp.close();

	snapshot_index.clear();
	map_index.clear();
	state = oldstate = NetDemo::st_stopped;
	netdemotic = pause_netdemotic = last_map_tic = 0;
	timingdemo = false;
}

/**
 * Error handler.
 *
 * Generic error handler for netdemo issues.
 *
 * @param message Error message.
 */
void NetDemo::error(const std::string &message)
{
	cleanUp();
	PrintFmt(PRINT_WARNING, "{}\n", message);
}

/**
 * Fatal error hendler.
 *
 * Error handler for netdemo issues that should blank out the view of
 * the game.  Generally used for issues that come up during playback.
 *
 * @param message Error message.
 */
void NetDemo::fatalError(const std::string &message)
{
	cleanUp();
	stopPlaying();

	PrintFmt(PRINT_ERROR, "{}\n", message);
}

//
// writeFileHeader()
//
//   Writes the header struct to the netdemo file in little-endian format
//   Assumes that demofp has been opened correctly elsewhere.  Does not close
//   the file.

bool NetDemo::writeFileHeader()
{
	memcpy(fileHeader.identifier.data(), "ODAD", 4);
	fileHeader.version = NETDEMOVER;
	streamHeader.compression        = 0;
	streamHeader.snapshot_spacing   = NetDemo::SNAPSHOT_SPACING;
	streamHeader.format_description = thisBuildDescription;

	demofp.seekp(0, std::ios::beg);
	const auto startingPosition = demofp.tellp();

	workingBuffer.clear();

	if (    fileHeader.Write(demofp)
	    and streamHeader.Write(workingBuffer))
	{
		writeChunk(workingBuffer.ptr(), workingBuffer.size(), NetDemo::MSG_HEADER);
		return true;
	}
	return false;
}

bool NetDemo::netdemo_file_header_t::Read(std::fstream& io_stream)
{
	if (io_stream.good())
	{
		return  M_ReadLE(io_stream, identifier)
		    and M_ReadLE(io_stream, version);
	}
	return false;
}

bool NetDemo::netdemo_file_header_t::Write(std::fstream& demofp) const
{
	if (demofp.good())
	{
		return  M_WriteLE(demofp, identifier)
		    and M_WriteLE(demofp, version);
	}
	return false;
}

bool NetDemo::netdemo_header3_t::Read(std::fstream& io_stream)
{
	if (io_stream.good())
	{
		return  M_ReadLE(io_stream, compression)
		    and M_ReadLE(io_stream, snapshot_index_size)
		    and M_ReadLE(io_stream, snapshot_index_offset)
		    and M_ReadLE(io_stream, map_index_size)
		    and M_ReadLE(io_stream, map_index_offset)
		    and M_ReadLE(io_stream, snapshot_spacing)
		    and M_ReadLE(io_stream, starting_gametic)
		    and M_ReadLE(io_stream, ending_gametic)
		    and M_ReadLE(io_stream, reserved);
	}
	return false;
}


bool NetDemo::netdemo_stream_header4_t::Read(buf_t& io_buf)
{
	io_buf.Read(compression);
	io_buf.Read(snapshot_spacing);
	io_buf.Read(starting_gametic);
	io_buf.Read(ending_gametic);
	io_buf.Read(format_description);

	return not io_buf.overflowed;
}

bool NetDemo::netdemo_stream_header4_t::Write(buf_t& io_buf) const
{
	io_buf.Write(compression);
	io_buf.Write(snapshot_spacing);
	io_buf.Write(starting_gametic);
	io_buf.Write(ending_gametic);
	io_buf.Write(format_description);

	return not io_buf.overflowed;
}

//
// readFileHeader()
//
//   Reads the header struct from the netdemo file, converting it from
//   little-endian format to whatever the client's architecture uses.  Assumes
//   that demofp has been opened correctly elsewhere.  Does not close the file.

bool NetDemo::readFileHeader()
{
	demofp.seekg(0, std::ios::beg);
	const auto startingPosition = demofp.tellg();

	const bool headerOk = fileHeader.Read(demofp);

	if (not (headerOk
	         and fileHeader.identifier[0] == 'O'
	         and fileHeader.identifier[1] == 'D'
	         and fileHeader.identifier[2] == 'A'
	         and fileHeader.identifier[3] == 'D'))
	{
		return false;
	}

	if (fileHeader.version == NETDEMOVER)
	{
		netdemo_message_t type;
		uint32_t          len = 0;
		uint32_t          tic = 0;

		if (readMessageHeader(type, len, tic) and type == MSG_HEADER and len != 0)
		{
			if (not readMessagePayloadToWorkingBuffer(len))
			{
				fatalError("Can not read netdemo stream header payload.");
				return false;
			}
			if (not streamHeader.Read(workingBuffer))
			{
				fatalError("Can not read netdemo stream header.");
				return false;
			}
			return true;
		}
	}

	if (fileHeader.version == 3)
	{
		netdemo_header3_t header3;

		if (header3.Read(demofp)
		        and demofp.tellg() - startingPosition == HEADER3_SIZE)
		{
			// Translate from 3 to NETDEMOVER
			streamHeader.Import(header3);
			return true;
		}
	}
	return false;
}

//
// pouplateMessageIndexes()
//
//   called from startPlaying, seeks through the demo and populates
//   map_index and snapshot_index vecs
void NetDemo::populateMessageIndexes()
{
	const auto streamOffset = demofp.tellg();

	netdemo_message_t type;
	uint32_t          len = 0;
	uint32_t          tic = 0;
	uint32_t          last_tic = 0;
	bool              eofWasFound = false;

	do
	{
		last_tic = tic;
		if (!readMessageHeader(type, len, tic))
		{
			break;
		}

		const std::streampos currentPosition = demofp.tellg();
		const std::streampos offset          = currentPosition - NetDemo::MESSAGE_HEADER_SIZE;
		const std::streampos nextMsg         = currentPosition + std::streampos(len);

		switch (type)
		{
			case NetDemo::MSG_PACKET:
				break;

			case NetDemo::MSG_SNAPSHOT:
				snapshot_index.emplace_back(tic, offset);
				break;

			case NetDemo::MSG_MAP_CHANGE:
				map_index.emplace_back(tic, offset);
				snapshot_index.emplace_back(tic, offset);
				break;

			case NetDemo::MSG_END_OF_NETDEMO:
				eofWasFound = true;
				break;

			case NetDemo::MSG_HEADER:
				PrintFmt(PRINT_WARNING,
				        "Additional netdemo stream header at {0:#x}!  Ignoring...\n",
				        std::streamoff(currentPosition));
				break;

		}
		if (eofWasFound)
		{
			break;
		}

		demofp.seekg(nextMsg);
	} while (demofp.good());

	// fix for playing a demo that hard crashed and couldnt write ending_gametic
	if (streamHeader.ending_gametic == 0)
	{
		streamHeader.ending_gametic = last_tic;
	}

	demofp.seekg(streamOffset, std::ios::beg);
}

//
// startRecording()
//
//   Creates the netdemo file with the specified filename.  A temporary
//   header is written which will be overwritten with the proper information
//   in stopRecording().

bool NetDemo::startRecording(const std::string &filename)
{
	this->filename = filename;

	if (isInPlayback())
	{
		error("Cannot record a netdemo while not connected to a server.");
		return false;
	}

	// Already recording so just ignore the command
	if (isRecording())
		return true;

	demofp.close();

	demofp = std::fstream(filename,
	                      std::ios::out |
	                      std::ios::binary |
	                      std::ios::trunc);
	if (not demofp.good())
	{
		//error("Unable to create netdemo file " + filename + ".");
		I_Warning("Unable to create netdemo file {}", filename);
		return false;
	}

	streamHeader = netdemo_stream_header4_t{};
	streamHeader.starting_gametic = gametic;

	// Note: The header is not finalized at this point.  Write it anyway to
	// reserve space in the output file for it and overwrite it later.
	if (not writeFileHeader())
	{
		error("Unable to write netdemo file header.");
		return false;
	}

	state = NetDemo::st_recording;
	PrintFmt(PRINT_HIGH, "Recording netdemo {}.\n", filename);

	if (connected)
	{
		// write a simulation of the connection sequence since the server
		// has already sent it to the client and it wasn't captured

		// Fake the launcher query response
		{
			buf_t& launcherBuffer = captured.Obtain();
			writeLauncherSequence(&launcherBuffer);
			writeMessages();
		}

		// Fake the server's side of the connection sequence
		writeConnectionSequence();
		writeMessages();

		captured.Write( odaproto::clc::NetDemoLoadSnap() );
		writeMessages();

		// Record any additional messages (usually a full update if auto-recording))
		// Do not write this message immediately because it needs to be written after
		// the map snapshot.
		capture(&net_message);
	}

	return true;
}


//
// startPlaying()
//
//

bool NetDemo::startPlaying(const std::string &filename)
{
	this->filename = filename;

	if (filename.empty())
	{
		error("No netdemo filename specified.");
		return false;
	}

	if (isPlaying())
	{
		// restart playing
		cleanUp();
		return startPlaying(filename);
	}

	if (isRecording())
	{
		error("Cannot play a netdemo while recording.");
		return false;
	}

	demofp = std::fstream(filename,
	                      std::ios::in |
	                      std::ios::binary);
	if (not demofp.good())
	{
		error("Unable to open netdemo file.");
		return false;
	}

	if (not readFileHeader())
	{
		error("Unable to read netdemo file header.");
		return false;
	}

	if constexpr (TRY_LOADING_OLD_NETDEMOS)
	{
		PrintFmt(PRINT_WARNING, "Attempting to load a version {} netdemo...\n", fileHeader.version);
	}
	else if (fileHeader.version != NETDEMOVER)
	{
		std::string buffer;
		const int latestVersion = LatestDemoVersion(fileHeader.version);
		if (latestVersion)
		{
			int maj, min, patch;
			BREAKVER(latestVersion, maj, min, patch);
			buffer = fmt::sprintf(
			          "This demo is too old to play in this version of Odamex.  Please "
			          "visit https://odamex.net/ to obtain Odamex %d.%d.%d or older.",
			          maj, min, patch);
		}
		else
		{
			buffer = fmt::sprintf(
			          "This demo is too new to play in this version of Odamex.  Please "
			          "visit https://odamex.net/ to obtain a newer version of Odamex.");
		}

		error(buffer);
		return false;
	}

	if (streamHeader.format_description.empty())
	{
		PrintFmt(PRINT_WARNING, "This demo did not supply any format description!  Proceeding at risk...\n");
	}
	else if (streamHeader.format_description != thisBuildDescription)
	{
		PrintFmt(PRINT_WARNING, "This demo was recorded with a different build: {}\n", streamHeader.format_description);
	}
	DPrintFmt("Netdemo recorded with build {}\n", streamHeader.format_description);

	populateMessageIndexes();

	// get set up to read server cmds
	state = NetDemo::st_playing;

	PrintFmt(PRINT_HIGH, "Playing netdemo {}.\n", filename);

	return true;
}


//
// pause()
//
//   Changes the netdemo's state to paused.  No messages will be read or written
//   while in this state.

bool NetDemo::pause()
{
	if (isPlaying())
	{
		timingdemo = false;
		oldstate = state;
		state = NetDemo::st_paused;
		return true;
	}

	return false;
}


//
// resume()
//
//   Changes the netdemo's state to its state prior to the call to pause()
//

bool NetDemo::resume()
{
	if (isPaused())
	{
		pause_netdemotic = 0;
		state = oldstate;
		return true;
	}

	return false;
}

//
// stopRecording()
//
//   Writes the netdemo index to file and rewrites the netdemo file header before
//   closing the netdemo file.

bool NetDemo::stopRecording()
{
	if (!isRecording())
	{
		return false;
	}
	state = NetDemo::st_stopped;

	// write any remaining messages that have been captured
	writeMessages();

	// write the end-of-demo marker - header + size
	byte stopdata[2] = {clc_netdemostop, 0};
	writeChunk(&stopdata[0], sizeof(stopdata), NetDemo::MSG_END_OF_NETDEMO);

	// write the number of the last gametic in the recording
	streamHeader.ending_gametic = gametic;

	demofp.flush();

	// rewrite the header for ending_gametic
	if (not writeFileHeader())
	{
		error("Unable to write updated netdemo file header.");
		return false;
	}

	demofp.close();

	PrintFmt(PRINT_HIGH, "Demo recording has stopped.\n");
	reset();
	return true;
}


//
// stopPlaying()
//
//   Closes the netdemo file and sets the state to stopped
//

bool NetDemo::stopPlaying()
{
	state = NetDemo::st_stopped;
	SZ_Clear(&net_message);
	CL_QuitNetGame(NQ_SILENT);

	demofp.close();

	PrintFmt(PRINT_HIGH, "Demo has ended.\n");
	reset();
	gameaction = ga_fullconsole;
	gamestate = GS_FULLCONSOLE;

	return true;
}

bool NetDemo::message_header_t::Write(std::fstream& io_stream) const
{
	if (io_stream.good())
	{
		const auto startingPosition = io_stream.tellp();
		return startingPosition >= 0
		    and M_WriteLE(io_stream, this->type)
		    and M_WriteLE(io_stream, this->length)
		    and M_WriteLE(io_stream, this->gametic)
		    and io_stream.tellp() - startingPosition == MESSAGE_HEADER_SIZE;
	}
	return false;
}

bool NetDemo::message_header_t::Read(std::fstream& io_stream)
{
	if (io_stream.good())
	{
		return  M_ReadLE(io_stream, this->type)
		    and M_ReadLE(io_stream, this->length)
		    and M_ReadLE(io_stream, this->gametic);
	}
	return false;
}

void NetDemo::writeChunk(const byte *data, size_t size, netdemo_message_t type)
{
	message_header_t msgheader;

	msgheader.type      = static_cast<byte>(type);
	msgheader.length    = size;
	msgheader.gametic   = gametic;

	if (msgheader.Write(demofp))
	{
		const auto dataStartPosition = demofp.tellp();
		demofp.write(reinterpret_cast<const char*>(data), size);    // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
		if (demofp.tellp() - dataStartPosition != size)
		{
			error("Unable to write netdemo message chunk\n");
		}
	}
}


//
// atSnapshotInterval()
//
//    Returns true if it is the appropriate time to write a snapshot
//
bool NetDemo::atSnapshotInterval()
{
	if (!connected || last_map_tic == 0 || gamestate != GS_LEVEL)
		return false;

	if (gametic == last_map_tic)
		return false;

	return ((gametic - last_map_tic) % streamHeader.snapshot_spacing == 0);
}


bool NetDemo::ticker()
{
	if (not isInPlayback())
		return false;

	if (isPlaying())
	{
		netdemotic++;
		if (netdemotic == pause_netdemotic)
		{
			pause_netdemotic = 0;
			pause();
			::paused = true;
		}
	}
	return true;
}

//
// writeMessages()
//
//   Writes the packets received from the server and captures local player
//   input and writes to the netdemo file.
//

void NetDemo::writeMessages()
{
	if (!isRecording())
		return;

	if (atSnapshotInterval())
	{
		writeSnapshotData(snapbuf);
		writeChunk(snapbuf.data(), snapbuf.size(), NetDemo::MSG_SNAPSHOT);
	}

	if (connected)
	{
		// Record the local player's data
		player_t& player = consoleplayer();
		if (player.mo)
		{
			captured.Write( CLC_NetdemoCap(player, localcmds[gametic % MAXSAVETICS], ::messenger) );
		}
	}

	workingBuffer.clear();

	if (workingBuffer.maxsize() < captured.SizeInBytes())
	{
		workingBuffer.resize(captured.SizeInBytes());
	}

	while (captured.SizeInMessages() > 0)
	{
		workingBuffer.WriteChunk(captured.Front().ptr(),
		                        captured.Front().size());
		captured.Pop();
	}

	writeChunk(workingBuffer.ptr(), workingBuffer.size(), NetDemo::MSG_PACKET);
}


//
// readMessageHeader()
//
//   Reads the message length and gametic from the netdemo file into the
//   len and tic parameters.
//   Returns false upon file read error.

bool NetDemo::readMessageHeader(netdemo_message_t& o_type, uint32_t& o_len, uint32_t& o_tic)
{
	o_len = 0;
	o_tic = 0;

	message_header_t msgHeader;

	if (msgHeader.Read(demofp))
	{
		o_len = msgHeader.length;
		o_tic = msgHeader.gametic;
		o_type = static_cast<netdemo_message_t>(msgHeader.type);

		return true;
	}
	return false;
}

bool NetDemo::readMessagePayloadToWorkingBuffer(uint32_t len)
{
	if (workingBuffer.maxsize() < len)
	{
		workingBuffer.resize(len + 1);
	}
	workingBuffer.clear();

	demofp.read(reinterpret_cast<char*>(workingBuffer.ptr()), len);     // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
	workingBuffer.setcursize(demofp.gcount());

	if (workingBuffer.size() < len)
	{
		return false;
	}
	return true;
}

//
// readMessageBody()
//
//   Reads a message of length len from the netdemo file and stores the
//   message in netbuffer.
//

void NetDemo::readMessageBody(buf_t *netbuffer, uint32_t len)
{
	if (not readMessagePayloadToWorkingBuffer(len))
	{
		fatalError("Can not read netdemo message.");
		return;
	}

	// ensure netbuffer has enough free space to hold this packet
	if (netbuffer->maxsize() - netbuffer->size() < len)
	{
		netbuffer->resize(len + netbuffer->size() + 1, false);
	}

	netbuffer->WriteChunk(workingBuffer.ptr(), len);

	if (!connected)
	{
		int type = netbuffer->ReadLong();
		if (type == MSG_CHALLENGE)
		{
			CL_PrepareConnect();
		}
		else if (type == 0)
		{
			CL_Connect();
		}
	}
	else
	{
		// Since packets are captured after the header is read, we do not
		// have to read the packet header
		//
		// Please note that we don't need to call CL_SaveCmd here because
		// the parse of CLC_NetdemoCap unpacks the PlayerInputs and fills
		// out the player.cmd.
		CL_ParseCommands();

		// Update the staleness tic latch only if we parsed out anything other
		// than the client-originated NetdemoCap message.  This ensures that
		// we accurately reproduce network error indications and prediction
		// bail-out.
		const auto& protosVector = CL_GetTicProtos();
		const bool  realMessagesWereParsed = protosVector.size() > 1
		                                     or (protosVector.size() == 1
		                                         and protosVector.front().header != clc_netdemocap);
		if (realMessagesWereParsed)
		{
			last_received = gametic;
		}
	}
}


//
// readMessages()
//
//   Read the next message from the netdemo file.  The message reprepsents one
//   tic worth of network messages and one message per tic ensures the timing
//   of playback matches the timing of the messages when they were recorded.
//
//   Snapshots and map changes are skipped as they are directly read elsewhere.

void NetDemo::readMessages(buf_t* netbuffer)
{
	if (!isPlaying())
	{
		return;
	}

	netdemo_message_t type;
	uint32_t          len = 0;
	uint32_t          tic = 0;

	// get the values for type, len and tic
	if (not readMessageHeader(type, len, tic))
	{
		fatalError("Failed to read netdemo message header.");
		return;
	}

    // Skip over any message (including snapshot) that isn't a payload packet or EOF sentinel.
	while (not (   type == NetDemo::MSG_PACKET
                or type == NetDemo::MSG_END_OF_NETDEMO))
	{
		// skip over snapshots and read the next message instead
		demofp.seekg(len, std::ios::cur);
		if (not readMessageHeader(type, len, tic))
		{
			fatalError("Failed to read netdemo message header.");
			return;
		}
	}

	// read from the input file and put the data into netbuffer
	gametic     = tic;
	netdemotic  = gametic - streamHeader.starting_gametic;
	readMessageBody(netbuffer, len);
}


//
// capture()
//
//   Copies data from inputbuffer just before the game parses it
//

void NetDemo::capture(const buf_t* inputbuffer)
{
	if (!isRecording())
	{
		return;
	}

	if (inputbuffer->size() > 0)
	{
		buf_t& buffer = captured.Obtain();
		buffer.WriteChunk(inputbuffer->ptr(), inputbuffer->size());
	}
}

void NetDemo::capture(const std::basic_string<byte>& buffer)
{
	if (isRecording())
	{
		if (buffer.size() > 0)
		{
			buf_t& queueBuffer = captured.Obtain();
			queueBuffer.WriteChunk(buffer.data(), buffer.length());
		}
	}
}

void NetDemo::capturePacketHeader(const PacketHeaderType& header)
{
	if (isRecording())
	{
		captured.Write( MSG_Header(header) );
	}
}

//
// writeLauncherSequence()
//
//   Emulates the sequence of messages the server sends a launcher program or
//   the client when a client first contacts a server to initiate a connection.
//   As much of this data is parsed and ignored by a connecting client, a good
//   deal of the data written to netbuffer is simply place holding data and not
//   accurate.
//

void NetDemo::writeLauncherSequence(buf_t *netbuffer)
{
	// Server sends launcher info
	MSG_WriteLong   (netbuffer, PROTO_CHALLENGE);
	MSG_WriteLong   (netbuffer, 0);     // server_token

	// get sv_hostname and write it
	MSG_WriteString (netbuffer, server_host);

	const auto playersingame = std::ranges::count_if(players, [](const auto& player){ return player.ingame(); });
	MSG_WriteByte   (netbuffer, playersingame);
	MSG_WriteByte   (netbuffer, 0);             // sv_maxclients
	MSG_WriteString (netbuffer, level.mapname.c_str());

	// names of all the wadfiles on the server
	const size_t numwads = std::min<size_t>(wadfiles.size(), 0xff);
	MSG_WriteByte   (netbuffer, numwads - 1);

	for (size_t i = 1; i < numwads; i++)
	{
		// Don't use absolute paths, as they present a security risk.
		MSG_WriteString(netbuffer, D_CleanseFileName(::wadfiles[i].getBasename()));
	}

	MSG_WriteBool   (netbuffer, false);     // deathmatch?
	MSG_WriteByte   (netbuffer, 0);     // sv_skill
	MSG_WriteBool   (netbuffer, (sv_gametype == GM_TEAMDM));
	MSG_WriteBool   (netbuffer, (sv_gametype == GM_CTF));

	for (const auto& player : players)
	{
		// Notes: client just ignores this data but still expects to parse it
		if (player.ingame())
		{
			MSG_WriteString(netbuffer, ""); // player's netname
			MSG_WriteShort(netbuffer, 0); // player's fragcount
			MSG_WriteLong(netbuffer, 0); // player's ping
			MSG_WriteByte(netbuffer, 0); // player's team
		}
	}

	// MD5 hash sums for all the wadfiles on the server
	for (size_t i = 1; i < numwads; i++)
	{
		MSG_WriteString(netbuffer, ::wadfiles[i].getMD5().getHexCStr());
	}

	MSG_WriteString (netbuffer, "");    // sv_website.cstring()

	if (G_IsTeamGame())
	{
		MSG_WriteLong   (netbuffer, 0);     // sv_scorelimit
		for (size_t n = 0; n < NUMTEAMS; n++)
		{
			MSG_WriteBool   (netbuffer, false);
		}
	}

	MSG_WriteShort  (netbuffer, VERSION);

	// Note: these are ignored by clients when the client connects anyway
	// so they don't need real data
	MSG_WriteString (netbuffer, "");    // sv_email.cstring()

	MSG_WriteShort  (netbuffer, 0);     // sv_timelimit
	MSG_WriteShort  (netbuffer, 0);     // timeleft before end of level
	MSG_WriteShort  (netbuffer, 0);     // sv_fraglimit

	MSG_WriteBool   (netbuffer, false); // sv_itemrespawn
	MSG_WriteBool   (netbuffer, false); // sv_weaponstay
	MSG_WriteBool   (netbuffer, false); // sv_friendlyfire
	MSG_WriteBool   (netbuffer, false); // sv_allowexit
	MSG_WriteBool   (netbuffer, false); // sv_infiniteammo
	MSG_WriteBool   (netbuffer, false); // sv_nomonsters
	MSG_WriteBool   (netbuffer, false); // sv_monstersrespawn
	MSG_WriteBool   (netbuffer, false); // sv_fastmonsters
	MSG_WriteBool   (netbuffer, false); // sv_allowjump
	MSG_WriteBool   (netbuffer, false); // sv_freelook
	MSG_WriteBool   (netbuffer, false); // sv_waddownload -- removed
	MSG_WriteBool   (netbuffer, false); // sv_emptyreset
	MSG_WriteBool   (netbuffer, false); // sv_cleanmaps -- removed
	MSG_WriteBool   (netbuffer, false); // sv_fragexitswitch

	for (const auto& player : players)
	{
		if (player.ingame())
		{
			MSG_WriteShort(netbuffer, player.killcount);
			MSG_WriteShort(netbuffer, player.deathcount);

			int timeingame = (time(NULL) - player.JoinTime) / 60;
			if (timeingame < 0)
				timeingame = 0;
			MSG_WriteShort(netbuffer, timeingame);
		}
	}

	MSG_WriteLong(netbuffer, LAUNCHER_SPECTATORS_MARKER);
	MSG_WriteShort(netbuffer, sv_maxplayers);

	for (const auto& player : players)
	{
		if (player.ingame())
			MSG_WriteBool(netbuffer, player.spectator);
	}

	MSG_WriteLong   (netbuffer, LAUNCHER_PASSWORD_MARKER);
	MSG_WriteShort  (netbuffer, 0); // join_passowrd

	MSG_WriteLong   (netbuffer, GAMEVER);

	// TODO: handle patch files
	MSG_WriteByte   (netbuffer, 0);  // patchfiles.size()
//  MSG_WriteByte   (netbuffer, patchfiles.size());

//  for (size_t n = 0; n < patchfiles.size(); n++)
//      MSG_WriteString(netbuffer, patchfiles[n].c_str());
}

//
// writeConnectionSequence()
//
//   Emulates the sequence of messages that the server sends to a client in
//   the packet with sequence number 0 and writes them to netbuffer.
//

extern int last_svgametic;

void NetDemo::writeConnectionSequence()
{
	const player_t& player = consoleplayer();

	{
		buf_t& headerBuffer = captured.Obtain();

		PacketHeaderType packetHeader {0};

		packetHeader.originatorTic  = last_svgametic;
		packetHeader.destinationTic = player.tic;

		// Please note that we pack the header in proper socket-style for the connection sequence
		// because the netdemo connection playback actually uses the messenger via CL_Connect.
		packetHeader.Pack(headerBuffer);
	}

	// Server sends our player id and digest
	captured.Write( SVC_ConsolePlayer(player, digest) );

	// our userinfo
	captured.Write( SVC_UserInfo(player, player.GameTime) );

	// Server sends its settings
	cvar_t *var = GetFirstCvar();
	while (var)
	{
		if (var->flags() & CVAR_SERVERINFO)
		{
			captured.Write( SVC_ServerSettings(*var) );
		}
		var = var->GetNext();
	}

	// Server tells everyone if we're a spectator
	captured.Write( SVC_PlayerMembers(player, SVC_PM_SPECTATOR) );

	// Server sends wads & map name
	captured.Write( SVC_LoadMap(wadfiles, patchfiles, level.mapname.c_str(), level.time) );

	// Server spawns the player
	captured.Write( SVC_SpawnPlayer(player) );
}


NetDemo::SnapshotVector::const_iterator NetDemo::lookupSnapshot(const SnapshotVector& i_vector, uint32_t gameticnum) const
{
	if (gameticnum < streamHeader.starting_gametic or
	    gameticnum > streamHeader.ending_gametic or
	    i_vector.empty())
	{
		return i_vector.end();
	}

	auto iter = std::upper_bound(i_vector.begin(),
	                             i_vector.end(),
	                             gameticnum);

	// We know that the tic number is within the valid range and that there's at least one snapshot,
	// but upper_bound will return end() if the tic number is between the start of the last snapshot
	// and the ending_gametic.
	//
	// In any case, we want to return the element BEFORE the result of upper_bound, unless it's the
	// very first element.

	if (iter == i_vector.begin())
	{
		return iter;
	}
	return iter-1;
}


// getSnapshotForNetdemotic()
//
//      Returns the snapshot that preceeds the netdemoticnum parameter or returns
//      snapshot_index.end() if the netdemoticnum is out of bounds.
//
NetDemo::SnapshotVector::const_iterator NetDemo::getSnapshotForNetdemotic(uint32_t i_netdemoticnum) const
{
	return lookupSnapshot(snapshot_index, streamHeader.starting_gametic + i_netdemoticnum);
}

// getSnapshotForGametic()
//
//      Returns the snapshot that preceeds the gameticnum parameter or returns
//      snapshot_index.end() if the gameticnum is out of bounds.
//
NetDemo::SnapshotVector::const_iterator NetDemo::getSnapshotForGametic(uint32_t gameticnum) const
{
	return lookupSnapshot(snapshot_index, gameticnum);
}

// getMapLoadSnapshotForGametic()
//
//      Returns the snapshot that loaded the map that is being played as of the given gametic.
//      Returns map_index.end() if the gametic is out of bounds.
NetDemo::SnapshotVector::const_iterator NetDemo::getMapLoadSnapshotForGametic(uint32_t gameticnum) const
{
	return lookupSnapshot(map_index, gameticnum);
}

// getCurrentSnapshotIter()
//
//      Returns the iterator into the snapshot_index vector that immediately
//      preceeds the current gametic.
//
NetDemo::SnapshotVector::const_iterator NetDemo::getCurrentSnapshotIter() const
{
	return lookupSnapshot(snapshot_index, static_cast<uint32_t>(gametic));
}

//
// getCurrentMapIter()
//
//      Returns the iterator into the map_index vector for the map that the
//      is currently being played.
//
NetDemo::SnapshotVector::const_iterator NetDemo::getCurrentMapIter() const
{
	return lookupSnapshot(map_index, static_cast<uint32_t>(gametic));
}

//
// nextTic()
//
//      Advance to the next gametic.
//
void NetDemo::nextTic()
{
	if (!isPaused())
		return;

	pause_netdemotic = netdemotic + 1;
	state = oldstate;
	::paused = false;
}

//
// prevTic()
//
//		Rewind to the previous gametic.
//		It has to rewind to the last snapshot
//		and replay from there.
//
void NetDemo::prevTic()
{
	if (!isPaused())
		return;

	seekNetdemotic(netdemotic - 1);
}

//
// nextSnapshot()
//
//      Reads the snapshot that follows the current gametic and
//      restores the world state to the snapshot
//
void NetDemo::nextSnapshot()
{
	auto currentIter = getCurrentSnapshotIter();

	if (currentIter   == snapshot_index.end() or
	    currentIter+1 == snapshot_index.end())
	{
		return;
	}

	readSnapshot(currentIter+1);
}


//
// prevSnapshot()
//
//      Reads the snapshot that preceeds the current gametic and
//      restores the world state to the snapshot
//
void NetDemo::prevSnapshot()
{
	auto iter = getCurrentSnapshotIter();

	if (iter == snapshot_index.end())        // Unlikely, but validate it anyway.
		return;

	if (iter != snapshot_index.begin())
	{
		iter -= 1;
	}

	readSnapshot(iter);
}

//
// nextMap()
//
//      Reads the snapshot at the begining of the next map and
//      restores the world state to the snapshot
//
void NetDemo::nextMap()
{
	auto iter = getCurrentMapIter();
	if (iter == map_index.end())
		return;

	iter += 1;

	if (iter == map_index.end())
		return;

	readSnapshot(iter);
}

//
// prevMap()
//
//      Reads the snapshot at the begining of the previous map and
//      restores the world state to the snapshot
//
void NetDemo::prevMap()
{
	auto iter = getCurrentMapIter();

	if (iter == map_index.end())
		return;

	if (iter != map_index.begin())
	{
		iter -= 1;
	}

	readSnapshot(iter);
}


//
// readSnapshot()
//
//
bool NetDemo::readSnapshot(SnapshotVector::const_iterator snap)
{
	if (not isPlaying())
		return false;

	gametic = snap->ticnum;
	demofp.seekg(snap->offset, std::ios::beg);

	// read the values for length, gametic, and message type
	netdemo_message_t type;
	uint32_t len = 0, tic = 0;
	if (!readMessageHeader(type, len, tic))
	{
		fatalError("Failed to read netdemo message header.");
		return false;
	}

	// Clear the snapshot buffer and read into it.
	snapbuf.clear();
	snapbuf.resize(len);

	demofp.read(reinterpret_cast<char*>(snapbuf.data()), len);  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
	if (demofp.gcount() < len)
	{
		fatalError("Unable to read snapshot from data file");
		return false;
	}

	readSnapshotData(snapbuf);
	netdemotic = snap->ticnum - streamHeader.starting_gametic;

	Wipe_Suppress(2);

	return true;
}


//
// calculateTotalTime()
//
//   Returns the total length of the demo in seconds
//
int NetDemo::calculateTotalTime() const
{
	if (not isInPlayback())
		return 0;

	return ((streamHeader.ending_gametic - streamHeader.starting_gametic) / TICRATE);
}


//
// calculateTimeElapsed()
//
//   Returns the number of seconds since the demo started playing
//
int NetDemo::calculateTimeElapsed() const
{
	if (not isInPlayback())
		return 0;

	int elapsed = netdemotic / TICRATE;
	int totaltime = calculateTotalTime();

	if (elapsed > totaltime)
		return totaltime;

	return elapsed;
}

const std::vector<int> NetDemo::getMapChangeTimes() const
{
	std::vector<int> times;

	for (const auto [ticnum, _] : map_index)
	{
		const int start_time = (ticnum - streamHeader.starting_gametic) / TICRATE;
		times.push_back(start_time);
	}

	return times;
}

bool NetDemo::seekGametic(int requestedGametic)
{
	if (not isInPlayback()
	    or std::cmp_less    (requestedGametic, streamHeader.starting_gametic)
	    or std::cmp_greater (requestedGametic, streamHeader.ending_gametic))
	{
		return false;
	}

	if (requestedGametic == gametic)
		return true;

	auto snapshotIter = getSnapshotForGametic(requestedGametic);
	if (snapshotIter == snapshot_index.end())
		return false;

	// First, we have to be playing to load a snapshot.  Then we have to be playing to
	// fast-forward to the requested tic.  If we fail, we just simply pause.
	resume();

	// If we're switching maps, then load the snapshot that walks the client through the
	// proper map-change message sequence before we try to load the commanded snapshot.
	// This avoids some glitches, including missing mobjs and mis-interpolations.
	const auto currentMapLoadIter = getCurrentMapIter();
	const auto destinationMapIter = getMapLoadSnapshotForGametic(requestedGametic);
	if (currentMapLoadIter != destinationMapIter)
	{
		readSnapshot(destinationMapIter);
	}

	auto currentSnapshotIter = getCurrentSnapshotIter();

	// We want to force a snapshot load if we need to skip backwards by any amount or if
	// we're advancing to another snapshot, and the target is more than a second out.
	// The only reason for the one second out is that we can just easily fast-forward
	// 35 tics.  It's pretty arbitary really.
	const bool mustLoadSnapshot = requestedGametic < gametic
	                              or (snapshotIter != currentSnapshotIter
	                                  and requestedGametic > gametic + TICRATE);

	const bool isReadyToFF = mustLoadSnapshot ? readSnapshot(snapshotIter) : true;

	if (isReadyToFF)
	{
		// FIXME:   If we try to pause at the very beginning of a snapshot, we get a horrible
		//          view interpolation error.  Workaround: advance one tic.
		if (requestedGametic == snapshotIter->ticnum)
		{
			requestedGametic += 1;
		}
		timingdemo = true;
		pause_netdemotic = requestedGametic - streamHeader.starting_gametic;

		return true;
	}
	pause();
	return false;
}

bool NetDemo::seekNetdemotic(int requestedNetdemotic)
{
	return seekGametic(requestedNetdemotic + streamHeader.starting_gametic);
}

void NetDemo::writeMapChange()
{
	if (connected && gamestate == GS_LEVEL)
	{
		writeSnapshotData(snapbuf);
		writeChunk(snapbuf.data(), snapbuf.size(), NetDemo::MSG_MAP_CHANGE);
		last_map_tic = gametic;
	}
}

void NetDemo::writeIntermission()
{
	if (connected && gamestate == GS_INTERMISSION)
	{
		writeSnapshotData(snapbuf);
		writeChunk(snapbuf.data(), snapbuf.size(), NetDemo::MSG_SNAPSHOT);
	}
}

//
// writeSnapshotData()
//
//   Write the entire state of the game to netbuffer.  Called by
//   writeSnapshot() and used to simulate SV_ClientFullUpdate() when
//   writing the connection sequence at the start of a netdemo.
//

void NetDemo::writeSnapshotData(std::vector<byte>& buf)
{
	G_SnapshotLevel();

	FLZOMemFile memfile;
	memfile.Open();         // open for writing

	FArchive arc(memfile);

	// Save the server cvars
	byte vars[4096], *vars_p;
	vars_p = vars;

	cvar_t::C_WriteCVars(&vars_p, CVAR_SERVERINFO, 4096);
	arc.WriteCount(vars_p - vars);
	arc.Write(vars, vars_p - vars);

	// write wad info
	arc << static_cast<byte>(wadfiles.size() - 1);
	for (size_t i = 1; i < wadfiles.size(); i++)
	{
		arc << D_CleanseFileName(::wadfiles[i].getBasename()).c_str();
		arc << ::wadfiles[i].getMD5().getHexCStr();
	}

	arc << static_cast<byte>(patchfiles.size());
	for (const auto& file : patchfiles)
	{
		arc << D_CleanseFileName(file.getBasename()).c_str();
		arc << file.getMD5().getHexCStr();
	}

	// write map info
	arc << level.mapname.c_str();
	arc << static_cast<byte>(gamestate == GS_INTERMISSION);

	P_SerializeRNGState(arc);
	P_SerializeACSDefereds(arc);
	P_SerializeHorde(arc);

	// Save the status of the flags in CTF
	for (int i = 0; i < NUMTEAMS; i++)
		arc << GetTeamInfo(static_cast<team_t>(i))->FlagData;

	// Save team points
	for (int i = 0; i < NUMTEAMS; i++)
		arc << GetTeamInfo(static_cast<team_t>(i))->Points;

	for (int i = 0; i < NUM_WORLDVARS; i++)
	{
		arc << ACS_WorldVars[i];
		ACSWorldGlobalArray worldarr = ACS_WorldArrays[i];
		arc << worldarr.size();
		for (const auto& [key, val] : worldarr)
		{
			arc << key;
			arc << val;
		}
	}


	for (int i = 0; i < NUM_GLOBALVARS; i++)
	{
		arc << ACS_GlobalVars[i];
		ACSWorldGlobalArray globalarr = ACS_GlobalArrays[i];
		arc << globalarr.size();
		for (const auto& [key, val] : globalarr)
		{
			arc << key;
			arc << val;
		}
	}

	arc << rollerState;

	// Storing the level-snapshots at this location is critically important.  Please see corresponding
	// comment in readSnapshotData.
	G_SerializeSnapshots(arc);

	// This must come after the snapshots so that we load it after the G_InitNew in readSnapshotData.
	arc << level.time;

	P_SerializeSprees(arc);

	byte check = 0x1d;
	arc << check;          // consistancy marker

	arc.Close();

	// Resize the snapshot buffer to hold our snapshot size.
	buf.resize(memfile.Length());
	memfile.WriteToBuffer(buf.data(), buf.size());

	if (level.info->snapshot != NULL)
	{
		delete level.info->snapshot;
		level.info->snapshot = NULL;
	}
}


void NetDemo::readSnapshotData(std::vector<byte>& buf)
{
	const byte cid = cmdstate.GetConsolePlayerId();
	const byte did = cmdstate.GetDisplayPlayerId();
	const byte fid = cmdstate.GetFreecamId();
	const bool wasFreecam = cmdstate.IsFreecam();

	for (auto& freecam : freecams)
	{
		freecam.persistPosition();
	}

	P_ClearAllNetIds();

	// Remove all players
	players.clear();

	CL_ResetWorldPrediction();
	::lastEchoedClientTic = 0;
	::last_svgametic      = 0;
	world_index           = 0;

	// Remove all actors
	TThinkerIterator<AActor> iterator;
	AActor *mo;
	while ( (mo = iterator.Next() ) )
		mo->Destroy();

	gameaction = ga_nothing;

	FLZOMemFile memfile;

	memfile.Open(buf.data()); // open for reading

	FArchive arc(memfile);

	// Read the server cvars
	byte vars[4096], *vars_p;
	vars_p = vars;
	size_t len = arc.ReadCount ();
	arc.Read(vars, len);
	cvar_t::C_ReadCVars(&vars_p);

	// read wad info
	OWantFiles newwadfiles, newpatchfiles;
	byte numwads, numpatches;
	std::string res, hashStr;

	arc >> numwads;
	for (size_t i = 0; i < numwads; i++)
	{
		arc >> res;
		arc >> hashStr;

		OMD5Hash hash;
		OMD5Hash::makeFromHexStr(hash, hashStr);

		OWantFile want;
		OWantFile::makeWithHash(want, res, OFILE_WAD, hash);
		newwadfiles.push_back(want);
	}

	arc >> numpatches;
	for (size_t i = 0; i < numpatches; i++)
	{
		arc >> res;
		arc >> hashStr;

		OMD5Hash hash;
		OMD5Hash::makeFromHexStr(hash, hashStr);

		OWantFile want;
		OWantFile::makeWithHash(want, res, OFILE_DEH, hash);
		newpatchfiles.push_back(want);
	}

	std::string mapname;
	bool intermission;
	arc >> mapname;
	arc >> intermission;

	P_SerializeRNGState(arc);
	P_SerializeACSDefereds(arc);
	P_SerializeHorde(arc);

	// Read the status of flags in CTF
	for (int i = 0; i < NUMTEAMS; i++)
		arc >> GetTeamInfo(static_cast<team_t>(i))->FlagData;

	// Read team points
	for (int i = 0; i < NUMTEAMS; i++)
		arc >> GetTeamInfo(static_cast<team_t>(i))->Points;

	for (int i = 0; i < NUM_WORLDVARS; i++)
	{
		arc >> ACS_WorldVars[i];
		int size, k, v;
		arc >> size;
		for (int j = 0; j < size; j++)
		{
			arc >> k;
			arc >> v;
			ACS_WorldArrays[i][k] = v;
		}
	}

	for (int i = 0; i < NUM_GLOBALVARS; i++)
	{
		arc >> ACS_GlobalVars[i];
		int size, k, v;
		arc >> size;
		for (int j = 0; j < size; j++)
		{
			arc >> k;
			arc >> v;
			ACS_GlobalArrays[i][k] = v;
		}
	}

	arc >> rollerState;

	multiplayer = true;

	// load a base level
	savegamerestore = true;     // Use the player actors in the savegame
	serverside = false;

	// load the resource files
	G_LoadWad(newwadfiles, newpatchfiles);

	// We read the level snapshots AFTER loading the wads because it's entirely possible that D_Shutdown
	// was needed in order to make a Wad Reboot happen across an unnatural level progression.  If that
	// happens, all level snapshots are wiped out unconditionally.  So by loading the level-snapshot
	// after the Load Wad operation, we ensure that it'll be present for level initialization.
	G_SerializeSnapshots(arc);

	G_InitNew(mapname);
	savegamerestore = false;

	// Read the level time AFTER G_InitNew, which would wipe it out otherwise.
	arc >> level.time;

	P_SerializeSprees(arc);

	// read consistancy marker
	byte check;
	arc >> check;

	arc.Close();

	if (check != 0x1d)
		fatalError("Bad snapshot");

	cmdstate.SetPlayerIds(cid);

	// try to restore display player
	const player_t *disp = &idplayer(did);

	if (validplayer(*disp) and disp->ingame() and not disp->spectator)
		cmdstate.SetDisplayPlayerId(did);

	if (wasFreecam)
		cmdstate.SetFreecamId(fid);

	// Link the CTF flag actors to CTFdata[i].actor
	TThinkerIterator<AActor> flagiterator;
	while ( (mo = flagiterator.Next() ) )
	{
		for (int iTeam = 0; iTeam < NUMTEAMS; iTeam++)
		{
			TeamInfo* teamInfo = GetTeamInfo(static_cast<team_t>(iTeam));
			if (mo->sprite == teamInfo->FlagDownSprite || mo->sprite == teamInfo->FlagCarrySprite)
				teamInfo->FlagData.actor = mo->ptr();
		}
	}

	// Make sure the status bar is displayed correctly
	R_ForceViewWindowResize();
	ST_Start();

	// Make sure the message handling understands that the player is fully up-to-date.
	// Especially important for rollback replication.
	::hasReceivedFullUpdate = true;
}
