// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// Copyright (C) 1998-2006 by Randy Heit (ZDoom).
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
//  Handlers for messages sent from the server.
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include "cl_parse.h"

#include <bitset>

#include "server.pb.h"

#include "c_console.h"
#include "c_dispatch.h"
#include "c_effect.h"
#include "c_maplist.h"
#include "cl_main.h"
#include "cl_maplist.h"
#include "cl_vote.h"
#include "cmdlib.h"
#include "d_main.h"
#include "d_player.h"
#include "g_announcer.h"
#include "g_gametype.h"
#include "g_levelstate.h"
#include "gi.h"
#include "i_video.h"
#include "m_argv.h"
#include "m_random.h"
#include "m_resfile.h"
#include "m_strindex.h"
#include "p_acs.h"
#include "p_ctf.h"
#include "p_horde.h"
#include "p_inter.h"
#include "p_lnspec.h"
#include "p_local.h"
#include "p_mobj.h"
#include "r_sky.h"
#include "r_state.h"
#include "s_sound.h"
#include "st_stuff.h"
#include "v_textcolors.h"
#include "p_mapformat.h"
#include "infomap.h"
#include "cl_replay.h"
#include "r_interp.h"
#include "m_doomobjcontainer.h"
#include "cl_netgraph.h"
#include "g_spree.h"
#include "g_deathspot.h"
#include "g_keepweapons.h"
#include "g_multikill.h"
#include "freecam.h"

#include "PlayerItemDataType.h"

#include "msg_message.h"

// Extern data from other files.

EXTERN_CVAR(cl_autorecord)
EXTERN_CVAR(cl_autorecord_coop)
EXTERN_CVAR(cl_autorecord_ctf)
EXTERN_CVAR(cl_autorecord_deathmatch)
EXTERN_CVAR(cl_autorecord_duel)
EXTERN_CVAR(cl_autorecord_teamdm)
EXTERN_CVAR(cl_autorecord_horde)
EXTERN_CVAR(cl_chatsounds)
EXTERN_CVAR(cl_connectalert)
EXTERN_CVAR(cl_disconnectalert)
EXTERN_CVAR(cl_interp)
EXTERN_CVAR(cl_netdemoname)
EXTERN_CVAR(cl_splitnetdemos)
EXTERN_CVAR(cl_team)
EXTERN_CVAR(hud_revealsecrets)
EXTERN_CVAR(mute_enemies)
EXTERN_CVAR(mute_spectators)
EXTERN_CVAR(show_messages)
EXTERN_CVAR(co_novileghosts)
EXTERN_CVAR(sv_sharekeys)
EXTERN_CVAR(cl_showsprees)
EXTERN_CVAR(snd_announcectf)
EXTERN_CVAR(snd_announcehorde)
EXTERN_CVAR(snd_announcesurvival)
EXTERN_CVAR(snd_announcecountdown)
EXTERN_CVAR(snd_announcetimewarnings)
EXTERN_CVAR(snd_announcefirstblood)
EXTERN_CVAR(snd_announcefragtracking)
EXTERN_CVAR(snd_announceleadtracking)
EXTERN_CVAR(snd_announceresulttracking)
EXTERN_CVAR(snd_announcesprees)
EXTERN_CVAR(snd_announcemultikills)
EXTERN_CVAR(sv_showsprees)


extern std::string digest;
extern bool forcenetdemosplit;
extern int last_svgametic;
extern int lastEchoedClientTic;
extern bool hasReceivedFullUpdate;
extern bool isReceivingFullUpdate;
extern std::map<unsigned short, SectorSnapshotManager> sector_snaps;
extern std::set<byte> teleported_players;
extern NetGraph netgraph;
extern int world_index;

void CL_CheckDisplayPlayer(void);
void CL_ClearPlayerJustTeleported(const player_t& player);
void CL_ClearSectorSnapshots();
player_t& CL_FindPlayer(size_t id);
std::string CL_GenerateNetDemoFileName(
    const std::string& filename = cl_netdemoname.str());
bool CL_PlayerJustTeleported(const player_t& player);
void CL_QuitAndTryDownload(const OWantFile& missing_file);
void CL_ResyncWorldIndex();
void CL_SpectatePlayer(player_t& player, bool spectate);
void G_PlayerReborn(player_t& p); // [Toke - todo] clean this function
void P_DestroyButtonThinkers();
void P_ExplodeMissile(AActor* mo);
void P_PlayerLeavesGame(player_t* player);
void P_SetPsprite(player_t& player, int position, int32_t stnum);
void P_SetButtonTexture(line_t* line, short texture);
void P_SpawnAvatars();

namespace
{

PacketHeaderType s_currentHeader;

int32_t ThisMessageClientTic()      { return s_currentHeader.destinationTic; }
int32_t ThisMessageServerTic()      { return s_currentHeader.originatorTic; }
bool    ThisMessageIsHighPriority() { return (s_currentHeader.flags & PacketHeaderType::FLAG_HIGH_PRIORITY) != 0; }

LargeMessage s_receivedLargeMessage;

/**
 * @brief Unpack a bitfield into an array of booleans.
 */
void UnpackBoolArray(std::span<bool> bools, uint32_t in)
{
	for (size_t i = 0; i < bools.size(); i++)
	{
		bools[i] = in & BIT(i);
	}
}

/**
 * @brief Common code for activating a line.
 */
void ActivateLine(AActor* mo, line_t* line, byte side,
                         LineActivationType activationType, const bool bossaction,
                         byte special = 0, int arg0 = 0, int arg1 = 0, int arg2 = 0,
                         int arg3 = 0, int arg4 = 0)
{
	// [SL] 2012-03-07 - If this is a player teleporting, add this player to
	// the set of recently teleported players.  This is used to flush past
	// positions since they cannot be used for interpolation.
	if (line && (mo && mo->player) &&
	    (P_IsTeleportLine(line->special)))
	{
		teleported_players.insert(mo->player->id);

		// [SL] 2012-03-21 - Server takes care of moving players that teleport.
		// Don't allow client to process it since it screws up interpolation.
		return;
	}

	s_SpecialFromServer = true;

	switch (activationType)
	{
	case LineCross:
		if (line)
			P_CrossSpecialLine(line, side, mo, bossaction);
		break;
	case LineUse:
		if (line)
			P_UseSpecialLine(mo, line, side, bossaction);
		break;
	case LineShoot:
		if (line)
			P_ShootSpecialLine(mo, line);
		break;
	case LinePush:
		if (line)
			P_PushSpecialLine(mo, line, side);
		break;
	case LineACS:
		LineSpecials[special](line, mo, arg0, arg1, arg2, arg3, arg4);
		break;
	default:
		break;
	}

	s_SpecialFromServer = false;
}

/**
 * @brief msg_noop - Nothing to see here. Move along.
 */
void CL_Noop(const odaproto::Noop* msg)
{
}

void CL_Header(const odaproto::Header* msg)
{
	s_currentHeader.sequence        = msg->sequence();
	s_currentHeader.originatorTic   = msg->originator_tic();
	s_currentHeader.destinationTic  = msg->destination_tic();
	s_currentHeader.reliableSize    = static_cast<uint16_t>(msg->reliable_size());
	s_currentHeader.flags           = static_cast<uint16_t>(msg->flags());

	if (ThisMessageIsHighPriority())
	{
		last_svgametic = s_currentHeader.originatorTic;
	}
}

void CL_LargeMessageStart(const odaproto::LargeMessageStart* msg)
{
	s_receivedLargeMessage.Restart(msg->size());
}

void CL_LargeMessageFragment(const odaproto::LargeMessageFragment* msg)
{
	s_receivedLargeMessage.Append(msg->payload().data(), msg->payload().length());
}

void CL_ParseBuffer(buf_t& buffer, int currentExpectedNewestPacket);

void CL_LargeMessageEnd(const odaproto::LargeMessageEnd* )
{
	if (s_receivedLargeMessage.IsComplete() and not s_receivedLargeMessage.IsEmpty())
	{
		CL_ParseBuffer(s_receivedLargeMessage.GetBufferRef(), ThisMessageServerTic());
		s_receivedLargeMessage.Restart(0);
	}
	else
	{
		PrintFmt(PRINT_WARNING,
		        "Incomplete large message!  total: {}, current: {}\n",
		        s_receivedLargeMessage.TotalSize(),
		        s_receivedLargeMessage.CurrentSize());
	}
}

/**
 * @brief svc_disconnect - Disconnect a client from the server.
 */
void CL_Disconnect(const odaproto::svc::Disconnect* msg)
{
	if (!msg->message().empty())
	{
		PrintFmt("Disconnected from server: {}", msg->message());
	}
	else
	{
		PrintFmt("Disconnected from server\n");
	}

	CL_QuitNetGame(NQ_SERVER_DROP);
}

/**
 * @brief svc_playerinfo - Your personal arsenal, as supplied by the server.
 */
void CL_PlayerInfo(const odaproto::svc::PlayerInfo* msg)
{
	player_t& player = consoleplayer();

	const odaproto::Player& playerInfo = msg->player();

	PlayerItemDataType playerState;

	const size_t ammoElementCount = std::min(playerState.ammo.size(), static_cast<size_t>(playerInfo.ammo_size()));

	std::copy(playerInfo.ammo().begin(),
	          playerInfo.ammo().begin() + ammoElementCount,
	          playerState.ammo.begin());

	std::copy(playerInfo.maxammo().begin(),
	          playerInfo.maxammo().begin() + ammoElementCount,
	          playerState.maxammo.begin());

	playerState.health        = playerInfo.health();
	playerState.armorpoints   = playerInfo.armorpoints();
	playerState.armortype     = playerInfo.armortype();
	playerState.lives         = playerInfo.lives();

	const size_t powersElementCount = std::min(playerState.powers.size(), static_cast<size_t>(playerInfo.powers_size()));
	std::copy(playerInfo.powers().begin(),
	          playerInfo.powers().begin() + powersElementCount,
	          playerState.powers.begin());

	playerState.readyweapon   = static_cast<weapontype_t>(playerInfo.readyweapon());
	playerState.pendingweapon = static_cast<weapontype_t>(playerInfo.pendingweapon());

	UnpackBoolArray(playerState.weaponowned, playerInfo.weaponowned());
	UnpackBoolArray(playerState.cards,       playerInfo.cards());

	playerState.backpack = playerInfo.backpack();
	playerState.cheats   = playerInfo.cheats();

	const size_t pspriteElementCount = std::min(playerState.psprites.size(), static_cast<size_t>(playerInfo.psprites_size()));

	for (size_t i = 0; i < pspriteElementCount; ++i)
	{
		playerState.psprites[i].statenum = static_cast<statenum_t>(playerInfo.psprites(i).statenum());
		playerState.psprites[i].tics     = static_cast<statenum_t>(playerInfo.psprites(i).tics());
	}

	if ((player.lives == 0 && playerInfo.lives() > 0) && !netdemo.isPlaying())
	{
		// stop spying so you know you're back from the dead.
		cmdstate.ResetDisplayPlayer();
		CL_CheckDisplayPlayer();
	}

	// We only rollback after we complete the reception of a full update.
	// Until then, we just flatly apply the PlayerInfo to the player.
	if (::hasReceivedFullUpdate)
	{
		const int oldTic = ThisMessageClientTic();

		const RollerResolveEnum result = rollerState.Resolve(oldTic, playerState, player);
		switch (result)
		{
			case RollerResolveEnum::HISTORY_CHANGED:
				DPrintFmt("Reconciled conflicting inventory that diverged on tic {}\n", oldTic);
				break;

			case RollerResolveEnum::INVALID_TIC:
				DPrintFmt("Cannot reconcile inventory: tic {} is too far in the past!\n", oldTic);
				break;

			case RollerResolveEnum::CURRENT_STATE_CHANGED: [[fallthrough]];
			case RollerResolveEnum::NO_CHANGE:             [[fallthrough]];
			default:
				break;
		}
	}
	else
	{
		rollerState.Clear();

		playerState.ToPlayer(player);
	}

	// If a full update was declared, don't try and correct any weapons.
	ClientReplay::getInstance().reset();
}

/**
 * @brief svc_moveplayer - Move a player.
 */
void CL_MovePlayer(const odaproto::svc::MovePlayer* msg)
{
	byte who = msg->playerid();
	player_t& p = idplayer(who);

	fixed_t x = msg->actor().pos().x();
	fixed_t y = msg->actor().pos().y();
	fixed_t z = msg->actor().pos().z();

	angle_t angle = msg->actor().angle();
	angle_t pitch = msg->actor().pitch();

	int frame = msg->frame();
	fixed_t momx = msg->actor().mom().x();
	fixed_t momy = msg->actor().mom().y();
	fixed_t momz = msg->actor().mom().z();

	// Restore the players' powers
	for (int i = 0; i < NUMPOWERS; i++)
	{
		if (i < msg->powers_size())
		{
			p.powers[i] = msg->powers(i);
		}
		else
		{
			p.powers[i] = 0;
		}
	}

	if (!validplayer(p) || !p.mo)
		return;

	// Mark the gametic this update arrived in for prediction code
	p.tic = gametic;
	p.mo->updatedDuringLocalTic  = gametic;
	p.mo->updatedDuringServerTic = ThisMessageServerTic();

	// GhostlyDeath -- Servers will never send updates on spectators
	if (p.spectator && (&p != &consoleplayer()))
		p.spectator = 0;

	// Set powerup statuses (online games)
	// in here too because PlayerThink doesn't run against other players online
	// the players don't think, man
	P_SetPlayerPowerupStatuses(p, p.powers);

	// This is a very bright frame. Looks cool :)
	if (frame == PLAYER_FULLBRIGHTFRAME)
		frame = 32773;

	// denis - fixme - security
	if (!p.mo->sprite ||
	    (p.mo->frame & FF_FRAMEMASK) >= sprites[p.mo->sprite].numframes)
		return;

	p.last_received = gametic;

	// [SL] 2012-02-21 - Save the position information to a snapshot
	const int snaptime = ThisMessageServerTic();
	PlayerSnapshot newsnap(snaptime);
	newsnap.setAuthoritative(true);

	newsnap.setClientTic(::lastEchoedClientTic);

	newsnap.setX(x);
	newsnap.setY(y);
	newsnap.setZ(z);
	newsnap.setMomX(momx);
	newsnap.setMomY(momy);
	newsnap.setMomZ(momz);
	newsnap.setAngle(angle);
	newsnap.setPitch(pitch);
	newsnap.setFrame(frame);

	// Mark the snapshot as continuous unless the player just teleported
	// and lerping should be disabled
	newsnap.setContinuous(!CL_PlayerJustTeleported(p));
	CL_ClearPlayerJustTeleported(p);

	p.snapshots.addSnapshot(newsnap);
}

void CL_UpdateLocalPlayer(const odaproto::svc::UpdateLocalPlayer* msg)
{
	player_t& p = consoleplayer();

	// The server has processed the ticcmd that the local client sent
	// during the the tic referenced below
	p.tic = ThisMessageClientTic();

	fixed_t x = msg->actor().pos().x();
	fixed_t y = msg->actor().pos().y();
	fixed_t z = msg->actor().pos().z();

	fixed_t momx = msg->actor().mom().x();
	fixed_t momy = msg->actor().mom().y();
	fixed_t momz = msg->actor().mom().z();

	byte waterlevel = msg->actor().waterlevel();

	const int snaptime = ThisMessageServerTic();
	PlayerSnapshot newsnapshot(snaptime);
	newsnapshot.setAuthoritative(true);
	newsnapshot.setPlayerTic(p.tic);
	newsnapshot.setClientTic(::lastEchoedClientTic);
	newsnapshot.setX(x);
	newsnapshot.setY(y);
	newsnapshot.setZ(z);
	newsnapshot.setMomX(momx);
	newsnapshot.setMomY(momy);
	newsnapshot.setMomZ(momz);
	newsnapshot.setWaterLevel(waterlevel);

	// Mark the snapshot as continuous unless the player just teleported
	// and lerping should be disabled
	newsnapshot.setContinuous(!CL_PlayerJustTeleported(p));
	CL_ClearPlayerJustTeleported(p);

	consoleplayer().snapshots.addSnapshot(newsnapshot);
}

// Set level locals.
void CL_LevelLocals(const odaproto::svc::LevelLocals* msg)
{
	uint32_t flags = msg->flags();

	if (flags & SVC_LL_TIME)
	{
		::level.time = msg->time();
	}

	if (flags & SVC_LL_TOTALS)
	{
		::level.total_secrets = msg->total_secrets();
		::level.total_items = msg->total_items();
		::level.total_monsters = msg->total_monsters();
	}

	if (flags & SVC_LL_SECRETS)
	{
		::level.found_secrets = msg->found_secrets();
	}

	if (flags & SVC_LL_ITEMS)
	{
		::level.found_items = msg->found_items();
	}

	if (flags & SVC_LL_MONSTERS)
	{
		::level.killed_monsters = msg->killed_monsters();
	}

	if (flags & SVC_LL_MONSTER_RESPAWNS)
	{
		::level.respawned_monsters = msg->respawned_monsters();
	}
}

//
// CL_SendPingReply
//
// Replies to a server's ping request
//
// [SL] 2011-05-11 - Changed from CL_ResendSvGametic to CL_SendPingReply
// for clarity since it sends timestamps, not gametics.
//
void CL_PingRequest(const odaproto::svc::PingRequest* msg)
{
	messenger.BestEffort().Write (CLC_PingReply(msg->ms_time()));
}

//
// CL_UpdatePing
// Update ping value
//
void CL_UpdatePing(const odaproto::svc::UpdatePing* msg)
{
	player_t& p = idplayer(msg->pid());
	if (!validplayer(p))
		return;

	p.ping = msg->ping();
}

//
// CL_SpawnMobj
//
void CL_SpawnMobj(const odaproto::svc::SpawnMobj* msg)
{
	// Read baseline

	baseline_t base;
	{
		const odaproto::Vec3& pos = msg->baseline().pos();
		base.pos.x = pos.x();
		base.pos.y = pos.y();
		base.pos.z = pos.z();
	}
	{
		const odaproto::Vec3& mom = msg->baseline().mom();
		base.mom.x = mom.x();
		base.mom.y = mom.y();
		base.mom.z = mom.z();
	}
	base.angle = msg->baseline().angle();
	base.targetid = msg->baseline().targetid();
	base.tracerid = msg->baseline().tracerid();
	base.movecount = msg->baseline().movecount();
	base.movedir = msg->baseline().movedir();
	base.rndindex = msg->baseline().rndindex();

	// Read other fields

	uint32_t netid  = msg->current().netid();
	mobjtype_t type = static_cast<mobjtype_t>(msg->current().type());

	if (!mobjinfo.contains(type))
		return;

	P_ClearId(netid);

	const auto floatbob = (mobjinfo[type].flags2 & MF2_FLOATBOB);
	// Spawn on the floor first so special1 can store the bob center offset.
	auto* mo = new AActor(base.pos.x, base.pos.y, floatbob ? ONFLOORZ : base.pos.z, type);
	if (floatbob)
	{
		mo->UnlinkFromWorld();
		mo->z = base.pos.z;
		mo->special1 = mo->z - mo->floorz;
		mo->LinkToWorld();
	}
	mo->baseline               = base;
	mo->updatedDuringLocalTic  = gametic;
	mo->updatedDuringServerTic = ThisMessageServerTic();
	mo->mobjtic                = ThisMessageServerTic() + 1;   // Because when the server sends the spawn message,
	                                                           // the mobjtic has already advanced.
	P_SetThingId(mo, netid);

	// Assign baseline/current data to spawned mobj

	const uint32_t bflags = msg->baseline_flags();

	// If position has changed, needs a relink.
	if (bflags & (baseline_t::POSX | baseline_t::POSY | baseline_t::POSZ))
	{
		mo->UnlinkFromWorld();

		if (bflags & baseline_t::POSX)
			mo->x = msg->current().pos().x();

		if (bflags & baseline_t::POSY)
			mo->y = msg->current().pos().y();

		if (bflags & baseline_t::POSZ)
			mo->z = msg->current().pos().z();

		mo->LinkToWorld();

		if (mo->subsector)
		{
			mo->floorz = P_FloorHeight(mo);
			mo->ceilingz = P_CeilingHeight(mo);
			mo->dropoffz = mo->floorz;
			mo->floorsector = mo->subsector->sector;
			if (floatbob)
				mo->special1 = mo->z - mo->floorz;
		}
	}

	if (bflags & baseline_t::MOMX)
		mo->momx = msg->current().mom().x();
	else
		mo->momx = base.mom.x;

	if (bflags & baseline_t::MOMY)
		mo->momy = msg->current().mom().y();
	else
		mo->momy = base.mom.y;

	if (bflags & baseline_t::MOMZ)
		mo->momz = msg->current().mom().z();
	else
		mo->momz = base.mom.z;

	if (bflags & baseline_t::ANGLE)
		mo->angle = msg->current().angle();
	else
		mo->angle = base.angle;

	AActor* target = NULL;
	if (bflags & baseline_t::TARGET)
		target = P_FindThingById(msg->current().targetid());
	else
		target = P_FindThingById(base.targetid);

	if (target)
	{
		mo->target = target->ptr();
	}
	else
	{
		mo->target = AActor::AActorPtr();
	}

	// Light up the projectile if it came from a horde boss
	if (mo->flags & MF_MISSILE && mo->target && (mo->target->oflags & MFO_ISHORDEBOSS))
	{
		mo->oflags |= MFO_FULLBRIGHT;
		mo->SetEffects(mo->effects | FX_YELLOWFOUNTAIN);
		mo->translation = translationref_t(&::bosstable[0]);
	}

	P_FriendlyEffects(mo);

	AActor* tracer = NULL;
	if (bflags & baseline_t::TRACER)
		tracer = P_FindThingById(msg->current().tracerid());
	else
		tracer = P_FindThingById(base.tracerid);

	if (tracer)
	{
		mo->tracer = tracer->ptr();
	}
	else
	{
		mo->tracer = AActor::AActorPtr();
	}

	if (bflags & baseline_t::MOVECOUNT)
		mo->movecount = msg->current().movecount();
	else
		mo->movecount = base.movecount;

	if (bflags & baseline_t::MOVEDIR)
		mo->movedir = msg->current().movedir();
	else
		mo->movedir = base.movedir;

	if (bflags & baseline_t::RNDINDEX)
		mo->rndindex = msg->current().rndindex();
	else
		mo->rndindex = base.rndindex;

	// denis - puff hack
	if (mo->type == MT_PUFF)
	{
		mo->momz = FRACUNIT;
		mo->tics -= M_Random() & 3;
		if (mo->tics < 1)
			mo->tics = 1;
	}

	// FIXME: Rework the following block once we get the tic timestamping refactored and develop
	//        a clear, easy-to-understand method of reconstructing the mobjs' post-spawned,
	//        pre-tic state, including any "random tic adjustments" that P_CheckMissileSpawn
	//        and other spawn-time functions may have applied.
	//
	//        Key, top-level requirements:
	//
	//          1.  When CL_SpawnMobj is complete, the mobj must proceed into the rest of the tic
	//              with the same state, anim tics, and mobjtic as the server would on the next
	//              frame following the SpawnMobj command.
	//
	//                  Remember, there are functions like P_CheckMissileSpawn, which may have
	//                  critically modified animation tics before even running through the first
	//                  mobj's first think + action calls, and all of that precedes the creation
	//                  of the SpawnMobj message.
	//
	//          2.  If the mobj truly spawned on the server in the same tic as the SpawnMobj,
	//              any complete state transitions that took place on the mobj must take place
	//              in this function as well.  That is, any spawn-time action functions due to
	//              having a spawnstate tics duration of 1 or 0 must also run before we return
	//              from CL_SpawnMobj.  This allows things like immediate sound effects and
	//              secondary mobjs to work (think a noisy, instant gib spawner).

	// FIXME:   Huge open question - should we do all the SetMobjState stuff after we setup the
	//          rest of the mobj attributes?

	if (msg->is_spawn_tic())
	{
		// Now do one advancement of the state, because that has happened between the creation of
		// the mobj and its corresponding SpawnMobj message.  Any associated actions will execute,
		// which is particularly important for a number of dehacked custom mobjs that do one-off
		// things on spawn.
		P_SetMobjState(mo, mo->info->spawnstate);
		P_AnimationTick(mo);
	}

	const auto statenum = statenum_t(msg->current().statenum());

	if (statenum >= S_NULL)
	{
		auto iter = states.find(statenum);
		if (iter != states.end())
		{
			// In the rare case that we do the spawnstate animation tic above and the state
			// we ultimately wind up in has a custom action, we want to make sure that we
			// don't inadvertently cause that custom action to fire twice by calling
			// P_SetMobjState twice.  Please note that this double-action does not necessarily
			// mean that the statenum must also be the spawnstate - spawnstate could have
			// led to it!
			if (mo->state != &iter->second)
			{
				P_SetMobjState(mo, statenum);
			}
			// Set animation tic to ensure that the initial state is consistent with the server.
			const int32_t tics = msg->current().tics();
			mo->tics = tics ? tics : -1;
		}
	}

	if (serverside && mo->flags & MF_COUNTKILL)
	{
		level.total_monsters++;
	}

	if (connected && (mo->flags & MF_MISSILE) && mo->info->seesound)
	{
		S_Sound(mo, CHAN_VOICE, mo->info->seesound, 1, ATTN_NORM);
	}

	if (mo->type == MT_IFOG)
	{
		S_Sound(mo, CHAN_VOICE, "misc/spawn", 1, ATTN_IDLE);
	}

	if (mo->type == MT_TFOG)
	{
		if (level.time) // don't play sound on first tic of the level
		{
			S_Sound(mo, CHAN_VOICE, "misc/teleport", 1, ATTN_NORM);
		}
	}

	if (type == MT_FOUNTAIN)
	{
		if (msg->args_size() >= 1)
			mo->SetEffects(msg->args().Get(0) << FX_FOUNTAINSHIFT);
	}

	if (type == MT_ZDOOMBRIDGE)
	{
		if (msg->args_size() >= 1)
			mo->radius = msg->args().Get(0) << FRACBITS;
		if (msg->args_size() >= 2)
			mo->height = msg->args().Get(1) << FRACBITS;
	}

	if (type == MT_SKYVIEWPOINT)
	{
		if (msg->args_size() >= 1)
			mo->tid = msg->args().Get(0);

		mo->AddToHash();

		// If this actor has no TID, make it the default sky box
		if (mo->tid == 0)
		{
			for (int j = 0; j < numsectors; j++)
			{
				if (sectors[j].SkyboxCeiling == NULL)
					sectors[j].SkyboxCeiling = mo->ptr();
				if (sectors[j].SkyboxFloor == NULL)
					sectors[j].SkyboxFloor = mo->ptr();
			}
		}

		// This viewpoint may satisfy pickers that were waiting on it.
		P_ResolveSkyPickers();
	}

	if (type == MT_SKYPICKER)
	{
		if (mo && mo->subsector)
		{
			const int secnum = static_cast<int>(mo->subsector->sector - sectors);
			const int tid = (msg->args_size() >= 1) ? msg->args().Get(0) : 0;
			const int planeflags = (msg->args_size() >= 2) ? msg->args().Get(1) : 0;
			P_AddSkyPicker(secnum, tid, planeflags);
			P_ResolveSkyPickers();
		}
	}

	if (type == MT_UPPERSTACK || type == MT_LOWERSTACK)
	{
		if (msg->args_size() >= 1)
			mo->tid = msg->args().Get(0);

		if (msg->args_size() >= 2)
			mo->args[0] = msg->args().Get(1);

		mo->AddToHash();

		P_AddStackLink(mo);
		P_ResolveStackLinks();
	}

	if (msg->spawn_flags() & SVC_SM_FLAGS)
	{
		mo->flags = ActorFlags1::unsafe_from_int(msg->current().flags());
	}

	if (msg->spawn_flags() & SVC_SM_FLAGS2)
	{
		mo->flags2 = ActorFlags2::unsafe_from_int(msg->current().flags2());
	}

	if (msg->spawn_flags() & SVC_SM_OFLAGS)
	{
		mo->oflags = ActorOFlags::unsafe_from_int(msg->current().oflags());

		if (mo->oflags & MFO_ISHORDEBOSS)
		{
			mo->SetEffects(FX_YELLOWFOUNTAIN);
			mo->translation = translationref_t(&::bosstable[0]);
		}
	}

	if (msg->spawn_flags() & SVC_SM_FRIEND)
	{
		mo->friend_playerid = msg->current().friend_playerid();
		mo->friend_teamid = static_cast<team_t>(msg->current().friend_teamid());
	}

	mo->UpdateActorLists();

	if (msg->has_corpse_color())
	{
		mo->corpse_color = msg->corpse_color();
		mo->corpse_team = static_cast<team_t>(msg->corpse_team());

		mo->translation =
		    R_GetCorpseTranslation(mo->corpse_color, mo->corpse_team, mo->corpse_isself);
	}

	if (msg->spawn_flags() & SVC_SM_CORPSE)
	{
		int frame = msg->current().frame();
		int tics = msg->current().tics();

		if (tics == 0xFF)
			tics = -1;

		// already spawned as gibs?
		if (!mo || mo->state == &states[S_GIBS])
			return;

		if ((frame & FF_FRAMEMASK) >= sprites[mo->sprite].numframes)
			return;

		mo->frame = frame;
		mo->tics = tics;

		// from P_KillMobj
		mo->flags &= ~(MF_SHOOTABLE | MF_FLOAT | MF_SKULLFLY);
		mo->flags |= MF_CORPSE | MF_DROPOFF;
		mo->height >>= 2;
		mo->flags &= ~MF_SOLID;
		if (mo->oflags & MFO_ISHORDEBOSS)
		{
			mo->SetEffects(0); // Remove sparkles from boss corpses
		}

		if (mo->player)
			mo->player->playerstate = PST_DEAD;
	}

	if (mo->flags & MF_FRIEND)
		P_FriendlyEffects(mo);
}

//
// CL_DisconnectClient
//
void CL_DisconnectClient(const odaproto::svc::DisconnectClient* msg)
{
	player_t& player = idplayer(msg->pid());
	if (players.empty() || !validplayer(player))
		return;

	const int playerid = player.id;

	if (player.id == consoleplayer().id)
	{
		connected = false;
		return;
	}

	if (player.mo)
	{
		P_DisconnectEffect(player.mo);

		// [AM] Destroying the player mobj is not our responsibility.  However, we do want
		//      to make sure that the mobj->player doesn't point to an invalid player.
		player.mo->player = NULL;
	}

	// Remove the player from the players list.
	for (Players::iterator it = players.begin(); it != players.end(); ++it)
	{
		if (it->id == player.id)
		{
			if (::cl_disconnectalert && &player != &consoleplayer())
				S_Sound(CHAN_INTERFACE, "misc/plpart", 1, ATTN_NONE);
			if (!it->spectator)
				P_PlayerLeavesGame(&(*it));
			players.erase(it);
			break;
		}
	}

	// Player ids get recycled, so anything left behind here would be handed to
	// whoever joins next under the same id.
	DeathSpotManager::getInstance().eraseDeathSpot(playerid);
	KeepWeaponsManager::getInstance().eraseLoadout(playerid);

	// if this was our displayplayer, update camera
	CL_CheckDisplayPlayer();
}

//
// LoadMap
//
// Read wad & deh filenames and map name from the server and loads
// the appropriate wads & map.
//
void CL_LoadMap(const odaproto::svc::LoadMap* msg)
{
	ClientReplay::getInstance().reset();
	G_ClearRoundState();
	bool splitnetdemo =
	    (netdemo.isRecording() && ::cl_splitnetdemos) || ::forcenetdemosplit;
	::forcenetdemosplit = false;

	am_cheating = 0;

	if (splitnetdemo)
		netdemo.stopRecording();

	size_t wadcount = msg->wadnames_size();
	OWantFiles newwadfiles;
	newwadfiles.reserve(wadcount);
	for (size_t i = 0; i < wadcount; i++)
	{
		std::string name = msg->wadnames().Get(i).name();
		std::string hashStr = msg->wadnames().Get(i).hash();

		OMD5Hash hash;
		OMD5Hash::makeFromHexStr(hash, hashStr);

		OWantFile file;
		if (!OWantFile::makeWithHash(file, name, OFILE_WAD, hash))
		{
			PrintFmt(PRINT_WARNING,
			         "Could not construct wanted file \"{}\" that server requested.\n",
			         name);
			CL_QuitNetGame(NQ_DISCONNECT);
			return;
		}
		newwadfiles.push_back(file);
	}

	size_t patchcount = msg->patchnames_size();
	OWantFiles newpatchfiles;
	newpatchfiles.reserve(patchcount);
	for (size_t i = 0; i < patchcount; i++)
	{
		std::string name = msg->patchnames().Get(i).name();
		std::string hashStr = msg->patchnames().Get(i).hash();

		OMD5Hash hash;
		OMD5Hash::makeFromHexStr(hash, hashStr);

		OWantFile file;
		if (!OWantFile::makeWithHash(file, name, OFILE_DEH, hash))
		{
			PrintFmt(PRINT_WARNING,
			         "Could not construct wanted patch \"{}\" that server requested.\n",
			         name);
			CL_QuitNetGame(NQ_DISCONNECT);
			return;
		}
		newpatchfiles.push_back(file);
	}

	std::string mapname = msg->mapname();
	int server_level_time = msg->time();

	// Load the specified WAD and DEH files and change the level.
	// if any WADs are missing, reconnect to begin downloading.
	G_LoadWad(newwadfiles, newpatchfiles);

	if (!missingfiles.empty())
	{
		if (::missingCommercialIWAD)
		{
			PrintFmt(PRINT_WARNING, "Server requires commercial IWAD that was not found.\n");
			CL_QuitNetGame(NQ_DISCONNECT);
			return;
		}

		OWantFile missing_file = missingfiles.front();
		CL_QuitAndTryDownload(missing_file);
		return;
	}

	// [SL] 2012-12-02 - Force the music to stop when the new map uses
	// the same music lump name that is currently playing. Otherwise,
	// the music from the old wad continues to play...
	S_StopMusic();

	G_InitNew(mapname);

	// [AM] Sync the server's level time with the client.
	::level.time = server_level_time;

	::movingsectors.clear();
	::teleported_players.clear();

	CL_ClearSectorSnapshots();
	R_ExpireTranslations(TRANSLIFE_MAP);
	for (auto& player : players)
		player.snapshots.clearSnapshots();

	// reset the world_index (force it to sync)
	CL_ResyncWorldIndex();
	::last_svgametic = 0;
	::lastEchoedClientTic = 0;

	CTF_CheckFlags(consoleplayer());

	gameaction = ga_nothing;

	// Autorecord netdemo or continue recording in a new file
	if (!(netdemo.isPlaying() || netdemo.isInPlayback()))
	{
		std::string filename;

		bool isFFA = sv_gametype == GM_DM && !G_IsDuelGame();
		bool isDuel = sv_gametype == GM_DM && G_IsDuelGame();

		bool bCanAutorecord = (sv_gametype == GM_COOP && cl_autorecord_coop) ||
		                      (isFFA && cl_autorecord_deathmatch) ||
		                      (isDuel && cl_autorecord_duel) ||
		                      (sv_gametype == GM_TEAMDM && cl_autorecord_teamdm) ||
		                      (sv_gametype == GM_CTF && cl_autorecord_ctf) ||
		                      (G_IsHordeMode() && cl_autorecord_horde);

		size_t param = Args.CheckParm("-netrecord");
		if (param && Args.GetArg(param + 1))
			filename = Args.GetArg(param + 1);

		if (((splitnetdemo || cl_autorecord) && bCanAutorecord) || param)
		{
			if (filename.empty())
				filename = CL_GenerateNetDemoFileName();
			else
				filename = CL_GenerateNetDemoFileName(filename);

			// NOTE(jsd): Presumably a warning is already printed.
			if (filename.empty())
			{
				netdemo.stopRecording();
				return;
			}

			netdemo.startRecording(filename);
		}
	}

	// write the map index to the netdemo
	if (netdemo.isRecording())
		netdemo.writeMapChange();
}

void CL_ConsolePlayer(const odaproto::svc::ConsolePlayer* msg)
{
	cmdstate.SetPlayerIds(msg->pid());
	::digest = msg->digest();
}

//
// CL_ExplodeMissile
//
void CL_ExplodeMissile(const odaproto::svc::ExplodeMissile* msg)
{
	AActor* mo = P_FindThingById(msg->netid());

	if (!mo)
		return;

	P_ExplodeMissile(mo);
}

//
// CL_RemoveMobj
//
void CL_RemoveMobj(const odaproto::svc::RemoveMobj* msg)
{
	uint32_t netid = msg->netid();

	AActor* mo = P_FindThingById(netid);

	if (mo and mo->player and mo->player->id == cmdstate.GetDisplayPlayerId() and not consoleplayer().spectator)
		cmdstate.ResetDisplayPlayer();

	if (mo && mo->flags & MF_COUNTITEM)
		level.found_items++;

	P_ClearId(netid);
}

//
// CL_SetupUserInfo
//
void CL_UserInfo(const odaproto::svc::UserInfo* msg)
{
	player_t* p = &CL_FindPlayer(msg->pid());

	p->userinfo.netname = msg->netname();

	p->userinfo.team = static_cast<team_t>(msg->team());
	if (p->userinfo.team < 0 || p->userinfo.team >= NUMTEAMS)
		p->userinfo.team = TEAM_BLUE;

	p->userinfo.gender = static_cast<gender_t>(msg->gender());
	if (p->userinfo.gender < 0 || p->userinfo.gender >= NUMGENDER)
		p->userinfo.gender = GENDER_OTHER;

	p->userinfo.colorpreset = static_cast<colorpreset_t>(msg->colorpreset());
	if (p->userinfo.colorpreset < 0 || p->userinfo.colorpreset >= NUMCOLOR)
		p->userinfo.colorpreset = COLOR_CUSTOM;

	p->userinfo.color.seta(255);
	p->userinfo.color.setr(msg->color().r());
	p->userinfo.color.setg(msg->color().g());
	p->userinfo.color.setb(msg->color().b());

	p->GameTime = msg->join_time();

	R_BuildPlayerTranslation(p->id, CL_GetPlayerColor(*p), p->userinfo.colorpreset);
	R_RebuildPlayerTintTables(p->id);

	// [SL] 2012-04-30 - Were we looking through a teammate's POV who changed
	// to the other team?
	// [SL] 2012-05-24 - Were we spectating a teammate before we changed teams?
	CL_CheckDisplayPlayer();
}

void CL_UpdateMobj(const odaproto::svc::UpdateMobj* msg, AActor* mo = nullptr, bool isTeleport = false)
{
	if (not mo)
	{
		mo = P_FindThingById(msg->actor().netid());

		if (not mo)
			return;
	}

	// Special handling: If we get a best-effort / order-not-guaranteed UpdateMobj, make sure that
	//                   we're not going backwards with it!  This avoids rare ghosts.
	if (ThisMessageServerTic() < mo->updatedDuringServerTic)
	{
		return;
	}

	// Keep action-internal tic checks in sync, and +1 because mobjtic was already advanced on the server
	// beyond gametic by the time the message was sent.
	mo->mobjtic = ThisMessageServerTic() + 1;

	const auto mode = static_cast<MobjModeEnum>(msg->mode());
	if (mode != mo->mode)
	{
		switch (mode)
		{
			case MobjModeEnum::SPAWN:
				P_SetMobjState(mo, mo->info->spawnstate);
				break;
			case MobjModeEnum::SEE:
				P_SetMobjState(mo, mo->info->seestate);
				break;
			case MobjModeEnum::PAIN:
				P_SetMobjState(mo, mo->info->painstate);
				break;
			case MobjModeEnum::MELEE:
				P_SetMobjState(mo, mo->info->meleestate);
				break;
			case MobjModeEnum::MISSILE:
				P_SetMobjState(mo, mo->info->missilestate);
				break;
			case MobjModeEnum::DEATH:
				P_SetMobjState(mo, mo->info->deathstate);
				break;
			case MobjModeEnum::XDEATH:
				P_SetMobjState(mo, mo->info->xdeathstate);
				break;
			case MobjModeEnum::RAISE:
				P_SetMobjState(mo, mo->info->raisestate);
				break;
			default:
				break;
		}
	}

	if (mo->state->statenum != msg->state())
	{
		P_SetMobjState(mo, msg->state());
	}
	mo->tics = msg->tics();

	mo->updatedDuringServerTic = ThisMessageServerTic();
	mo->updatedDuringLocalTic = gametic;

	uint32_t flags = msg->flags();

	baseline_t update = mo->baseline;
	if (flags & baseline_t::POSX)
	{
		update.pos.x = msg->actor().pos().x();
	}
	if (flags & baseline_t::POSY)
	{
		update.pos.y = msg->actor().pos().y();
	}
	if (flags & baseline_t::POSZ)
	{
		update.pos.z = msg->actor().pos().z();
	}
	if (flags & baseline_t::ANGLE)
	{
		update.angle = msg->actor().angle();
	}
	if (flags & baseline_t::MOVEDIR)
	{
		update.movedir = msg->actor().movedir();
	}
	if (flags & baseline_t::MOVECOUNT)
	{
		update.movecount = msg->actor().movecount();
	}
	if (flags & baseline_t::RNDINDEX)
	{
		update.rndindex = msg->actor().rndindex();
	}
	if (flags & baseline_t::TARGET)
	{
		update.targetid = msg->actor().targetid();
	}
	if (flags & baseline_t::TRACER)
	{
		update.tracerid = msg->actor().tracerid();
	}

	if (flags & baseline_t::MOMX)
	{
		update.mom.x = msg->actor().mom().x();
	}
	if (flags & baseline_t::MOMY)
	{
		update.mom.y = msg->actor().mom().y();
	}
	if (flags & baseline_t::MOMZ)
	{
		update.mom.z = msg->actor().mom().z();
	}

	if (mo->player)
	{
		// [SL] 2013-07-21 - Save the position information to a snapshot
		const int snaptime = ThisMessageServerTic();
		PlayerSnapshot newsnap(snaptime);
		newsnap.setAuthoritative(true);

		newsnap.setClientTic(::lastEchoedClientTic);
		newsnap.setX(update.pos.x);
		newsnap.setY(update.pos.y);
		newsnap.setZ(update.pos.z);
		newsnap.setAngle(update.angle);
		newsnap.setMomX(update.mom.x);
		newsnap.setMomY(update.mom.y);
		newsnap.setMomZ(update.mom.z);

		mo->player->snapshots.addSnapshot(newsnap);
	}
	else
	{
		if (isTeleport)
		{
			CL_TeleportThing(mo, update.pos.x, update.pos.y, update.pos.z);
		}
		else
		{
			CL_MoveThing(mo, update.pos.x, update.pos.y, update.pos.z);
		}
		if ((flags & baseline_t::POSZ) && (mo->flags2 & MF2_FLOATBOB))
			mo->special1 = mo->z - mo->floorz;
		mo->angle = update.angle;
		mo->momx = update.mom.x;
		mo->momy = update.mom.y;
		mo->momz = update.mom.z;
	}

	mo->rndindex  = update.rndindex;
	mo->movedir   = update.movedir;
	mo->movecount = update.movecount;
	mo->threshold = msg->threshold();

	AActor* target = P_FindThingById(update.targetid);
	if (target)
		mo->target = target->ptr();
	else
		mo->target = AActor::AActorPtr();

	AActor* tracer = P_FindThingById(update.tracerid);
	if (tracer)
		mo->tracer = tracer->ptr();
	else
		mo->tracer = AActor::AActorPtr();
}

void CL_TeleportMobj(const odaproto::svc::TeleportMobj* msg)
{
	if (AActor* mo = P_FindThingById(msg->update().actor().netid()))
	{
		CL_UpdateMobj(& msg->update(), mo, true);
	}
}

//
// CL_SpawnPlayer
//
void CL_SpawnPlayer(const odaproto::svc::SpawnPlayer* msg)
{
	const size_t playernum = msg->pid();
	const size_t netid = msg->actor().netid();
	player_t& p = CL_FindPlayer(playernum);

	const angle_t angle = msg->actor().angle();
	const fixed_t x = msg->actor().pos().x();
	const fixed_t y = msg->actor().pos().y();
	const fixed_t z = msg->actor().pos().z();

	P_ClearId(netid);

	// First, disassociate the corpse or the temporary placeholder mobj.
	if (p.mo)
	{
		p.mo->player = nullptr;
		p.mo->health = 0;

		// Don't leave a stale placeholder mobj hanging around forever, if that's what it is!
		if (p.mo->oflags & MFO_ISAWAITINGSPAWN)
		{
			p.mo->Destroy();
		}
	}

	// The server decides whether this spawn keeps the loadout.
	if (msg->keepweapons())
		KeepWeaponsManager::getInstance().setLoadout(p.id, p);

	G_PlayerReborn(p);

	AActor* mobj = new AActor(x, y, z, MT_PLAYER);

	mobj->momx = mobj->momy = mobj->momz = 0;

	mobj->updatedDuringServerTic = ThisMessageServerTic();
	mobj->updatedDuringLocalTic  = gametic;
	mobj->credibility.Lionize();

	// set color translations for player sprites
	mobj->translation = translationref_t(translationtables + 256 * playernum, playernum);
	mobj->angle = angle;
	mobj->pitch = 0;
	mobj->player = &p;
	mobj->health = p.health;
	P_SetThingId(mobj, netid);

	SpreeManager::getInstance().erasePoints(p.id);
	MultiKillManager::getInstance().eraseMultiKills(p.id);

	p.mo = p.camera = mobj->ptr();
	p.fov = 90.0f;
	p.playerstate = PST_LIVE;
	p.refire = 0;
	p.damagecount = 0;
	p.bonuscount = 0;
	p.extralight = 0;
	p.fixedcolormap = 0;

	p.xviewshift = 0;
	p.viewheight = VIEWHEIGHT;

	p.attacker = AActor::AActorPtr();
	p.viewz = z + VIEWHEIGHT;

	// spawn a teleport fog
	// tfog = new AActor (x, y, z + gameinfo.telefogHeight, MT_TFOG);

	// setup gun psprite
	P_SetupPsprites(p);

	// give all cards in death match mode
	if (!G_IsCoopGame())
	{
		for (size_t i = 0; i < NUMCARDS; i++)
			p.cards[i] = true;
	}
	else if (sv_sharekeys)
	{
		const uint32_t cards = msg->cards();
		UnpackBoolArray(p.cards, cards);
	}

	if (p.id == cmdstate.GetConsolePlayerId())
	{
		// denis - if this concerns the local player, restart the status bar
		ST_Start();

		// flash taskbar icon
		IWindow* window = I_GetWindow();
		window->flashWindow();

		// [SL] 2012-04-23 - Clear predicted sectors
		movingsectors.clear();

		CL_ResetWorldPrediction();

		// Rollback history from time-of-respawn to now is full of the dead state.
		// Instead of doing complex rollbacks, just wipe history and start fresh.
		// Any intervening updates to important state will come in subsequent
		// reliable, well-ordered messages.
		rollerState.Clear();
		for (int32_t tic = ThisMessageClientTic(); tic <= gametic; ++tic)
		{
			rollerState.Record(tic, p);
		}

		if (not netdemo.isPlaying() && not consoleplayer().spectator)
		{
			cmdstate.ResetDisplayPlayer();
			CL_CheckDisplayPlayer();
		}
	}

	if (p.id == displayplayer().id)
	{
		// [SL] 2012-03-08 - Resync with the server's incoming tic since we don't care
		// about players/sectors jumping to new positions when the displayplayer spawns
		CL_ResyncWorldIndex();
		OInterpolation::getInstance().resetBobInterpolation();
	}

	if (level.behavior && !p.spectator && p.playerstate == PST_LIVE)
	{
		if (p.deathcount)
			::level.behavior->StartTypedScripts(SCRIPT_Respawn, p.mo);
		else
			::level.behavior->StartTypedScripts(SCRIPT_Enter, p.mo);
	}

	const int snaptime = ThisMessageServerTic();
	PlayerSnapshot newsnap(snaptime, p, ::lastEchoedClientTic);
	newsnap.setAuthoritative(true);
	newsnap.setContinuous(false);
	p.snapshots.clearSnapshots();
	p.snapshots.addSnapshot(newsnap);
}

//
// CL_DamagePlayer
//
void CL_DamagePlayer(const odaproto::svc::DamagePlayer* msg)
{
	const uint32_t  netid        = msg->netid();
	const uint32_t  attackerid   = msg->inflictorid();
	const int       healthDamage = msg->health_damage();
	//const int armorDamage = msg->armor_damage(); // unused for now...
	const int       health       = msg->player_health();
	const int       armorpoints  = msg->player_armorpoints();
	const int       oldTic       = ThisMessageClientTic();

	const AActor* actor    = P_FindThingById(netid);
	const AActor* attacker = P_FindThingById(attackerid);

	if (!actor || !actor->player)
		return;

	player_t& player = *actor->player;

	if (attacker != NULL)
		player.attacker = attacker->ptr();

	if (player.id == cmdstate.GetConsolePlayerId())
	{
		rollerState.ResolveHealth      (oldTic, health,      player);
		rollerState.ResolveArmorpoints (oldTic, armorpoints, player);
	}
	else
	{
		player.health = std::min(player.health, health);
		player.armorpoints = std::min(player.armorpoints, armorpoints);
		player.mo->health = player.health;

		if (player.health < 0)
		{
			if (player.cheats & CF_BUDDHA)
			{
				player.health = 1;
				player.mo->health = 1;
			}
			else
				player.health = 0;
		}

		player.armorpoints = std::max(player.armorpoints, 0);
	}

	if (player.armorpoints == 0)
		player.armortype = 0;

	if (healthDamage > 0)
	{
		player.damagecount += healthDamage;

		if (player.damagecount > 100)
			player.damagecount = 100;

		if (player.mo->info->painstate)
			P_SetMobjState(player.mo, player.mo->info->painstate);
	}
}

//
// CL_KillMobj
//
void CL_KillMobj(const odaproto::svc::KillMobj* msg)
{
	const uint32_t srcid    = msg->source_netid();
	const uint32_t tgtid    = msg->target_netid();
	const uint32_t infid    = msg->inflictor_netid();
	const int      health   = msg->health();
	const bool     joinkill = msg->joinkill();
	const int      lives    = msg->lives();

	AActor* source = P_FindThingById(srcid);
	AActor* target = P_FindThingById(tgtid);
	AActor* inflictor = P_FindThingById(infid);

	if (!target)
		return;

	// This used to be bundled with a svc_movemobj and svc_mobjspeedangle,
	// so emulate them here.
	target->rndindex = msg->target_rndindex();

	if (target->player)
	{
		// [SL] 2013-07-21 - Save the position information to a snapshot
		const int snaptime = ThisMessageServerTic();
		PlayerSnapshot newsnap(snaptime);
		newsnap.setAuthoritative(true);

		newsnap.setPlayerTic(target->player->tic);
		newsnap.setClientTic(::lastEchoedClientTic);

		newsnap.setX(msg->target_pos().x());
		newsnap.setY(msg->target_pos().y());
		newsnap.setZ(msg->target_pos().z());
		newsnap.setAngle(msg->target_angle());
		newsnap.setMomX(msg->target_mom().x());
		newsnap.setMomY(msg->target_mom().y());
		newsnap.setMomZ(msg->target_mom().z());

		target->player->snapshots.addSnapshot(newsnap);
	}
	else
	{
		target->x = msg->target_pos().x();
		target->y = msg->target_pos().y();
		target->z = msg->target_pos().z();
		target->angle = msg->target_angle();
		target->momx = msg->target_mom().x();
		target->momy = msg->target_mom().y();
		target->momz = msg->target_mom().z();

		target->updatedDuringServerTic = ThisMessageServerTic();
		target->updatedDuringLocalTic = gametic;
	}

	target->health = health;

	if (!serverside && target->flags & MF_COUNTKILL)
		level.killed_monsters++;

	if (target->player == &consoleplayer())
	{
		ClientReplay::getInstance().reset();
		for (size_t i = 0; i < MAXSAVETICS; i++)
			localcmds[i].Clear();
	}

	if (target->player && lives >= 0)
		target->player->lives = lives;

	P_KillMobj(source, target, inflictor, joinkill, MOD_NONE);

	freecam_t* freecam = freecam_t::getfreecam(firstcam_id);

	if (freecam
		and freecam->mo
		and not netdemo.isInPlayback()
		and target->player == &consoleplayer()
		and DeathSpotManager::getInstance().hasDeathSpot(cmdstate.GetConsolePlayerId()))
	{
		const DeathSpot_s spot = DeathSpotManager::getInstance().getDeathSpot(cmdstate.GetConsolePlayerId());
		CL_TeleportThing(freecam->mo, spot.x, spot.y, spot.z);
		freecam->mo->angle = spot.angle;
		freecam->mo->pitch = 0;
		// set to starting viewz once we get floorz
		freecam->mo->z = freecam->mo->floorz + (VIEWHEIGHT - freecam->mo->height);
		freecam->mo->viewz = freecam->mo->z + freecam->mo->height;
		freecam->cmd.clear();
		freecam->mo->momx = freecam->mo->momy = freecam->mo->momz = 0;
		freecam->dontInterpolateThisTic();
	}
}

//
// CL_RaiseMobj
//
void CL_RaiseMobj(const odaproto::svc::RaiseMobj* msg)
{
	uint32_t srcid = msg->source_netid();
	uint32_t cpsid = msg->corpse().netid();

	AActor* source = P_FindThingById(srcid);
	AActor* corpsehit = P_FindThingById(cpsid);

	if (!corpsehit)
		return;

	corpsehit->x = msg->corpse().pos().x();
	corpsehit->y = msg->corpse().pos().y();
	corpsehit->z = msg->corpse().pos().z();
	corpsehit->angle = msg->corpse().angle();
	corpsehit->momx = msg->corpse().mom().x();
	corpsehit->momy = msg->corpse().mom().y();
	corpsehit->momz = msg->corpse().mom().z();

	corpsehit->updatedDuringServerTic = ThisMessageServerTic();
	corpsehit->updatedDuringLocalTic  = gametic;

	mobjinfo_t* info = corpsehit->info;

	P_SetMobjState(corpsehit, info->raisestate);

	// [Nes] - Classic demo compatability: Ghost monster bug.
	if (co_novileghosts)
	{
		corpsehit->height = P_ThingInfoHeight(info); // [RH] Use real mobj height
		corpsehit->radius = info->radius;            // [RH] Use real radius
	}
	else
	{
		corpsehit->height <<= 2;
	}

	corpsehit->flags = info->flags;

	const auto msgflags = OFlags<mobjflag_t>::unsafe_from_int(msg->corpse().flags());

	if (msgflags & MF_FRIEND)
	{
		corpsehit->flags |= MF_FRIEND;
		corpsehit->friend_playerid = msg->corpse().friend_playerid();
		corpsehit->friend_teamid = static_cast<team_t>(msg->corpse().friend_teamid());
	}

	corpsehit->health = info->spawnhealth;
	corpsehit->target = AActor::AActorPtr();
	corpsehit->UpdateActorLists();

	if (corpsehit->flags & MF_FRIEND)
		P_FriendlyEffects(corpsehit);
}

//
// CL_UpdateSector
// Updates floorheight and ceilingheight of a sector.
//
void CL_UpdateSector(const odaproto::svc::UpdateSector* msg)
{
	int sectornum = msg->sectornum();
	fixed_t floorheight = msg->sector().floor_height();
	fixed_t ceilingheight = msg->sector().ceiling_height();
	int floorpic = msg->sector().floorpic();
	int ceilingpic = msg->sector().ceilingpic();
	int special = msg->sector().special();

	if (!::sectors || sectornum < 0 || sectornum >= ::numsectors)
		return;

	sector_t* sector = &::sectors[sectornum];
	P_SetCeilingHeight(sector, ceilingheight);
	P_SetFloorHeight(sector, floorheight);

	if (floorpic >= ::numflats)
		floorpic = ::numflats;

	sector->floorpic = floorpic;

	if (ceilingpic >= ::numflats)
		ceilingpic = ::numflats;

	sector->ceilingpic = ceilingpic;
	sector->special = special;
	sector->moveable = true;

	P_ChangeSector(sector, false);

	SectorSnapshot snap(ThisMessageServerTic(), sector);
	snap.setAuthoritative(true);
	sector_snaps[sectornum].addSnapshot(snap);
}

//
// CL_Print
//
void CL_Print(const odaproto::svc::Print* msg)
{
	const auto level = static_cast<printlevel_t>(msg->level());
	const std::string& str = msg->message();

	// Disallow getting NORCON messages
	if (level == PRINT_NORCON)
		return;

	// TODO : Clientchat moved, remove that but PRINT_SERVERCHAT
	if (level == PRINT_CHAT)
		PrintFmt(level, "{:c}*{}", TEXTCOLOR_ESCAPE, str);
	else if (level == PRINT_TEAMCHAT)
		PrintFmt(level, "{:c}!{}", TEXTCOLOR_ESCAPE, str);
	else if (level == PRINT_SERVERCHAT)
		PrintFmt(level, "{:s}{}", TEXTCOLOR_YELLOW, str);
	else
		PrintFmt(level, "{}", str);

	if (show_messages)
	{
		if (level == PRINT_CHAT || level == PRINT_SERVERCHAT)
			S_Sound(CHAN_INTERFACE, gameinfo.chatSound.data(), 1, ATTN_NONE);
		else if (level == PRINT_TEAMCHAT)
			S_Sound(CHAN_INTERFACE, "misc/teamchat", 1, ATTN_NONE);
	}
}

/**
 * @brief Updates less-vital members of a player struct.
 */
void CL_PlayerMembers(const odaproto::svc::PlayerMembers* msg)
{
	player_t& p = CL_FindPlayer(msg->pid());
	byte flags = msg->flags();

	if (flags & SVC_PM_SPECTATOR)
	{
		CL_SpectatePlayer(p, msg->spectator());
	}

	if (flags & SVC_PM_READY)
	{
		p.ready = msg->ready();
	}

	if (flags & SVC_PM_LIVES)
	{
		p.lives = msg->lives();
	}

	if (flags & SVC_PM_DAMAGE)
	{
		p.monsterdmgcount = msg->monsterdmgcount();
	}

	if (flags & SVC_PM_SCORE)
	{
		p.roundwins = msg->roundwins();
		p.points = msg->points();
		p.fragcount = msg->fragcount();
		p.deathcount = msg->deathcount();
		p.killcount = msg->killcount();
		p.secretcount = msg->secretcount();
		p.totalpoints = msg->totalpoints();
		p.totaldeaths = msg->totaldeaths();
	}

	if (flags & SVC_PM_CHEATS)
	{
		if (!p.spectator)
			p.cheats = msg->cheats();
	}

	// Our own weapon is driven by prediction and the rollback state, so this is only
	// here to tell us what everyone else is holding.
	if ((flags & SVC_PM_WEAPON) and p.id != cmdstate.GetConsolePlayerId())
	{
		const int32_t ready = msg->readyweapon();
		const int32_t pending = msg->pendingweapon();

		if (ready >= 0 && ready < NUMWEAPONS && p.readyweapon != ready)
		{
			p.readyweapon = static_cast<weapontype_t>(ready);
			p.pendingweapon = wp_nochange;
			P_BringUpWeapon(p);
		}

		if (pending >= 0 && pending < NUMWEAPONS)
			p.pendingweapon = static_cast<weapontype_t>(pending);
	}
}

//
// [deathz0r] Receive team frags/captures
//
void CL_TeamMembers(const odaproto::svc::TeamMembers* msg)
{
	team_t team = static_cast<team_t>(msg->team());
	int points = msg->points();
	int roundWins = msg->roundwins();

	// Ensure our team is valid.
	TeamInfo* info = GetTeamInfo(team);
	if (info->Team >= NUMTEAMS)
		return;

	info->Points = points;
	info->RoundWins = roundWins;
}

void CL_ActivateLine(const odaproto::svc::ActivateLine* msg)
{
	int linenum = msg->linenum();
	AActor* mo = P_FindThingById(msg->activator_netid());
	byte side = msg->side();
	LineActivationType activationType =
	    static_cast<LineActivationType>(msg->activation_type());
	const bool bossaction = msg->bossaction();

	if (!::lines || linenum >= ::numlines || linenum < 0)
		return;

	ActivateLine(mo, &::lines[linenum], side, activationType, bossaction);
}

//
// Sector movers
//

void CL_MovingSectorElevator(const odaproto::svc::MovingSectorElevator* msg)
{
	int sectornum = msg->sector();

	if (!::sectors || sectornum < 0 || sectornum >= ::numsectors)
		return;

	const int serverTic = ThisMessageServerTic();
	SectorSnapshot snap(serverTic);

	// Elevators
	snap.setCeilingHeight       (msg->ceiling_height());
	snap.setCeilingMoverType    (SEC_ELEVATOR);
	snap.setCeilingType         (static_cast<DElevator::EElevator>(msg->ceil_type()));
	snap.setCeilingStatus       (msg->ceil_status());
	snap.setCeilingDirection    (msg->ceil_dir());
	snap.setCeilingDestination  (msg->ceil_dest());
	snap.setCeilingSpeed        (msg->ceil_speed());

	snap.setFloorMoverType  (SEC_ELEVATOR);
	snap.setFloorHeight     (msg->floor_height());
	snap.setFloorDestination(msg->floor_dest());

	// The following floor attributes simply match the ceiling's.
	snap.setFloorType       (snap.getCeilingType());
	snap.setFloorStatus     (snap.getCeilingStatus());
	snap.setFloorDirection  (snap.getCeilingDirection());
	snap.setFloorSpeed      (snap.getCeilingSpeed());

	snap.setSector(&::sectors[sectornum]);

	snap.setAuthoritative(true);
	sector_snaps[sectornum].addSnapshot(snap);
}

void CL_MovingSectorPillar(const odaproto::svc::MovingSectorPillar* msg)
{
	int sectornum = msg->sector();

	if (!::sectors || sectornum < 0 || sectornum >= ::numsectors)
		return;

	const int serverTic = ThisMessageServerTic();
	SectorSnapshot snap(serverTic);

		// Pillars
	snap.setCeilingHeight       (msg->ceiling_height());
	snap.setCeilingMoverType    (SEC_PILLAR);
	snap.setCeilingType         (static_cast<DPillar::EPillar>(msg->ceil_type()));
	snap.setCeilingStatus       (msg->ceil_status());
	snap.setCeilingSpeed        (msg->ceil_speed());
	snap.setCeilingDestination  (msg->ceil_dest());
	snap.setCeilingCrush        (msg->ceil_crush());

	snap.setFloorHeight     (msg->floor_height());
	snap.setFloorMoverType  (SEC_PILLAR);
	snap.setFloorSpeed      (msg->floor_speed());
	snap.setFloorDestination(msg->floor_dest());

	// The following floor attributes simply match the ceiling's.
	snap.setFloorType   (snap.getCeilingType());
	snap.setFloorStatus (snap.getCeilingStatus());
	snap.setFloorCrush  (snap.getCeilingCrush());

	snap.setSector(&::sectors[sectornum]);

	snap.setAuthoritative(true);
	sector_snaps[sectornum].addSnapshot(snap);
}

void CL_MovingSectorCeiling(const odaproto::svc::MovingSectorCeiling* msg)
{
	int sectornum = msg->sector();

	if (!::sectors || sectornum < 0 || sectornum >= ::numsectors)
		return;

	const int serverTic = ThisMessageServerTic();
	SectorSnapshot snap(serverTic);

	// Ceilings / Crushers
	snap.setCeilingHeight       (msg->ceiling_height());
	snap.setCeilingMoverType    (SEC_CEILING);
	snap.setCeilingType         (msg->ceil_type());
	snap.setCeilingLow          (msg->ceil_low());
	snap.setCeilingHigh         (msg->ceil_high());
	snap.setCeilingSpeed        (msg->ceil_speed());
	snap.setCrusherSpeed1       (msg->crusher_speed_1());
	snap.setCrusherSpeed2       (msg->crusher_speed_2());
	snap.setCeilingCrush        (msg->ceil_crush());
	snap.setSilent              (msg->silent());
	snap.setCeilingDirection    (msg->ceil_dir());
	snap.setCeilingTexture      (msg->ceil_tex());
	snap.setCeilingSpecial      (msg->ceil_new_special());
	snap.setCeilingTag          (msg->ceil_tag());
	snap.setCeilingOldDirection (msg->ceil_old_dir());

	snap.setSector(&::sectors[sectornum]);

	snap.setAuthoritative(true);
	sector_snaps[sectornum].addSnapshot(snap);
}

void CL_MovingSectorDoor(const odaproto::svc::MovingSectorDoor* msg)
{
	int sectornum = msg->sector();

	if (!::sectors || sectornum < 0 || sectornum >= ::numsectors)
		return;

	const int serverTic = ThisMessageServerTic();
	SectorSnapshot snap(serverTic);

	// Doors
	snap.setCeilingHeight   (msg->ceiling_height());
	snap.setCeilingMoverType(SEC_DOOR);
	snap.setCeilingType     (static_cast<DDoor::EVlDoor>(msg->ceil_type()));
	snap.setCeilingHigh     (msg->ceil_height());
	snap.setCeilingSpeed    (msg->ceil_speed());
	snap.setCeilingWait     (msg->ceil_wait());
	snap.setCeilingCounter  (msg->ceil_counter());
	snap.setCeilingStatus   (msg->ceil_status());

	int LineIndex = msg->ceil_line();

	// If the moving sector's line is -1, it is likely a type 666 door
	if (!lines || LineIndex >= numlines || LineIndex < 0)
		snap.setCeilingLine(NULL);
	else
		snap.setCeilingLine(&lines[LineIndex]);

	snap.setSector(&::sectors[sectornum]);

	snap.setAuthoritative(true);
	sector_snaps[sectornum].addSnapshot(snap);
}

void CL_MovingSectorFloor(const odaproto::svc::MovingSectorFloor* msg)
{
	int sectornum = msg->sector();

	if (!::sectors || sectornum < 0 || sectornum >= ::numsectors)
		return;

	const int serverTic = ThisMessageServerTic();
	SectorSnapshot snap(serverTic);

	// Floors/Stairbuilders
	snap.setFloorHeight     (msg->floor_height());
	snap.setFloorMoverType  (SEC_FLOOR);
	snap.setFloorType       (static_cast<DFloor::EFloor>(msg->floor_type()));
	snap.setFloorStatus     (msg->floor_status());
	snap.setFloorCrush      (msg->floor_crush());
	snap.setFloorDirection  (msg->floor_dir());
	snap.setFloorSpecial    (msg->floor_new_special());
	snap.setFloorTexture    (msg->floor_tex());
	snap.setFloorDestination(msg->floor_dest());
	snap.setFloorSpeed      (msg->floor_speed());
	snap.setResetCounter    (msg->reset_counter());
	snap.setOrgHeight       (msg->orig_height());
	snap.setDelay           (msg->delay());
	snap.setPauseTime       (msg->pause_time());
	snap.setStepTime        (msg->step_time());
	snap.setPerStepTime     (msg->per_step_time());
	snap.setFloorOffset     (msg->floor_offset());
	snap.setFloorChange     (msg->floor_change());

	int LineIndex = msg->floor_line();

	if (!lines || LineIndex >= numlines || LineIndex < 0)
		snap.setFloorLine(NULL);
	else
		snap.setFloorLine(&lines[LineIndex]);

	snap.setSector(&::sectors[sectornum]);

	snap.setAuthoritative(true);
	sector_snaps[sectornum].addSnapshot(snap);
}

void CL_MovingSectorPlat(const odaproto::svc::MovingSectorPlat* msg)
{
	int sectornum = msg->sector();

	if (!::sectors || sectornum < 0 || sectornum >= ::numsectors)
		return;

	const int serverTic = ThisMessageServerTic();
	SectorSnapshot snap(serverTic);

	// Platforms/Lifts
	snap.setFloorHeight     (msg->floor_height());
	snap.setFloorMoverType  (SEC_PLAT);
	snap.setFloorSpeed      (msg->floor_speed());
	snap.setFloorLow        (msg->floor_low());
	snap.setFloorHigh       (msg->floor_high());
	snap.setFloorWait       (msg->floor_wait());
	snap.setFloorCounter    (msg->floor_counter());
	snap.setFloorStatus     (msg->floor_status());
	snap.setOldFloorStatus  (msg->floor_old_status());
	snap.setFloorCrush      (msg->floor_crush());
	snap.setFloorTag        (msg->floor_tag());
	snap.setFloorType       (msg->floor_type());
	snap.setFloorOffset     (msg->floor_offset());
	snap.setFloorLip        (msg->floor_lip());

	snap.setSector(&::sectors[sectornum]);

	snap.setAuthoritative(true);
	sector_snaps[sectornum].addSnapshot(snap);
}

//
// CL_Sound
//
void CL_PlaySound(const odaproto::svc::PlaySound* msg)
{
	int channel = msg->channel();
	int sfx_id = msg->sfxid();
	float volume = msg->volume();
	int attenuation = msg->attenuation();

	switch (msg->source_case())
	{
	case odaproto::svc::PlaySound::SOURCE_NOT_SET:
		S_SoundID(channel, sfx_id, volume, attenuation);
		return;
	case odaproto::svc::PlaySound::kNetid: {
		// play at thing location
		AActor* mo = P_FindThingById(msg->netid());
		if (!mo)
			return;

		S_SoundID(mo, channel, sfx_id, volume, attenuation);
		return;
	}
	case odaproto::svc::PlaySound::kPos: {
		// play at approximate thing location
		S_SoundID(msg->pos().x(), msg->pos().y(), channel, sfx_id, volume, attenuation);
		return;
	}
	}
}

void CL_Reconnect( [[ maybe_unused ]] const odaproto::svc::Reconnect* msg)
{
	CL_Reconnect(NQ_SERVER_DROP);
}

void CL_ExitLevel( [[ maybe_unused ]] const odaproto::svc::ExitLevel* msg)
{
	gameaction = ga_completed;

	ClientReplay::getInstance().reset();

	if (netdemo.isRecording())
		netdemo.writeIntermission();
}

void CL_TouchSpecial(const odaproto::svc::TouchSpecial* msg)
{
	uint32_t id = msg->netid();
	AActor* mo = P_FindThingById(id);

	player_t& player = consoleplayer();
	if (not player.mo)
		return;

	if (!mo)
	{
		// Record this item into the replay engine for future replaying
		ClientReplay::getInstance().recordReplayItem(::last_svgametic, id);
		return;
	}

	// Do a switcheroo of the new state for the historical state at the time of the pickup
	// so that we can run the actual P_GiveSpecial function and let it produce the result
	// of the pickup *at that old point in time*.  With that result in hand, we undo the
	// switcheroo and resolve the potentially-modified history.

	const int oldTic = ThisMessageClientTic();
	auto optionalHistory = rollerState.GetStateAtTic(oldTic);
	const PlayerItemDataType currentClientSideState {player};

	if (optionalHistory)
	{
		optionalHistory->get().ToPlayer(player);
	}

	const ItemEquipVal giveResult = P_GiveSpecial(player, *mo);
	if (giveResult == IEV_EquipRemove)
	{
		mo->Destroy();
	}

	if (optionalHistory)
	{
		const PlayerItemDataType modifiedHistory {player};

		currentClientSideState.ToPlayer(player);

		rollerState.Resolve(oldTic, modifiedHistory, player);
	}
}

// ---------------------------------------------------------------------------------------------------------
//	CL_ForceSetTeam
//	Allows server to force set a players team setting
// ---------------------------------------------------------------------------------------------------------

void CL_ForceTeam(const odaproto::svc::ForceTeam* msg)
{
	team_t t = static_cast<team_t>(msg->team());

	if (t < NUMTEAMS || t == TEAM_NONE)
	{
		consoleplayer().userinfo.team = t;
	}

	// Setting the cl_team will send a playerinfo packet back to the server.
	// Unfortunately, this is unavoidable until we rework the team system.
	cl_team.Set(GetTeamInfo(consoleplayer().userinfo.team)->ColorStringUpper.c_str());
}

//
// CL_Switch
// denis - switch state and timing
// Note: this will also be called for doors
void CL_Switch(const odaproto::svc::Switch* msg)
{
	int l = msg->linenum();
	byte switchactive = msg->switch_active();
	unsigned int special = msg->special();
	unsigned int state = msg->state(); // DActiveButton::EWhere
	short texture = msg->button_texture();
	unsigned int time = msg->timer();

	if (!::lines || l < 0 || l >= ::numlines || state >= 3)
		return;

	// denis - fixme - security

	// P_ChangeSwitchTexture toggles, so the presser has to skip the server's
	// copy of its own change.
	if (not P_SetButtonInfo(&lines[l], state, time) and switchactive and
	    not lines[l].switchactive)
	{
		// only playsound if we've received the full update from
		// the server (not setting up the map from the server)
		bool repeat;

		if (map_format.getZDoom())
			repeat = lines[l].flags & ML_REPEATSPECIAL;
		else
			repeat = P_IsSpecialBoomRepeatable(lines[l].special);

		P_ChangeSwitchTexture(&lines[l], repeat, hasReceivedFullUpdate);
	}

	// Only accept texture change from server while receiving the full update
	// - this is to fix warmup switch desyncs
	if (!hasReceivedFullUpdate && texture)
	{
		P_SetButtonTexture(&lines[l], texture);
	}
	lines[l].special = special;
}

/**
 * Handle the svc_say server message, which contains a message from another
 * client with a player id attached to it.
 */
void CL_Say(const odaproto::svc::Say* msg)
{
	byte message_visibility = msg->visibility();
	byte player_id = msg->pid();
	const char* message = msg->message().c_str();

	bool filtermessage = false;

	player_t& player = idplayer(player_id);

	if (not validplayer(player))
		return;

	if (player.isExplicitlyMuted)
		return;

	bool spectator = player.spectator || player.playerstate == PST_DOWNLOAD;

	if (consoleplayer().id != player.id)
	{
		if (spectator && mute_spectators)
			filtermessage = true;

		if (mute_enemies && !spectator &&
		    (G_IsFFAGame() ||
		     (G_IsTeamGame() && player.userinfo.team != consoleplayer().userinfo.team)))
			filtermessage = true;
	}

	const std::string& name = player.userinfo.netname;
	printlevel_t publicmsg = filtermessage ? PRINT_FILTERCHAT : PRINT_CHAT;
	printlevel_t publicteammsg = filtermessage ? PRINT_FILTERCHAT : PRINT_TEAMCHAT;

	if (message_visibility == 0)
	{
		if (strnicmp(message, "/me ", 4) == 0)
			PrintFmt(publicmsg, "* {} {}\n", name, &message[4]);
		else
			PrintFmt(publicmsg, "{}: {}\n", name, message);

		if (show_messages && !filtermessage)
		{
			if (cl_chatsounds == 1)
				S_Sound(CHAN_INTERFACE, gameinfo.chatSound.data(), 1, ATTN_NONE);
		}
	}
	else if (message_visibility == 1)
	{
		if (strnicmp(message, "/me ", 4) == 0)
			PrintFmt(publicteammsg, "* {} {}\n", name, &message[4]);
		else
			PrintFmt(publicteammsg, "{}: {}\n", name, message);

		if (show_messages && cl_chatsounds && !filtermessage)
			S_Sound(CHAN_INTERFACE, "misc/teamchat", 1, ATTN_NONE);
	}
}

void CL_CTFRefresh(const odaproto::svc::CTFRefresh* msg)
{
	P_CaptureLeadState();

	// clear player flags client may have imagined
	for (auto& player : players)
	{
		for (size_t i = 0; i < NUMTEAMS; i++)
		{
			player.flags[i] = false;
		}
	}

	for (size_t i = 0; i < NUMTEAMS; i++)
	{
		team_t team = static_cast<team_t>(i);
		TeamInfo* teamInfo = GetTeamInfo(team);

		if (i < static_cast<size_t>(msg->team_info_size()))
		{
			const odaproto::svc::CTFRefresh_TeamInfo& info = msg->team_info().Get(i);

			flag_state_t state = static_cast<flag_state_t>(info.flag_state());
			if (state < flag_home || state >= NUMFLAGSTATES)
			{
				continue;
			}

			teamInfo->Points = info.points();
			teamInfo->FlagData.flagger = 0;
			teamInfo->FlagData.state = state;

			if (teamInfo->FlagData.state == flag_carried)
			{
				player_t& player = idplayer(info.flag_flagger());
				if (validplayer(player))
				{
					CTF_CarryFlag(player, team);
				}
			}
		}
	}

	// Check for lead change announcements
	P_CheckLeadChangeAnnouncement();
}

void CL_CTFEvent(const odaproto::svc::CTFEvent* msg)
{
	// Range checking on events.
	if (msg->event() <= SCORE_REFRESH || msg->event() >= NUM_CTF_SCORE)
	{
		return;
	}
	if (msg->target_team() < 0 || msg->target_team() > TEAM_NONE ||
	    msg->target_team() == NUMTEAMS)
	{
		return;
	}
	if (msg->player_team() < 0 || msg->player_team() > TEAM_NONE ||
	    msg->player_team() == NUMTEAMS)
	{
		return;
	}

	// Convert our data to proper types.
	flag_score_t event = static_cast<flag_score_t>(msg->event());
	team_t target_team = static_cast<team_t>(msg->target_team());
	player_t& player = idplayer(msg->player_id());
	team_t player_team = static_cast<team_t>(msg->player_team());
	TeamInfo* target_teaminfo = GetTeamInfo(target_team);

	// If our player is valid, assign passed points to them.
	if (validplayer(player))
	{
		if (G_IsRoundsGame())
		{
			player.totalpoints = msg->player_totalpoints();
		}
		else
		{
			player.points = msg->player_points();
		}
	}

	switch (event)
	{
	default:
	case SCORE_NONE:
	case SCORE_REFRESH:
	case SCORE_KILL:
	case SCORE_BETRAYAL:
	case SCORE_CARRIERKILL:
		break;

	case SCORE_GRAB:
	case SCORE_FIRSTGRAB:
	case SCORE_MANUALRETURN:
		if (validplayer(player))
		{
			CTF_CarryFlag(player, target_team);
			if (player.id == displayplayer().id)
				player.bonuscount = BONUSADD;
		}
		break;

	case SCORE_CAPTURE:
		if (validplayer(player))
		{
			player.flags[target_team] = 0;
		}

		target_teaminfo->FlagData.flagger = 0;
		target_teaminfo->FlagData.state = flag_home;
		if (target_teaminfo->FlagData.actor)
			target_teaminfo->FlagData.actor->Destroy();
		break;

	case SCORE_RETURN:
		if (validplayer(player))
		{
			player.flags[target_team] = 0;
		}

		target_teaminfo->FlagData.flagger = 0;
		target_teaminfo->FlagData.state = flag_home;
		if (target_teaminfo->FlagData.actor)
			target_teaminfo->FlagData.actor->Destroy();
		break;

	case SCORE_DROP:
		if (validplayer(player))
		{
			player.flags[target_team] = 0;
		}

		target_teaminfo->FlagData.flagger = 0;
		target_teaminfo->FlagData.state = flag_dropped;
		if (target_teaminfo->FlagData.actor)
			target_teaminfo->FlagData.actor->Destroy();
		break;
	}

	// [AM] Play CTF sound, moved from server.
	CTF_Sound(target_team, player_team, event);

	// [AM] Show CTF message.
	CTF_Message(target_team, player_team, event);
}

//
// CL_SecretEvent
// Client interpretation of a secret found by another player
//
void CL_SecretEvent(const odaproto::svc::SecretEvent* msg)
{
	player_t& player = idplayer(msg->pid());
	int sectornum = static_cast<int>(msg->sectornum());
	//short special = msg->sector().special();

	if (!::sectors || sectornum >= numsectors)
		return;

	sector_t* sector = &::sectors[sectornum];
	sector->flags &= ~SECF_SECRET;
	sector->secretsector = false;

	if (!map_format.getZDoom())
		if (sector->special < 32)
			sector->special = 0;

	// Don't show other secrets if requested
	if (!::hud_revealsecrets || ::hud_revealsecrets > 2)
		return;

	PrintFmt("{}{} {}found a secret!\n", TEXTCOLOR_YELLOW,
	                player.userinfo.netname, TEXTCOLOR_NORMAL);

	if (::hud_revealsecrets == 1)
		S_Sound(CHAN_INTERFACE, "misc/secret", 1, ATTN_NONE);
}

void CL_ServerSettings(const odaproto::svc::ServerSettings* msg)
{
	const std::string& CvarKey = msg->key();
	const std::string& CvarValue = msg->value();

	cvar_t* var = cvar_t::FindCVar(CvarKey);

	// GhostlyDeath <June 19, 2008> -- Read CVAR or dump it
	if (var)
	{
		if (var->flags() & CVAR_SERVERINFO)
			var->Set(CvarValue);
	}
	else
	{
		// [Russell] - create a new "temporary" cvar, CVAR_AUTO marks it
		// for cleanup on program termination
		// [AM] We have no way of telling of cvars are CVAR_NOENABLEDISABLE,
		//      so let's set it on all cvars.
		var = new cvar_t(CvarKey.c_str(), NULL, "", CVARTYPE_NONE,
		                 CVAR_SERVERINFO | CVAR_AUTO | CVAR_UNSETTABLE |
		                     CVAR_NOENABLEDISABLE);
		var->Set(CvarValue);
	}

	// Nes - update the skies in case sv_freelook is changed.
	R_InitSkyMap();
}

//
// CL_ConnectClient
//
void CL_ConnectClient(const odaproto::svc::ConnectClient* msg)
{
	player_t& player = idplayer(msg->pid());

	CL_CheckDisplayPlayer();

	if (!::cl_connectalert)
		return;

	// GhostlyDeath <August 1, 2008> -- Play connect sound
	if (&player == &consoleplayer())
		return;

	S_Sound(CHAN_INTERFACE, "misc/pljoin", 1, ATTN_NONE);
}

// Print a message in the middle of the screen
void CL_MidPrint(const odaproto::svc::MidPrint* msg)
{
	C_MidPrint(msg->message().c_str(), NULL, msg->time());
}

//
// CL_ServerGametic
// Announces that the server has advanced its gametic.  Please see the schema / protocol
// file for detailed notes.
//
void CL_ServerGametic(const odaproto::svc::ServerGametic* msg)
{
	::lastEchoedClientTic = msg->client_tic();

	CL_AdvanceWorldPredictionTic(ThisMessageServerTic());

	netgraph.addServerSideMetrics(msg->reliable_messages_in_flight(), msg->throttle());
}

//
// CL_UpdateIntTimeLeft
// Changes the value of level.inttimeleft
//
void CL_IntTimeLeft(const odaproto::svc::IntTimeLeft* msg)
{
	::level.inttimeleft = msg->timeleft(); // convert from seconds to tics
}

//
// CL_FullUpdateDone
//
// Takes care of any business that needs to be done once the client has a full
// view of the game world.
//
void CL_FullUpdateDone( [[ maybe_unused ]] const odaproto::svc::FullUpdateDone* msg)
{
	// Because a Full Update follows a server-side flush, which is ultimately triggered by
	// lengthy client operations such as wad or map load, or even something like dragging
	// the client window around, we want to make sure that we resume real-time operation
	// as soon as possible and not try to do a faster-than-realtime catch-up.  If we don't
	// do this, then we potentially run many extra tics faster-than-realtime and generate
	// so many extra player commands that the server backs up its own queue and it takes
	// several seconds for the server to actually process the command.
	D_DiscardElapsedTime();

	::hasReceivedFullUpdate = true;
	::isReceivingFullUpdate = false;
}

//
// CL_RailTrail
//
void CL_RailTrail(const odaproto::svc::RailTrail* msg)
{
	v3double_t start, end;

	start.x = FIXED2DOUBLE(msg->start().x());
	start.y = FIXED2DOUBLE(msg->start().y());
	start.z = FIXED2DOUBLE(msg->start().z());

	end.x = FIXED2DOUBLE(msg->end().x());
	end.y = FIXED2DOUBLE(msg->end().y());
	end.z = FIXED2DOUBLE(msg->end().z());

	P_DrawRailTrail(start, end);
}

void CL_PlayerState(const odaproto::svc::PlayerState* msg)
{
	byte id = msg->player().playerid();
	int health = msg->player().health();
	int armortype = msg->player().armortype();
	int armorpoints = msg->player().armorpoints();
	int lives = msg->player().lives();
	const int32_t readyweapon = msg->player().readyweapon();

	byte cardByte = msg->player().cards();
	std::bitset<6> cardBits(cardByte);

	int ammo[NUMAMMO];
	for (int i = 0; i < NUMAMMO; i++)
	{
		if (i < msg->player().ammo_size())
		{
			ammo[i] = msg->player().ammo().Get(i);
		}
		else
		{
			ammo[i] = 0;
		}
	}

	struct PspriteUpdate
	{
		statenum_t statenum   = S_NULL;
		fixed_t    sx         = 0;
		fixed_t    sy         = 0;
		bool       positioned = false;
	};

	std::array<PspriteUpdate, NUMPSPRITES> pspupdates;
	for (int i = 0; i < NUMPSPRITES; i++)
	{
		if (i < msg->player().psprites_size())
		{
			const odaproto::PspriteState& psprite = msg->player().psprites().Get(i);
			const int32_t state = psprite.statenum();
            if (!states.contains(state))
			{
				continue;
			}
			pspupdates[i].statenum = static_cast<statenum_t>(state);
			pspupdates[i].sx = psprite.sx();
			pspupdates[i].sy = psprite.sy();
			pspupdates[i].positioned = true;
		}
	}

	int powerups[NUMPOWERS];
	for (int i = 0; i < NUMPOWERS; i++)
	{
		if (i < msg->player().powers_size())
		{
			powerups[i] = msg->player().powers().Get(i);
		}
		else
		{
			powerups[i] = 0;
		}
	}

	uint32_t cheats = msg->player().cheats();

	player_t& player = idplayer(id);
	if (!validplayer(player) || !player.mo)
		return;

	player.health = player.mo->health = health;
	player.armortype = armortype;
	player.armorpoints = armorpoints;
	player.lives = lives;

	if (readyweapon >= 0 && readyweapon < NUMWEAPONS)
	{
		const auto weap = static_cast<weapontype_t>(readyweapon);

		player.readyweapon = weap;
		player.pendingweapon = wp_nochange;

		if (!player.weaponowned[weap])
			P_GiveWeapon(player, weap, false);
	}

	for (int i = 0; i < NUMCARDS; i++)
		player.cards[i] = cardBits[i];

	for (int i = 0; i < NUMAMMO; i++)
		player.ammo[i] = ammo[i];

	player.psprite_authority_tic = gametic;

	for (int i = 0; i < NUMPSPRITES; i++)
	{
		// S_LIGHTDONE wont be sent by server bc it has length of 0 tics, so reset like this
		if (i == ps_flash and pspupdates[ps_flash].statenum == S_NULL and player.psprites[ps_flash].statenum != S_NULL)
		{
			player.extralight = 0;
		}

		P_SetPsprite(player, i, pspupdates[i].statenum);

		if (pspupdates[i].positioned && player.psprites[i].statenum != S_NULL)
		{
			player.psprites[i].sx = pspupdates[i].sx;
			player.psprites[i].sy = pspupdates[i].sy;
		}
	}

	for (int i = 0; i < NUMPOWERS; i++)
		player.powers[i] = powerups[i];

	P_SetPlayerPowerupStatuses(player, powerups);

	if (!player.spectator)
		player.cheats = cheats;
}

/**
 * @brief Set local levelstate.
 */
void CL_LevelState(const odaproto::svc::LevelState* msg)
{
	// Set local levelstate.
	SerializedLevelState sls;
	sls.state = static_cast<LevelState::States>(msg->state());
	sls.countdown_done_time = msg->countdown_done_time();
	sls.ingame_start_time = msg->ingame_start_time();
	sls.round_number = msg->round_number();
	sls.last_wininfo_type = static_cast<WinInfo::WinType>(msg->last_wininfo_type());
	sls.last_wininfo_id = msg->last_wininfo_id();
	::levelstate.unserialize(sls);
}

void CL_ResetMap( [[ maybe_unused ]] const odaproto::svc::ResetMap* msg)
{
	ClientReplay::getInstance().reset();

	G_ClearRoundState();

	DeathSpotManager::getInstance().clearDeathSpots();
	KeepWeaponsManager::getInstance().clearLoadouts();

	// Destroy every actor with a netid that isn't a player.  We're going to
	// get the contents of the map with a full update later on anyway.
	AActor* mo;
	TThinkerIterator<AActor> iterator;
	while ((mo = iterator.Next()))
	{
		if (mo->netid && mo->type != MT_PLAYER)
		{
			mo->Destroy();
		}
	}

	// destroy all moving sector effects and sounds
	// Also restore original light levels
	// so light glowing looks normal
	for (int i = 0; i < numsectors; i++)
	{
		if (sectors[i].floordata)
		{
			S_StopSound(sectors[i].soundorg);
			sectors[i].floordata->Destroy();
		}

		if (sectors[i].ceilingdata)
		{
			S_StopSound(sectors[i].soundorg);
			sectors[i].ceilingdata->Destroy();
		}

		// Restore the old light levels so lighting effects look good every time
		sectors[i].lightlevel = ::originalLightLevels[i];
	}

	P_DestroyButtonThinkers();

	// Nothing else clears these once the buttons are gone, and a line left
	// marked active ignores every switch message the new round sends it.
	for (int i = 0; i < numlines; i++)
	{
		lines[i].switchactive = false;
	}

	P_DestroyScrollerThinkers();

	P_DestroyLightThinkers();

	// You don't get to keep cards.  This isn't communicated anywhere else.
	if (sv_gametype == GM_COOP)
		P_ClearPlayerCards(consoleplayer());

	// Now before we write the netdemo map change, spawn fresh avatars so that
	// the "new map" snapshot has them in the correct position right from the
	// get-go. This is key for ensuring that maps that rely on tic-1 avatar
	// actions behave correctly.
	P_SpawnAvatars();

	// write the map index to the netdemo
	if (netdemo.isRecording() && hasReceivedFullUpdate)
		netdemo.writeMapChange();
}

void CL_PlayerQueuePos(const odaproto::svc::PlayerQueuePos* msg)
{
	player_t& player = idplayer(msg->pid());
	byte queuePos = msg->queuepos();

	if (player.id == cmdstate.GetConsolePlayerId())
	{
		if (queuePos > 0 && player.QueuePosition == 0)
		{
			PrintFmt(PRINT_HIGH, "Position in line to play: {}\n", queuePos);
		}
		else if (player.spectator && queuePos == 0 && player.QueuePosition > 0)
		{
			PrintFmt(PRINT_HIGH, "You have been removed from the queue.\n");
		}
	}

	player.QueuePosition = queuePos;
}

void CL_FullUpdateStart( [[ maybe_unused ]] const odaproto::svc::FullUpdateStart* msg)
{
	::hasReceivedFullUpdate = false;
	::isReceivingFullUpdate = true;
}

void CL_LineUpdate(const odaproto::svc::LineUpdate* msg)
{
	int linenum = msg->linenum();
	short flags = msg->flags();
	byte lucency = msg->lucency();

	if (linenum < 0 || linenum >= ::numlines)
		return;

	line_t* line = &lines[linenum];
	line->flags = flags;
	line->lucency = lucency;
}

/**
 * @brief Update sector properties dynamically.
 */
void CL_SectorProperties(const odaproto::svc::SectorProperties* msg)
{
	int secnum = msg->sectornum();
	uint32_t changes = msg->changes();

	if (secnum < 0 || secnum >= ::numsectors)
		return;

	sector_t* sector = &::sectors[secnum];

	for (int i = 0, prop = 1; prop < SPC_Max; i++)
	{
		prop = 1 << i;
		if ((prop & changes) == 0)
			continue;

		switch (prop)
		{
		case SPC_FlatPic:
			sector->floorpic = msg->sector().floorpic();
			sector->ceilingpic = msg->sector().ceilingpic();
			break;
		case SPC_LightLevel:
			sector->lightlevel = msg->sector().lightlevel();
			break;
		case SPC_Color: {
			byte r = msg->sector().colormap().color().r();
			byte g = msg->sector().colormap().color().g();
			byte b = msg->sector().colormap().color().b();
			sector->colormap = GetSpecialLights(r, g, b, sector->colormap->fade.getr(),
			                                    sector->colormap->fade.getg(),
			                                    sector->colormap->fade.getb());
			break;
		}
		case SPC_Fade: {
			byte r = msg->sector().colormap().fade().r();
			byte g = msg->sector().colormap().fade().g();
			byte b = msg->sector().colormap().fade().b();
			sector->colormap = GetSpecialLights(sector->colormap->color.getr(),
			                                    sector->colormap->color.getg(),
			                                    sector->colormap->color.getb(), r, g, b);
			break;
		}
		case SPC_Gravity:
			*&sector->gravity = msg->sector().gravity();
			break;
		case SPC_Panning:
			sector->ceiling_xoffs = msg->sector().ceiling_offs().x();
			sector->ceiling_yoffs = msg->sector().ceiling_offs().y();
			sector->floor_xoffs = msg->sector().floor_offs().x();
			sector->floor_yoffs = msg->sector().floor_offs().y();
			break;
		case SPC_Scale:
			sector->ceiling_xscale = msg->sector().ceiling_scale().x();
			sector->ceiling_yscale = msg->sector().ceiling_scale().y();
			sector->floor_xscale = msg->sector().floor_scale().x();
			sector->floor_yscale = msg->sector().floor_scale().y();
			break;
		case SPC_Rotation:
			sector->floor_angle = msg->sector().floor_angle();
			sector->ceiling_angle = msg->sector().ceiling_angle();
			break;
		case SPC_AlignBase:
			sector->base_ceiling_angle = msg->sector().base_ceiling_angle();
			sector->base_ceiling_yoffs = msg->sector().base_ceiling_yoffs();
			sector->base_floor_angle = msg->sector().base_floor_angle();
			sector->base_floor_yoffs = msg->sector().base_floor_yoffs();
			break;
		case SPC_Special:
			sector->special = msg->sector().special();
		default:
			break;
		}
	}
}

void CL_LineSideUpdate(const odaproto::svc::LineSideUpdate* msg)
{
	int linenum = msg->linenum();
	int side = msg->side();
	uint32_t changes = msg->changes();

	if (linenum < 0 || linenum >= ::numlines)
		return;

	if (side < 0 || side >= 2 || lines[linenum].sidenum[side] != R_NOSIDE)
		return;

	side_t* currentSidedef = sides + lines[linenum].sidenum[side];

	for (int i = 0, prop = 1; prop < SDPC_Max; i++)
	{
		prop = BIT(i);
		if ((prop & changes) == 0)
			continue;

		switch (prop)
		{
		case SDPC_TexTop:
			currentSidedef->toptexture = msg->toptexture();
			break;
		case SDPC_TexMid:
			currentSidedef->midtexture = msg->midtexture();
			break;
		case SDPC_TexBottom:
			currentSidedef->bottomtexture = msg->bottomtexture();
			break;
		default:
			break;
		}
	}
}

void CL_WakeupMobj(const odaproto::svc::WakeupMobj* msg)
{
	AActor* mo = P_FindThingById(msg->netid());

	// It is tempting to try to verify that the current state is somewhere in the set of
	// truly "idle", passively-spawnstate states, but that can get tricky if we have any
	// monsters that have any complexity to those states.
	if (mo == nullptr or mo->state == nullptr)
	{
		return;
	}

	if (AActor* target = P_FindThingById(msg->targetid()))
	{
		mo->target = target->ptr();
	}
	else
	{
		mo->target = AActor::AActorPtr();
	}

	if (AActor* goal = P_FindThingById(msg->goalid()))
	{
		mo->goal = goal->ptr();
	}
	else
	{
		mo->goal = AActor::AActorPtr();
	}

	mo->angle        = msg->angle();
	mo->lastlook     = msg->lastlook();
	mo->movecount    = msg->movecount();
	mo->movedir      = msg->movedir();
	mo->pursuecount  = msg->pursuecount();
	mo->reactiontime = msg->reactiontime();
	mo->special      = msg->special();
	mo->strafecount  = msg->strafecount();
	mo->threshold    = msg->threshold();

	if (msg->seesound())
	{
		P_PlayWakeupSound(mo);
	}
}

//
// CL_SetMobjState
//
void CL_SetMobjState(const odaproto::svc::MobjState* msg)
{
	AActor* mo = P_FindThingById(msg->netid());
	int s = msg->mostate();

	if (mo == NULL || !states.contains(s))
		return;

	P_SetMobjState(mo, static_cast<statenum_t>(s));
}

//
// CL_DamageMobj
//
void CL_DamageMobj(const odaproto::svc::DamageMobj* msg)
{
	uint32_t netid = msg->netid();
	int health = msg->health();
	int pain = msg->pain();

	AActor* mo = P_FindThingById(netid);

	if (mo == NULL)
		return;

	mo->health = health;

	if (pain < mo->info->painchance)
		P_SetMobjState(mo, mo->info->painstate);
}

void CL_ExecuteLineSpecial(const odaproto::svc::ExecuteLineSpecial* msg)
{
	byte special = msg->special();
	int linenum = msg->linenum();
	AActor* activator = P_FindThingById(msg->activator_netid());
	int arg0 = msg->arg0();
	int arg1 = msg->arg1();
	int arg2 = msg->arg2();
	int arg3 = msg->arg3();
	int arg4 = msg->arg4();

	if (linenum != -1 && linenum >= ::numlines)
		return;

	line_t* line = nullptr;
	if (linenum != -1)
		line = &::lines[linenum];

	ActivateLine(activator, line, 0, LineACS, false, special, arg0, arg1, arg2, arg3,
	             arg4);
}

void CL_ExecuteACSSpecial(const odaproto::svc::ExecuteACSSpecial* msg)
{
	byte special = msg->special();
	uint32_t netid = msg->activator_netid();
	std::string print = msg->print();
	byte count = msg->args().size();

	int acsArgs[16];
	ArrayInit(acsArgs, 0);
	std::copy(msg->args().begin(), msg->args().end(), acsArgs);

	AActor* activator = P_FindThingById(netid);

	switch (special)
	{
	case DLevelScript::PCD_CLEARINVENTORY:
		DLevelScript::ACS_ClearInventory(activator);
		break;

	case DLevelScript::PCD_SETLINETEXTURE:
		DLevelScript::ACS_SetLineTexture(acsArgs, count);
		break;

	case DLevelScript::PCD_ENDPRINT:
	case DLevelScript::PCD_ENDPRINTBOLD:
		DLevelScript::ACS_Print(special, activator, print.c_str());
		break;

	case DLevelScript::PCD_SETMUSIC:
	case DLevelScript::PCD_SETMUSICDIRECT:
	case DLevelScript::PCD_LOCALSETMUSIC:
	case DLevelScript::PCD_LOCALSETMUSICDIRECT:
		DLevelScript::ACS_ChangeMusic(special, activator, acsArgs, count);
		break;

	case DLevelScript::PCD_SECTORSOUND:
	case DLevelScript::PCD_AMBIENTSOUND:
	case DLevelScript::PCD_LOCALAMBIENTSOUND:
	case DLevelScript::PCD_ACTIVATORSOUND:
	case DLevelScript::PCD_THINGSOUND:
		DLevelScript::ACS_StartSound(special, activator, acsArgs, count);
		break;

	case DLevelScript::PCD_SETLINEBLOCKING:
		DLevelScript::ACS_SetLineBlocking(acsArgs, count);
		break;

	case DLevelScript::PCD_SETLINEMONSTERBLOCKING:
		DLevelScript::ACS_SetLineMonsterBlocking(acsArgs, count);
		break;

	case DLevelScript::PCD_SETLINESPECIAL:
		DLevelScript::ACS_SetLineSpecial(acsArgs, count);
		break;

	case DLevelScript::PCD_SETTHINGSPECIAL:
		DLevelScript::ACS_SetThingSpecial(acsArgs, count);
		break;

	case DLevelScript::PCD_FADERANGE:
		DLevelScript::ACS_FadeRange(activator, acsArgs, count);
		break;

	case DLevelScript::PCD_CANCELFADE:
		DLevelScript::ACS_CancelFade(activator);
		break;

	case DLevelScript::PCD_CHANGEFLOOR:
	case DLevelScript::PCD_CHANGECEILING:
		DLevelScript::ACS_ChangeFlat(special, acsArgs, count);
		break;

	case DLevelScript::PCD_SOUNDSEQUENCE:
		DLevelScript::ACS_SoundSequence(acsArgs, count);
		break;

	default:
		PrintFmt(PRINT_HIGH, "Invalid ACS special: {}", special);
		break;
	}
}

/**
 * @brief Update a thinker.
 */
void CL_ThinkerUpdate(const odaproto::svc::ThinkerUpdate* msg)
{
	switch (msg->thinker_case())
	{
	case odaproto::svc::ThinkerUpdate::kScroller: {
		DScroller::EScrollType scrollType =
		    static_cast<DScroller::EScrollType>(msg->scroller().type());
		fixed_t dx = msg->scroller().scroll_x();
		fixed_t dy = msg->scroller().scroll_y();
		int affectee = msg->scroller().affectee();
		int accel = msg->scroller().accel();
		int control = msg->scroller().control();
		if (::numsides <= 0 || ::numsectors <= 0)
			break;
		if (affectee < 0)
			break;
		if (scrollType == DScroller::sc_side && affectee > ::numsides)
			break;
		if (scrollType != DScroller::sc_side && affectee > ::numsectors)
			break;
		// remove null checks after 11 is released
		// because right now, control sectors of 0 won't scroll
		if (!control || control < 0)
			control = -1;
		if (!accel || accel < 0)
			accel = 0;

		new DScroller(scrollType, dx, dy, control, affectee, accel);
		break;
	}
	case odaproto::svc::ThinkerUpdate::kFireFlicker: {
		short secnum = msg->fire_flicker().sector();
		int min = msg->fire_flicker().min_light();
		int max = msg->fire_flicker().max_light();
		if (::numsectors <= 0)
			break;
		if (secnum < ::numsectors)
			new DFireFlicker(&::sectors[secnum], max, min);
		break;
	}
	case odaproto::svc::ThinkerUpdate::kFlicker: {
		short secnum = msg->flicker().sector();
		int min = msg->flicker().min_light();
		int max = msg->flicker().max_light();
		if (::numsectors <= 0)
			break;
		if (secnum < ::numsectors)
			new DFlicker(&::sectors[secnum], max, min);
		break;
	}
	case odaproto::svc::ThinkerUpdate::kLightFlash: {
		short secnum = msg->light_flash().sector();
		int min = msg->light_flash().min_light();
		int max = msg->light_flash().max_light();
		if (::numsectors <= 0)
			break;
		if (secnum < ::numsectors)
			new DLightFlash(&::sectors[secnum], min, max);
		break;
	}
	case odaproto::svc::ThinkerUpdate::kStrobe: {
		short secnum = msg->strobe().sector();
		int min = msg->strobe().min_light();
		int max = msg->strobe().max_light();
		int dark = msg->strobe().dark_time();
		int bright = msg->strobe().bright_time();
		int count = msg->strobe().count();
		if (::numsectors <= 0)
			break;
		if (secnum < ::numsectors)
		{
			DStrobe* strobe = new DStrobe(&::sectors[secnum], max, min, bright, dark);
			strobe->SetCount(count);
		}
		break;
	}
	case odaproto::svc::ThinkerUpdate::kGlow: {
		short secnum = msg->glow().sector();
		if (::numsectors <= 0)
			break;
		if (secnum < ::numsectors)
			new DGlow(&::sectors[secnum]);
		break;
	}
	case odaproto::svc::ThinkerUpdate::kGlow2: {
		short secnum = msg->glow2().sector();
		int start = msg->glow2().start();
		int end = msg->glow2().end();
		int tics = msg->glow2().max_tics();
		bool oneShot = msg->glow2().one_shot();
		if (::numsectors <= 0)
			break;
		if (secnum < ::numsectors)
			new DGlow2(&::sectors[secnum], start, end, tics, oneShot);
		break;
	}
	case odaproto::svc::ThinkerUpdate::kPhased: {
		short secnum = msg->phased().sector();
		int base = msg->phased().base_level();
		int phase = msg->phased().phase();
		if (::numsectors <= 0)
			break;
		if (secnum < ::numsectors)
			new DPhased(&::sectors[secnum], base, phase);
		break;
	}
	default:
		break;
	}
}

void CL_VoteUpdate(const odaproto::svc::VoteUpdate* msg)
{
	vote_result_t result = static_cast<vote_result_t>(msg->result());

	if (result < 0 || result >= NUMVOTERESULTS)
		return;

	vote_state_t vote_state;
	vote_state.result = result;
	vote_state.votestring = msg->votestring();
	vote_state.countdown = msg->countdown();
	vote_state.yes = msg->yes();
	vote_state.yes_needed = msg->yes_needed();
	vote_state.no = msg->no();
	vote_state.no_needed = msg->no_needed();
	vote_state.abs = msg->abs();

	VoteState::instance().set(vote_state);
}

// Got a packet that contains the maplist status
void CL_Maplist(const odaproto::svc::Maplist* msg)
{
	// The update status might require us to bail out.
	maplist_status_t status = static_cast<maplist_status_t>(msg->status());
	if (status < 0 || status >= NUM_MAPLIST_STATUS)
		return;

	MaplistCache::instance().status_handler(status);
}

// Got a packet that contains a chunk of the maplist.
void CL_MaplistUpdate(const odaproto::svc::MaplistUpdate* msg)
{
	// The update status might require us to bail out.
	maplist_status_t status = static_cast<maplist_status_t>(msg->status());
	if (status < 0 || status >= NUM_MAPLIST_STATUS)
		return;

	// Some statuses require an early out.
	if (!MaplistCache::instance().update_status_handler(status))
		return;

	OStringIndexer indexer = OStringIndexer::maplistFactory();

	// Parse our dictionary first.
	for (const auto& [idx, str] : msg->dict())
	{
		indexer.setIndex(idx, str);
	}

	// Load our maps into the local cache.
	MaplistCache::instance().set_size(msg->maplist().size());

	for (int i = 0; i < msg->maplist().size(); i++)
	{
		const odaproto::svc::MaplistUpdate::Row& row = msg->maplist().Get(i);
		const std::string& map = indexer.getString(row.map());
		const std::string& lastmap = indexer.getString(row.lastmap());

		maplist_entry_t maplist_entry;
		maplist_entry.map = map;
		maplist_entry.lastmap = lastmap;
		for (int j = 0; j < row.wads_size(); j++)
		{
			const std::string& wad = indexer.getString(row.wads().Get(j));
			maplist_entry.wads.push_back(wad);
		}

		MaplistCache::instance().set_cache_entry(i, maplist_entry);
	}
}

// Got a packet that contains the next and current index.
void CL_MaplistIndex(const odaproto::svc::MaplistIndex* msg)
{
	if (msg->count() > 0)
	{
		MaplistCache::instance().set_next_index(msg->next_index());
		if (msg->count() > 1)
		{
			MaplistCache::instance().set_this_index(msg->this_index());
		}
		else
		{
			MaplistCache::instance().unset_this_index();
		}
	}
}

void CL_Toast(const odaproto::svc::Toast* msg)
{
	toast_t toast;
	toast.flags = msg->flags();
	toast.left = msg->left();
	toast.left_pid = msg->left_pid();
	toast.right = msg->right();
	toast.right_pid = msg->right_pid();
	toast.icon = msg->icon();
	toast.points = msg->points();
	toast.spree_color = msg->spree_color();

	COM_PushToast(toast);
}

void CL_HordeInfo(const odaproto::svc::HordeInfo* msg)
{
	hordeInfo_t info;

	info.state = static_cast<hordeState_e>(msg->state());
	info.wave = msg->wave();
	info.waveTime = msg->wave_time();
	info.bossTime = msg->boss_time();
	info.defineID = msg->define_id();
	info.spawnedHealth = msg->spawned_health();
	info.killedHealth = msg->killed_health();
	info.bossHealth = msg->boss_health();
	info.bossDamage = msg->boss_damage();
	info.waveStartHealth = msg->wave_start_health();

	P_SetHordeInfo(info);
}

void CL_Spree(const odaproto::svc::Spree* msg)
{
	int playerId = msg->pid();
	int spreeLevel = msg->spree_level();
	const int ticsAgo = static_cast<int>(msg->tics_ago());

	const bool update =
	    SpreeManager::getInstance().setRawSpree(playerId, spreeLevel, ticsAgo);

	// Old spree before we connected?
	// Don't announce it.
	if (ticsAgo > 0)
		return;

	// No need to check cl_showofflinesprees here since this will only fire online or during a netdemo.
	if (cl_showsprees and sv_showsprees and std::cmp_equal(cmdstate.GetDisplayPlayerId(), playerId) and update)
	{
		// Play the sound for the new spree
		const SpreeRecord_t& record = SpreeManager::getInstance().getSpreeRecord(playerId);
		const std::string sound = AnnouncerManager::getInstance().getTokenForEvent(
		    "spree " + std::to_string(record.spreeLevel + 1));

		AnnouncerManager::getInstance().setPendingSpree(record.spreeLevel, sound,
		                                                record.spree.gameSfxToken);
	}
}

void CL_SpreeBreaker(const odaproto::svc::SpreeBreaker* msg)
{
	SpreeBreaker_t breaker;

	breaker.spreeEndedPlayerId = msg->victim_pid();
	breaker.spreeEndedName = msg->victim_name();
	breaker.spreeEnderPlayerId = msg->source_pid();
	breaker.spreeEnderName = msg->source_name();
	breaker.endedPoints = msg->spree_points();
	const auto type = static_cast<SpreeBreakerType>(msg->spree_breaker_type());
	const int level = msg->spree_level();
	const int ticsAgo = static_cast<int>(msg->tics_ago());

	SpreeManager::getInstance().setRawSpreeBreaker(breaker, level, type, ticsAgo);
}

void CL_AnnouncerEvent(const odaproto::svc::AnnouncerEvent* msg)
{
	AnnouncerManager& instance = AnnouncerManager::getInstance();

	const std::string& key = msg->key();
	const std::string sound = instance.getTokenForEvent(key);

	if (sound.empty() or S_FindSound(sound.c_str()) == -1)
		return;

	if (not snd_announcectf and AnnouncerManager::isKeyCTFToken(key))
		return;

	if (not snd_announcehorde and AnnouncerManager::isKeyHordeToken(key))
		return;

	if (not snd_announcesurvival and AnnouncerManager::isKeySurvivalToken(key))
		return;

	if (not snd_announcecountdown and AnnouncerManager::isKeyCountdownToken(key))
		return;

	if (not snd_announcetimewarnings and AnnouncerManager::isKeyTimeWarningsToken(key))
		return;

	if (not snd_announcefirstblood and AnnouncerManager::isKeyFirstBloodToken(key))
		return;

	if (not snd_announcefragtracking and AnnouncerManager::isKeyFragTrackingToken(key))
		return;

	if (not snd_announceleadtracking and AnnouncerManager::isKeyLeadTrackingToken(key))
		return;

	if (not snd_announceresulttracking and AnnouncerManager::isKeyResultTrackingToken(key))
		return;

	if (not snd_announcesprees and AnnouncerManager::isKeySpreeToken(key))
		return;

	if (not snd_announcemultikills and AnnouncerManager::isKeyMultiToken(key))
		return;

	S_Sound(CHAN_ANNOUNCER, sound.c_str(), 1, ATTN_NONE);
}

void CL_NoiseAlert(const odaproto::svc::NoiseAlert* msg)
{
	const uint32_t sectorIndex = msg->sectornum();

	if (sectorIndex < static_cast<uint32_t>(::numsectors))
	{
		sector_t& sector = ::sectors[sectorIndex];

		AActor* soundtarget = P_FindThingById(msg->soundtarget_netid());

		if (soundtarget)
		{
			P_NoiseAlert(*soundtarget, sector);
		}
	}
}

void CL_PlayerAmmo(const odaproto::svc::PlayerAmmo* msg)
{
	std::array<int, NUMAMMO> ammo;
	std::copy(msg->ammo().begin(),
	          msg->ammo().end(),
	          ammo.begin());

	if (rollerState.ResolveAmmo(ThisMessageClientTic(), ammo, consoleplayer()))
	{
		DPrintFmt("Reconciled ammo on tic {}\n",
		          ThisMessageClientTic());
	}
}

void CL_PlayerMaxAmmo(const odaproto::svc::PlayerMaxAmmo* msg)
{
	std::array<int, NUMAMMO> maxammo;
	std::copy(msg->maxammo().begin(),
	          msg->maxammo().end(),
	          maxammo.begin());

	if (rollerState.ResolveMaxAmmo(ThisMessageClientTic(),
	                               maxammo,
	                               consoleplayer()))
	{
		DPrintFmt("Reconciled maxammo on tic {}\n",
		          ThisMessageClientTic());
	}
}

void CL_PlayerWeaponOwned(const odaproto::svc::PlayerWeaponOwned* msg)
{
	std::array<bool, NUMWEAPONS> weaponowned;
	std::copy(msg->weaponowned().begin(),
	          msg->weaponowned().end(),
	          weaponowned.begin());

	if (rollerState.ResolveWeaponOwned(ThisMessageClientTic(),
	                                   weaponowned,
	                                   consoleplayer()))
	{
		DPrintFmt("Reconciled weaponowned on tic {}\n",
		          ThisMessageClientTic());
	}
}

void CL_PlayerWeaponSelection(const odaproto::svc::PlayerWeaponSelection* msg)
{
	if (rollerState.ResolveWeaponSelection(ThisMessageClientTic(),
	                                       static_cast<weapontype_t>(msg->readyweapon()),
	                                       static_cast<weapontype_t>(msg->pendingweapon()),
	                                       consoleplayer()))
	{
		DPrintFmt("Reconciled weapon selection on tic {}\n",
		          ThisMessageClientTic());
	}
}

void CL_PlayerPowers(const odaproto::svc::PlayerPowers* msg)
{
	std::array<int, NUMPOWERS> powers;
	std::copy(msg->powers().begin(),
	          msg->powers().end(),
	          powers.begin());

	if (rollerState.ResolvePowers(ThisMessageClientTic(),
	                              powers,
	                              consoleplayer()))
	{
		DPrintFmt("Reconciled powers on tic {}\n",
		          ThisMessageClientTic());
	}

}

void CL_PlayerPsprites(const odaproto::svc::PlayerPsprites* msg)
{
	std::array<PspriteStateType, NUMPSPRITES> psprites;

	const size_t count = std::min(psprites.size(),
	                              static_cast<size_t>(msg->psprites_size()));
	for (size_t i = 0; i < count; ++i)
	{
	    psprites[i].statenum = static_cast<statenum_t>(msg->psprites(i).statenum());
	    psprites[i].tics     = msg->psprites(i).tics();
	}

	if (rollerState.ResolvePsprites(ThisMessageClientTic(),
	                                psprites,
	                                consoleplayer()))
	{
		DPrintFmt("Reconciled psprites on tic {}\n",
		          ThisMessageClientTic());
	}
}

void CL_ConfigureAvatar(const odaproto::svc::ConfigureAvatar* msg)
{
    MapThing avatarMapthing;

    const odaproto::MapThing& mapthing = msg->avatar_mapthing();

    avatarMapthing.thingid  = mapthing.thingid();
    avatarMapthing.x        = mapthing.x();
    avatarMapthing.y        = mapthing.y();
    avatarMapthing.z        = mapthing.z();
    avatarMapthing.angle    = mapthing.angle();
    avatarMapthing.type     = mapthing.type();
    avatarMapthing.flags    = MapThingFlags::unsafe_from_int(static_cast<int16_t>(mapthing.flags()));
    avatarMapthing.special  = mapthing.special();

	const size_t argCount = std::min(avatarMapthing.args.size(), static_cast<size_t>(mapthing.args_size()));
	std::copy(mapthing.args().begin(),
	          mapthing.args().begin() + argCount,
	          avatarMapthing.args.begin());

	const uint32_t netid = msg->netid();

	const auto avatarIter = std::ranges::find_if(::voodoostarts,
	                                     [&avatarMapthing](const auto& voodooStart)
	                                     {
	                                         return voodooStart.mapThing == avatarMapthing;
	                                     });

	if (avatarIter == ::voodoostarts.end())
	{
		PrintFmt(PRINT_WARNING, "Cannot find Avatar at pos ({}, {}, {}), id {}, angle {}, type {}, flags {}, special {}\n",
		        avatarMapthing.x,
		        avatarMapthing.y,
		        avatarMapthing.z,
		        avatarMapthing.thingid,
		        avatarMapthing.angle,
		        avatarMapthing.type,
		        avatarMapthing.flags.to_int(),
		        int(avatarMapthing.special));
		return;
	}

	if (AActor* mo = P_FindThingById(msg->netid()))
	{
		if (mo != avatarIter->mobj)
		{
			PrintFmt(PRINT_WARNING, "Netid {} cannot be assigned to avatar: already assigned to a mobj of type {}\n",
			        netid,
			        mo->type);
		}
	}
	else
	{
		// There was a bug that caused avatar mobjs to not get linked back to voodoostarts when
		// unarchiving the mobj.  The avatar mobj still exists, but we can't get to it through
		// the voodoostart structure.  We can dodge the crash that was caused by just checking
		// for null.
		if (avatarIter->mobj)
		{
			P_SetThingId(avatarIter->mobj, netid);
		}
	}
}

void CL_ShareKeys(const odaproto::svc::ShareKeys* msg)
{
	static std::unordered_set<uint32_t, std::identity> s_playerIds;

	s_playerIds.clear();
	s_playerIds.insert(msg->pids().begin(),
	                   msg->pids().end());

	std::array<bool, NUMCARDS> cards;       // NOLINT (cppcoreguidelines-pro-type-member-init)
	UnpackBoolArray(cards, msg->cards());

	for (auto& player : players)
	{
		if (s_playerIds.contains(player.id))
		{
			// When the local player is getting their key, keep the rollback history accurate.
			// Remote players just get a simple assignment - we don't rollback their inventories
			// because we don't predict changes to them.
			if (player.id == cmdstate.GetConsolePlayerId())
			{
				const int  oldTic                = ThisMessageClientTic();
				const bool rollbackWasSuccessful = rollerState.ResolveCards(oldTic, cards, player);

				if (not rollbackWasSuccessful)
				{
					player.cards = cards;
				}
			}
			else
			{
				player.cards = cards;
			}
		}
	}
}

void CL_NetdemoCap(const odaproto::clc::NetdemoCap* msg)
{
	odaproto::clc::PlayerInput& currentInputMessage = localcmds[gametic % MAXSAVETICS];
	currentInputMessage.ParseFromString(msg->packed_player_input());

	player_t& clientPlayer = consoleplayer();

	// Note clientPlayer->viewz should not be set with the value from the demo here
	// it is an aggregate value and will be set correctly later

	// We do not assign the tic here - that must come from the UpdateLocalPlayer message
	// as part of the overall prediction algorithm.
	CLC_UnpackPlayerInputMessageToPlayer(currentInputMessage, clientPlayer);

	clientPlayer.readyweapon   = static_cast<weapontype_t>(msg->readyweapon());
	clientPlayer.pendingweapon = static_cast<weapontype_t>(msg->pendingweapon());

	if (clientPlayer.mo)
	{
		clientPlayer.mo->x             = msg->actor().pos().x();
		clientPlayer.mo->y             = msg->actor().pos().y();
		clientPlayer.mo->z             = msg->actor().pos().z();
		clientPlayer.mo->momx          = msg->actor().mom().x();
		clientPlayer.mo->momy          = msg->actor().mom().y();
		clientPlayer.mo->momz          = msg->actor().mom().z();
		clientPlayer.mo->angle         = msg->actor().angle();
		clientPlayer.mo->pitch         = msg->actor().pitch();
		clientPlayer.viewheight        = msg->viewheight();
		clientPlayer.deltaviewheight   = msg->deltaviewheight();
		clientPlayer.jumpTics          = msg->jumptics();
		clientPlayer.mo->reactiontime  = msg->actor().reactiontime();
		clientPlayer.mo->waterlevel    = msg->actor().waterlevel();;
	}
}

void CL_NetDemoStop( [[ maybe_unused ]] const odaproto::clc::NetDemoStop* msg)
{
	::netdemo.stopPlaying();
}

void CL_NetDemoLoadSnap( [[ maybe_unused ]] const odaproto::clc::NetDemoLoadSnap* msg)
{
	AddCommandString("netprevmap");
}

//-----------------------------------------------------------------------------
// Everything below this line is not a message parsing funciton.
//-----------------------------------------------------------------------------

Protos protos;

void RecordProto(const msg_t header, google::protobuf::Message* msg)
{
	static int protostic;

	if (protostic != gametic)
	{
		::protos.clear();
		protostic = gametic;
	}

	Proto proto;
	proto.header = header;
	proto.name = ::msg_info[static_cast<byte>(header)].getName();
	if (msg)
	{
		proto.size = msg->ByteSizeLong();
		proto.data = msg->DebugString();

		// Replace braces in debug string - we don't have that char in the font.
		for (size_t i = 0; i < proto.data.size(); i++)
		{
			if (proto.data[i] == '{')
				proto.data[i] = '(';
			else if (proto.data[i] == '}')
				proto.data[i] = ')';
		}
		TrimStringEnd(proto.data);
	}
	::protos.push_back(proto);
}

}   // end of the big honking anonymous namespace.

const Protos& CL_GetTicProtos()
{
	return ::protos;
}

namespace
{
	// multimap because:
	//  1.  Packets can technically arrive well out-of-order, and
	//      we want ordered handling.
	//  2.  c++11 and up guarantee that ordering between
	//      values that share a given key is the order of iteration.
	//
	// ParseResultType contains a unique_ptr to a parsed message.
	//
	// The key is the server tic that the message originated on.
	// It is expected that the first value for a given tic is the header.
	std::multimap<int32_t, ParseResultType> s_deferredMessages;
}


/**
 * @brief Read a server message off the wire.
 */
ParseResultType CL_ParseCommand(buf_t& buffer)
{
	ParseResultType result;

	// What type of message we have.
	result.cmd = static_cast<msg_t>(buffer.ReadUnVarint());

	if (result.cmd == msg_ack)
	{
		// Special case: the ack handling happens here, not in ProcessCommand.
		// The reason for this is that we don't want to leave this function without
		// having advanced the underlying packet read buffer to the next encoded
		// message, and the data payload that we report back from this function is
		// fundamentally a protobuf message, which acks are not, so we don't have a
		// proper way of defering ack handling to ProcessCommand.  It's just a lot
		// easier and less complication overall to say that acks get special handling,
		// especially as something that has to operate as part of the protocol itself.
		const int sequence = buffer.ReadLong();
		messenger.Acknowledge(sequence);
		result.code = PERR_OK;
		return result;
	}

	// Turn the message into a protobuf.
	google::protobuf::Message* msg = nullptr;
	result.code = MSG_ParseMessage(msg, result.cmd, buffer);
	result.msg.reset(msg);                      // This does the right thing even if nullptr.

	// Process headers immediately so that if, somehow, we have a netdemo with multiple
	// tics worth of messages in a single step, including the headers, we have the current
	// header state set immediately to know that we need to actually process the header
	// again in the future IAW the logic that pushes any message into the future.
	//
	// Also, this is just more technically correct because the header's information applies
	// to *itself* just as much as the messages that follow it.
	//
	if (result.code == PERR_OK and result.cmd == msg_header)
	{
		CL_Header(static_cast<const odaproto::Header*>(result.msg.get()));
	}

	// Because the result type contains a unique_ptr, which is uncopyable,
	// we can be sure that either copy elision or a move happens here.
	return result;
}

#define SV_MSG(header, func, type)           \
	case header:                             \
		func(static_cast<const type*>(parsedCommand.msg.get())); \
		break

parseError_e CL_ProcessCommand(const ParseResultType& parsedCommand)
{
	// Run the proper message function.
	switch (parsedCommand.cmd)
	{
		// Acknowledgements are handled specially at parse time, so if we get here,
		// we know all's good... We also intentionally DON'T add this to the Protos
		// history vector because we don't want to clutter it up when reviewing
		// netdemos.
		case msg_ack:
			return PERR_OK;

		/* clang-format off */
		SV_MSG(msg_noop, CL_Noop, odaproto::Noop);
		SV_MSG(msg_header, CL_Header, odaproto::Header);

		SV_MSG(msg_largemessagestart,    CL_LargeMessageStart,    odaproto::LargeMessageStart);
		SV_MSG(msg_largemessagefragment, CL_LargeMessageFragment, odaproto::LargeMessageFragment);
		SV_MSG(msg_largemessageend,      CL_LargeMessageEnd,      odaproto::LargeMessageEnd);

		SV_MSG(svc_disconnect, CL_Disconnect, odaproto::svc::Disconnect);
		SV_MSG(svc_playerinfo, CL_PlayerInfo, odaproto::svc::PlayerInfo);
		SV_MSG(svc_moveplayer, CL_MovePlayer, odaproto::svc::MovePlayer);
		SV_MSG(svc_updatelocalplayer, CL_UpdateLocalPlayer, odaproto::svc::UpdateLocalPlayer);
		SV_MSG(svc_levellocals, CL_LevelLocals, odaproto::svc::LevelLocals);
		SV_MSG(svc_pingrequest, CL_PingRequest, odaproto::svc::PingRequest);
		SV_MSG(svc_updateping, CL_UpdatePing, odaproto::svc::UpdatePing);
		SV_MSG(svc_spawnmobj, CL_SpawnMobj, odaproto::svc::SpawnMobj);
		SV_MSG(svc_disconnectclient, CL_DisconnectClient, odaproto::svc::DisconnectClient);
		SV_MSG(svc_loadmap, CL_LoadMap, odaproto::svc::LoadMap);
		SV_MSG(svc_consoleplayer, CL_ConsolePlayer, odaproto::svc::ConsolePlayer);
		SV_MSG(svc_explodemissile, CL_ExplodeMissile, odaproto::svc::ExplodeMissile);
		SV_MSG(svc_removemobj, CL_RemoveMobj, odaproto::svc::RemoveMobj);
		SV_MSG(svc_userinfo, CL_UserInfo, odaproto::svc::UserInfo);
		SV_MSG(svc_updatemobj, CL_UpdateMobj, odaproto::svc::UpdateMobj);
		SV_MSG(svc_teleportmobj, CL_TeleportMobj, odaproto::svc::TeleportMobj);
		SV_MSG(svc_spawnplayer, CL_SpawnPlayer, odaproto::svc::SpawnPlayer);
		SV_MSG(svc_damageplayer, CL_DamagePlayer, odaproto::svc::DamagePlayer);
		SV_MSG(svc_killmobj, CL_KillMobj, odaproto::svc::KillMobj);
		SV_MSG(svc_raisemobj, CL_RaiseMobj, odaproto::svc::RaiseMobj);
		SV_MSG(svc_updatesector, CL_UpdateSector, odaproto::svc::UpdateSector);
		SV_MSG(svc_print, CL_Print, odaproto::svc::Print);
		SV_MSG(svc_playermembers, CL_PlayerMembers, odaproto::svc::PlayerMembers);
		SV_MSG(svc_teammembers, CL_TeamMembers, odaproto::svc::TeamMembers);
		SV_MSG(svc_activateline, CL_ActivateLine, odaproto::svc::ActivateLine);

		SV_MSG(svc_movingsectorelevator, CL_MovingSectorElevator, odaproto::svc::MovingSectorElevator);
		SV_MSG(svc_movingsectorpillar,   CL_MovingSectorPillar,   odaproto::svc::MovingSectorPillar);
		SV_MSG(svc_movingsectorceiling,  CL_MovingSectorCeiling,  odaproto::svc::MovingSectorCeiling);
		SV_MSG(svc_movingsectordoor,     CL_MovingSectorDoor,     odaproto::svc::MovingSectorDoor);
		SV_MSG(svc_movingsectorfloor,    CL_MovingSectorFloor,    odaproto::svc::MovingSectorFloor);
		SV_MSG(svc_movingsectorplat,     CL_MovingSectorPlat,     odaproto::svc::MovingSectorPlat);

		SV_MSG(svc_playsound, CL_PlaySound, odaproto::svc::PlaySound);
		SV_MSG(svc_reconnect, CL_Reconnect, odaproto::svc::Reconnect);
		SV_MSG(svc_exitlevel, CL_ExitLevel, odaproto::svc::ExitLevel);
		SV_MSG(svc_touchspecial, CL_TouchSpecial, odaproto::svc::TouchSpecial);
		SV_MSG(svc_forceteam, CL_ForceTeam, odaproto::svc::ForceTeam);
		SV_MSG(svc_switch, CL_Switch, odaproto::svc::Switch);
		SV_MSG(svc_say, CL_Say, odaproto::svc::Say);
		SV_MSG(svc_ctfrefresh, CL_CTFRefresh, odaproto::svc::CTFRefresh);
		SV_MSG(svc_ctfevent, CL_CTFEvent, odaproto::svc::CTFEvent);
		SV_MSG(svc_secretevent, CL_SecretEvent, odaproto::svc::SecretEvent);
		SV_MSG(svc_serversettings, CL_ServerSettings, odaproto::svc::ServerSettings);
		SV_MSG(svc_connectclient, CL_ConnectClient, odaproto::svc::ConnectClient);
		SV_MSG(svc_midprint, CL_MidPrint, odaproto::svc::MidPrint);
		SV_MSG(svc_servergametic, CL_ServerGametic, odaproto::svc::ServerGametic);
		SV_MSG(svc_inttimeleft, CL_IntTimeLeft, odaproto::svc::IntTimeLeft);
		SV_MSG(svc_fullupdatedone, CL_FullUpdateDone, odaproto::svc::FullUpdateDone);
		SV_MSG(svc_railtrail, CL_RailTrail, odaproto::svc::RailTrail);
		SV_MSG(svc_playerstate, CL_PlayerState, odaproto::svc::PlayerState);
		SV_MSG(svc_levelstate, CL_LevelState, odaproto::svc::LevelState);
		SV_MSG(svc_resetmap, CL_ResetMap, odaproto::svc::ResetMap);
		SV_MSG(svc_playerqueuepos, CL_PlayerQueuePos, odaproto::svc::PlayerQueuePos);
		SV_MSG(svc_fullupdatestart, CL_FullUpdateStart, odaproto::svc::FullUpdateStart);
		SV_MSG(svc_lineupdate, CL_LineUpdate, odaproto::svc::LineUpdate);
		SV_MSG(svc_sectorproperties, CL_SectorProperties, odaproto::svc::SectorProperties);
		SV_MSG(svc_linesideupdate, CL_LineSideUpdate, odaproto::svc::LineSideUpdate);
		SV_MSG(svc_wakeupmobj, CL_WakeupMobj, odaproto::svc::WakeupMobj);
		SV_MSG(svc_mobjstate, CL_SetMobjState, odaproto::svc::MobjState);
		SV_MSG(svc_damagemobj, CL_DamageMobj, odaproto::svc::DamageMobj);
		SV_MSG(svc_executelinespecial, CL_ExecuteLineSpecial, odaproto::svc::ExecuteLineSpecial);
		SV_MSG(svc_executeacsspecial, CL_ExecuteACSSpecial, odaproto::svc::ExecuteACSSpecial);
		SV_MSG(svc_thinkerupdate, CL_ThinkerUpdate, odaproto::svc::ThinkerUpdate);
		SV_MSG(svc_vote_update, CL_VoteUpdate, odaproto::svc::VoteUpdate);
		SV_MSG(svc_maplist, CL_Maplist, odaproto::svc::Maplist);
		SV_MSG(svc_maplist_update, CL_MaplistUpdate, odaproto::svc::MaplistUpdate);
		SV_MSG(svc_maplist_index, CL_MaplistIndex, odaproto::svc::MaplistIndex);
		SV_MSG(svc_toast, CL_Toast, odaproto::svc::Toast);
		SV_MSG(svc_hordeinfo, CL_HordeInfo, odaproto::svc::HordeInfo);
		SV_MSG(svc_spree, CL_Spree, odaproto::svc::Spree);
		SV_MSG(svc_spreebreaker, CL_SpreeBreaker, odaproto::svc::SpreeBreaker);
		SV_MSG(svc_announcerevent, CL_AnnouncerEvent, odaproto::svc::AnnouncerEvent);
		SV_MSG(svc_noisealert, CL_NoiseAlert, odaproto::svc::NoiseAlert);
		SV_MSG(svc_playerammo, CL_PlayerAmmo, odaproto::svc::PlayerAmmo);
		SV_MSG(svc_playermaxammo, CL_PlayerMaxAmmo, odaproto::svc::PlayerMaxAmmo);
		SV_MSG(svc_playerweaponowned, CL_PlayerWeaponOwned, odaproto::svc::PlayerWeaponOwned);
		SV_MSG(svc_playerweaponselection, CL_PlayerWeaponSelection, odaproto::svc::PlayerWeaponSelection);
		SV_MSG(svc_playerpowers, CL_PlayerPowers, odaproto::svc::PlayerPowers);
		SV_MSG(svc_playerpsprites, CL_PlayerPsprites, odaproto::svc::PlayerPsprites);
		SV_MSG(svc_configureavatar, CL_ConfigureAvatar, odaproto::svc::ConfigureAvatar);
		SV_MSG(svc_sharekeys, CL_ShareKeys, odaproto::svc::ShareKeys);

		SV_MSG(clc_netdemocap, CL_NetdemoCap, odaproto::clc::NetdemoCap);
		SV_MSG(clc_netdemostop, CL_NetDemoStop, odaproto::clc::NetDemoStop);
		SV_MSG(clc_netdemoloadsnap, CL_NetDemoLoadSnap, odaproto::clc::NetDemoLoadSnap);
		/* clang-format on */
	default:
		return PERR_UNKNOWN_HEADER;
	}

	RecordProto(static_cast<msg_t>(parsedCommand.cmd), parsedCommand.msg.get());
	return PERR_OK;
}

namespace
{
	std::string SVCName(msg_t header)
	{
		std::string svc = ::msg_info[header].getName();
		if (svc.empty())
		{
			svc = fmt::sprintf("svc_%u", header);
		}
		return svc;
	}

	void CL_ParseOne(buf_t& buffer, int currentExpectedNewestPacket)
	{
		ParseResultType result = CL_ParseCommand(buffer);

		parseError_e processResult = result.code;
		if (result.code == PERR_OK)
		{
			// Any messages that exceed the expected newest packet are deferred.
			//
			// Special exception: clc_netdemocap.  It must always be handled immediately because the
			//                    NetDemo class always delineates local tics with it, and it contains
			//                    critical information for the next tic, particularly PlayerInputs.
			if (ThisMessageServerTic() <= currentExpectedNewestPacket
				or result.cmd == clc_netdemocap)
			{
				// When echoing server gametic back to it, use the tic that comes from the High Priority packet.
				// This is because the High Priority packet is always live and comes out every tic.  It's totally
				// possible for the server to go without sending anything Reliable or Best-Effort if things are
				// all-quiet.
				if (ThisMessageIsHighPriority())
				{
					messenger.SetDestinationTic(ThisMessageServerTic());
				}

				processResult = CL_ProcessCommand(result);
			}
			else
			{
				// Acks have already been handled by CL_ParseCommand and are processed without regard to tic.
				// Don't bother deferring them.
				if (result.cmd != msg_ack)
				{
					s_deferredMessages.emplace(ThisMessageServerTic(), std::move(result));
				}
				return;
			}
		}

		if (processResult != PERR_OK or buffer.overflowed)
		{
			const Protos& protos = CL_GetTicProtos();

			std::string err;
			if (result.code == PERR_UNKNOWN_HEADER)
			{
				err = "Unknown message header";
			}
			else if (result.code == PERR_UNKNOWN_MESSAGE)
			{
				err = "Message is not known to message decoder";
			}
			else if (result.code == PERR_BAD_DECODE)
			{
				err = "Could not decode message";
			}
			else if (buffer.overflowed)
			{
				err = "Message overflowed";
			}
			else
			{
				err = "Unknown error";
			}

			if (!protos.empty())
			{
				PrintFmt(PRINT_WARNING, "CL_ParseCommands: {}\n", err);

				for (auto it = protos.begin(); it != protos.end(); ++it)
				{
					char latest = (it == protos.end() - 1) ? '>' : ' ';
					ptrdiff_t idx = it - protos.begin() + 1;
					std::string svc = SVCName(it->header);
					size_t siz = it->size;
					PrintFmt(PRINT_WARNING, "{:c} {:>2d} [{}] {}b\n", latest, idx, svc,
					         siz);
				}
			}
			else
			{
				PrintFmt(PRINT_WARNING, "CL_ParseCommands: {}\n", err);
			}

			CL_QuitNetGame(NQ_PROTO);
		}
	}

	void CL_ParseBuffer(buf_t& buffer, int currentExpectedNewestPacket)
	{
		while (connected)
		{
			if (buffer.BytesLeftToRead() == 0)
			{
				break;
			}

			const size_t byteStart = buffer.BytesRead();
			CL_ParseOne(buffer, currentExpectedNewestPacket);

			// Measure length of each message, so we can keep track of bandwidth.
			if (buffer.BytesRead() < byteStart)
			{
				PrintFmt("CL_ParseCommands: end byte ({}) < start byte ({})\n",
				        buffer.BytesRead(), byteStart);
			}
		}
	}

	int CL_HandleCurrentDeferredMessages()
	{
		const bool syncValuesAreSet           = world_index != 0 and last_svgametic != 0;
		const bool worldIsCycling             = gamestate == GS_LEVEL;
		const int currentExpectedNewestPacket = syncValuesAreSet and worldIsCycling ? (world_index + int(cl_interp)) : std::numeric_limits<int>::max();

		for (auto deferredMessageIter  = s_deferredMessages.begin();
		          deferredMessageIter != s_deferredMessages.end();
		          deferredMessageIter  = s_deferredMessages.erase(deferredMessageIter)
		    )
		{
			if (deferredMessageIter->first > currentExpectedNewestPacket)
			{
				break;
			}
			CL_ProcessCommand(deferredMessageIter->second);
		}
		return currentExpectedNewestPacket;
	}
}


void CL_ProcessDeferredCommands()
{
	CL_HandleCurrentDeferredMessages();
}

//
// CL_ParseCommands
//
void CL_ParseCommands(const std::optional<PacketHeaderType>& optionalHeader)
{
	// Before we move onto anything new in the net_message buffer, deal with any
	// previously-received deferred messages that have become current.
	const int currentExpectedNewestPacket = CL_HandleCurrentDeferredMessages();

	if (optionalHeader)
	{
		s_currentHeader = *optionalHeader;
		if (ThisMessageIsHighPriority())
		{
			last_svgametic = s_currentHeader.originatorTic;
		}

		// If this packet is "from the future," we'll put its decoded messages into the deferredMessages container
		// in ParseOne via ParseBuffer, but we need to make sure that we put the corresponding header in, too.  We
		// do that here, right away, so that when we eventually process the future tic's deferred messages, we handle
		// the header first.
		if (s_currentHeader.originatorTic > currentExpectedNewestPacket)
		{
			auto headerProto = MSG_Header(s_currentHeader);
			ParseResultType futureReception { .msg  = std::make_unique<decltype(headerProto)>(std::move(headerProto)),
			                                  .code = PERR_OK,
			                                  .cmd  = msg_header };
			s_deferredMessages.emplace(s_currentHeader.originatorTic, std::move(futureReception));
		}
	}

	CL_ParseBuffer(::net_message, currentExpectedNewestPacket);
}
