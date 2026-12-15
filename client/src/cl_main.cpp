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
//	CL_MAIN
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include "r_context.h"

#include "gstrings.h"
#include "d_player.h"
#include "g_game.h"
#include "p_local.h"
#include "p_tick.h"
#include "s_sound.h"
#include "gi.h"
#include "i_net.h"
#include "i_system.h"
#include "c_dispatch.h"
#include "st_stuff.h"
#include "m_argv.h"
#include "cl_main.h"
#include "c_effect.h"
#include "c_console.h"
#include "d_main.h"
#include "p_ctf.h"
#include "m_random.h"
#include "m_memio.h"
#include "w_ident.h"
#include "md5.h"
#include "m_fileio.h"
#include "r_sky.h"
#include "r_interp.h"
#include "cl_demo.h"
#include "cl_download.h"
#include "cl_maplist.h"
#include "cl_vote.h"
#include "p_mobj.h"
#include "p_snapshot.h"
#include "p_lnspec.h"
#include "cl_netgraph.h"
#include "p_pspr.h"
#include "clc_message.h"
#include "g_levelstate.h"
#include "v_text.h"
#include "hu_stuff.h"
#include "p_acs.h"
#include "i_input.h"
#include "resources/res_filelib.h"
#include "i_time.h"
#include "msg_pack.h"

#include "g_gametype.h"
#include "cl_parse.h"
#include "cl_replay.h"
#include "freecam.h"

#include "m_consolecommandstream.h"

#include "OdaMessenger.h"
#include "CanarySocket.h"
#include "PlayerStateRoller.h"

#include <bitset>
#include <chrono>
#include <memory_resource>
#include <ranges>
#include <regex>
#include <set>
#include <sstream>

#include "server.pb.h"

#if _MSC_VER == 1310
#pragma optimize("",off)
#endif

#ifndef _WIN32
#   include <netinet/in.h>
#endif

// denis - fancy gfx, but no game manipulation
bool clientside = true, serverside = false;
baseapp_t baseapp = client;

gameplatform_t platform;

extern bool step_mode;

// denis - client version (VERSION or other supported)
short version = 0;
int gameversion = 0;				// GhostlyDeath -- Bigger Game Version
int gameversiontosend = 0;		// If the server is 0.4, let's fake our client info

int last_received;

// [SL] 2012-03-17 - world_index is the gametic on the server that the client
// is currently simulating.  world_index_accum is a continuous accumulator that
// is used to advance world_index if appropriate.
int       world_index = 0;
float     world_index_accum = 0.0f;

int       last_svgametic = 0;
int       lastEchoedClientTic = 0;

bool      hasReceivedFullUpdate = false;

static bool resource_digests_unacked = false;
static int  resource_digests_sent_tic = 0;
static bool resource_digests_wanted = false;
bool      isReceivingFullUpdate = false;

std::string connectpasshash = "";

bool      connected;
netadr_t  serveraddr; // address of a server
netadr_t  lastconaddr;

extern NetGraph netgraph;
namespace
{
	auto pool { std::make_unique<std::pmr::unsynchronized_pool_resource>() };
}
OdaMessenger messenger { pool };

static std::unique_ptr<CanarySocketClient> s_canary;

PlayerStateRoller rollerState{};

// denis - unique session key provided by the server
std::string digest;

std::string server_host = "";	// hostname of server

// [SL] 2011-06-27 - Class to record and playback network recordings
NetDemo netdemo;
// [SL] 2011-07-06 - not really connected (playing back a netdemo)
bool forcenetdemosplit = false;		// need to split demo due to svc_reconnect

odaproto::clc::PlayerInput localcmds[MAXSAVETICS];

// [SL] 2012-03-07 - Players that were teleported during the current gametic
std::set<byte> teleported_players;

// [SL] 2012-04-06 - moving sector snapshots received from the server
std::map<unsigned short, SectorSnapshotManager> sector_snaps;

EXTERN_CVAR (sv_weaponstay)
EXTERN_CVAR (sv_teamsinplay)

EXTERN_CVAR (sv_downloadsites)
EXTERN_CVAR (cl_downloadsites)

EXTERN_CVAR (cl_predictsectors)

EXTERN_CVAR (mute_spectators)
EXTERN_CVAR (mute_enemies)

EXTERN_CVAR (cl_autoaim)
EXTERN_CVAR (cl_noclip_spectator)

EXTERN_CVAR (cl_interp)
EXTERN_CVAR (cl_serverdownload)
EXTERN_CVAR (cl_forcedownload)

// [SL] Force enemies to have the specified color
EXTERN_CVAR (r_forceenemycolor)
EXTERN_CVAR (r_forceteamcolor)

EXTERN_CVAR (hud_revealsecrets)
EXTERN_CVAR(debug_disconnect)

void P_PlayerLeavesGame(player_t* player);

constexpr int PACKET_LOSS_HALT_THRESHOLD_TICS   = (TICRATE * 2) - 5;  // Just shy of 2 seconds.
constexpr int NETWORK_ERROR_ICON_THRESHOLD_TICS = TICRATE;            // 1 second.

bool CL_PacketLossHaltIsInEffect()
{
	return connected and gametic - last_received > PACKET_LOSS_HALT_THRESHOLD_TICS;
}

bool CL_NetworkErrorIsIndicated()
{
	return connected and gametic - last_received > NETWORK_ERROR_ICON_THRESHOLD_TICS;
}

//
// CL_GetPlayerColor
//
// Returns the color for the player after applying game logic (teammate, enemy)
// and applying CVARs like r_forceteamcolor and r_forceenemycolor.
//
argb_t CL_GetPlayerColor(const player_t& player)
{
	return R_GetPlayerDrawColor(player.userinfo.color, player.userinfo.team,
	                            player.id == cmdstate.GetConsolePlayerId());
}

static void CL_RebuildAllPlayerTranslations()
{
	R_RebuildTranslations();

	// [SL] vanilla demo colors override
	if (demoplayback)
		return;

	for (auto& player : players)
	{
		R_BuildPlayerTranslation(player.id, CL_GetPlayerColor(player), player.userinfo.colorpreset);
	}
}

CVAR_FUNC_IMPL (r_enemycolor)
{
	CL_RebuildAllPlayerTranslations();
}

CVAR_FUNC_IMPL (r_teamcolor)
{
	CL_RebuildAllPlayerTranslations();
}

CVAR_FUNC_IMPL (r_forceenemycolor)
{
	CL_RebuildAllPlayerTranslations();
}

CVAR_FUNC_IMPL (r_forceteamcolor)
{
	CL_RebuildAllPlayerTranslations();
}

CVAR_FUNC_IMPL (cl_team)
{
	if (var.asInt() >= sv_teamsinplay)
		var.Set(sv_teamsinplay.asInt() - 1);

	CL_RebuildAllPlayerTranslations();
}

EXTERN_CVAR (sv_maxplayers)
EXTERN_CVAR (sv_maxclients)
EXTERN_CVAR (sv_infiniteammo)
EXTERN_CVAR (sv_nomonsters)
EXTERN_CVAR (sv_fastmonsters)
EXTERN_CVAR (sv_allowexit)
EXTERN_CVAR (sv_allowjump)
EXTERN_CVAR (sv_allowredscreen)
EXTERN_CVAR (sv_scorelimit)
EXTERN_CVAR (sv_itemsrespawn)
EXTERN_CVAR (sv_allowcheats)
EXTERN_CVAR (sv_allowtargetnames)
EXTERN_CVAR (sv_keepkeys)
EXTERN_CVAR (cl_mouselook)
EXTERN_CVAR (sv_freelook)
EXTERN_CVAR (cl_disconnectalert)
EXTERN_CVAR (waddirs)

void CL_PlayerTimes();
void CL_TryToConnect(uint32_t server_token);

bool M_FindFreeName(std::string &filename, const std::string &extension);

void CL_SimulateWorld();

// some doom functions (not csDoom)
void D_Display(void);
void D_DoAdvanceDemo(void);
void M_Ticker(void);

size_t P_NumPlayersInGame();
void P_KillMobj (AActor *source, AActor *target, const AActor *inflictor, bool joinkill, int mod);
void P_SetPsprite (player_t& player, int position, int32_t stnum);
void P_ExplodeMissile (AActor* mo);
bool P_CheckMissileSpawn (AActor* th);

void P_PlayerLookUpDown (player_t *p);
team_t D_TeamByName (const char *team);
gender_t D_GenderByName (const char *gender);
void AM_Stop();

//
// CL_CalculateWorldIndexSync
//
// Calculates world_index based on the most recently received gametic from the
// server and the number of tics the client wants to withold for interpolation.
//
static int CL_CalculateWorldIndexSync()
{
	return last_svgametic ? last_svgametic - cl_interp : 0;
}

//
// CL_CalculateWorldIndexDriftCorrection
//
// [SL] 2012-03-17 - Try to maintain sync with the server by gradually
// slowing down or speeding up world_index
//
static int CL_CalculateWorldIndexDriftCorrection()
{
	static constexpr float CORRECTION_PERIOD = 1.0f / 16.0f;

	int delta = CL_CalculateWorldIndexSync() - world_index;
	if (delta == 0)
		world_index_accum = 0.0f;
	else
		world_index_accum += CORRECTION_PERIOD * delta;

	// truncate the decimal portion of world_index_accum
	int correction = static_cast<int>(world_index_accum);

	// reset world_index_accum if our correction will affect world_index
	if (correction != 0)
		world_index_accum = 0.0f;

	return correction;
}

//
// CL_ResyncWorldIndex
//
// Recalculate world_index based and resets world_index_accum, which keeps
// track of how much the sync has drifted.
//
void CL_ResyncWorldIndex()
{
	world_index = CL_CalculateWorldIndexSync();
	world_index_accum = 0.0f;

	D_DiscardElapsedTime();
	CL_ResetWorldPrediction();
}

void Host_EndGame(const char *msg)
{
    PrintFmt("{}", msg);
	CL_QuitNetGame(NQ_SILENT);
}

void CL_QuitNetGame(const netQuitReason_e reason)
{
	if(connected && !simulated_connection)
	{
		CL_CompleteDisconnect(reason);

		sv_gametype = GM_COOP;
		ClientReplay::getInstance().reset();
	}
	else
	{
		// Make sure we do a proper silent disconnect in single player.
		CL_CompleteDisconnect(NQ_SILENT);
	}

	if (paused)
	{
		paused = false;
		S_ResumeMusic();
	}

	serveraddr = {};
	AM_Stop();

	serverside = clientside = true;
	network_game = false;
	simulated_connection = false;	// Ch0wW : don't block people connect to a server after playing a demo

	sv_freelook = 1;
	sv_allowjump = 1;
	sv_allowexit = 1;
	sv_allowredscreen = 1;

	mute_spectators = 0.f;
	mute_enemies = 0.f;

	{
		// [jsd] unlink player pointers from AActors; solves crash in R_ProjectSprites after a svc_disconnect message.
		for (auto& player : players) {
			if (player.mo) {
				player.mo->player = NULL;
			}
		}

		players.clear();
	}

	freecams.clear();

	hasReceivedFullUpdate = false;
	resource_digests_unacked = false;
	resource_digests_wanted = false;

	if (netdemo.isRecording())
		netdemo.stopRecording();

	if (netdemo.isInPlayback())
		netdemo.stopPlaying();

	demoplayback = false;

	// Reset the palette to default
	V_ResetPalette();

	cvar_t::C_RestoreCVars();

	switch (reason)
	{
	default: // Also NQ_SILENT
		break;
	case NQ_DISCONNECT:
		PrintFmt("Disconnected from server\n");
		break;
	case NQ_ABORT:
		PrintFmt("Connection attempt aborted\n");
		break;
	case NQ_PROTO:
		PrintFmt("Disconnected from server: Unrecoverable protocol error\n");
		break;
	case NQ_SERVER_DROP:
		PrintFmt("Dropped by server\n");
		break;
	case NQ_SERVER_ABORT:
		PrintFmt("Server terminated unexpectedly\n");
		break;
	}

	if (::debug_disconnect)
		PrintFmt("{}\n", M_GetStacktrace("Disconnect location:", false));
}

static void CL_HandleDisconnectCompletionPacket()
{
	// We're in the middle of trying to complete the client-initiated disconnection.
	// The only thing we care to handle now are Acknowledgements and the DisconnectClient
	// confirmation.
	while (::net_message.BytesLeftToRead() > 0)
	{
		const ParseResultType result = CL_ParseCommand(::net_message);

		switch (result.cmd)
		{
			case svc_disconnectclient:
			case msg_ack:               // fall-thru
				CL_ProcessCommand(result);
				break;
			default:
				break;
		}
	}
}

static void CL_GracefulClientInitiatedDisconnect()
{
	const dtime_t oneTicInNanosec = static_cast<dtime_t>(1000000000.0 / static_cast<double>(TICRATE));

	messenger.Clear();

	// Again, make sure that we allow for immediate retransmits.
	messenger.SetRetransmitDelay(0);

	messenger.Reliable().Write(CLC_DisconnectMe());
	messenger.SendAll(gametic, serveraddr);

	const dtime_t disconnectStartTime   = I_GetTime();
	const dtime_t disconnectTimeoutTime = disconnectStartTime + I_ConvertTimeFromMs(2000);

	// We have to maintain a fake tic to ensure that we don't exhaust the messenger's
	// byte budget.  It doesn't matter that we're faking out the messenger because we'll
	// be resetting it to default at the end of this function.

	int fakeTics = gametic;
	while (connected and I_GetTime() < disconnectTimeoutTime)
	{
		I_Sleep(oneTicInNanosec);

		++fakeTics;
		while (NET_GetPacket())
		{
			if (messenger.Receive(gametic, ::net_message) == MessageResultEnum::ACCEPT)
			{
				// If we see ACCEPT, it means we have acks that have to be handled immediately.
				messenger.NextReceivedPacket(::net_message);
				CL_HandleDisconnectCompletionPacket();
			}
		}

		// Now make sure any received, enqueued reliable packets get serviced.
		// This is where a svc_disconnectclient would get handled and thereby `connected` goes false.
		while (messenger.NextReceivedPacket(::net_message))
		{
			CL_HandleDisconnectCompletionPacket();
		}

		// Make sure that the server gets its acks during this packet burndown phase.
		messenger.SendAll(fakeTics, serveraddr);
	}

	if (connected)
	{
		PrintFmt(PRINT_WARNING, "Server did not acknowledge the disconnection - continuing anyway - expecting (and ignoring) challenge errors...\n");
	}
}

static void CL_DrainSocket()
{
	const dtime_t oneTicInNanosec = static_cast<dtime_t>(1000000000.0 / static_cast<double>(TICRATE));

	// In a very high-latency situation, even though we've seen the svc_disconnectclient
	// confirmation from the server, the pipe could still be backed up with
	// retransmits and acks.  Just drain until we get several consecutive tics
	// without new packets.
	int         consecutiveTicsWithoutPackets = 0;
	const int   desiredTicsWithoutPackets     = 5;  // total guess..

	const dtime_t lastTimeout = I_GetTime() + I_ConvertTimeFromMs(2000);
	while (consecutiveTicsWithoutPackets < desiredTicsWithoutPackets and I_GetTime() < lastTimeout)
	{
		I_Sleep(oneTicInNanosec);
		bool packetWasSeen = false;
		while (NET_GetPacket())
		{
			packetWasSeen = true;
		}

		consecutiveTicsWithoutPackets = packetWasSeen ? 0 : consecutiveTicsWithoutPackets + 1;
	}

	if (consecutiveTicsWithoutPackets < desiredTicsWithoutPackets)
	{
		PrintFmt(PRINT_WARNING, "Still too many packets inbound - continuing anyway - expecting (and ignoring) challenge errors...\n");
	}
}

void CL_CompleteDisconnect(netQuitReason_e reason)
{
	if (connected and not simulated_connection)
	{
		switch (reason)
		{
			// The server instructed us to drop, so it's already walking us out the door - we only need to
			// // send the acknowledgements, nothing else.
			case NQ_SERVER_DROP:
				messenger.SendAll(gametic, serveraddr);
				break;

			// The server is just *gone*.  Just silently go away.
			case NQ_SERVER_ABORT:
				break;

			// Now the cases where server and client are operating normally.
			case NQ_SILENT:             [[ fallthrough ]];
			case NQ_DISCONNECT:         [[ fallthrough ]];
			case NQ_ABORT:              [[ fallthrough ]];
			case NQ_PROTO:
				CL_GracefulClientInitiatedDisconnect();
				break;
		}

		CL_DrainSocket();
	}

	connected             = false;
	::lastEchoedClientTic = 0;
	::last_svgametic      = 0;
	world_index           = 0;

	cmdstate.ResetDisplayPlayer();

	messenger = OdaMessenger{ pool };

	CL_ResetWorldPrediction();
	P_ClearAllNetIds();
	s_canary.reset();
	gameaction = ga_fullconsole;
}

void CL_Reconnect(netQuitReason_e reason)
{
	hasReceivedFullUpdate = false;

	if (netdemo.isRecording())
		forcenetdemosplit = true;

	ClientReplay::getInstance().reset();

	if (connected)
	{
		CL_CompleteDisconnect(reason);
	}
	else if (lastconaddr.ip[0])
	{
		serveraddr = lastconaddr;
	}

	simulated_connection = false;	// Ch0wW : don't block people connect to a server after playing a demo
	connecttimeout = 0;
}

std::string spyplayername;
void CL_CheckDisplayPlayer(void);

//
// CL_CheckDisplayPlayer
//
// Perfoms validation on the value of displayplayer_id based on the current
// game state and status of the consoleplayer.
//
void CL_CheckDisplayPlayer(void)
{
	static byte previd = cmdstate.GetConsolePlayerId();
	byte newid = 0;

	if (cmdstate.IsFreecam())
		return;

	// [jsd]: try to spy on player by name when connected if spyplayername is set:
	if (spyplayername.length() > 0) {
		player_t &spyplayer = nameplayer(spyplayername);
		if (validplayer(spyplayer)) {
			cmdstate.SetDisplayPlayerId(spyplayer.id);
		}
	}

	if (cmdstate.GetDisplayPlayerId() != previd)
		newid = cmdstate.GetDisplayPlayerId();

	if (!validplayer(displayplayer()) || !displayplayer().mo)
		newid = cmdstate.GetConsolePlayerId();

	if (!P_CanSpy(consoleplayer(), displayplayer(), demoplayback || netdemo.isInPlayback()))
		newid = cmdstate.GetConsolePlayerId();

	if (displayplayer().spectator)
		newid = cmdstate.GetConsolePlayerId();

	if (newid)
	{
		// Request information about this player from the server
		// (weapons, ammo, health, etc)
		messenger.Reliable().Write(CLC_Spy(newid));
		cmdstate.SetDisplayPlayerId(newid);

		// We have no idea where the new view target's weapon is sitting until the
		// server tells us, and in a netdemo it may never tell us at all.
		//
		// Park it at the neutral position rather than wherever we last
		// left this player.
		if (newid != cmdstate.GetConsolePlayerId() and validplayer(displayplayer()))
			P_RestPsprites(displayplayer());

		// Changing display player can sometimes affect status bar visibility
		// since the status bar isn't visible when display player is a spectator.
		// The status bar needs to be refreshed as well because the status bar face
		// widget background color changes.
		if (idplayer(newid).spectator != idplayer(previd).spectator)
			R_ForceViewWindowResize();
		ST_ForceRefresh();

		previd = newid;
	}

}

//
// CL_SpyCycle
//
// Cycles through the point-of-view of players in the game.  Checks
// are made to ensure only spectators can view enemy players.
//
template<class Iterator>
void CL_SpyCycle(const Iterator& begin, const Iterator& end, bool forward)
{
	// Make sure we have players to iterate over
	if (players.empty())
		return;

	if (gamestate == GS_INTERMISSION)
	{
		cmdstate.ResetDisplayPlayer();
		return;
	}

	if (!validplayer(displayplayer()))
	{
		CL_CheckDisplayPlayer();
		return;
	}

	// set the sentinal iterator to point to displayplayer
	Iterator sentinal = begin;
	while (sentinal != end and sentinal->id != cmdstate.GetDisplayPlayerId())
		++sentinal;

	// We can't find the displayplayer.  This is bad.
	if (sentinal == end)
		return;

	// iterate through all of the players until we reach sentinal again
	Iterator it = sentinal;

	do
	{
		// Increment iterator and wrap around if we hit end.
		// The sentinal will stop the lop.
		if (++it == end)
		{
			if (freecams.empty() or not CL_FreecamAllowSpy())
			{
				it = begin;
			}
			else // freecams available
			{
				cmdstate.SetFreecamId(forward ? freecams.front().id : freecams.back().id);
				R_ForceViewWindowResize();
				ST_ForceRefresh();
				return;
			}

		}

		if (CL_SpyPlayerIfAble(*it))
			return;

	} while (it != sentinal);
}

bool CL_SpyPlayerIfAble(player_t& player)
{
	// spectators only cycle between active players
	if (P_CanSpy(consoleplayer(), player, demoplayback or netdemo.isInPlayback()))
	{
		cmdstate.SetDisplayPlayerId(player.id);
		CL_CheckDisplayPlayer();

		if (demoplayback)
		{
			cmdstate.SetConsolePlayerId(player.id);
			ST_ForceRefresh();
		}

		P_FriendlyEffects(); // Mark any new friendly monsters with an effect

		return true;
	}
	return false;
}

void CL_SpyCycleFreecams(bool forward)
{
	const byte current_id = cmdstate.GetFreecamId();

	if (players.empty() and freecams.empty())
		return;

	const freecam_t* nextcam = freecam_t::getfreecam(forward ? current_id + 1 : current_id - 1);

	if (nextcam)
	{
		cmdstate.SetFreecamId(nextcam->id);
	}
	else // back to players
	{
		if (forward)
		{
			for (auto& player : players)
			{
				if (CL_SpyPlayerIfAble(player))
					break;
			}
		}
		else
		{
			for (auto& player : std::ranges::reverse_view(players))
			{
				if (CL_SpyPlayerIfAble(player))
					break;
			}
		}
		R_ForceViewWindowResize();
		ST_ForceRefresh();
	}
}

//
// CL_GetDisplayCamera
//
// Returns the camera of the object currently being displayed on screen
// Does not have to be a player!
//
AActor::AActorPtr& CL_GetDisplayCamera()
{
	if (cmdstate.IsPlayer())
		return displayplayer().camera;
	if (cmdstate.IsFreecam())
		return freecam_t::getfreecam(cmdstate.GetFreecamId())->mo;

	return displayplayer().camera;
}

// CL_GetDisplayMobj
//
// Returns the mobj of the object currently being displayed on screen
// Does not have to be a player!
//
AActor::AActorPtr& CL_GetDisplayMobj()
{
	if (cmdstate.IsPlayer())
		return displayplayer().mo;
	if (cmdstate.IsFreecam())
		return freecam_t::getfreecam(cmdstate.GetFreecamId())->mo;

	return displayplayer().mo;
}

commandingMobj_e CL_ActiveCommandingMobj()
{
	if (cmdstate.IsPlayer())
		return commandingMobj_e::PLAYER;
	if (cmdstate.IsFreecam())
		return commandingMobj_e::FREECAM;

	// this should never happen
	return commandingMobj_e::UNKNOWN;
}

void D_ProcessEvents();
void G_BuildTiccmd (ticcmd_t& cmd);

//
// NetUpdate
// Reads inputs, processes them, builds ticcmd for console player.
//
void NetUpdate (void)
{
	I_StartTic ();
	D_ProcessEvents ();

	switch (CL_ActiveCommandingMobj())
	{
		case commandingMobj_e::PLAYER:
			G_BuildTiccmd(consoleplayer().netcmds[gametic % BACKUPTICS]);
		    break;
	    case commandingMobj_e::FREECAM:
		    G_BuildTiccmd(freecam_t::getfreecam(cmdstate.GetFreecamId())->cmd);
		    break;
	    case commandingMobj_e::UNKNOWN:
		    PrintFmt("Warning - unknown commanding mobj, resetting to consoleplayer\n");
		    cmdstate.ResetDisplayPlayer();
		    CL_CheckDisplayPlayer();
		    G_BuildTiccmd(consoleplayer().netcmds[gametic % BACKUPTICS]);
		    break;
	}		
}

extern bool advancedemo;
uint64_t nextstep = 0;
int canceltics = 0;

void CL_StepTics(unsigned int count)
{
	DObject::BeginFrame ();

	// run the realtics tics
	while (count--)
	{
		if (canceltics && canceltics--)
			continue;

		NetUpdate();

		if (advancedemo)
			D_DoAdvanceDemo();

		C_Ticker();
		M_Ticker();
		HU_Ticker();

		if (P_AtInterval(TICRATE))
			CL_PlayerTimes();

		if (sv_gametype == GM_CTF)
			CTF_RunTics ();

		::levelstate.tic();

		Maplist_Runtic();

		OInterpolation::getInstance().ticGameInterpolation();

		G_Ticker ();

		if (netdemo.ticker())
		{
			gametic = netdemo.getGametic();
		}
		else
		{
			++gametic;
		}
	}

	DObject::EndFrame ();
}

//
// CL_DisplayTics
//
void CL_DisplayTics()
{
	I_GetEvents(true);
	D_Display();
}

//
// CL_RunTics
//
void CL_RunTics()
{
	const std::string cmd = M_ConsoleInput();
	if (cmd.length())
		AddCommandString(cmd);

	if (step_mode)
	{
		NetUpdate();

		if (nextstep)
		{
			canceltics = 0;
			CL_StepTics(nextstep);
			nextstep = 0;

			// debugging output
			extern unsigned char prndindex;
			if (!(players.empty()) && players.begin()->mo)
				PrintFmt("level.time {}, prndindex {}, {} {} {}\n",
				         level.time, prndindex, players.begin()->mo->x, players.begin()->mo->y, players.begin()->mo->z);
			else
 				PrintFmt("level.time {}, prndindex {}\n", level.time, prndindex);
		}
	}
	else
	{
		CL_StepTics(1);
	}

	if (!connected)
		CL_RequestConnectInfo();

	// Re-send resource digests until the server acknowledges receipt.
	if (::resource_digests_unacked and ::connected and not ::simulated_connection and
	    ::gametic - ::resource_digests_sent_tic > 5 * TICRATE)
	{
		CL_SendResourceDigests();
	}

	S_UpdateSounds(CL_GetDisplayCamera());	// move positional sounds
	S_UpdateMusic();	// play another chunk of music

	D_DisplayTicker();
}

/////// CONSOLE COMMANDS ///////

BEGIN_COMMAND (stepmode)
{
	step_mode = !step_mode;
}
END_COMMAND (stepmode)

BEGIN_COMMAND (step)
{
	nextstep = argc > 1 ? atoi(argv[1]) : 1;
}
END_COMMAND (step)

BEGIN_COMMAND (connect)
{
	if (argc == 1)
	{
	    PrintFmt("Usage: connect ip[:port] [password]\n");
	    PrintFmt("\n");
	    PrintFmt("Connect to a server, with optional port number");
	    PrintFmt(" and/or password\n");
	    PrintFmt("eg: connect 127.0.0.1\n");
	    PrintFmt("eg: connect 192.168.0.1:12345 secretpass\n");

	    return;
	}

	simulated_connection = false;	// Ch0wW : don't block people connect to a server after playing a demo

	C_FullConsole();
	gamestate = GS_CONNECTING;

	CL_QuitNetGame(NQ_SILENT);

	if (argc > 1)
	{
		std::string target = argv[1];

        // [Russell] - Passworded servers
        if(argc > 2)
        {
            connectpasshash = MD5SUM(argv[2]);
        }
        else
        {
            connectpasshash = "";
        }

		if(NET_StringToAdr (target.c_str(), &serveraddr))
		{
			if (!serveraddr.port)
				I_SetPort(serveraddr, SERVERPORT);

			lastconaddr = serveraddr;
		}
		else
		{
			PrintFmt("Could not resolve host {}\n", target);
			serveraddr = {};
		}
	}

	connecttimeout = 0;
}
END_COMMAND (connect)


BEGIN_COMMAND (disconnect)
{
	CL_QuitNetGame(NQ_SILENT);
}
END_COMMAND (disconnect)


BEGIN_COMMAND (reconnect)
{
	CL_Reconnect(NQ_SILENT);
}
END_COMMAND (reconnect)

BEGIN_COMMAND (players)
{
	// Gather all ingame players
	std::map<int, std::string> mplayers;
	for (const auto& player : players) {
		if (player.ingame()) {
			mplayers[player.id] = player.userinfo.netname;
		}
	}

	// Print them, ordered by player id.
	PrintFmt("PLAYERS IN GAME:\n");
	for (const auto& [id, name] : mplayers) {
		PrintFmt("{:>3d}. {}\n", id, name);
	}
	PrintFmt("{} {}\n", mplayers.size(), mplayers.size() == 1 ? "PLAYER" : "PLAYERS");
}
END_COMMAND (players)


BEGIN_COMMAND (playerinfo)
{
	player_t *player = &consoleplayer();

	if(argc > 1)
	{
		player_t &p = idplayer(atoi(argv[1]));

		if (!validplayer(p))
		{
			PrintFmt("Bad player number\n");
			return;
		}
		else
			player = &p;
	}

	if (!validplayer(*player))
	{
		PrintFmt("Not a valid player\n");
		return;
	}

	const std::string color = fmt::format("#{:02X}{:02X}{:02X}",
	    player->userinfo.color.getr(),
	    player->userinfo.color.getg(),
	    player->userinfo.color.getb());

	PrintFmt(PRINT_HIGH, "---------------[player info]----------- \n");
	PrintFmt(PRINT_HIGH, " userinfo.netname     - {:s} \n",		player->userinfo.netname);

	if (sv_gametype == GM_CTF || sv_gametype == GM_TEAMDM) {
		PrintFmt(PRINT_HIGH, " userinfo.team        - {:s} \n",
		       GetTeamInfo(player->userinfo.team)->ColorizedTeamName());
	}
	PrintFmt(PRINT_HIGH, " userinfo.aimdist     - {:d} \n",		player->userinfo.aimdist >> FRACBITS);
	PrintFmt(PRINT_HIGH, " userinfo.colorpreset - {:d} \n",		player->userinfo.colorpreset);
	PrintFmt(PRINT_HIGH, " userinfo.color       - {:s} \n",		color);
	PrintFmt(PRINT_HIGH, " userinfo.gender      - {:d} \n",		player->userinfo.gender);
	PrintFmt(PRINT_HIGH, " time                 - {:d} \n",		player->GameTime);
	PrintFmt(PRINT_HIGH, " spectator            - {:d} \n",		player->spectator);
	PrintFmt(PRINT_HIGH, " downloader           - {:d} \n",		player->playerstate == PST_DOWNLOAD);
	PrintFmt(PRINT_HIGH, "--------------------------------------- \n");
}
END_COMMAND (playerinfo)


BEGIN_COMMAND (kill)
{
    if (sv_allowcheats || G_IsCoopGame())
        messenger.Reliable().Write(CLC_Kill());
    else
        PrintFmt("You must run the server with '+set sv_allowcheats 1' or disable sv_keepkeys to enable this command.\n");
}
END_COMMAND (kill)


BEGIN_COMMAND (serverinfo)
{
	std::vector<std::string> server_cvars;

    cvar_t *Cvar = GetFirstCvar();
    size_t MaxFieldLength = 0;

    // [Russell] - Find the largest cvar name, used for formatting
    while (Cvar)
	{
        if (Cvar->flags() & CVAR_SERVERINFO)
        {
            size_t FieldLength = Cvar->name().length();

            if (FieldLength > MaxFieldLength)
                MaxFieldLength = FieldLength;

			// store this cvar name in our vector to be sorted later
			server_cvars.push_back(Cvar->name());
        }

        Cvar = Cvar->GetNext();
    }

	// sort the list of cvars
	std::sort(server_cvars.begin(), server_cvars.end());

    // Heading
    PrintFmt("\n{1:>{0}} - Value\n", MaxFieldLength, "Name");

    // Data
	for (const auto& varname : server_cvars)
	{
		cvar_t *dummy;
		Cvar = cvar_t::FindCVar(varname.c_str(), &dummy);

		PrintFmt("{1:>{0}} - {2}\n",
			     MaxFieldLength,
			     Cvar->name(),
			     Cvar->str());
	}

    PrintFmt("\n");
}
END_COMMAND (serverinfo)


BEGIN_COMMAND (rcon)
{
	if (connected && argc > 1)
	{
		const std::string_view commandString {args, std::min(static_cast<size_t>(256), strlen(args)) };

		messenger.Reliable().Write(CLC_Rcon(commandString));
	}
}
END_COMMAND (rcon)


BEGIN_COMMAND (rcon_password)
{
	if (connected && argc > 1)
	{
		messenger.Reliable().Write(CLC_RconPassword(MD5SUM(std::string(argv[1]) + digest)));
	}
}
END_COMMAND (rcon_password)

BEGIN_COMMAND (rcon_logout)
{
	if (connected)
	{
		messenger.Reliable().Write(CLC_RconLogout());
	}
}
END_COMMAND (rcon_logout)


BEGIN_COMMAND (playerteam)
{
	if (G_IsTeamGame())
		PrintFmt("Your are in the {} team.\n", V_GetTeamColor(consoleplayer().userinfo.team));
	else
		PrintFmt("You need to play a team-based gamemode in order to use this command.\n");
}
END_COMMAND (playerteam)

BEGIN_COMMAND (changeteams)
{
	int iTeam = static_cast<int>(consoleplayer().userinfo.team);
	iTeam = (iTeam + 1) % sv_teamsinplay.asInt();
	cl_team.Set(GetTeamInfo(static_cast<team_t>(iTeam))->ColorStringUpper);
}
END_COMMAND (changeteams)

BEGIN_COMMAND (spectate)
{
	bool spectator = consoleplayer().spectator;

	if (spectator)
	{
		// reset camera to self
		cmdstate.ResetDisplayPlayer();
		CL_CheckDisplayPlayer();
	}

	// Only send message if currently not a spectator, or to remove from play queue
	if (!spectator || consoleplayer().QueuePosition > 0)
	{
		messenger.Reliable().Write(CLC_SpectateBegin());
	}
}
END_COMMAND (spectate)

BEGIN_COMMAND(ready)
{
	messenger.Reliable().Write(CLC_Netcmd("ready"));
}
END_COMMAND(ready)

static void NetCmdHelp()
{
	PrintFmt(PRINT_HIGH,
	         "netcmd - Send an arbitrary string command to a server\n\n"
	         "Common commands:\n"
	         "  ] netcmd help\n"
	         "  Check to see if the server has any server-specific netcmd's.\n\n"
	         "  ] netcmd motd\n"
	         "  Ask the server for the MOTD.\n\n"
	         "  ] netcmd ready\n"
	         "  Set yourself as ready or unready.\n\n"
	         "  ] netcmd vote <\"yes\"|\"no\">\n"
	         "  Vote \"yes\" or \"no\" in an ongoing vote.\n");
}

BEGIN_COMMAND(netcmd)
{
	if (argc < 2)
	{
		NetCmdHelp();
		return;
	}

	messenger.Reliable().Write(CLC_Netcmd(argv+1, argv + argc));
}
END_COMMAND(netcmd)

BEGIN_COMMAND (join)
{
	//if (P_NumPlayersInGame() >= sv_maxplayers)
	//{
	//	C_MidPrint("The game is currently full", NULL);
	//	return;
	//}

	messenger.Reliable().Write(CLC_SpectateEnd());
}
END_COMMAND (join)

BEGIN_COMMAND (flagnext)
{
	if (sv_gametype == GM_CTF && (consoleplayer().spectator || netdemo.isPlaying()))
	{
		for (int i = 0; i < NUMTEAMS; i++)
		{
			byte id = GetTeamInfo(static_cast<team_t>(i))->FlagData.flagger;
			if (id != 0 and cmdstate.GetDisplayPlayerId() != id)
			{
				cmdstate.SetDisplayPlayerId(id);
				CL_CheckDisplayPlayer();
				return;
			}
		}
	}
}
END_COMMAND (flagnext)

BEGIN_COMMAND (spynext)
{
	if (cmdstate.IsFreecam())
		CL_SpyCycleFreecams(true);
	else
		CL_SpyCycle(players.begin(), players.end(), true);
}
END_COMMAND (spynext)

BEGIN_COMMAND (spyprev)
{
	if (cmdstate.IsFreecam())
		CL_SpyCycleFreecams(false);
	else
		CL_SpyCycle(players.rbegin(), players.rend(), false);
}
END_COMMAND (spyprev)

BEGIN_COMMAND (spy)
{
	if (argc <= 1) {
		if (spyplayername.length() > 0) {
			PrintFmt(PRINT_HIGH, "Unfollowing player '{}'.\n", spyplayername);

			// revert to not spying:
			cmdstate.ResetDisplayPlayer();
		} else {
			PrintFmt(PRINT_HIGH, "Expecting player name.  Try 'players' to list all player names.\n");
		}

		// clear last player name:
		spyplayername = "";
	} else {
		// remember player name in case of disconnect/reconnect e.g. level change:
		spyplayername = argv[1];

		PrintFmt(PRINT_HIGH, "Following player '{}'. Use 'spy' with no player name to unfollow.\n",
			     spyplayername);
	}

	CL_CheckDisplayPlayer();
}
END_COMMAND (spy)

void call_terms();

void CL_QuitCommand()
{
	call_terms();
	exit(EXIT_SUCCESS);
}

BEGIN_COMMAND (quit)
{
	CL_QuitCommand();
}
END_COMMAND (quit)

// An alias for 'quit'
BEGIN_COMMAND (exit)
{
	CL_QuitCommand();
}
END_COMMAND (exit)

//
// NetDemo related functions
//

CVAR_FUNC_IMPL (cl_netdemoname)
{
	// No empty format strings allowed.
	if (var.str().empty())
		var.RestoreDefault();
}

EXTERN_CVAR(cl_netdemodir)

//
// CL_GenerateNetDemoFileName
//
//
std::string CL_GenerateNetDemoFileName(const std::string &filename = cl_netdemoname.str())
{
	const std::string expanded_filename(M_ExpandTokens(filename));
	std::string newfilename(expanded_filename);
	newfilename = M_GetNetDemoFileName(newfilename, cl_netdemodir);

	// keep trying to find a filename that doesn't yet exist
	if (!M_FindFreeName(newfilename, "odd"))
	{
		I_Warning("Unable to generate netdemo file name.");
		return std::string();
	}

	return newfilename;
}

void CL_NetDemoPlay(const std::string& filename)
{
	std::string found = M_FindUserFileName(filename, ".odd");
	if (found.empty())
	{
		found = M_FindNetDemoFileName(filename, cl_netdemodir);
		if (found.empty())
		{
			PrintFmt(PRINT_WARNING, "Could not find demo {}.\n", filename);
			return;
		}
	}

	netdemo.startPlaying(found);
}

BEGIN_COMMAND(stopnetdemo)
{
	if (netdemo.isRecording())
	{
		netdemo.stopRecording();
	}
	else if (netdemo.isPlaying())
	{
		netdemo.stopPlaying();
	}
}
END_COMMAND(stopnetdemo)

BEGIN_COMMAND(netrecord)
{
	if (netdemo.isRecording())
	{
		PrintFmt(PRINT_HIGH, "Already recording a netdemo.  Please stop recording before "\
		         "beginning a new netdemo recording.\n");
		return;
	}

	if (!connected || simulated_connection)
	{
		PrintFmt(PRINT_HIGH, "You must be connected to a server to record a netdemo.\n");
		return;
	}

	std::string filename;
	if (argc > 1 && strlen(argv[1]) > 0)
		filename = CL_GenerateNetDemoFileName(argv[1]);
	else
		filename = CL_GenerateNetDemoFileName();

	if (netdemo.startRecording(filename))
		netdemo.writeMapChange();
}
END_COMMAND(netrecord)

BEGIN_COMMAND(netpause)
{
	if (netdemo.isPaused())
	{
		netdemo.resume();
		paused = false;
		PrintFmt(PRINT_HIGH, "Demo resumed.\n");
	}
	else if (netdemo.isPlaying())
	{
		netdemo.pause();
		paused = true;
		PrintFmt(PRINT_HIGH, "Demo paused.\n");
	}
}
END_COMMAND(netpause)

BEGIN_COMMAND(netplay)
{
	if(argc <= 1)
	{
		PrintFmt(PRINT_HIGH, "Usage: netplay <demoname>\n");
		return;
	}

	if (!connected)
	{
 		G_CheckDemoStatus();	// cleans up vanilla demo or single player game
	}

	CL_QuitNetGame(NQ_SILENT);
	connected = false;

	std::string filename = argv[1];
	CL_NetDemoPlay(filename);
}
END_COMMAND(netplay)

BEGIN_COMMAND(netdemostats)
{
	if (not netdemo.isInPlayback())
		return;

	std::vector<int> maptimes = netdemo.getMapChangeTimes();
	int curtime = netdemo.calculateTimeElapsed();
	int totaltime = netdemo.calculateTotalTime();

	PrintFmt(PRINT_HIGH, "\n{}\n", netdemo.getFileName());
	PrintFmt(PRINT_HIGH, "============================================\n");
	PrintFmt(PRINT_HIGH, "Total time: {} seconds\n", totaltime);
	PrintFmt(PRINT_HIGH, "Current position: {} seconds ({}%)\n",
		curtime, curtime * 100 / totaltime);
	PrintFmt(PRINT_HIGH, "Number of maps: {}\n", maptimes.size());
	for (size_t i = 0; i < maptimes.size(); i++)
	{
		PrintFmt(PRINT_HIGH, "> {:02d} Starting time: {} seconds\n",
			i + 1, maptimes[i]);
	}
}
END_COMMAND(netdemostats)

BEGIN_COMMAND(netff)
{
	if (netdemo.isPlaying())
		netdemo.nextSnapshot();
	else if (netdemo.isPaused())
		netdemo.nextTic();
}
END_COMMAND(netff)

BEGIN_COMMAND(netrew)
{
	if (netdemo.isPlaying())
		netdemo.prevSnapshot();
	else if (netdemo.isPaused())
		netdemo.prevTic();
}
END_COMMAND(netrew)

BEGIN_COMMAND(netnextmap)
{
	if (netdemo.isPlaying())
		netdemo.nextMap();
}
END_COMMAND(netnextmap)

BEGIN_COMMAND(netprevmap)
{
	if (netdemo.isPlaying())
		netdemo.prevMap();
}
END_COMMAND(netprevmap)

enum class SeekKindEnum
{
	NONE,
	ABSOLUTE_NETDEMOTIC,
	RELATIVE_NETDEMOTIC,
	ABSOLUTE_GAMETIC,
};

struct SeekParseResult
{
	SeekKindEnum kind    { SeekKindEnum::NONE };
	int          tics    { 0 };
	bool         isExact { true };
};

template <typename DurationType>
auto ParseTimeAs(const char* str, bool isNegative)
{
	const static std::regex regexHMS { "(\\d+):(\\d+):(\\d+)" };
	const static std::regex regexMS  { "(\\d+):(\\d+)" };

	std::tm dateTime {};
	std::cmatch match;
	if (std::regex_match(str, match, regexHMS))
	{
		std::from_chars(match[1].first, match[1].second, dateTime.tm_hour);
		std::from_chars(match[2].first, match[2].second, dateTime.tm_min);
		std::from_chars(match[3].first, match[3].second, dateTime.tm_sec);
	}
	else if (std::regex_match(str, match, regexMS))
	{
		std::from_chars(match[1].first, match[1].second, dateTime.tm_min);
		std::from_chars(match[2].first, match[2].second, dateTime.tm_sec);
	}

	const auto ticks = (DurationType(std::chrono::hours   { dateTime.tm_hour }) +
	                    DurationType(std::chrono::minutes { dateTime.tm_min  }) +
	                    DurationType(std::chrono::seconds { dateTime.tm_sec  })).count();

	return isNegative ? -ticks : ticks;
}

SeekParseResult ParseSeekValue(const char* valueStr)
{
	SeekParseResult result;

	if (not valueStr)
	{
		return result;
	}

	switch (*valueStr)
	{
		case 'g':       [[ fallthrough ]];
		case 'G':
			result.kind = SeekKindEnum::ABSOLUTE_GAMETIC;
			++valueStr;
			break;

		case '+':       [[ fallthrough ]];
		case '-':
			result.kind = SeekKindEnum::RELATIVE_NETDEMOTIC;
			break;

		default:
			result.kind = SeekKindEnum::ABSOLUTE_NETDEMOTIC;
			break;
	}

	char*      firstUnparsedPtr {nullptr};
	const long intValue = std::strtol(valueStr, & firstUnparsedPtr, 0);

	if (intValue and firstUnparsedPtr and *firstUnparsedPtr != ':')
	{
		result.tics = (result.kind == SeekKindEnum::ABSOLUTE_GAMETIC ? std::abs(intValue) : intValue);
		return result;
	}

	// If we already determined that we have a relative indicator, record the sign
	// and then skip it before trying to parse a time value.
	const bool isNegative = *valueStr == '-';

	if (result.kind == SeekKindEnum::RELATIVE_NETDEMOTIC)
	{
		++valueStr;
	}

	using TicsType = std::chrono::duration<int,
	                                       std::ratio<1, TICRATE>>;

	if (int timeParseResult = ParseTimeAs<TicsType>(valueStr, isNegative))
	{
		result.tics = timeParseResult;
	}
	// Okay, direct-to-tics didn't work.  Try milliseconds and flooring it to tics.
	else if (auto timeParseResult = ParseTimeAs<std::chrono::milliseconds>(valueStr, isNegative))
	{
		result.tics    = (timeParseResult * TICRATE) / 1000;
		result.isExact = false;
	}
	else
	{
		result.kind = SeekKindEnum::NONE;
	}
	return result;
}

BEGIN_COMMAND(netseek)
{
	if (argc <= 1)
	{
		PrintFmt(PRINT_HIGH, "Absolute seek:\n"
		                     "    netseek  <netdemo tic number>\n"
		                     "    netseek g<recorded gametic number>\n"
		                     "    netseek  <[hh:]mm:ss>\n"
		                     "Relative seek forward:\n"
		                     "    netseek +<tics>\n"
		                     "    netseek +<[hh:]mm:ss>\n"
		                     "Relative seek backward:\n"
		                     "    netseek -<tics>\n"
		                     "    netseek -<[hh:]mm:ss>\n"
		        );
		return;
	}
	if (not netdemo.isInPlayback())
	{
		PrintFmt(PRINT_WARNING, "Cannot seek because a netdemo isn't playing.  Use the 'netplay' command to start.\n");
		return;
	}

	const SeekParseResult parseResult = ParseSeekValue(argv[1]);

	DPrintFmt("Seek command: {} tics: {}\n",
	          parseResult.kind == SeekKindEnum::NONE ? "NONE" :
	          parseResult.kind == SeekKindEnum::ABSOLUTE_NETDEMOTIC ? "ABSOLUTE_NETDEMOTIC" :
	          parseResult.kind == SeekKindEnum::RELATIVE_NETDEMOTIC ? "RELATIVE_NETDEMOTIC" :
	          parseResult.kind == SeekKindEnum::ABSOLUTE_GAMETIC ? "ABSOLUTE_GAMETIC" :
	          "???",
	          parseResult.tics);

	if (parseResult.kind != SeekKindEnum::NONE and not parseResult.isExact)
	{
		PrintFmt(PRINT_WARNING, "Inexact seek: {} is not an exact tic.  Seeking to closest preceding tic...\n", argv[1]);
	}

	switch (parseResult.kind)
	{
		case SeekKindEnum::NONE:
			PrintFmt(PRINT_WARNING, "Cannot seek: cannot parse {}\n", argv[1]);
			break;

		case SeekKindEnum::ABSOLUTE_NETDEMOTIC:
			if (not netdemo.seekNetdemotic(parseResult.tics))
			{
				PrintFmt(PRINT_WARNING, "Cannot seek: {} is an invalid tic number\n", parseResult.tics);
			}
			break;

		case SeekKindEnum::RELATIVE_NETDEMOTIC:
			if (not netdemo.seekNetdemotic(netdemo.getNetdemotic() + parseResult.tics))
			{
				PrintFmt(PRINT_WARNING, "Cannot seek: {} {}{} == {} is an invalid tic number\n",
				         netdemo.getNetdemotic(),
				         parseResult.tics < 0 ? "" : "+",
				         parseResult.tics,
				         netdemo.getNetdemotic() + parseResult.tics);
			}
			break;

		case SeekKindEnum::ABSOLUTE_GAMETIC:
			if (not netdemo.seekGametic(parseResult.tics))
			{
				PrintFmt(PRINT_WARNING, "Cannot seek: {} is an invalid gametic number\n", parseResult.tics);
			}
			break;
	}
}
END_COMMAND(netseek)

//
// CL_MoveThing
//
void CL_MoveThing(AActor *mobj, fixed_t x, fixed_t y, fixed_t z)
{
	if (!mobj)
		return;

	// [SL] 2011-11-06 - Return before setting the thing's floorz value if
	// the thing hasn't moved.  This ensures the floorz value is correct for
	// things that have spawned (too close to a ledge) but have not yet moved.
	if (mobj->x == x && mobj->y == y && mobj->z == z)
		return;

	if (not P_CheckPosition(mobj, x, y))
	{
		// In the event that the server puts the mobj into a place where it's overlapping
		// another mobj, the movement code is going to deadlock these mobjs, preventing
		// motion prediction and certainly ghosting out them out.  They essentially have
		// mispredicted NON-motion, so downgrade their credibility.
		if (BlockingMobj)
		{
			if (BlockingMobj->IsMonster())
			{
				BlockingMobj->credibility.MarkMispredicted();
			}
			if (mobj->IsMonster())
			{
				mobj->credibility.MarkMispredicted();
			}
		}
	}

	mobj->UnlinkFromWorld ();
	mobj->x = x;
	mobj->y = y;
	mobj->z = z;
	mobj->floorz = tmfloorz;
	mobj->ceilingz = tmceilingz;
	mobj->dropoffz = tmdropoffz;
	mobj->floorsector = tmfloorsector;
	mobj->LinkToWorld ();
}

/// Move a mobj as though it had teleported via P_TeleportMove.
///
/// One major way this differs from plain old CL_MoveThing is that, like P_TeleportMove, it does
/// not call P_CheckPosition, and instead uses a relatively simple assignment of position without
/// doing things that would trigger dropoff, or trigger specials immediately.
///
/// Special knowledge:  It is assumed that the real P_TeleportMove is called as the result of a
///                     an immediately preceding ActivateLine.  The server still sends us the
///                     TeleportMobj message to ensure that mispredictions are corrected ASAP,
///                     and we need to perform the lightweight equivalent of that here.
void CL_TeleportThing(AActor *mobj, fixed_t x, fixed_t y, fixed_t z)
{
	if (not mobj)
		return;

	// If a preceding ActivateLine put us in the right spot, there's no need to do anything more.
	if (mobj->x == x and mobj->y == y and mobj->z == z)
		return;

	// The remainder of this function is modeled after the key parts of P_TeleportMove that directly
	// influence the client and its predictions, minus the parts that the server MUST decide and the
	// parts that the assumed preceding CL_ActivateLine + real P_TeleportMove would've already done.
	// Reminder - we're doing this to clear up any potential mispredictions based on the thing's
	// potentially mispredicted starting state.

	const subsector_t* newsubsec = P_PointInSubsector (x,y);

	mobj->SetOrigin(x, y, z);
	mobj->floorz       = P_FloorHeight(x, y, newsubsec->sector);
	mobj->ceilingz     = P_CeilingHeight(x, y, newsubsec->sector);
	mobj->dropoffz     = mobj->floorz;
	mobj->floorsector  = newsubsec->sector;
}

//
// CL_SendResourceDigests
//
// Sends hashes and content digests of our loaded resource files so the
// server can verify they match its own. Called after each successful
// resource load, and re-sent periodically until the server acknowledges
// with svc_resourcedigestsack. Only a server that asked for them in
// svc_loadmap gets them, since an older server drops a client that sends
// a message it doesn't know.
//
void CL_SendResourceDigests()
{
	if (not ::connected or ::simulated_connection or not ::resource_digests_wanted)
		return;

	::messenger.Reliable().Write(CLC_ResourceDigests(::wadfiles, ::patchfiles));

	::resource_digests_unacked = true;
	::resource_digests_sent_tic = ::gametic;
}

//
// CL_AckResourceDigests
//
// The server accepted our resource digests; stop re-sending them.
//
void CL_AckResourceDigests()
{
	::resource_digests_unacked = false;
}

//
// CL_SetResourceDigestsWanted
//
// Records whether the server wants our resource digests after each load.
//
void CL_SetResourceDigestsWanted(const bool wanted)
{
	::resource_digests_wanted = wanted;
}

//
// CL_SendUserInfo
//
void CL_SendUserInfo(buf_t& netBuf)
{
	D_SetupUserInfo();

	if (not simulated_connection)
	{
		MSG_Pack(netBuf, CLC_UserInfo(consoleplayer().userinfo));
	}

	// Refresh Player Translations AFTER sending the new status to the server.
	CL_RebuildAllPlayerTranslations();
}

//
// CL_FindPlayer
//
player_t &CL_FindPlayer(size_t id)
{
	player_t *p = &idplayer(id);

	// Totally new player?
	if(!validplayer(*p))
	{
		if (players.size() >= MAXPLAYERS)
			return *p;

		p = &players.emplace_back();
		p->id = id;
	}

	return *p;
}

/**
 * @brief Update a player's spectate setting and do any necessary busywork for it.
 *
 * @param player Plyaer to update.
 * @param spectate New spectate setting.
*/
void CL_SpectatePlayer(player_t& player, bool spectate)
{
	bool wasalive = !player.spectator && player.mo && player.mo->health > 0;
	bool wasspectator = player.spectator;
	player.spectator = spectate;

	if (player.spectator && wasalive)
		P_DisconnectEffect(player.mo);
	if (player.spectator && player.mo && !wasspectator)
		P_PlayerLeavesGame(&player);

	// [tm512 2014/04/11] Do as the server does when unspectating a player.
	// If the player has a "valid" mo upon going to PST_LIVE, any enemies
	// that are still targeting the spectating player will cause a stack
	// overflow in P_SetMobjState.

	if (!player.spectator && !wasalive)
	{
		if (player.mo)
			P_KillMobj(nullptr, player.mo, nullptr, true, MOD_NONE);

		player.playerstate = PST_REBORN;
	}

	if (&player == &consoleplayer())
	{
		R_ForceViewWindowResize();		// toggline spectator mode affects status bar visibility

		P_FriendlyEffects(); // Mark any new friendly monsters with an effect

		if (player.spectator)
		{
			player.playerstate = PST_LIVE;				// Resurrect dead spectators
			player.cheats |= CF_FLY;					// Make players fly by default
			player.deltaviewheight = 1000 << FRACBITS;	// GhostlyDeath -- Sometimes if the player spectates while he is falling down he squats

			if (cl_noclip_spectator)
				player.cheats |= CF_NOCLIP;

			movingsectors.clear(); // Clear all moving sectors, otherwise client side prediction will not move active sectors
		}
		else
		{
			if (not netdemo.isInPlayback())
			{
				cmdstate.ResetDisplayPlayer(); // get out of spynext
			}
			player.cheats &= ~CF_FLY;	// remove flying ability
			player.cheats &= ~CF_NOCLIP;
		}

		ClientReplay::getInstance().reset();

		CL_RebuildAllPlayerTranslations();
	}
	else
	{
		R_BuildPlayerTranslation(player.id, CL_GetPlayerColor(player), player.userinfo.colorpreset);
	}

	P_ClearPlayerPowerups(player);	// Remove all current powerups

	// GhostlyDeath -- If the player matches our display player...
	CL_CheckDisplayPlayer();
}

int connecttimeout = 0;

//
// [denis] CL_RequestConnectInfo
// Do what a launcher does...
//
void CL_RequestConnectInfo(void)
{
	if (!serveraddr.ip[0])
		return;

	gamestate = GS_CONNECTING;

	if(!connecttimeout)
	{
		connecttimeout = 140;

		PrintFmt(PRINT_HIGH, "Connecting to {}...\n", NET_AdrToString(serveraddr));

		buf_t netBuf {MAX_UDP_PACKET};
		MSG_WriteLong(&netBuf, LAUNCHER_CHALLENGE);
		NET_SendPacket(netBuf, serveraddr);
	}

	connecttimeout--;
}

/**
 * @brief Quit the network game while attempting to download a file.
 *
 * @param missing_file Missing file to attempt to download.
 */
void CL_QuitAndTryDownload(const OWantFile& missing_file)
{
	// Need to set this here, otherwise we render a frame of wild pointers
	// filled with garbage data.
	gamestate = GS_FULLCONSOLE;

	if (missing_file.getBasename().empty())
	{
		PrintFmt(PRINT_WARNING,
		         "Tried to download an empty file.  This is probably a bug "
		         "in the client where an empty file is considered missing.\n");
		CL_QuitNetGame(NQ_DISCONNECT);
		return;
	}

	if (!cl_serverdownload)
	{
		// Downloading is disabled client-side
		PrintFmt(PRINT_WARNING,
		         "Unable to find \"{}\". Downloading is disabled on your client.  Go to "
		         "Options > Network Options to enable downloading.\n",
		         missing_file.getBasename());
		CL_QuitNetGame(NQ_DISCONNECT);
		return;
	}

	if (netdemo.isPlaying())
	{
		// Playing a netdemo and unable to download from the server
		PrintFmt(PRINT_WARNING,
		         "Unable to find \"{}\".  Cannot download while playing a netdemo.\n",
		         missing_file.getBasename());
		CL_QuitNetGame(NQ_DISCONNECT);
		return;
	}

	if (sv_downloadsites.str().empty() && cl_downloadsites.str().empty())
	{
		// Nobody has any download sites configured.
		PrintFmt("Unable to find \"{}\".  Both your client and the server have no "
		         "download sites configured.\n",
		         missing_file.getBasename());
		CL_QuitNetGame(NQ_DISCONNECT);
		return;
	}

	// Gather our server and client sites.
	StringTokens serversites = TokenizeString(sv_downloadsites.str(), " ");
	StringTokens clientsites = TokenizeString(cl_downloadsites.str(), " ");

	// Shuffle the sites so we evenly distribute our requests.
	std::shuffle(serversites.begin(), serversites.end(), rng);
	std::shuffle(clientsites.begin(), clientsites.end(), rng);

	// Combine them into one big site list.
	Websites downloadsites;
	downloadsites.reserve(serversites.size() + clientsites.size());
	downloadsites.insert(downloadsites.end(), serversites.begin(), serversites.end());
	downloadsites.insert(downloadsites.end(), clientsites.begin(), clientsites.end());

	// Disconnect from the server before we start the download.
	PrintFmt(PRINT_HIGH, "Need to download \"{}\", disconnecting from server...\n",
	         missing_file.getBasename());
	CL_QuitNetGame(NQ_SILENT);

	// Start the download.
	CL_StartDownload(downloadsites, missing_file, DL_RECONNECT);
}

// Globals to store the filename and hash to download


//
// [denis] CL_PrepareConnect
// Process server info and switch to the right wads...
//
bool CL_PrepareConnect()
{
	G_CleanupDemo();	// stop demos from playing before wiping out Zone memory

	cvar_t::C_BackupCVars(CVAR_SERVERINFO);

	uint32_t server_token = MSG_ReadLong();
	server_host = MSG_ReadString();

	bool recv_teamplay_stats = 0;
	gameversiontosend = 0;

	byte playercount = MSG_ReadByte(); // players
	MSG_ReadByte(); // max_players

	std::string server_map = MSG_ReadString();
	byte server_wads = MSG_ReadByte();

	PrintFmt("Found server at {}.\n\n", NET_AdrToString(::serveraddr));
	PrintFmt("> Hostname: {}\n", server_host);

	std::vector<std::string> newwadnames;
	newwadnames.reserve(server_wads);
	for (byte i = 0; i < server_wads; i++)
	{
		newwadnames.push_back(MSG_ReadString());
	}

	MSG_ReadBool();							// deathmatch
	MSG_ReadByte();							// skill
	recv_teamplay_stats |= MSG_ReadBool();	// teamplay
	recv_teamplay_stats |= MSG_ReadBool();	// ctf

	for (byte i = 0; i < playercount; i++)
	{
		MSG_ReadString();
		MSG_ReadShort();
		MSG_ReadLong();
		MSG_ReadByte();
	}

	OWantFiles newwadfiles;
	newwadfiles.resize(server_wads);
	for (byte i = 0; i < server_wads; i++)
	{
		OWantFile& file = newwadfiles.at(i);
		const std::string hashStr = MSG_ReadString();
		OMD5Hash hash;
		OMD5Hash::makeFromHexStr(hash, hashStr);
		if (!OWantFile::makeWithHash(file, newwadnames.at(i), OFILE_WAD, hash))
		{
			PrintFmt(PRINT_WARNING,
			         "Could not construct wanted file \"{}\" that server requested.\n",
			         newwadnames.at(i));
			CL_QuitNetGame(NQ_ABORT);
			return false;
		}

		PrintFmt("> {}\n   {}\n", file.getBasename(),
		         file.getWantedMD5().getHexStr());
	}

	// Download website - needed for HTTP downloading to work.
	sv_downloadsites.Set(MSG_ReadString());

	// Receive conditional teamplay information
	if (recv_teamplay_stats)
	{
		MSG_ReadLong();

		for(size_t i = 0; i < NUMTEAMS; i++)
		{
			bool enabled = MSG_ReadBool();

			if (enabled)
				MSG_ReadLong();
		}
	}

	PrintFmt("> Map: {}\n", server_map);

	version = MSG_ReadShort();
	if(version > VERSION)
		version = VERSION;
	if(version < 62)
		version = 62;

	/* GhostlyDeath -- Need the actual version info */
	if (version == 65)
	{
		size_t l;
		MSG_ReadString();

		for (l = 0; l < 3; l++)
			MSG_ReadShort();
		for (l = 0; l < 14; l++)
			MSG_ReadBool();
		for (l = 0; l < playercount; l++)
		{
			MSG_ReadShort();
			MSG_ReadShort();
			MSG_ReadShort();
		}

		MSG_ReadLong();
		MSG_ReadShort();

		for (l = 0; l < playercount; l++)
			MSG_ReadBool();

		MSG_ReadLong();
		MSG_ReadShort();

		gameversion = MSG_ReadLong();

		// GhostlyDeath -- Assume 40 for compatibility and fake it
		if (((gameversion % 256) % 10) == -1)
		{
			gameversion = 40;
			gameversiontosend = 40;
		}

		int major, minor, patch;
		BREAKVER(gameversion, major, minor, patch);
		PrintFmt(PRINT_HIGH, "> Server Version {}.{}.{}\n", major, minor, patch);

		std::string msg = VersionMessage(::gameversion, GAMEVER, NULL);
		if (!msg.empty())
		{
			PrintFmt(PRINT_WARNING, "{}", msg);
			CL_QuitNetGame(NQ_ABORT);
			return false;
		}
	}
	else
	{
		// [AM] Not worth sorting out what version it actually is.
		std::string msg = VersionMessage(MAKEVER(0, 3, 0), GAMEVER, NULL);
		PrintFmt(PRINT_WARNING, "{}", msg);
		CL_QuitNetGame(NQ_ABORT);
		return false;
	}

	// DEH/BEX Patch files
	size_t patch_count = MSG_ReadByte();

	OWantFiles newpatchfiles;
	newpatchfiles.resize(patch_count);
	for (byte i = 0; i < patch_count; ++i)
	{
		OWantFile& file = newpatchfiles.at(i);
		std::string filename = MSG_ReadString();
		if (!OWantFile::make(file, filename, OFILE_DEH))
		{
			PrintFmt(PRINT_WARNING,
			         "Could not construct wanted file \"{}\" that server requested.\n",
			         filename);
			CL_QuitNetGame(NQ_ABORT);
			return false;
		}

		PrintFmt("> {}\n", file.getBasename());
	}

	if (MSG_BytesLeft() >= 4 and MSG_ReadLong() == 0x01020306)
	{
		for (byte i = 0; i < server_wads; i++)
		{
			OMD5Hash digest;
			OMD5Hash::makeFromHexStr(digest, MSG_ReadString());
			newwadfiles.at(i).setWantedContentDigest(digest);
		}
	}

	// TODO: Allow deh/bex file downloads
	PrintFmt("\n");
	bool ok = D_DoomWadReboot(newwadfiles, newpatchfiles);
	if (!ok && missingfiles.empty())
	{
		PrintFmt(PRINT_WARNING, "Could not load required set of WAD files.\n");
		CL_QuitNetGame(NQ_ABORT);
		return false;
	}
	else if ((!ok && !missingfiles.empty()) || cl_forcedownload)
	{
		if (::missingCommercialIWAD)
		{
			PrintFmt(PRINT_WARNING,
			         "Server requires commercial IWAD that was not found.\n");
			CL_QuitNetGame(NQ_ABORT);
			return false;
		}

		OWantFile missing_file;
		if (missingfiles.empty())				// cl_forcedownload
		{
			missing_file = newwadfiles.back();
		}
		else									// client is really missing a file
		{
			missing_file = missingfiles.front();
		}

		CL_QuitAndTryDownload(missing_file);
		return false;
	}

	hasReceivedFullUpdate = false;

	connecttimeout = 0;
	CL_TryToConnect(server_token);

	return true;
}

//
//  Connecting to a server...
//
bool CL_Connect()
{
	players.clear();
	freecams.clear();

	connected = true;
	multiplayer = true;
	network_game = true;
	serverside = false;
	simulated_connection = netdemo.isPlaying();

	if (not simulated_connection)
	{
		sockaddr_in tcpAddress;
		sockaddr_in udpAddress;

		NetadrToSockadr(&serveraddr, &tcpAddress);

		NET_GetSockaddr(udpAddress);

		s_canary = std::make_unique<CanarySocketClient>();
		s_canary->Connect(tcpAddress, udpAddress);
	}

	messenger = OdaMessenger(pool);
	messenger.SetMaxRate(20);               // FIXME: total guess.
	messenger.SetPacketsPerRetransmit(10);  // To align with the size of the traditional cmd buffer.
	messenger.SetRetransmitDelay(0);        // This causes an immediate retransmit to relieve the risk of
	                                        // packet loss on commands from the client.  Reliability comes
	                                        // at the cost of _potential_ additionald latency, and the
	                                        // slight increase in packets/tic is worth latency mitigation...
	// Rewind!
	// CL_Connect is only called after we already know that the sequence is 0, so we can just let
	// the messenger do its thing.
	::net_message.SeekRead(0, buf_t::BT_START);

	if (messenger.Receive(gametic, ::net_message) == MessageResultEnum::ABORT)
	{
		CL_QuitNetGame(NQ_PROTO);
	}
	else
	{
		PrintFmt("Requesting server state...\n");
		if (messenger.NextReceivedPacket(::net_message))
		{
			CL_ParseCommands(messenger.GetCurrentReceivedPacketHeader());
		}
	}

	messenger.SendAll(gametic, ::serveraddr);

	if (gameaction == ga_fullconsole) // Host_EndGame was called
		return false;

	D_SetupUserInfo();

	//raise the weapon
	if(validplayer(consoleplayer()))
		consoleplayer().psprites[ps_weapon].sy = 32*FRACUNIT+0x6000;

	last_received = gametic;
	gamestate = GS_CONNECTED;

	return true;
}


//
// CL_InitNetwork
//
void CL_InitNetwork (void)
{
    const char *v = Args.CheckValue ("-port");
    if (v)
    {
		localport = atoi (v);
		PrintFmt(PRINT_HIGH, "using alternate port {}\n", localport);
    }
    else
		localport = CLIENTPORT;

    // set up a socket and net_message buffer
    InitNetCommon();

    messenger.Clear();

    size_t ParamIndex = Args.CheckParm ("-connect");

    if (ParamIndex)
    {
		const char *ipaddress = Args.GetArg(ParamIndex + 1);

		if (ipaddress && ipaddress[0] != '-' && ipaddress[0] != '+')
		{
			NET_StringToAdr (ipaddress, &serveraddr);

			const char *passhash = Args.GetArg(ParamIndex + 2);

			if (passhash && passhash[0] != '-' && passhash[0] != '+')
			{
				connectpasshash = MD5SUM(passhash);
			}

			if (!serveraddr.port)
				I_SetPort(serveraddr, SERVERPORT);

			lastconaddr = serveraddr;
			gamestate = GS_CONNECTING;
		}
    }

    connected = false;
}

void CL_TryToConnect(uint32_t server_token)
{
	if (!serveraddr.ip[0])
		return;

	if (!connecttimeout)
	{
		connecttimeout = 140; // 140 tics = 4 seconds

		PrintFmt("Joining server...\n");

		messenger.Clear();

		// The following is part of the connection sequence that doesn't play
		// nicely with the rest of the messaging...  This is why we do direct
		// unmanaged packet sends.
		//
		buf_t netBuf {MAX_UDP_PACKET};
		MSG_WriteLong(&netBuf, PROTO_CHALLENGE); // send challenge
		MSG_WriteLong(&netBuf, server_token); // confirm server token
		MSG_WriteShort(&netBuf, version); // send client version
		MSG_WriteByte(&netBuf, 0); // send type of connection (play/spectate/rcon/download)

		// GhostlyDeath -- Send more version info
		if (gameversiontosend)
			MSG_WriteLong(&netBuf, gameversiontosend);
		else
			MSG_WriteLong(&netBuf, GAMEVER);

		CL_SendUserInfo(netBuf); // send userinfo

		MSG_WriteString(&netBuf, connectpasshash.c_str());

		// After the password, where a protobreak server stops reading.
		MSG_Pack(netBuf, CLC_ResourceDigests(::wadfiles, ::patchfiles));

		NET_SendPacket(netBuf, serveraddr);
	}

	connecttimeout--;
}

//
// CL_PlayerJustTeleported
//
// Returns true if we have received a svc_activateline message from the server
// involving this player and teleportation
//
bool CL_PlayerJustTeleported(const player_t& player)
{
	if (teleported_players.find(player.id) != teleported_players.end())
		return true;

	return false;
}

//
// CL_ClearPlayerJustTeleported
//
void CL_ClearPlayerJustTeleported(const player_t& player)
{
	teleported_players.erase(player.id);
}

ItemEquipVal P_GiveWeapon(player_t *player, weapontype_t weapon, OUtil::SafeBool dropped);

//
// CL_ClearSectorSnapshots
//
// Removes all sector snapshots at the start of a map, etc
//
void CL_ClearSectorSnapshots()
{
	sector_snaps.clear();
}

/**
 * @brief Read the header of the packet and prepare the rest of it for reading.
 *
 * @return False if the packet was set aside for reliability sequencing, otherwise true.
 */
MessageResultEnum CL_ReadPacketHeader()
{
	::netgraph.addTrafficIn(::net_message.size());
	return ::messenger.Receive(gametic, ::net_message);
}

// Returns true if all is good, false if we need to bail out of further processing.
MessageResultEnum CL_AcceptNetMessage()
{
	if (::messenger.NextReceivedPacket(::net_message))
	{
		if (netdemo.isRecording())
		{
			netdemo.capturePacketHeader(::messenger.GetCurrentReceivedPacketHeader());
			netdemo.capture(&::net_message);
		}

		CL_ParseCommands(::messenger.GetCurrentReceivedPacketHeader());

		if (gameaction == ga_fullconsole) // Host_EndGame was called
		{
			return MessageResultEnum::ABORT;
		}
		return MessageResultEnum::ACCEPT;
	}

	// In this case, there is no new packet, but it's possible that the client has
	// deferred messages on its own entirely in a previous tic.  We want to handle
	// those even if there's no actual new packet off the network, so try to do so.
	CL_ProcessDeferredCommands();

	return MessageResultEnum::DEFER;
}

MessageResultEnum CL_ProcessCurrentAvailableMessages()
{
	if (        s_canary
	    and     s_canary->IsConnected()
	    and not s_canary->IsAlive())
	{
		CL_QuitNetGame(NQ_SERVER_ABORT);
		return MessageResultEnum::ABORT;
	}

	auto result = CL_AcceptNetMessage();
	while (result == MessageResultEnum::ACCEPT)
	{
		result = CL_AcceptNetMessage();
	}
	return result;
}

void CL_Clear()
{
	size_t left = MSG_BytesLeft();
	MSG_ReadChunk(left);
}

void CL_SaveCmd(void)
{
	odaproto::clc::PlayerInput& netcmd = localcmds[gametic % MAXSAVETICS];
	CLC_PackPlayerInputMessageFromPlayer(netcmd, consoleplayer(), gametic, world_index);
}

extern int outrate;

//
// CL_SendCmd
//
void CL_SendCmd(void)
{
	player_t& player = consoleplayer();

	if (netdemo.isPlaying())    // we're not really connected to a server
		return;

	if (gametic < 1 )
		return;

	if (player.mo)
	{
		// GhostlyDeath -- If we are spectating, tell the server of our new position
		if (player.spectator)
		{
			messenger.BestEffort().Write (CLC_SpectateUpdate(player));
		}

		if (not player.mobjsToUpdate.empty())
		{
			odaproto::clc::SendMobjUpdate onDemandMobjsMsg;

			for (auto& mobjPtr : player.mobjsToUpdate)
			{
				// We use the collection of AActorPtrs because it lets us safely and lazily keep the
				// mobjs up to date and not have to worry about all the situations that would otherwise
				// force us to go out of our way to discard the pending requests.
				if (mobjPtr)
				{
					constexpr int MAX_CHALLENGE_RATE_HZ       = 5;
					constexpr int MAX_CHALLENGE_INTERVAL_TICS = TICRATE / MAX_CHALLENGE_RATE_HZ;

					mobjPtr.get()->credibility.Challenge(MAX_CHALLENGE_INTERVAL_TICS);
					onDemandMobjsMsg.add_netid(mobjPtr->netid);
				}
			}
			messenger.Reliable().Write(onDemandMobjsMsg);

			player.mobjsToUpdate.clear();
		}

		odaproto::clc::PlayerInput& currentNetcmd = localcmds[gametic % MAXSAVETICS];

		// Write current client-tic.  Server later sends this back to client
		// when sending svc_updatelocalplayer so the client knows which ticcmds
		// need to be used for client's positional prediction and item data reconciliation.
		currentNetcmd.set_tic(gametic);
		messenger.Reliable().Write(currentNetcmd);
	}

	if (netdemo.isRecording())
	{
		if (not messenger.RecordingIsEnabled())
		{
			messenger.EnableRecording();
		}
	}
	else
	{
		if (messenger.RecordingIsEnabled())
		{
			messenger.DisableRecording();
		}
	}

	{
		// In normal client operation, we use the fine-grained messenger sending APIs so that we can
		// have the retransmissions to go out immediately instead of on the next tic.  This is key
		// for ensuring that the send of a brand-new, most-current PlayerInput message has immediate
		// packet redundancy so that no _single_ packet drop can cause player input to arrive late.

		OdaMessenger::Sender guard(messenger, gametic, serveraddr);

		guard.SendHighPriority();
		guard.SendStandard();           // We do not check for ABORT because the client has the last_received
		                                // safety checks (see defs of and calls to CL_PacketLossHaltIsInEffect() and
		                                // CL_NetworkErrorIsIndicated()), and we want the client to try to stay
		                                // connected as long as possible, unless dictated by the user or the server.

		const size_t retransmittedByteCount = guard.SendRetransmissions();

		const int currentSendSize    = messenger.GetLastSendSize();
		const int totalSentByteCount = currentSendSize + static_cast<int>(retransmittedByteCount);

		netgraph.setReliableNonContiguousRetransmits(messenger.GetNonContiguousRetransmitPackets());
		netgraph.setReliableSendDepth(messenger.GetPendingAckCount());
		netgraph.addTrafficOut(totalSentByteCount);
		outrate += totalSentByteCount;
	}
}

//
// CL_PlayerTimes
//
void CL_PlayerTimes()
{
	for (auto& player : players)
	{
		if (player.ingame())
			player.GameTime++;
	}
}

//
// CL_SendCheat
//
void CL_SendCheat(int cheats)
{
	messenger.Reliable().Write(CLC_Cheat(cheats));
}

//
// CL_SendGiveCheat
//
void CL_SendGiveCheat(const char* item)
{
	messenger.Reliable().Write(CLC_CheatGive(item));
}

//
// CL_SendSummonCheat
//
void CL_SendSummonCheat(const char* summon)
{
	messenger.Reliable().Write(CLC_CheatSummon(summon));
}

//
// CL_SendSummonFriendCheat
//
void CL_SendSummonFriendCheat(const char* summon)
{
	messenger.Reliable().Write(CLC_CheatSummonFriend(summon));
}

bool CL_FreecamAllowedOnLevel()
{
	return (netdemo.isInPlayback() or (G_IsLivesGame() and not G_IsTeamGame()));
}

bool CL_FreecamAllowSpy()
{
	return (netdemo.isInPlayback() or
		   (consoleplayer().playerstate == PST_DEAD and
			consoleplayer().lives < 1 and
			::levelstate.getState() == LevelState::INGAME));
}

void PickupMessage (const AActor *toucher, const char *message)
{
	// Some maps have multiple items stacked on top of each other.
	// It looks odd to display pickup messages for all of them.
	static int lastmessagetic;
	static const char *lastmessage = NULL;

	if (toucher == consoleplayer().camera
		&& (lastmessagetic != gametic || lastmessage != message))
	{
		lastmessagetic = gametic;
		lastmessage = message;
		PrintFmt(PRINT_PICKUP, "{}\n", message);
	}
}

//
// void WeaponPickupMessage (weapontype_t &Weapon)
//
// This is used for displaying weaponstay messages, it is inevitably a hack
// because weaponstay is a hack
void WeaponPickupMessage (const AActor *toucher, const weapontype_t &Weapon)
{
    switch (Weapon)
    {
        case wp_shotgun:
        {
            PickupMessage(toucher, GStrings(GOTSHOTGUN));
        }
        break;

        case wp_chaingun:
        {
            PickupMessage(toucher, GStrings(GOTCHAINGUN));
        }
        break;

        case wp_missile:
        {
            PickupMessage(toucher, GStrings(GOTLAUNCHER));
        }
        break;

        case wp_plasma:
        {
            PickupMessage(toucher, GStrings(GOTPLASMA));
        }
        break;

        case wp_bfg:
        {
            PickupMessage(toucher, GStrings(GOTBFG9000));
        }
        break;

        case wp_chainsaw:
        {
            PickupMessage(toucher, GStrings(GOTCHAINSAW));
        }
        break;

        case wp_supershotgun:
        {
            PickupMessage(toucher, GStrings(GOTSHOTGUN2));
        }
        break;

        default:
        break;
    }
}

void CL_RemoveCompletedMovingSectors()
{
	// are all the snapshots in the container invalid or too old?
	std::erase_if(sector_snaps, [](const auto& pair){
		const auto& mgr = pair.second;
		const int time = mgr.getMostRecentTime();
		return (world_index - time > NUM_SNAPSHOTS) || mgr.empty();
	});
}

CVAR_FUNC_IMPL (cl_interp)
{
	// Resync the world index since the sync offset has changed
	CL_ResyncWorldIndex();
	netgraph.setInterpolation(var);
}

//
// CL_SimulateSectors
//
// Iterates through the list of moving sector snapshot containers
// and loads the world_index snapshot for each sector that is not
// currently being predicted.  Predicted sectors are handled elsewhere.
//
void CL_SimulateSectors()
{
	// Get rid of snapshots for sectors that are done moving
	CL_RemoveCompletedMovingSectors();

	// Move sectors
	for (const auto& [sectornum, snapmanager] : sector_snaps)
	{
		if (sectornum >= numsectors)
			continue;

		sector_t *sector = &sectors[sectornum];

		// will this sector be handled when predicting sectors?
		if (cl_predictsectors && CL_SectorIsPredicting(sector))
			continue;

		// Fetch the snapshot for this world_index and run the sector's
		// thinkers to play any sector sounds
		SectorSnapshot snap = snapmanager.getSnapshot(world_index);
		if (snap.isValid())
		{
			snap.toSector(sector);

			if (sector->ceilingdata)
				sector->ceilingdata->RunThink();
			if (sector->floordata && sector->ceilingdata != sector->floordata)
				sector->floordata->RunThink();

			snap.toSector(sector);
		}
	}
}

static v3fixed_t CurrentDeltaFromSnapshot(const player_t& player, const PlayerSnapshot& prevsnap)
{
	v3fixed_t offset;
	M_SetVec3Fixed(&offset, prevsnap.getX() - player.mo->x,
	                        prevsnap.getY() - player.mo->y,
	                        prevsnap.getZ() - player.mo->z);
	return offset;
}

//
// CL_SimulatePlayers()
//
// Iterates through the players vector and loads the given world_index snapshot
// for all players except consoleplayer, as this is handled by the prediction
// functions.
//
void CL_SimulatePlayers(int serverTic)
{
	for (auto& player : players)
	{
		if (!player.mo || player.spectator)
			continue;

		// Consoleplayer is handled in CL_PredictWorld
		if (player.id == cmdstate.GetConsolePlayerId())
			continue;

		PlayerSnapshot snap = player.snapshots.getSnapshot(serverTic);
		if (snap.isValid())
		{
			// Examine the old position.  If it doesn't match the snapshot for the
			// previous serverTic, then old position was probably extrapolated
			// and should be smoothly moved towards the corrected position instead
			// of snapping to it.

			if (snap.isContinuous())
			{
				// [SL] Save the position prior to the new update so it can be
				// used for rendering interpolation.
				// 
				// Skip the position if CL_ResetSectors already captured it this
				// tic, before rolling the sector under them back (and with it,
				// this player's z).
				if (player.mo->prevCaptureTic != gametic)
				{
					player.mo->prevx = player.mo->x;
					player.mo->prevy = player.mo->y;
					player.mo->prevz = player.mo->z;
				}
				player.mo->prevangle = player.mo->angle;
				player.mo->prevpitch = player.mo->pitch;

				v3fixed_t offset = CurrentDeltaFromSnapshot(player,
				                                            player.snapshots.getSnapshot(serverTic - 1));

				// A player standing on the floor has their z dictated by the sector beneath them.
				// When that sector is moving, the rollback has just placed them at this tic's
				// floor height while the previous snapshot is one tic of sector motion away, so
				// the z difference is not an extrapolation error.
				//
				// Correcting for it would push them off the floor every tic (presenting as a short
				// "jitter" when the lift reaches the top and stops.
				if (player.mo->z <= player.mo->floorz)
					offset.z = 0;

				// The following block is there to "jailbreak" a remote player whose predicted mobj
				// movement resulted in a substantial disagreement with the server for a relatively
				// excessive period of time.  In practice, this has been seen in rare conditions where
				// a remote player is sandwiched by one or more moving sectors where the combined
				// predictions result in a wildly different outcome than the server - i.e. did the
				// player escape from the sandwich, and in what direction?  It can be a matter of just
				// a few tics where there's an opportunity to escape, but the observer's latency and
				// predicted sector motion causes the simulated player to miss its chance.
				//
				// When this happens, the remote player mobj can become trapped in a location where
				// the movement prediction logic blocks motion, but the server MovePlayer messages
				// yield snapshots that specify positions that are excessively distant from the mobj.
				//
				// This can happen naturally and in a benign manner *very* briefly for things like
				// instant-mover lift sectors, which resolve naturally via extrapolation handling,
				// so we need to check to see if this excessive distance persists for multiple tics.
				//
				// When this condition holds for a relatively long amount of time, we set the current
				// snapshot to discontinuous so that the remote player's mobj makes an instantaneous
				// jump to the official position.  From that point forward, normal prediction resumes.

				constexpr fixed_t EXCESSIVE_DISTANCE = 128 * FRACUNIT;
				constexpr int     EXCESSIVE_TIME     = 10;

				if (offset.MagnitudeIsGreaterThan(EXCESSIVE_DISTANCE))
				{
					int ticsAgo = 2;
					while (ticsAgo <= EXCESSIVE_TIME)
					{
						const PlayerSnapshot historicalSnap = player.snapshots.getSnapshot(serverTic - ticsAgo);

							if (not (    historicalSnap.isValid()
							     and historicalSnap.isContinuous()
							     and CurrentDeltaFromSnapshot(player, historicalSnap).MagnitudeIsGreaterThan(EXCESSIVE_DISTANCE)))
						{
							break;
						}
						++ticsAgo;
					}

					if (ticsAgo > EXCESSIVE_TIME)
					{
						snap.setContinuous(false);
					}
				}

				if (snap.isContinuous() and offset.MagnitudeIsGreaterThan(2 * FRACUNIT))
				{
					#ifdef _SNAPSHOT_DEBUG_
					PrintFmt(PRINT_HIGH, "Snapshot {}, Correcting extrapolation error of {}\n",
					         serverTic, dist >> FRACBITS);
					#endif  // _SNAPSHOT_DEBUG_

					static constexpr fixed_t correction_amount = FRACUNIT * 0.80f;
					M_ScaleVec3Fixed(&offset, &offset, correction_amount);

					// Apply a smoothing offset to the current snapshot
					snap.setX(snap.getX() - offset.x);
					snap.setY(snap.getY() - offset.y);
					snap.setZ(snap.getZ() - offset.z);

					// We calculated a new position based on what we assumed is an extrapolation.
					// We treat the new position as also extrapolated, so mark it as such.
					// This ensures that it goes through a proper movement check before it's
					// applied to the player, which prevents things like the player being "popped"
					// through ceilings and floors on instant lifts.
					snap.setExtrapolated(true);
				}
			}

			int oldframe = player.mo->frame;
			snap.toPlayer(player);

			if (player.playerstate != PST_LIVE)
				player.mo->frame = oldframe;

			if (!snap.isContinuous())
			{
				// [SL] Save the position after to the new update so this position
				// won't be interpolated.
				player.mo->prevx = player.mo->x;
				player.mo->prevy = player.mo->y;
				player.mo->prevz = player.mo->z;
				player.mo->prevangle = player.mo->angle;
				player.mo->prevpitch = player.mo->pitch;
			}
		}
	}
}


//
// CL_SimulateWorld
//
// Maintains synchronization with the server by manipulating world_index.
// Loads snapshots for all moving sectors and players for the server gametic
// denoted by world_index.
//
void CL_SimulateWorld()
{
	if (gamestate != GS_LEVEL || netdemo.isPaused())
		return;

	// if the world_index falls outside this range, resync it
	static constexpr int MAX_BEHIND = 16;
	static constexpr int MAX_AHEAD = 16;

	int lower_sync_limit = CL_CalculateWorldIndexSync() - MAX_BEHIND;
	int upper_sync_limit = CL_CalculateWorldIndexSync() + MAX_AHEAD;

	// Was the displayplayer just teleported?
	const bool continuous = cmdstate.IsPlayer() and displayplayer().snapshots.getSnapshot(world_index).isContinuous();

	// Reset the synchronization with the server if needed
	if (world_index <= 0 || !continuous ||
		world_index > upper_sync_limit || world_index < lower_sync_limit)
	{
		#ifdef _WORLD_INDEX_DEBUG_
		std::string reason;
		if (!continuous)
			reason = "discontinuous";
		else if (world_index > upper_sync_limit)
			reason = "too far ahead of server";
		else if (world_index < lower_sync_limit)
			reason = "too far behind server";
		else
			reason = "invalid world_index";

		PrintFmt(PRINT_HIGH, "Gametic {}, world_index {}, Resynching world index ({}).\n",
			gametic, world_index, reason);
		#endif // _WORLD_INDEX_DEBUG_

		CL_ResyncWorldIndex();
	}

	// Not using interpolation?  Use the last update always
	if (!cl_interp)
		world_index = last_svgametic;

	#ifdef _WORLD_INDEX_DEBUG_
	PrintFmt(PRINT_HIGH, "Gametic {}, simulating world_index {}\n",
		gametic, world_index);
	#endif // _WORLD_INDEX_DEBUG_

	// [SL] 2012-03-29 - Add sync information to the netgraph
	netgraph.setWorldIndexSync(world_index - (last_svgametic - cl_interp));

	CL_SimulateSectors();

	// [SL] 2012-03-17 - Try to maintain sync with the server by gradually
	// slowing down or speeding up world_index
	int drift_correction = CL_CalculateWorldIndexDriftCorrection();

	#ifdef _WORLD_INDEX_DEBUG_
	if (drift_correction != 0)
		PrintFmt(PRINT_HIGH, "Gametic {}, increasing world index by {}.\n",
				 gametic, drift_correction);
	#endif // _WORLD_INDEX_DEBUG_

	world_index = world_index + 1 + drift_correction;
}

/// This function updates the given player's mobjsToUpdate to contain only the small subset
/// that are highest-priority for immediate on-demand updates from the server.  The intended
/// use is to bust ghosts that are nearby and/or are likely to create other ghosts.
///
/// It assumes that the player's sortedMobjs have been pre-loaded with mobjs that are believed
/// likely candidates to be ghosts.
void CL_SelectPotentialDesynchedMobjs(player_t& player)
{
	if (player.sortedMobjs.empty())
		return;

	if (not player.serverRefreshRequestsAreEnabled)
	{
		player.sortedMobjs.clear();
		return;
	}

	// Though we are updating the player given to this function, we want to sort from wherever
	// the camera is, which may or may not be the same player.
	const player_t& viewingPlayer = displayplayer();
	const AActor*   camera        = viewingPlayer.camera ? viewingPlayer.camera : viewingPlayer.mo;
	if (camera)
	{
		constexpr size_t MAX_ELEMENTS_TO_REQUEST = 10;
		if (player.sortedMobjs.size() > MAX_ELEMENTS_TO_REQUEST)
		{
			const int mostSignificantX = FIXED2INT(camera->x);
			const int mostSignificantY = FIXED2INT(camera->y);

			for (auto mobjInfoIter  = player.sortedMobjs.begin();
			          mobjInfoIter != player.sortedMobjs.end();
			        )
			{
				// Make sure that any mobjs that will go away at the end of this tic are excluded.
				if (mobjInfoIter->actorPtr->WasDestroyed())
				{
					using std::swap;
					swap(*mobjInfoIter, player.sortedMobjs.back());
					player.sortedMobjs.pop_back();

					// Note that we leave the iterator in place because it already points to an
					// unprocessed element.
				}
				else
				{
					// Do the arithmetic in 64 bits to avoid a known integer overflow at the extremes of our range.
					const int64_t dx = mostSignificantX - FIXED2INT(mobjInfoIter->actorPtr->x);
					const int64_t dy = mostSignificantY - FIXED2INT(mobjInfoIter->actorPtr->y);

					// The sort key is distance squared divided by time since start of predicted
					// motion.  This provides a decent balance between closest mobjs and mobjs that
					// are distant but have been wandering long enough to cause credible monsters
					// to become ghosts themselves.
					mobjInfoIter->distanceSquared = (dx * dx) + (dy * dy);

					if (const int64_t age = mobjInfoIter->actorPtr->credibility.GetMotionAge())
					{
						mobjInfoIter->distanceSquared /= age;
					}
					++mobjInfoIter;
				}
			}

			// If we happened to drop below the max elements due to destroyed mobjs, don't bother sorting.
			if (player.sortedMobjs.size() > MAX_ELEMENTS_TO_REQUEST)
			{
				auto priorityCompare = [](const auto& mobj1, const auto& mobj2)
				{
					return mobj1.distanceSquared < mobj2.distanceSquared;
				};

				// Partial_sort because it's optimized for selecting a small number of sorted
				// elements from a much, much larger set.
				std::partial_sort(player.sortedMobjs.begin(),
				                  player.sortedMobjs.begin() + MAX_ELEMENTS_TO_REQUEST,
				                  player.sortedMobjs.end(),
				                  priorityCompare);

				player.sortedMobjs.erase(player.sortedMobjs.begin() + MAX_ELEMENTS_TO_REQUEST,
				                         player.sortedMobjs.end());
			}

			for (const auto& mobjInfo : player.sortedMobjs)
			{
				player.mobjsToUpdate.insert(mobjInfo.actorPtr->ptr());
			}
			player.sortedMobjs.clear();
		}
	}
}

void OnChangedSwitchTexture (line_t *line, int useAgain) {}
void SV_OnActivatedLine(line_t* line, AActor* mo, const int side,
                        const LineActivationType activationType, const bool bossaction)
{
}
