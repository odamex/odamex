// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// Copyright (C) 1993-1996 by id Software, Inc.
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
//		Player related stuff.
//		Bobbing POV/weapon, movement.
//		Pending weapon.
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include <ctime>

#include <limits.h>

#include "cmdlib.h"
#include "c_dispatch.h"
#include "d_event.h"
#include "p_local.h"
#include "s_sound.h"
#include "i_system.h"
#include "p_tick.h"
#include "gi.h"
#include "m_wdlstats.h"

#include "p_snapshot.h"
#include "g_gametype.h"

#include "p_mapformat.h"
#include "g_multikill.h"
#include "g_deathspot.h"
#include "g_keepweapons.h"

#include "freecam.h"

#include <span>

//
// Movement.
//

EXTERN_CVAR (sv_allowjump)
EXTERN_CVAR (cl_mouselook)
EXTERN_CVAR (sv_freelook)
EXTERN_CVAR (co_zdoomphys)
EXTERN_CVAR (cl_deathcam)
EXTERN_CVAR (sv_forcerespawn)
EXTERN_CVAR (sv_forcerespawntime)
EXTERN_CVAR (sv_spawndelaytime)
EXTERN_CVAR (g_lives)
EXTERN_CVAR (r_softinvulneffect)

extern bool predicting, step_mode;

static player_t nullplayer;		// used to indicate 'player not found' when searching
EXTERN_CVAR (sv_allowmovebob)
EXTERN_CVAR (sv_showplayerpowerups)
EXTERN_CVAR (cl_movebob)
EXTERN_CVAR (sv_keepweapons)

player_t &idplayer(byte id)
{
	// Put a cached lookup mechanism in here.

	// full search
	for (auto& player : players)
	{
		// Add to the cache while we search
		if (player.id == id)
			return player;
	}

	return nullplayer;
}

/**
 * Find player by netname.  Note that this search is case-insensitive.
 *
 * @param  netname Name of player to look for.
 * @return         Player reference of found player, or nullplayer.
 */
player_t &nameplayer(std::string_view netname)
{
	for (auto& player : players)
	{
		if (iequals(netname, player.userinfo.netname))
			return player;
	}

	return nullplayer;
}

bool validplayer(const player_t &ref)
{
	if (&ref == &nullplayer)
		return false;

	if (players.empty())
		return false;

	return true;
}

/**
 * @brief Clear all cards from a player.
 *
 * @param p Player to clear.
*/
void P_ClearPlayerCards(player_t& p)
{
	for (size_t i = 0; i < NUMCARDS; i++)
		p.cards[i] = false;
}

/**
 * @brief Clear all powerups from a player.
 *
 * @param p Player to clear.
 */
void P_ClearPlayerPowerups(player_t& p)
{
	for (size_t i = 0; i < NUMPOWERS; i++)
		p.powers[i] = 0;
}

/**
 * @brief Clear all scores from a player.
 *
 * @param p Player to clear.
 * @param wins True if a player's wins should be cleared as well - should
 *             usually be True unless it's a reset across rounds.
 */
void P_ClearPlayerScores(player_t& p, byte flags)
{
	if (flags & SCORES_CLEAR_WINS)
		p.roundwins = 0;

	if (flags & SCORES_CLEAR_POINTS)
	{
		p.lives = g_lives.asInt();
		p.fragcount = 0;
		p.itemcount = 0;
		p.secretcount = 0;
		p.deathcount = 0; // [Toke - Scores - deaths]
		p.monsterdmgcount = 0;
		p.killcount = 0;  // [deathz0r] Coop kills
		p.points = 0;
	}

	if (flags & SCORES_CLEAR_TOTALPOINTS)
	{
		p.totalpoints = 0;
		p.totaldeaths = 0;
	}
}

/**
 * @brief Execute the query.
 *
 * @return Results of the query.
 */
PlayerResults PlayerQuery::execute()
{
	PlayerResults results;

	// Construct a base result set from all ingame players, possibly filtered.
	for (auto& player : ::players)
	{
		if (!player.ingame() || player.spectator)
			continue;

		results.total += 1;
		if (player.userinfo.team != TEAM_NONE)
		{
			results.teamTotal[player.userinfo.team] += 1;
		}

		if (m_ready && !player.ready)
			continue;

		if (m_health && player.health <= 0)
			continue;

		if (m_lives && player.lives <= 0)
			continue;

		if (m_notLives && player.lives > 0)
			continue;

		if (m_team != TEAM_NONE && player.userinfo.team != m_team)
			continue;

		results.players.push_back(&player);
	}

	// We have no filtered players, we have our totals, there is no more
	// useful work to be done.
	if (results.players.size() == 0)
	{
		return results;
	}

	// Sort our list of players if needed.
	switch (m_sort)
	{
	case SORT_NONE:
		break;
	case SORT_FRAGS:
		std::sort(results.players.rbegin(), results.players.rend(),
			[](const player_t* a, const player_t* b){ return a->fragcount < b->fragcount; });
		if (m_sortFilter == SFILTER_MAX || m_sortFilter == SFILTER_NOT_MAX)
		{
			// Since it's sorted, we know the top fragger is at the front.
			int top = results.players.at(0)->fragcount;
			std::erase_if(results.players, [this, top](const player_t* player){
				return (m_sortFilter == SFILTER_MAX) ? player->fragcount != top
				                                     : player->fragcount == top;
			});
		}
		break;
	case SORT_LIVES:
		std::sort(results.players.rbegin(), results.players.rend(),
			[](const player_t* a, const player_t* b){ return a->lives < b->lives; });
		if (m_sortFilter == SFILTER_MAX || m_sortFilter == SFILTER_NOT_MAX)
		{
			// Since it's sorted, we know the player with top lives is at the front.
			int top = results.players.at(0)->lives;
			std::erase_if(results.players, [this, top](const player_t* player){
				return (m_sortFilter == SFILTER_MAX) ? player->lives != top
				                                     : player->lives == top;
			});
		}
		break;
	case SORT_WINS:
		std::sort(results.players.rbegin(), results.players.rend(),
			[](const player_t* a, const player_t* b){ return a->roundwins < b->roundwins; });
		if (m_sortFilter == SFILTER_MAX || m_sortFilter == SFILTER_NOT_MAX)
		{
			// Since it's sorted, we know the top winner is at the front.
			int top = results.players.at(0)->roundwins;
			std::erase_if(results.players, [this, top](const player_t* player){
				return (m_sortFilter == SFILTER_MAX) ? player->roundwins != top
				                                     : player->roundwins == top;
			});
		}
		break;
	}

	// Get the final totals.
	for (const auto& player : results.players)
	{
		results.count += 1;
		results.teamCount[player->userinfo.team] += 1;
	}

	return results;
}

/**
 * @brief Execute the query.
 *
 * @return Results of the query.
 */
PlayersView SpecQuery::execute()
{
	PlayersView rvo;

	for (auto& player : ::players)
	{
		if (!player.ingame() || !player.spectator)
			continue;

		if (m_onlyInQueue && player.QueuePosition == 0)
			continue;

		rvo.push_back(&player);
	}

	return rvo;
}


//
// P_NumPlayersInGame()
//
// Returns the number of players who are active in the current game.  This does
// not include spectators or downloaders.
//
size_t P_NumPlayersInGame()
{
	return PlayerQuery().execute().count;
}

//
// P_NumReadyPlayersInGame()
//
// Returns the number of players who are marked ready in the current game.
// This does not include spectators or downloaders.
//
size_t P_NumReadyPlayersInGame()
{
	return PlayerQuery().isReady().execute().count;
}

// P_NumPlayersOnTeam()
//
// Returns the number of active players on a team.  No specs or downloaders.
size_t P_NumPlayersOnTeam(team_t team)
{
	return PlayerQuery().onTeam(team).execute().teamTotal[team];
}

//
// P_Thrust
// Moves the given origin along a given angle.
//
void P_SideThrust (player_t& player, angle_t angle, fixed_t move)
{
	angle = (angle - ANG90) >> ANGLETOFINESHIFT;

	player.mo->momx += FixedMul (move, finecosine[angle]);
	player.mo->momy += FixedMul (move, finesine[angle]);
}

void P_ForwardThrust (player_t& player, angle_t angle, fixed_t move)
{
	angle >>= ANGLETOFINESHIFT;

	if ((player.mo->waterlevel || (player.mo->flags2 & MF2_FLY))
		&& player.mo->pitch != 0)
	{
		angle_t pitch = static_cast<angle_t>(player.mo->pitch) >> ANGLETOFINESHIFT;
		fixed_t zpush = FixedMul (move, finesine[pitch]);
		if (player.mo->waterlevel && player.mo->waterlevel < 2 && zpush < 0)
			zpush = 0;
		player.mo->momz -= zpush;
		move = FixedMul (move, finecosine[pitch]);
	}
	player.mo->momx += FixedMul (move, finecosine[angle]);
	player.mo->momy += FixedMul (move, finesine[angle]);
}

//
// P_CalcHeight
// Calculate the walking / running height adjustment
//
void P_CalcHeight (player_t& player)
{
	// Regular movement bobbing
	// (needs to be calculated for gun swing even if not on ground)
	// OPTIMIZE: tablify angle

	// killough 10/98: Make bobbing depend only on player-applied motion.
	//
	// Note: don't reduce bobbing here if on ice: if you reduce bobbing here,
	// it causes bobbing jerkiness when the player moves from ice to non-ice,
	// and vice-versa.

	if ((player.mo->flags2 & MF2_FLY) && !player.mo->onground)
	{
		player.bob = FRACUNIT / 2;
	}

	if ((serverside || !predicting) && !player.spectator)
	{
		player.bob = FixedMul (player.mo->momx, player.mo->momx)
					+ FixedMul (player.mo->momy, player.mo->momy);
		player.bob >>= 2;

		if (player.bob > MAXBOB)
			player.bob = MAXBOB;
	}

    if (player.cheats & CF_NOMOMENTUM || (!co_zdoomphys && !player.mo->onground))
	{
		player.viewz = player.mo->z + VIEWHEIGHT;

		if (player.viewz > player.mo->ceilingz-4*FRACUNIT)
			player.viewz = player.mo->ceilingz-4*FRACUNIT;

		if (player.prevviewz == 1) // don't interp first frame
			player.prevviewz = player.viewz;
		return;
	}

	int angle = (FINEANGLES/20*level.time) & FINEMASK;
	fixed_t bob;
	if (!player.spectator)
		bob = FixedMul (player.bob>>(player.mo->waterlevel > 1 ? 2 : 1), finesine[angle]);
	else
		bob = 0;

	// move viewheight
	if (player.playerstate == PST_LIVE)
	{
		player.viewheight += player.deltaviewheight;

		if (player.viewheight > VIEWHEIGHT)
		{
			player.viewheight = VIEWHEIGHT;
			player.deltaviewheight = 0;
		}
		else if (player.viewheight < VIEWHEIGHT/2)
		{
			player.viewheight = VIEWHEIGHT/2;
			if (player.deltaviewheight <= 0)
				player.deltaviewheight = 1;
		}

		if (player.deltaviewheight)
		{
			player.deltaviewheight += FRACUNIT/4;
			if (!player.deltaviewheight)
				player.deltaviewheight = 1;
		}
	}

	// [SL] Scale view-bobbing based on user's preference (if the server allows)
	if (sv_allowmovebob || (clientside && serverside))
		bob *= cl_movebob;

	player.viewz = player.mo->z + player.viewheight + bob;

	if (player.viewz > player.mo->ceilingz-4*FRACUNIT)
		player.viewz = player.mo->ceilingz-4*FRACUNIT;
	if (player.viewz < player.mo->floorz + 4*FRACUNIT)
		player.viewz = player.mo->floorz + 4*FRACUNIT;

	if (player.prevviewz == 1) // don't interp first frame
		player.prevviewz = player.viewz;
}

//
// P_PlayerLookUpDown
//
void P_PlayerLookUpDown (player_t& p)
{
	// [RH] Look up/down stuff
	if (!sv_freelook && (!p.spectator))
	{
		p.mo->pitch = 0;
	}
	else
	{
		const int look = p.cmd.pitch << 16;

		// The player's view pitch is clamped between -32 and +56 degrees,
		// which translates to about half a screen height up and (more than)
		// one full screen height down from straight ahead when view panning
		// is used.
		if (look)
		{
			if (look == INT_MIN)
			{ // center view
				p.mo->pitch = 0;
			}
			else if (look > 0)
			{ // look up
				p.mo->pitch -= look;
				if (p.mo->pitch < -ANG(32))
					p.mo->pitch = -ANG(32);
			}
			else
			{ // look down
				p.mo->pitch -= look;
				if (p.mo->pitch > ANG(56))
					p.mo->pitch = ANG(56);
			}
		}
	}
}

CVAR_FUNC_IMPL (sv_aircontrol)
{
	level.aircontrol = static_cast<fixed_t>(static_cast<float>(var) * 65536.f);
	G_AirControlChanged();
}

//
// P_MoveFreecam
//
void P_MoveFreecam (freecam_t& freecam)
{
	if (not freecam.mo)
		return;

	AActor *freecamMobj = freecam.mo;

	// Reactiontime is used to prevent movement
	//	for a bit after a teleport.
	if (freecamMobj->reactiontime)
	{
		freecamMobj->reactiontime--;
		return;
	}

	if (freecam.cmd.upmove != 0)
	{
    const int upmovefactor = 9;
		freecamMobj->momz = freecam.cmd.upmove << upmovefactor;
	}

	// Look left/right
	freecamMobj->angle += freecam.cmd.yaw << 16;

	// Look up/down stuff
	const int look = freecam.cmd.pitch << 16;

	if (look)
	{
		if (look == INT_MIN)
		{ // center view
			freecamMobj->pitch = 0;
		}
		else if (look > 0)
		{ // look up
			freecamMobj->pitch -= look;
			if (freecamMobj->pitch < -ANG(32))
				freecamMobj->pitch = -ANG(32);
		}
		else
		{ // look down
			freecamMobj->pitch -= look;
			if (freecamMobj->pitch > ANG(56))
				freecamMobj->pitch = ANG(56);
		}
	}

	if (freecam.cmd.forwardmove | freecam.cmd.sidemove)
	{
		int friction;
		const int movefactor = P_GetMoveFactor(freecamMobj, &friction);
		
		fixed_t forwardmove = (freecam.cmd.forwardmove * movefactor) >> 8;
		const fixed_t sidemove = (freecam.cmd.sidemove * movefactor) >> 8;

		if (forwardmove)
		{
			const angle_t ang = freecamMobj->angle >> ANGLETOFINESHIFT;

			if (freecamMobj->pitch != 0)
			{
				const angle_t pitch = static_cast<angle_t>(freecamMobj->pitch) >> ANGLETOFINESHIFT;
				fixed_t zpush = FixedMul(forwardmove, finesine[pitch]);
				if (freecamMobj->waterlevel and freecamMobj->waterlevel < 2 and zpush < 0)
					zpush = 0;

				freecamMobj->momz -= zpush;
				forwardmove = FixedMul(forwardmove, finecosine[pitch]);
			}
			freecamMobj->momx += FixedMul(forwardmove, finecosine[ang]);
			freecamMobj->momy += FixedMul(forwardmove, finesine[ang]);
		}
		if (sidemove)
		{
			const fixed_t ang = (freecamMobj->angle - ANG90) >> ANGLETOFINESHIFT;

			freecamMobj->momx += FixedMul(sidemove, finecosine[ang]);
			freecamMobj->momy += FixedMul(sidemove, finesine[ang]);
		}
	}

	if ((freecam.cmd.buttons & BT_JUMP) == BT_JUMP)
	{
		const int freecamJumpFactor = 3;
		freecam.mo->momz = freecamJumpFactor * FRACUNIT;
	}
}


//
// P_MovePlayer
//
void P_MovePlayer (player_t& player)
{
	if (!player.mo || player.playerstate == PST_DEAD)
		return;

	AActor *mo = player.mo;

	mo->onground = (mo->z <= mo->floorz) || (mo->flags2 & MF2_ONMOBJ);

	// [RH] Don't let frozen players move
	if (player.cheats & CF_FROZEN)
		return;

	// Move around.
	// Reactiontime is used to prevent movement
	//	for a bit after a teleport.
	if (player.mo->reactiontime)
	{
		player.mo->reactiontime--;
		return;
	}

	if (player.cmd.upmove == -32768)
	{
		// Only land if in the air
		if ((player.mo->flags2 & MF2_FLY) && player.mo->waterlevel < 2)
		{
			player.mo->flags2 &= ~MF2_FLY;
			player.mo->flags &= ~MF_NOGRAVITY;
		}
	}
	else if (player.cmd.upmove != 0)
	{
		if (player.mo->waterlevel >= 2 || player.mo->flags2 & MF2_FLY)
		{
			player.mo->momz = player.cmd.upmove << 9;

			if (player.mo->waterlevel < 2 && !(player.mo->flags2 & MF2_FLY))
			{
				player.mo->flags2 |= MF2_FLY;
				player.mo->flags |= MF_NOGRAVITY;
				if (player.mo->momz <= -39*FRACUNIT)
					S_StopSound(player.mo, CHAN_VOICE);	// Stop falling scream
			}
		}
	}

	// Look left/right
	mo->angle += player.cmd.yaw << 16;

	// Look up/down stuff
	P_PlayerLookUpDown(player);

	// killough 10/98:
	//
	// We must apply thrust to the player and bobbing separately, to avoid
	// anomalies. The thrust applied to bobbing is always the same strength on
	// ice, because the player still "works just as hard" to move, while the
	// thrust applied to the movement varies with 'movefactor'.

	if (player.cmd.forwardmove | player.cmd.sidemove)
	{
		int friction;

		int movefactor = P_GetMoveFactor (mo, &friction);
		int bobfactor = friction < ORIG_FRICTION ? movefactor : ORIG_FRICTION_FACTOR;
		if (!mo->onground && !(mo->flags2 & MF2_FLY) && !mo->waterlevel)
		{
			// [RH] allow very limited movement if not on ground.
			if (co_zdoomphys)
			{
				movefactor = FixedMul (movefactor, level.aircontrol);
				bobfactor = FixedMul (bobfactor, level.aircontrol);
			}
			else
			{
				movefactor >>= 8;
				bobfactor >>= 8;
			}
		}
		const fixed_t forwardmove = (player.cmd.forwardmove * movefactor) >> 8;
		const fixed_t sidemove = (player.cmd.sidemove * movefactor) >> 8;

		// [ML] Check for these conditions unless advanced physics is on
		if(co_zdoomphys or
		    (not co_zdoomphys and (mo->onground or (mo->flags2 & MF2_FLY) or mo->waterlevel)))
		{
			if (forwardmove)
			{
				P_ForwardThrust (player, mo->angle, forwardmove);
			}
			if (sidemove)
			{
				P_SideThrust (player, mo->angle, sidemove);
			}
		}

		if (mo->state == &states[S_PLAY])
		{
			// denis - fixme - this function might destoy player.mo without setting it to 0
			P_SetMobjState (player.mo, S_PLAY_RUN1);
		}

		if (player.cheats & CF_REVERTPLEASE)
		{
			player.cheats &= ~CF_REVERTPLEASE;
			player.camera = player.mo;
		}
	}

	// [RH] check for jump
	if (player.jumpTics)
		player.jumpTics--;

	if ((player.cmd.buttons & BT_JUMP) == BT_JUMP)
	{
		if (player.mo->waterlevel >= 2)
		{
			player.mo->momz = 4*FRACUNIT;
		}
		else if (player.mo->flags2 & MF2_FLY)
		{
			player.mo->momz = 3*FRACUNIT;
		}
		else if (sv_allowjump && player.mo->onground && !player.jumpTics)
		{
			const bool springpad = player.mo->floorsector->flags & SECF_SPRINGPAD;
      const int nextJumpDelay = 18;
			player.mo->momz += springpad ? 4*FRACUNIT : 8*FRACUNIT;

//			[SL] No jumping sound...
//			if(!player.spectator)
//				UV_SoundAvoidPlayer(player.mo, CHAN_VOICE, "player/male/jump1", ATTN_NORM);

			player.mo->flags2 &= ~MF2_ONMOBJ;
			player.jumpTics = springpad ? 0 : nextJumpDelay;
		}
	}
}

// [RH] (Adapted from Q2)
// P_FallingDamage
//
void P_FallingDamage (AActor *ent)
{
	float	delta;
	int		damage;

	if (!ent->player)
		return;		// not a player

	if (ent->flags & MF_NOCLIP)
		return;

	if ((ent->player->oldvelocity[2] < 0)
		&& (ent->momz > ent->player->oldvelocity[2])
		&& (!(ent->flags2 & MF2_ONMOBJ)
			|| !(ent->z <= ent->floorz)))
	{
		delta = static_cast<float>(ent->player->oldvelocity[2]);
	}
	else
	{
		if (!(ent->flags2 & MF2_ONMOBJ))
			return;
		delta = static_cast<float>(ent->momz - ent->player->oldvelocity[2]);
	}
	delta = delta*delta * 2.03904313e-11f;

	if (delta < 1)
		return;

	if (delta < 15)
	{
		//ent->s.event = EV_FOOTSTEP;
		return;
	}

	if (delta > 30)
	{
		damage = static_cast<int>((delta-30)/2);
		if (damage < 1)
			damage = 1;

		if (0)
			P_DamageMobj (ent, NULL, NULL, damage, MOD_FALLING);
	}
	else
	{
		//ent->s.event = EV_FALLSHORT;
		return;
	}
}

//
// P_DeathThink
// Fall on your face when dying.
// Decrease POV height to floor height.
//
#define ANG5	(ANG90/18)

void P_DeathThink (player_t& player)
{
	bool reduce_redness = true;

	P_MovePsprites (player);
	player.mo->onground = (player.mo->z <= player.mo->floorz);

	// fall to the ground
	if (player.viewheight > 6*FRACUNIT)
		player.viewheight -= FRACUNIT;

	if (player.viewheight < 6*FRACUNIT)
		player.viewheight = 6*FRACUNIT;

	player.deltaviewheight = 0;
	P_CalcHeight (player);

	// adjust the player's view to follow its attacker
	if (cl_deathcam && clientside &&
		player.attacker && player.attacker != player.mo)
	{
		angle_t angle = P_PointToAngle (player.mo->x,
								 		player.mo->y,
								 		player.attacker->x,
								 		player.attacker->y);

		angle_t delta = angle - player.mo->angle;

		if (delta < ANG5 || delta > static_cast<unsigned>(-ANG5))
			player.mo->angle = angle;
		else
		{
			if (delta < ANG180)
				player.mo->angle += ANG5;
			else
				player.mo->angle -= ANG5;

			// not yet looking at killer so keep the red tinting
			reduce_redness = false;
		}
	}

	if (player.damagecount && reduce_redness && !predicting)
		player.damagecount--;

	if(serverside)
	{
		bool force_respawn =	(!clientside && sv_forcerespawn &&
								level.time >= player.death_time + sv_forcerespawntime * TICRATE);

		// [SL] Can we respawn yet?
		int respawn_time = player.death_time + sv_spawndelaytime * TICRATE;
		bool delay_respawn =	(!clientside && level.time < respawn_time);

		// [Toke - dmflags] Old location of DF_FORCE_RESPAWN
		if (player.ingame() &&
		    ((player.cmd.buttons & BT_USE && !delay_respawn) || force_respawn) &&
		    ((g_lives && player.lives > 0) || !g_lives))
		{
			// Run (shift) + Use (space) erases your death spot so you spawn
			// at the beginning.
			if ((player.cmd.buttons & BT_USE) and (player.cmd.modifiers & MOD_RUN))
				DeathSpotManager::getInstance().eraseDeathSpot(player.id);

			// Something is standing where we would come back, so there is
			// nowhere to go yet. Stay dead until it moves.
			// A forced respawn gives up on the spot and instead uses a normal start.
			if (multiplayer and not force_respawn and
			    G_IsDeathSpotBlocked(G_CheckDeathSpot(player)))
			{
				return;
			}

			player.playerstate = PST_REBORN;

			// Granting the respawn is what earns the loadout back, so only a
			// death stashes one.
			if (::sv_keepweapons)
				KeepWeaponsManager::getInstance().setLoadout(player.id, player);
		}
	}
}

bool P_AreTeammates(const player_t &a, const player_t &b)
{
	// not your own teammate (at least for friendly fire, etc)
	if (a.id == b.id)
		return false;

	return G_IsCoopGame() ||
		  ((a.userinfo.team == b.userinfo.team) &&
		   G_IsTeamGame());
}

bool P_CanSpy(player_t &viewer, player_t &other, bool demo)
{
	// skip if out of lives in survival
	if (G_IsLivesGame() && other.lives < 1)
		return false;

	// otherwise viewers can always spy themselves.
	if (viewer.id == other.id)
		return true;

	// You cannot view those without bodies or spectators.
	if (!other.mo || other.spectator)
		return false;

	// Demo-watchers can view anybody.
	if (demo)
		return true;

	// Is the player a teammate?
	bool isTeammate = false;
	if (G_IsCoopGame())
	{
		// You are everyone's teammate in a coop game.
		isTeammate = true;
	}
	else if (G_IsTeamGame())
	{
		if (viewer.userinfo.team == other.userinfo.team)
		{
			// You are on the same team.
			isTeammate = true;
		}
		else if (G_IsLivesGame())
		{
			PlayerResults pr =
			    PlayerQuery().hasLives().onTeam(viewer.userinfo.team).execute();
			if (pr.count == 0)
			{
				// You are on a different team but your teammates are dead, so
				// it doesn't really matter if you spectate them.
				isTeammate = true;
			}
		}
	}

	if (isTeammate || viewer.spectator)
	{
		return true;
	}

	// A player who is out of lives in LMS can see everyone else
	if (::sv_gametype == GM_DM && ::g_lives && viewer.lives < 1)
		return true;

	return false;
}

void P_SetPlayerInvulnBleed(player_t& player, std::span<const int, NUMPOWERS> powers)
{
	if (sv_showplayerpowerups)
	{
		// Don't show blood if the player is invuln
		if (powers[pw_invulnerability])
			player.mo->flags |= MF_NOBLOOD;
		else
			player.mo->flags &= ~MF_NOBLOOD;
	}
}

void P_SwitchSpyOnNoLives(const player_t& player)
{
	if (clientside)
	{
		// [AM] If the player runs out of lives in an LMS gamemode, having
		//      them spectate another player after a beat is expected.
		if (::g_lives and player.lives < 1 and
		    player.id == cmdstate.GetDisplayPlayerId() and
		    level.time >= player.death_time + (TICRATE * 2) and
		    ::levelstate.getState() == LevelState::INGAME)
		{
			// CL_SpyCycle is located in cl and templated, so we use this
			// instead.
			AddCommandString("spynext");
		}
	}
}

void P_BumpPlayerCounters(player_t& player)
{
	// Counters, time dependent power ups.

	// Strength counts up to diminish fade.
	if (player.powers[pw_strength])
		player.powers[pw_strength]++;

	if (player.powers[pw_invulnerability])
		player.powers[pw_invulnerability]--;

	if (player.powers[pw_invisibility])
		player.powers[pw_invisibility]--;

	if (player.powers[pw_infrared])
		player.powers[pw_infrared]--;

	if (player.powers[pw_ironfeet])
		player.powers[pw_ironfeet]--;

	if (player.damagecount)
		player.damagecount--;

	if (player.bonuscount)
		player.bonuscount--;

	if (player.hazardcount)
		player.hazardcount--;
}

void P_SetPlayerPowerupStatuses(player_t& player, std::span<const int, NUMPOWERS> powers)
{
	if (!player.mo)
		return;

	if (powers[pw_strength])
		player.mo->statusflags |= SF_BERSERK;
	else
		player.mo->statusflags &= ~SF_BERSERK;

	if (powers[pw_invulnerability] > 4 * 32 ||
		        powers[pw_invulnerability] & 8)
		player.mo->statusflags |= SF_INVULN;
	else
		player.mo->statusflags &= ~SF_INVULN;

	if (powers[pw_invisibility] > 4 * 32 ||
			powers[pw_invisibility] & 8)
		player.mo->statusflags |= SF_INVIS;
	else
		player.mo->statusflags &= ~SF_INVIS;

	if (powers[pw_infrared] > 4 * 32 ||
			powers[pw_infrared] & 8)
		player.mo->statusflags |= SF_INFRARED;
	else
		player.mo->statusflags &= ~SF_INFRARED;

	if (powers[pw_ironfeet] > 4 * 32 ||
			powers[pw_ironfeet] & 8)
		player.mo->statusflags |= SF_IRONFEET;
	else
		player.mo->statusflags &= ~SF_IRONFEET;

	if (powers[pw_allmap])
		player.mo->statusflags |= SF_ALLMAP;
	else
		player.mo->statusflags &= ~SF_ALLMAP;

	P_SetPlayerInvulnBleed(player, powers);
}

//
// P_FreecamThink
//
void P_FreecamThink(freecam_t& freecam)
{
	if (not freecam.mo)
	{
		PrintFmt("Warning: freecam does not have a valid Actor, resetting to consoleplayer\n");
		cmdstate.ResetDisplayPlayer();
		return;
	}

	P_MoveFreecam(freecam);

	// calc height
	freecam.mo->z = std::min(freecam.mo->z, freecam.mo->ceilingz - (freecam.mo->height * 2));
	freecam.mo->z = std::max(freecam.mo->z, freecam.mo->floorz);
	freecam.mo->viewz = freecam.mo->z + freecam.mo->height;

	// A special event has no other buttons.
	if (freecam.cmd.buttons & BT_SPECIAL)
		freecam.cmd.buttons = 0;
}


//
// P_PlayerThink
//
void P_PlayerThink (player_t& player)
{
	weapontype_t newweapon;

	// [SL] 2011-10-31 - Thinker called before the client has received a message
	// to spawn a mobj from the server.  Just bail from this function and
	// hope the client receives the spawn message at a later time.
	if (!player.mo && clientside && multiplayer)
	{
		DPrintFmt("Warning: P_PlayerThink called for player {} without a valid Actor.\n",
				  player.userinfo.netname);
		return;
	}
	else if (!player.mo)
		I_Error("No player {} start\n", player.id);

	player.xviewshift = 0;		// [RH] Make sure view is in right place
	player.prevviewz = player.viewz;
	player.mo->prevangle = player.mo->angle;
	player.mo->prevpitch = player.mo->pitch;

	// fixme: do this in the cheat code
	if (player.cheats & CF_NOCLIP)
		player.mo->flags |= MF_NOCLIP;
	else
		player.mo->flags &= ~MF_NOCLIP;

	if (player.cheats & CF_FLY)
		player.mo->flags |= MF_NOGRAVITY, player.mo->flags2 |= MF2_FLY;
	else
		player.mo->flags &= ~MF_NOGRAVITY, player.mo->flags2 &= ~MF2_FLY;

	// chain saw run forward
	if (player.mo->flags & MF_JUSTATTACKED)
	{
		player.cmd.yaw = 0;
		player.cmd.forwardmove = 0xc800/2;
		player.cmd.sidemove = 0;
		player.mo->flags &= ~MF_JUSTATTACKED;
	}

	P_TicMultiKill(player);

	if (player.playerstate == PST_DEAD)
	{
		P_DeathThink(player);
		P_SwitchSpyOnNoLives(player);
		return;
	}

	P_MovePlayer (player);
	P_CalcHeight (player);

	if (player.mo->subsector &&
		(player.mo->subsector->sector->special ||
		player.mo->subsector->sector->damageamount ||
		player.mo->subsector->sector->flags & SECF_SECRET))
		map_format.player_in_special_sector(player);

	// Check for weapon change.

	// A special event has no other buttons.
	if (player.cmd.buttons & BT_SPECIAL)
		player.cmd.buttons = 0;

	if ((player.cmd.buttons & BT_CHANGE) || player.cmd.impulse >= 50)
	{
		// [RH] Support direct weapon changes
		if (player.cmd.impulse) {
			newweapon = static_cast<weapontype_t>(player.cmd.impulse - 50);
		} else {
			// The actual changing of the weapon is done
			//	when the weapon psprite can do it
			//	(read: not in the middle of an attack).
			newweapon = static_cast<weapontype_t>((player.cmd.buttons&BT_WEAPONMASK)>>BT_WEAPONSHIFT);

			if (newweapon == wp_fist
				&& player.weaponowned[wp_chainsaw]
				&& !(player.readyweapon == wp_chainsaw
					 && player.powers[pw_strength]))
			{
				newweapon = wp_chainsaw;
			}

			if (newweapon == wp_shotgun
				&& player.weaponowned[wp_supershotgun]
				&& player.readyweapon != wp_supershotgun)
			{
				newweapon = wp_supershotgun;
			}
		}

		if ((newweapon >= 0 && newweapon < NUMWEAPONS)
			&& player.weaponowned[newweapon]
			&& newweapon != player.readyweapon)
		{
			// NEVER go to plasma or BFG in shareware,
			if ((newweapon != wp_plasma && newweapon != wp_bfg)
			|| (gamemode != shareware) )
			{
				player.pendingweapon = newweapon;
			}
		}
	}

	// check for use
	if (player.cmd.buttons & BT_USE)
	{
		if (!player.usedown)
		{
			P_UseLines (player);
			player.usedown = true;
		}
	}
	else
		player.usedown = false;

	// cycle psprites
	P_MovePsprites (player);

	P_BumpPlayerCounters(player);

	if (not player.powers[pw_invisibility])
		player.mo->flags &= ~MF_SHADOW;

	// For offline/chase cam
	P_SetPlayerPowerupStatuses(player, player.powers);

	if (player.hazardcount && not (::level.time % player.hazardinterval) && player.hazardcount > 16 * TICRATE)
		P_DamageMobj(player.mo, NULL, NULL, 5);

	// Handling colormaps.
	if (displayplayer().powers[pw_invulnerability])
	{
		if (displayplayer().powers[pw_invulnerability] > 4*32
			|| (displayplayer().powers[pw_invulnerability]&8) )
			if (r_softinvulneffect)
				displayplayer().fixedcolormap = 1;
			else
				displayplayer().fixedcolormap = INVERSECOLORMAP;
		else
			displayplayer().fixedcolormap = 0;
	}
	else if (player.powers[pw_infrared])
	{
		if (player.powers[pw_infrared] > 4*32
			|| (player.powers[pw_infrared]&8) )
		{
			// almost full bright
			player.fixedcolormap = 1;
		}
		else
			player.fixedcolormap = 0;
	}
	else
		player.fixedcolormap = 0;

	// Handle air supply
	if (player.mo->waterlevel < 3 || player.powers[pw_ironfeet] || player.cheats & CF_GODMODE)
	{
		player.air_finished = level.time + level.airsupply * TICRATE;
	}
	else if (level.airsupply != 0 && player.air_finished <= level.time && !(level.time & 31))
	{
		P_DamageMobj (player.mo, NULL, NULL, 2 + 2*((level.time-player.air_finished)/TICRATE), MOD_WATER, DMG_NO_ARMOR);
	}

	// [BC] Handle WDL Beacon
	if (serverside && player.ingame() && !player.spectator && player.mo->health > 0)
	{
		if (P_AtInterval(5))
		{
			M_LogWDLEvent(WDL_EVENT_PLAYERBEACON, &player, NULL, player.mo->angle / 4, 0,
			              0, 0);
		}
	}
}

#define CASE_STR(str) case str : return #str

fixed_t P_TickWeaponBobX()
{
	// Update bob - this happens once per gametic
	player_t& player = displayplayer();
	const float bob_amount =
		((clientside && sv_allowmovebob) || (clientside && serverside)) ? cl_movebob
		: 1.0f;

	return P_CalculateWeaponBobX(player, bob_amount);
}

fixed_t P_TickWeaponBobY()
{
	// Update bob - this happens once per gametic
	player_t& player = displayplayer();
	const float bob_amount =
		((clientside && sv_allowmovebob) || (clientside && serverside)) ? cl_movebob
		: 1.0f;

	return P_CalculateWeaponBobY(player, bob_amount);
}

const char* PlayerState(size_t state)
{
	statenum_t st = static_cast<statenum_t>(state);

	switch (st)
	{
		CASE_STR(S_PLAY);
		CASE_STR(S_PLAY_RUN1);
		CASE_STR(S_PLAY_RUN2);
		CASE_STR(S_PLAY_RUN3);
		CASE_STR(S_PLAY_RUN4);
		CASE_STR(S_PLAY_ATK1);
		CASE_STR(S_PLAY_ATK2);
		CASE_STR(S_PLAY_PAIN);
		CASE_STR(S_PLAY_PAIN2);
		CASE_STR(S_PLAY_DIE1);
		CASE_STR(S_PLAY_DIE2);
		CASE_STR(S_PLAY_DIE3);
		CASE_STR(S_PLAY_DIE4);
		CASE_STR(S_PLAY_DIE5);
		CASE_STR(S_PLAY_DIE6);
		CASE_STR(S_PLAY_DIE7);
		CASE_STR(S_PLAY_XDIE1);
		CASE_STR(S_PLAY_XDIE2);
		CASE_STR(S_PLAY_XDIE3);
		CASE_STR(S_PLAY_XDIE4);
		CASE_STR(S_PLAY_XDIE5);
		CASE_STR(S_PLAY_XDIE6);
		CASE_STR(S_PLAY_XDIE7);
		CASE_STR(S_PLAY_XDIE8);
		CASE_STR(S_PLAY_XDIE9);
	default:
		return "Unknown";
	}
}

#define STATE_NUM(mo) (mo->state->statenum)

BEGIN_COMMAND(cheat_players)
{
	PrintFmt("== PLAYERS ==");

	int dead = 0;

	AActor* mo;
	TThinkerIterator<AActor> iterator;
	while ((mo = iterator.Next()))
	{

		if (mo->type == MT_PLAYER)
		{
			if (STATE_NUM(mo) == S_PLAY_DIE7 || STATE_NUM(mo) == S_PLAY_XDIE9)
			{
				dead += 1;
				continue;
			}

			if (mo->player)
			{
				PrintFmt("{:03d}: {}\n", mo->player->id,
				         mo->player->userinfo.netname);
			}
			else
			{
				PrintFmt("???: ???\n");
			}
			PrintFmt("State: {}\n", PlayerState(mo->state->statenum));
			PrintFmt("{}, {}, {}\n", FIXED2FLOAT(mo->x), FIXED2FLOAT(mo->y),
			         FIXED2FLOAT(mo->z));
		}
	}

	PrintFmt("== Skipped {} dead players ==\n", dead);
}
END_COMMAND(cheat_players)

namespace
{
	void UpdateMuteState(size_t argc, char** argv, const char* actionVerb, bool isMuting)
	{
		for (size_t i = 1; i < argc; ++i)
		{
			const auto playerId = ParseNum<decltype(std::declval<player_t>().id)>(argv[i]);
			if (not playerId or *playerId == cmdstate.GetConsolePlayerId())
			{
				PrintFmt("Invalid player ID: {}\n", argv[i]);
				continue;
			}

			player_t& player = idplayer(*playerId);
			if (not validplayer(player))
			{
				PrintFmt("Invalid player ID: {}\n", argv[i]);
				continue;
			}

			player.isExplicitlyMuted = isMuting;

			PrintFmt("{} player {}: {}\n", actionVerb, *playerId, player.userinfo.netname);
		}
	}

	bool ValidateMuteSupport(const char* muteOrUnmute)
	{
		// TODO:  server-side muting
		if (not clientside)
		{
			PrintFmt("Server-side {} is not yet supported.\n", muteOrUnmute);
			return false;
		}

		if (simulated_connection or demoplayback)
		{
			PrintFmt("{} disabled during demo playback.\n", muteOrUnmute);
			return false;
		}

		if (not multiplayer)
		{
			PrintFmt("{} requires a multiplayer game.\n", muteOrUnmute);
			return false;
		}

		return true;
	}
}

BEGIN_COMMAND(mute)
{
	if (not ValidateMuteSupport("mute"))
		return;

	if (argc > 1)
	{
		UpdateMuteState(argc, argv, "Muted", true);
	}
	else
	{
		// Initially the intent was to take either number or name, but then I realized that
		// allowing name opens up opportunities for scoundrels to be sneaky.  So we only
		// accept player numbers.
		//
		PrintFmt("Usage: mute <player number>...\n"
		         "  players:\n");

		int alreadyMutedCount = 0;
		int eligibleCount     = 0;

		for (auto& player : players)
		{
			if (not (player.id == cmdstate.GetConsolePlayerId() or player.isExplicitlyMuted))
			{
				++eligibleCount;
				PrintFmt("    {}. {}\n", static_cast<uint32_t>(player.id), player.userinfo.netname);
			}

			if (player.isExplicitlyMuted)
			{
				++alreadyMutedCount;
			}
		}

		if (eligibleCount == 0 and alreadyMutedCount == 0)
		{
			PrintFmt("    No mutable players: Cannot mute self\n");
		}
		if (alreadyMutedCount > 0)
		{
			// If we printed actual players, add an extra newline before the "hid" message
			// as an eye-catcher to ensure that the last name in the list doesn't visually
			// "blend into" the "hid" message.
			if (eligibleCount > 0)
			{
				PrintFmt("\n");
			}
			PrintFmt("    hid {} muted player{}.  See 'unmute' command to unmute.\n",
			         alreadyMutedCount,
			         alreadyMutedCount > 1 ? "s" : "");
		}
	}
}
END_COMMAND(mute)

BEGIN_COMMAND(unmute)
{
	if (not ValidateMuteSupport("unmute"))
		return;

	if (argc > 1)
	{
		UpdateMuteState(argc, argv, "Unmuted", false);
	}
	else
	{
		// We only take id numbers.
		PrintFmt("Usage: unmute <player number>...\n"
		         "  muted players:\n");

		int mutedCount = 0;
		for (auto& player : players)
		{
			if (player.isExplicitlyMuted)
			{
				++mutedCount;
				PrintFmt("    {}. {}\n", static_cast<uint32_t>(player.id), player.userinfo.netname);
			}
		}

		if (mutedCount == 0)
		{
			PrintFmt("    no muted players.\n");
		}
	}
}
END_COMMAND(unmute)

void player_t::Serialize (FArchive &arc)
{
	size_t i;

	if (arc.IsStoring ())
	{ // saving to archive
		arc << id
			<< playerstate
			<< spectator
//			<< deadspectator
			<< cmd
			<< userinfo
			<< viewz
			<< viewheight
			<< deltaviewheight
			<< bob
			<< health
			<< armorpoints
			<< armortype
			<< backpack
			<< lives
			<< roundwins
			<< fragcount
			<< readyweapon
			<< pendingweapon
			<< attackdown
			<< usedown
			<< cheats
			<< refire
			<< killcount
			<< itemcount
			<< secretcount
			<< damagecount
			<< bonuscount
			<< didsecret
			<< points
			/*<< attacker->netid*/
			<< extralight
			<< fixedcolormap
			<< xviewshift
			<< jumpTics
			<< death_time
			<< air_finished
			<< isExplicitlyMuted;
		for (i = 0; i < NUMPOWERS; i++)
			arc << powers[i];
		for (i = 0; i < NUMCARDS; i++)
			arc << cards[i];
		for (i = 0; i < NUMWEAPONS; i++)
			arc << weaponowned[i];
		for (i = 0; i < NUMAMMO; i++)
			arc << ammo[i] << maxammo[i];
		for (i = 0; i < NUMPSPRITES; i++)
			arc << psprites[i];
		for (i = 0; i < 3; i++)
			arc << oldvelocity[i];
	}
	else
	{ // Restoring from archive
		UserInfo dummyuserinfo;

		arc >> id
			>> playerstate
			>> spectator
//			>> deadspectator
			>> cmd
			>> userinfo // Q: Would it be better to restore the userinfo from the archive?
			>> viewz
			>> viewheight
			>> deltaviewheight
			>> bob
			>> health
			>> armorpoints
			>> armortype
			>> backpack
			>> lives
			>> roundwins
			>> fragcount
			>> readyweapon
			>> pendingweapon
			>> attackdown
			>> usedown
			>> cheats
			>> refire
			>> killcount
			>> itemcount
			>> secretcount
			>> damagecount
			>> bonuscount
			>> didsecret
			>> points
			/*>> attacker->netid*/
			>> extralight
			>> fixedcolormap
			>> xviewshift
			>> jumpTics
			>> death_time
			>> air_finished
			>> isExplicitlyMuted;
		for (i = 0; i < NUMPOWERS; i++)
			arc >> powers[i];
		for (i = 0; i < NUMCARDS; i++)
			arc >> cards[i];
		for (i = 0; i < NUMWEAPONS; i++)
			arc >> weaponowned[i];
		for (i = 0; i < NUMAMMO; i++)
			arc >> ammo[i] >> maxammo[i];
		for (i = 0; i < NUMPSPRITES; i++)
			arc >> psprites[i];
		for (i = 0; i < 3; i++)
			arc >> oldvelocity[i];

		camera = mo;

//		if (&consoleplayer() != this)
//			userinfo = dummyuserinfo;
	}
}

player_t::player_t() :
	id(0),
	playerstate(PST_LIVE),
	mo(AActor::AActorPtr()),
	cmd(ticcmd_t()),
	cmdqueue(),
	userinfo(UserInfo()),
	fov(90.0),
	viewz(0 << FRACBITS),
	prevviewz(0 << FRACBITS),
	viewheight(0 << FRACBITS),
	deltaviewheight(0 << FRACBITS),
	bob(0 << FRACBITS),
	health(0),
	armorpoints(0),
	armortype(0),
	backpack(false),
	lives(0),
	roundwins(0),
	points(0),
	fragcount(0),
	deathcount(0),
	monsterdmgcount(0),
	killcount(0),
	itemcount(0),
	secretcount(0),
	pendingweapon(wp_fist),
	readyweapon(wp_fist),
	psprnum(0),
	pendingweaponMonitor{ pendingweapon },
	readyweaponMonitor  { readyweapon },
	weaponOwnedMonitors { weaponowned },
	ammoMonitors        { ammo },
	maxAmmoMonitors     { maxammo },
	powerMonitors       { powers },
	pspriteMonitors     { psprites },
	cheats(0),
	refire(0),
	damagecount(0),
	bonuscount(0),
	extralight(0),
	fixedcolormap(0),
	xviewshift(0),
	jumpTics(0),
	death_time(0),
	suicidedelay(0),
	camera(AActor::AActorPtr()),
	air_finished(0),
	GameTime(0),
	JoinTime(time_t()),
	ping(0),
	last_received(0),
	tic(-1),
	snapshots(PlayerSnapshotManager()),
	spying(0),
	spectator(false),
	joindelay(0),
	timeout_callvote(0),
	timeout_vote(0),
	ready(false),
	timeout_ready(0),
	prefcolor(argb_t(0, 0, 0, 0)),
	blend_color(argb_t(0, 0, 0, 0)),
	doreborn(false),
	QueuePosition(0),
	hazardcount(0),
	hazardinterval(0),
	LastMessage(LastMessage_s()),
	isExplicitlyMuted(false),
	playerInfoIsRequested(false),
	serverRefreshRequestsAreEnabled(false),
	client{}
{
	cmd.clear();
	powers.fill(0);
	cards.fill(false);
	flags.fill(false);
	weaponowned.fill(false);
	ammo.fill(false);
	maxammo.fill(false);

	// Can't put this in initializer list?
	attacker = AActor::AActorPtr();

	const pspdef_t zeropsp = { .statenum = S_NULL, .tics = 0, .sx = 0, .sy = 0 };
	psprites.fill(zeropsp);
	ArrayInit(oldvelocity, 0);

	LastMessage.Time = 0;
	LastMessage.Message = "";

	ArrayInit(netcmds, ticcmd_t());
}

player_t::~player_t()
{
}
