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

#pragma once

#include "i_net.h"
#include "d_player.h"
#include "d_ticcmd.h"
#include "r_defs.h"
#include "cl_demo.h"

#include "client.pb.h"

#include "OdaMessenger.h"
#include "PlayerStateRoller.h"

extern netadr_t  serveraddr;
extern bool      connected;
extern int       connecttimeout;

extern int   last_received;

extern NetDemo           netdemo;
extern OdaMessenger      messenger;
extern PlayerStateRoller rollerState;

#define MAXSAVETICS 70
extern odaproto::clc::PlayerInput localcmds[MAXSAVETICS];

extern bool predicting;

enum commandingMobj_e
{
	PLAYER,
	FREECAM,
	UNKNOWN
};

enum netQuitReason_e
{
	NQ_SILENT,          // Don't print a message.
	NQ_DISCONNECT,      // Generic message for "typical" forced disconnects initiated by the client.
	NQ_ABORT,           // Connection attempt was aborted
	NQ_PROTO,           // Encountered something unexpected in the protocol
	NQ_SERVER_DROP,     // Server dropped us on the floor, so just ack and drop our side of the connection.
	NQ_SERVER_ABORT,    // Server aborted.  We know it won't talk to us anymore, just bail out.
};

struct PlayerItemDataType;

void CL_QuitNetGame(const netQuitReason_e reason);
void CL_CompleteDisconnect(netQuitReason_e reason);
void CL_Reconnect(netQuitReason_e reason);
void CL_InitNetwork ();
void CL_RequestConnectInfo();
bool CL_PrepareConnect();
MessageResultEnum CL_ReadPacketHeader();
MessageResultEnum CL_AcceptNetMessage();
MessageResultEnum CL_ProcessCurrentAvailableMessages();
void CL_SendCmd();
void CL_SaveCmd();
void CL_MoveThing(AActor *mobj, fixed_t x, fixed_t y, fixed_t z);
void CL_TeleportThing(AActor *mobj, fixed_t x, fixed_t y, fixed_t z);
void CL_SimulatePlayers(int serverTic);
bool CL_PredictWorld();
void CL_ResetWorldPrediction();
void CL_AdvanceWorldPredictionTic(int serverTic);
void CL_SelectPotentialDesynchedMobjs(player_t& player);
void CL_SendUserInfo(buf_t& netBuf);
void CL_SendResourceDigests();
void CL_AckResourceDigests();
void CL_SetResourceDigestsWanted(bool wanted);
bool CL_Connect();
bool CL_LoadResourceFiles(const std::vector<std::string>& resource_filenames,
                          const std::vector<std::string>& resource_filehashes);

bool CL_PacketLossHaltIsInEffect();
bool CL_NetworkErrorIsIndicated();

void CL_SendCheat(int cheats);
void CL_SendGiveCheat(const char* item);
void CL_SendSummonCheat(const char* summon);
void CL_SendSummonFriendCheat(const char* summon);

bool CL_FreecamAllowedOnLevel();
bool CL_FreecamAllowSpy();
AActor::AActorPtr& CL_GetDisplayCamera();
AActor::AActorPtr& CL_GetDisplayMobj();
commandingMobj_e CL_ActiveCommandingMobj();

void CL_DisplayTics();
void CL_RunTics();

bool CL_SectorIsPredicting(sector_t *sector);
argb_t CL_GetPlayerColor(const player_t& player);

std::string M_ExpandTokens(const std::string &str);

void SexMessage(const char* from, char* to, gender_t gender, std::string_view victim,
                std::string_view killer, std::string_view spree);
