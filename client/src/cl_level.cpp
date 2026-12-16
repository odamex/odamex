// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// Copyright (C) 1993-1996 by id Software, Inc.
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
//	G_LEVEL
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include <set>

#include "am_map.h"
#include "c_console.h"
#include "c_dispatch.h"
#include "cl_main.h"
#include "d_event.h"
#include "d_main.h"
#include "f_finale.h"
#include "g_game.h"
#include "g_levelstate.h"
#include "g_gametype.h"
#include "g_mapinfo.h"
#include "gi.h"
#include "g_skill.h"
#include "i_system.h"
#include "i_music.h"
#include "i_time.h"
BEGIN_DISABLE_WARNING_GNU("-Wold-style-cast")
#include "minilzo.h"
END_DISABLE_WARNING_GNU
#include "m_argv.h"
#include "m_random.h"
#include "p_acs.h"
#include "p_local.h"
#include "p_saveg.h"
#include "p_setup.h"
#include "r_data.h"
#include "r_sky.h"
#include "r_interp.h"
#include "s_sound.h"
#include "s_sndseq.h"
#include "st_stuff.h"
#include "v_video.h"
#include "w_wad.h"
#include "wi_stuff.h"
#include "z_zone.h"
#include "m_wdlstats.h"
#include "i_shims.h"
#include "g_spree.h"
#include "g_deathspot.h"
#include "g_keepweapons.h"
#include "freecam.h"


#define lioffset(x)		offsetof(level_pwad_info_t,x)
#define cioffset(x)		offsetof(cluster_info_t,x)

void CL_ClearSectorSnapshots();
bool G_CheckSpot (player_t &player, const mapthing2_t& mthing);
void P_SpawnPlayer (player_t &player, const mapthing2_t& mthing);

EXTERN_CVAR(sv_fastmonsters)
EXTERN_CVAR(sv_monstersrespawn)
EXTERN_CVAR(sv_gravity)
EXTERN_CVAR(sv_aircontrol)
EXTERN_CVAR(g_resetinvonexit)
EXTERN_CVAR(sv_timelimit)
EXTERN_CVAR(cl_noclip_spectator)

// Start time for timing demos
dtime_t starttime;

// [AM] Stores the reset snapshot
FLZOMemFile	*reset_snapshot = NULL;

extern bool r_underwater;

extern int mousex, mousey, joyforward, joystrafe, joyturn, joylook, Impulse;
extern bool sendpause, sendsave, sendcenterview;
extern time_t instanceLaunchTime;

//
// G_InitNew
// Can be called by the startup code or the menu task,
// consoleplayer, displayplayer, should be set.
//
static OLumpName d_mapname;

void G_DeferedInitNew (const OLumpName& mapname)
{
	G_CleanupDemo();
	d_mapname = mapname;
	gameaction = ga_newgame;
}

void G_DeferedFullReset()
{
	G_ClearRoundKillStats();
}

void G_DeferedReset()
{
	G_ClearRoundKillStats();
}

BEGIN_COMMAND (wad) // denis - changes wads
{
	// [Russell] print out some useful info
	if (argc == 1)
	{
	    PrintFmt(PRINT_HIGH, "Usage: wad pwad [...] [deh/bex [...]]\n");
	    PrintFmt(PRINT_HIGH, "       wad iwad [pwad [...]] [deh/bex [...]]\n");
	    PrintFmt(PRINT_HIGH, "\n");
	    PrintFmt(PRINT_HIGH, "Load a wad file on the fly, pwads/dehs/bexs require extension\n");
	    PrintFmt(PRINT_HIGH, "eg: wad doom\n");

	    return;
	}

	const std::string wadstr = C_EscapeWadList(VectorArgs(argc, argv));

	if (!DefaultsLoaded)
	{
		::startupwadstring = wadstr;
		return;
	}

	if (paused)
	{
		paused = false;
		S_ResumeMusic();
	}

	C_HideConsole();

	G_LoadWadString(wadstr);

	D_StartTitle ();
	CL_QuitNetGame(NQ_SILENT);
	S_StopMusic();
	currentmusic = gameinfo.titleMusic.c_str();

	S_StartMusic(currentmusic.c_str());
}
END_COMMAND (wad)

EXTERN_CVAR(sv_allowexit)
EXTERN_CVAR(sv_nomonsters)
EXTERN_CVAR(sv_freelook)
EXTERN_CVAR(sv_allowjump)


//
// G_DoNewGame
// Is called whenever a new Singleplayer game will be started.
//
void G_DoNewGame (void)
{
	if (demoplayback)
	{
		cvar_t::C_RestoreCVars ();
		demoplayback = false;
		D_SetupUserInfo ();
	}

	CL_QuitNetGame(NQ_SILENT);

	multiplayer = false;

	// denis - single player warp (like in d_main)
	serverside = true;

	players.clear();
	players.emplace_back();
	players.front().doreborn = true;
	players.back().id = 1;
	cmdstate.SetConsolePlayerId(1);
	cmdstate.SetDisplayPlayerId(1);

	G_InitNew(d_mapname);
	gameaction = ga_nothing;
}

extern std::string defdemoname;

std::string G_GetPlayerState()
{
	if (demoplayback)
	{
		return "Viewing " + ::defdemoname;
	}

	if (consoleplayer().spectator)
	{
		return "Spectating";
	}

	if (consoleplayer().QueuePosition > 0)
	{
		return "In Queue";
	}

	if (G_IsLivesGame() and consoleplayer().lives == 0)
	{
		return "Dead";
	}

	return "In Game";
}

int64_t G_GetRoundStartTime()
{
	if (not multiplayer or demoplayback or sv_timelimit <= 0 or
	    ::levelstate.getState() == LevelState::WARMUP or
	    ::levelstate.getState() == LevelState::WARMUP_COUNTDOWN or
	    ::levelstate.getState() == LevelState::WARMUP_FORCED_COUNTDOWN)
		return instanceLaunchTime;

	return static_cast<int64_t>(std::time(nullptr)) - (::level.time / TICRATE);
}

int64_t G_GetRoundEndTime()
{
	if (not multiplayer or demoplayback or sv_timelimit <= 0 or
	    ::levelstate.getState() == LevelState::WARMUP or
	    ::levelstate.getState() == LevelState::WARMUP_COUNTDOWN or
	    ::levelstate.getState() == LevelState::WARMUP_FORCED_COUNTDOWN)
		return 0;

	int64_t const time =
		static_cast<int64_t>(std::time(nullptr)) -
		(::level.time / TICRATE) +
		(G_GetEndingTic() / TICRATE);

	return time;
}

StatusUpdate G_GameStatusUpdate()
{
	StatusUpdate update = {};
	std::string const wadlevelstr = G_GetWadMapSummary();
	std::string const mode = G_GetGameMode();
	std::string const state = G_GetPlayerState();
	std::string stats;

	if (state == "In Game" or state == "Dead")
	{
		stats = G_GetPlayerStatLineForMode();
	}

	update.current_size = G_GetCurrentPlayerCount();
	update.max_size = G_GetMaxServerPlayerCount();
	update.join_secret = "";
	update.party_id = "";
	update.start = G_GetRoundStartTime();
	update.end = G_GetRoundEndTime();
	update.privacy = Private;
	update.small_image = G_GetSmallIconForMode();
	update.small_image_text = stats; // X Kills / X Damage [[/ X Other Stats],[]...]
	update.large_image = G_GetMainIconForMode();
	update.large_image_text = wadlevelstr; // WAD, WAD | MAPXX - Map Name
	update.details = mode + G_GetScoreForModes();
	update.state = G_GetPlayerState();

	return update;
}

void G_InitNew (const char *mapname)
{
	// [RH] Remove all particles
	R_ClearParticles ();

	for (auto& player : players)
	{
		player.mo = AActor::AActorPtr();
		player.camera = AActor::AActorPtr();
		player.attacker = AActor::AActorPtr();
	}

	if (!savegamerestore)
		G_ClearSnapshots ();

	// [RH] Mark all levels as not visited
	if (!savegamerestore)
	{
		LevelInfos& levels = getLevelInfos();
		for (size_t i = 0; i < levels.size(); i++)
		{
			level_pwad_info_t& level = levels.at(i);
			level.flags &= ~LEVEL_VISITED;
		}
	}

	if (CL_FreecamAllowedOnLevel() and freecam_t::prevmap != mapname)
	{
		for (auto& freecam : freecams)
		{
			freecam.reset();
		}
		freecam_t::prevmap = mapname;
	}

	cvar_t::UnlatchCVars ();

	SpreeManager::getInstance().clearSprees();

	if (paused)
	{
		paused = false;
		S_ResumeMusic();
	}

	// If were in chasecam mode, clear out // [Toke - fix]
	if ((consoleplayer().cheats & CF_CHASECAM))
	{
		consoleplayer().cheats &= ~CF_CHASECAM;
	}

	// [RH] If this map doesn't exist, bomb out
	if (W_CheckNumForName (mapname) == -1)
	{
		I_Error("Could not find map {}\n", mapname);
	}

	const bool wantFast = sv_fastmonsters || G_GetCurrentSkill().fast_monsters;
	G_SetFast(wantFast);

	if (!savegamerestore)
	{
		M_ClearRandom ();
		ACS_WorldVars.fill(0);
		ACS_GlobalVars.fill(0);
		for (auto& globalarr : ACS_GlobalArrays)
			globalarr.clear();
		for (auto& worldarr : ACS_WorldArrays)
			worldarr.clear();
		level.time = 0;
		level.inttimeleft = 0;
	}

	AM_Stop();

	usergame = true;				// will be set false if a demo
	paused = false;
	viewactive = true;

	D_SetupUserInfo();

	level.mapname = mapname;

	// [AM}] WDL stats (for testing purposes)
	M_StartWDLLog(true);

	G_DoLoadLevel (0);
}

//
// G_DoCompleted
//
bool 			secretexit;
static int		startpos;	// [RH] Support for multiple starts per level
extern int		NoWipe;		// [RH] Don't wipe when travelling in hubs

// [RH] The position parameter to these next three functions should
//		match the first parameter of the single player start spots
//		that should appear in the next map.
static void goOn(int position)
{
	LevelInfos& levels = getLevelInfos();
	ClusterInfos& clusters = getClusterInfos();
	cluster_info_t& thiscluster = clusters.findByCluster(level.cluster);
	cluster_info_t& nextcluster = clusters.findByCluster(levels.findByName(level.nextmap).cluster);

	startpos = position;
	gameaction = ga_completed;

	if (thiscluster.cluster != 0 && (thiscluster.flags & CLUSTER_HUB))
	{
		if ((level.flags & LEVEL_NOINTERMISSION) || (nextcluster.cluster == thiscluster.cluster))
		{
			NoWipe = 4;
		}
		D_DrawIcon = "TELEICON";
	}
}

void G_ExitLevel (int position, int drawscores, bool resetinv)
{
	if (resetinv)
	{
		for (auto& player : players)
		{
			if (player.ingame())
			{
				player.doreborn = true;
			}
		}
	}

	secretexit = false;

	goOn (position);

	//gameaction = ga_completed;
}

// Here's for the german edition.
void G_SecretExitLevel (int position, int drawscores, bool resetinv)
{
	if (resetinv)
	{
		for (auto& player : players)
		{
			if (player.ingame())
			{
				player.doreborn = true;
			}
		}
	}

	// IF NO WOLF3D LEVELS, NO SECRET EXIT!
	if ( (gameinfo.flags & GI_MAPxx)
		 && (W_CheckNumForName("map31")<0))
		secretexit = false;
	else
		secretexit = true;

    goOn (position);
	//gameaction = ga_completed;
}

void G_DoCompleted (void)
{
	gameaction = ga_nothing;

	for (auto& player : players)
		if (player.ingame())
			G_PlayerFinishLevel(player);

	V_RestoreScreenPalette();
	R_ExitLevel();

	// [RH] Mark this level as having been visited
	if (!(level.flags & LEVEL_CHANGEMAPCHEAT))
	{
		getLevelInfos().findByName(level.mapname).flags |= LEVEL_VISITED;
		if(level.flags & LEVEL_SECRET)
		{
			for (auto& player : players)
				player.didsecret = true;
		}
	}

	SpreeManager::getInstance().clearSprees();

	const WinInfo& win = levelstate.getWinInfo();
	switch (win.type)
	{
		case WinInfo::WIN_EVERYBODY:
			wminfo.winner = true;
			break;
		case WinInfo::WIN_TEAM:
			wminfo.winner = consoleplayer().userinfo.team == win.id;
			break;
		case WinInfo::WIN_PLAYER:
		    wminfo.winner = std::cmp_equal(cmdstate.GetConsolePlayerId(), win.id);
			break;
		default:
			wminfo.winner = false;
	}

	AM_Stop();

	wminfo.epsd = level.cluster - 1;		// Only used for DOOM I.
	wminfo.lname0 = level.info->pname;
	wminfo.current = level.mapname;

	if (sv_gametype != GM_COOP && !(level.flags & LEVEL_CHANGEMAPCHEAT))
	{
		wminfo.next = level.mapname;
		wminfo.lname1 = level.info->pname;
	}
	else
	{
		wminfo.next.clear();

		if (!level.endpic.empty() && level.flags & LEVEL_NOINTERMISSION)
		{
			gameaction = ga_victory;
			return;
		}
		if (secretexit)
		{
			if (W_CheckNumForName (level.secretmap) != -1)
			{
				wminfo.next = level.secretmap;
				wminfo.lname1 = getLevelInfos().findByName(level.secretmap).pname;
			}
			else
			{
				secretexit = false;
			}
		}
		if (wminfo.next.empty())
		{
			wminfo.next = level.nextmap;
			wminfo.lname1 = getLevelInfos().findByName(level.nextmap).pname;
		}
	}

	wminfo.maxkills = (level.total_monsters+level.respawned_monsters);
	wminfo.maxitems = level.total_items;
	wminfo.maxsecret = level.total_secrets;
	wminfo.maxfrags = 0;
	wminfo.partime = TICRATE * level.partime;

	wminfo.plyr.resize(players.size());

	unsigned int i = 0;
	for (const auto& player : players)
	{
		wminfo.plyr[i].in = player.ingame();
		wminfo.plyr[i].skills = player.killcount;
		wminfo.plyr[i].sitems = player.itemcount;
		wminfo.plyr[i].ssecret = player.secretcount;
		wminfo.plyr[i].stime = level.time;
		//memcpy (wminfo.plyr[i].frags, players[i].frags
		//		, sizeof(wminfo.plyr[i].frags));
		wminfo.plyr[i].fragcount = player.fragcount;

		if(&player == &consoleplayer())
			wminfo.pnum = i;
		i++;
	}

	wminfo.didsecret = consoleplayer().didsecret;

	// [RH] If we're in a hub and staying within that hub, take a snapshot
	//		of the level. If we're traveling to a new hub, take stuff from
	//		the player and clear the world vars. If this is just an
	//		ordinary cluster (not a hub), take stuff from the player, but
	//		leave the world vars alone.
	LevelInfos& levels= getLevelInfos();
	ClusterInfos& clusters = getClusterInfos();
	{
		cluster_info_t& thiscluster = clusters.findByCluster(::level.cluster);
		cluster_info_t& nextcluster = clusters.findByCluster(levels.findByName(::level.nextmap).cluster);

		if (&thiscluster != &nextcluster || sv_gametype == GM_DM || !(thiscluster.flags & CLUSTER_HUB))
		{
			for (auto& player : players)
				if (player.ingame())
					G_PlayerFinishLevel(player); // take away cards and stuff

			if (nextcluster.flags & CLUSTER_HUB) {
				ACS_WorldVars.fill(0);
				for (auto& worldarr : ACS_WorldArrays)
					worldarr.clear();
				P_RemoveDefereds ();
				G_ClearSnapshots ();
			}
		}
		else
		{
			G_SnapshotLevel ();
		}

		if (!(nextcluster.flags & CLUSTER_HUB) || !(thiscluster.flags & CLUSTER_HUB))
		{
			level.time = 0;	// Reset time to zero if not entering/staying in a hub
			//level.inttimeleft = 0;
		}

		if (sv_gametype == GM_COOP)
		{
			if (level.flags & LEVEL_NOINTERMISSION && strnicmp(level.nextmap.c_str(), "EndGame", 7) == 0)
			{
				if (!multiplayer || demoplayback)
				{
					// Normal progression
					G_WorldDone();
					return;
				}
			}
			else if (&nextcluster == &thiscluster && thiscluster.flags & CLUSTER_HUB)
			{
				// Cluster progression
				G_WorldDone();
				return;
			}
		}
	}

	gamestate = GS_INTERMISSION;
	viewactive = false;

	WI_Start (&wminfo);
}



//
// G_DoLoadLevel
//
extern gamestate_t 	wipegamestate;


void G_DoLoadLevel (int position)
{
	static int lastposition = 0;

	if (position == -1)
		position = lastposition;
	else
		lastposition = position;

	cvar_t::UnlatchCVars();

	G_InitLevelLocals ();

	std::string title =
	    fmt::format("{}: \"{}" TEXTCOLOR_BOLD "\"", level.mapname, level.level_name);
	if (!level.author.empty())
		title += fmt::format(" by {}" TEXTCOLOR_BOLD, G_StripAuthorPrefix(level.author));

    PrintFmt_Bold ("\n\35\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36\36"
                 "\36\36\36\36\36\36\36\36\36\36\36\36\37\n"
                 "{}\n\n", title);

	if (wipegamestate == GS_LEVEL)
		wipegamestate = GS_FORCEWIPE;

	const bool demoscreen = (gamestate == GS_DEMOSCREEN);

	gamestate = GS_LEVEL;

	// We're entering the level state - reset the rollback history.
	rollerState = PlayerStateRoller {};

	// [SL] Hide the console unless this is just part of the demo loop
	// It's annoying to have the console close every time a new demo starts...
	if (!demoscreen)
		C_HideConsole();

	// [SL] clear the saved sector data from the last level
	OInterpolation::getInstance().resetGameInterpolation();

	G_ClearRoundKillStats();

	DeathSpotManager::getInstance().clearDeathSpots();
	KeepWeaponsManager::getInstance().clearLoadouts();

	// Set the sky map.
	// First thing, we have a dummy sky texture name,
	//	a flat. The data is in the WAD only because
	//	we look for an actual index, instead of simply
	//	setting one.
	skyflatnum = R_FlatNumForName(SKYFLATNAME);

	R_SetDefaultSky(level.skypic);

	R_InitSkiesForLevel();

	// DOOM determines the sky texture to be used
	// depending on the current episode, and the game version.
	// [RH] Fetch sky parameters from level_locals_t.
	// [ML] 5/11/06 - remove sky2 remenants
	// [SL] 2012-03-19 - Add sky2 back
	// [EB] 9/6/2024 - remove sky1 (now using SKYDEFS), sky2 left for hexen style non doublesky sky2
	// MIA TODO: remove this except for sky2 stuff (for non doublesky use of sky2)
	sky1texture = R_TextureNumForName(level.skypic);
	if (!level.skypic2.empty() && !(level.flags & LEVEL_DOUBLESKY))
	{
		sky2texture = R_TextureNumForName(level.skypic2);
		sky2scrollxdelta = level.sky2ScrollDelta;
	}
	else
	{
		sky2texture = 0;
		sky2scrollxdelta = 0;
	}
	sky2columnoffset = 0;

	// [RH] Set up details about sky rendering
	R_InitSkyMap();

	for (auto& player : players)
	{
		if (player.ingame())
		{
			if (::g_resetinvonexit || player.playerstate == PST_DEAD ||
			    player.playerstate == PST_REBORN)
			{
				player.doreborn = true;
			}
			player.playerstate = PST_ENTER;
		}

		// Properly reset Cards, Powerups, and scores.
		P_ClearPlayerCards(player);
		P_ClearPlayerPowerups(player);
		P_ClearPlayerScores(player, SCORES_CLEAR_ALL);
	}

	// initialize the msecnode_t freelist.					phares 3/25/98
	// any nodes in the freelist are gone by now, cleared
	// by Z_FreeTags() when the previous level ended or player
	// died.

	{
		extern msecnode_t *headsecnode; // phares 3/25/98
		headsecnode = NULL;

		// denis - todo - wtf is this crap?
		// [RH] Need to prevent the AActor destructor from trying to
		//		free the nodes
		AActor *actor;
		TThinkerIterator<AActor> iterator;

		while ( (actor = iterator.Next ()) )
			actor->touching_sectorlist = NULL;
	}

 	SN_StopAllSequences (); // denis - todo - equivalent?
	P_SetupLevel (level.mapname.c_str(), position);

	// [AM] Prevent holding onto stale snapshots.
	CL_ClearSectorSnapshots();

	// [SL] 2011-09-18 - Find an alternative start if the single player start
	// point is not availible.
	if (!multiplayer && !consoleplayer().mo && consoleplayer().ingame())
	{
		// Check for a co-op start point
		for (size_t n = 0; n < playerstarts.size() && !consoleplayer().mo; n++)
		{
			if (G_CheckSpot(consoleplayer(), playerstarts[n]))
				P_SpawnPlayer(consoleplayer(), playerstarts[n]);
		}

		// Check for a free deathmatch start point
		for (size_t n = 0; n < DeathMatchStarts.size() && !consoleplayer().mo; n++)
		{
			if (G_CheckSpot(consoleplayer(), DeathMatchStarts[n]))
				P_SpawnPlayer(consoleplayer(), DeathMatchStarts[n]);
		}

		for (int iTeam = 0; iTeam < NUMTEAMS; iTeam++)
		{
			TeamInfo* teamInfo = GetTeamInfo(static_cast<team_t>(iTeam));
			for (auto& teamstart : teamInfo->Starts)
			{
				if (G_CheckSpot(consoleplayer(), teamstart))
					P_SpawnPlayer(consoleplayer(), teamstart);
			}
		}
	}

	if (not cmdstate.IsFreecam())
	{
		// view the guy you are playing..
		// unless level load is from a netdemo snapshot and display is freecam
		cmdstate.ResetDisplayPlayer();
	}

	ST_Start();		// [RH] Make sure status bar knows who we are
	gameaction = ga_nothing;

	// clear cmd building stuff // denis - todo - could we get rid of this?
	Impulse = 0;
	for (size_t i = 0; i < NUM_ACTIONS; i++)
		if (i != ACTION_MLOOK && i != ACTION_KLOOK)
			Actions[i] = 0;
	joyforward = joystrafe = joyturn = joylook = 0;
	mousex = mousey = 0;
	sendpause = sendsave = paused = sendcenterview = false;

	if (timingdemo)
	{
		static bool firstTime = true;

		if (firstTime)
		{
			starttime = I_MSTime();
			firstTime = false;
		}
	}

	level.starttime = I_MSTime() * TICRATE / 1000;
	G_UnSnapshotLevel (!savegamerestore);	// [RH] Restore the state of the level.

	// clientside freecam
	if (CL_FreecamAllowedOnLevel())
	{
		freecam_t* freecam = freecam_t::getfreecam(firstcam_id);
		const std::optional<mapthing2_t> start = P_GetFirstAvailableSpawn();

		if (freecam and start.has_value() and freecam->wipedOnLevelChange())
		{
			freecam->build(start.value(), freecam->needsPosition(), cl_noclip_spectator != 0.0f);
		}

		if (not freecam and start.has_value())
		{
			auto* f = new freecam_t(firstcam_id, start.value(), cl_noclip_spectator != 0.0f);
			freecams.push_back(*f);
		}
	}	

	P_DoDeferedScripts ();	// [RH] Do script actions that were triggered on another map.

	::levelstate.reset();

	C_FlushDisplay ();
}

//
// G_WorldDone
//
void G_WorldDone()
{
	LevelInfos& levels = getLevelInfos();
	ClusterInfos& clusters = getClusterInfos();

	gameaction = ga_worlddone;

	R_ExitLevel();

	if (level.flags & LEVEL_CHANGEMAPCHEAT)
		return;

	cluster_info_t& thiscluster = clusters.findByCluster(level.cluster);

	// Sort out default options to pass to F_StartFinale
	finale_options_t options = { .music = "", .flat = "", .text = "", .pic = "" };
	options.music = !level.intermusic.empty() ? level.intermusic : thiscluster.messagemusic;

	if (!level.interbackdrop.empty())
	{
		if (W_CheckNumForName(level.interbackdrop, ns_flats) == -1)
			options.pic = level.interbackdrop;
		else
			options.flat = level.interbackdrop;
	}
	else if (!thiscluster.finalepic.empty())
	{
		options.pic = thiscluster.finalepic;
	}
	else
	{
		options.flat = thiscluster.finaleflat;
	}

	if (secretexit)
	{
		options.text = (!level.intertextsecret.empty()) ? level.intertextsecret : thiscluster.exittext;
	}
	else
	{
		options.text = (!level.intertext.empty()) ? level.intertext : thiscluster.exittext;
	}

	if (!strnicmp(level.nextmap.c_str(), "EndGame", 7))
	{
		AM_Stop();
		if (thiscluster.flags & CLUSTER_EXITTEXTISLUMP)
		{
			options.text = W_CacheLumpName<const char>(thiscluster.exittext, PU_STATIC);
		}
		F_StartFinale(options);
	}
	else
	{
		// Figure out if we took a secret exit.
		cluster_info_t& nextcluster = (secretexit) ?
			clusters.findByCluster(levels.findByName(::level.secretmap).cluster) :
			clusters.findByCluster(levels.findByName(::level.nextmap).cluster);

		if (nextcluster.cluster != level.cluster && sv_gametype == GM_COOP && options.text != "-") {
			// Only start the finale if the next level's cluster is different
			// than the current one and we're not in deathmatch.
			if (!nextcluster.entertext.empty())
			{
				// All of our options need to be from the next cluster.
				options.music = nextcluster.messagemusic;
				if (!nextcluster.finalepic.empty())
				{
					options.pic = nextcluster.finalepic;
				}
				else
				{
					options.flat = nextcluster.finaleflat;
				}
				options.text = nextcluster.entertext;

				AM_Stop();
				F_StartFinale(options);
			}
			else if (!thiscluster.exittext.empty())
			{
				AM_Stop();
				if (thiscluster.flags & CLUSTER_EXITTEXTISLUMP)
				{
					options.text = W_CacheLumpName<const char>(thiscluster.exittext, PU_STATIC);
				}
				F_StartFinale(options);
			}
		}
	}
}
