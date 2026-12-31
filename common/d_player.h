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
//	D_PLAYER
//
//-----------------------------------------------------------------------------

#pragma once

#include <deque>
#include <list>
#include <memory>
#include <memory_resource>
#include <queue>

#include <time.h>

// Finally, for odd reasons, the player input
// is buffered within the player data struct,
// as commands per game tick.
#include "d_ticcmd.h"

// The player data structure depends on a number
// of other structs: items (internal inventory),
// animation states (closely tied to the sprites
// used to represent them, unfortunately).
#include "d_items.h"
#include "p_pspr.h"

// In addition, the player is just a special
// case of the generic moving object/actor.
#include "actor.h"

#include "d_netinf.h"
#include "i_net.h"

#include "p_snapshot.h"
#include "clc_message.h"

#include "OdaMessenger.h"
#include "LatchedItemMonitor.h"
#include "PspriteStateType.h"

#include "p_horde.h"
#include "freecam.h"

struct client_t
{
	std::unique_ptr<std::pmr::unsynchronized_pool_resource> pool     { std::make_unique<std::pmr::unsynchronized_pool_resource>() };
	std::unique_ptr<OdaMessenger>                           messenger{ std::make_unique<OdaMessenger>(pool) };

	netadr_t    address           { };
	short       version           { 0 };    // protocol version supported by the client
	int         packedversion     { 0 };
	int         last_received     { 0 };    // for timeouts
	int         lastclientcmdtic  { 0 };
	std::string digest            { };          // randomly generated string that the client must use for any hashes it sends back
	bool        allow_rcon        { false };    // allow remote admin
	bool        displaydisconnect { true  };    // display disconnect message when disconnecting
	bool        isFlushing        { false };    // TODO: fold this into the protocol state machine.  Indicates that we're driving down to 0 unacked messages.

	struct download_t
	{
		std::string name         { };
		std::string md5          { };
		unsigned int next_offset { 0 };
	} download;

	client_t() = default;

	// Clients are not copyable.  They can be moved, but not copied.
	client_t(const client_t &other)            = delete;
	client_t& operator=(const client_t& other) = delete;

	client_t(client_t&&)            = default;
	client_t& operator=(client_t&&) = default;
};

//
// Player states.
//
typedef enum
{
	// Connecting or hacking
	PST_CONTACT,

	// Stealing or pirating
	PST_DOWNLOAD,

	// Staling or loitering
	PST_SPECTATE,

	// Spying or remote server administration
	PST_STEALTH_SPECTATE,

	// Playing or camping.
	PST_LIVE,

	// Dead on the ground, view follows killer.
	PST_DEAD,

	// Ready to restart/respawn???
	PST_REBORN,

	// These are cleaned up at the end of a frame
	PST_DISCONNECT,

    // [BC] Entered the game
	PST_ENTER

} playerstate_t;


//
// Player internal flags, for cheats and debug.
//
typedef enum
{
	CF_NOCLIP =			(1 << 0), // No clipping, walk through barriers.
	CF_GODMODE =		(1 << 1), // No damage, no health loss.
	CF_NOMOMENTUM =		(1 << 2), // Not really a cheat, just a debug aid.
	CF_NOTARGET =		(1 << 3), // [RH] Monsters don't target
	CF_FLY =			(1 << 4), // [RH] Flying player
	CF_CHASECAM =		(1 << 5), // [RH] Put camera behind player
	CF_FROZEN =			(1 << 6), // [RH] Don't let the player move
	CF_REVERTPLEASE =	(1 << 7), // [RH] Stick camera in player's head if he moves
	CF_BUDDHA =			(1 << 8), // [Ch0wW] Buddha Cheatcode
} cheat_t;

inline constexpr int ReJoinDelay = TICRATE * 5;
inline constexpr int SuicideDelay = TICRATE * 10;

inline constexpr int BACKUPTICS = 12;

// psprite_authority_tic when the server has never told us a player's psprites.
inline constexpr int PSPRITE_AUTHORITY_NONE = -1;

class player_t
{
public:
	void Serialize (FArchive &arc);

	[[nodiscard]] bool ingame() const
	{
		return playerstate == PST_LIVE ||
				playerstate == PST_DEAD ||
				playerstate == PST_REBORN ||
				playerstate == PST_ENTER;
	}

	// player identifier on server
	byte		id;

	// current player state, see playerstate_t
	byte		playerstate;

	AActor::AActorPtr	mo;

	struct ticcmd_t cmd;                                // the ticcmd currently being processed
	std::deque<odaproto::clc::PlayerInput> cmdqueue;    // all received Player Inputs

	// [RH] who is this?
	UserInfo	userinfo;

	// FOV in degrees
	float		fov;
	// Focal origin above r.z
	fixed_t		viewz;
	fixed_t		prevviewz;
	// Base height above floor for viewz.
	fixed_t		viewheight;
    // Bob/squat speed.
	fixed_t		deltaviewheight;
    // bounded/scaled total momentum.
	fixed_t		bob;

	// Player health is kept in sync with mo->health -
	// health bonuses and damage are applied to both.
	int			health;
	int			armorpoints;
    // Armor type is 0-2.
	int			armortype;

    // Power ups. invinc and invis are tic counters.
	std::array<int, NUMPOWERS> powers;
	std::array<bool, NUMCARDS> cards;
	bool		backpack;

	// [AM] Lives left.
	int			lives;
	// [AM] Rounds won in round-based games.
	int			roundwins;
	// [Toke - CTF] Points in a special game mode
	int			points;
	// [Toke - CTF - Carry] Remembers the flag when grabbed
	std::array<bool, NUMTEAMS> flags;

    // Frags, deaths, monster kills
	int			fragcount;
	int			deathcount;
	int			monsterdmgcount;
	int			killcount, itemcount, secretcount;		// for intermission

	bool		didsecret;	// player has completed a secret level -- for ID24 intermissions

	// Total points/frags that aren't reset after rounds. Used for LMS/TLMS/LMSCTF.
	int totalpoints;
	// Total Deaths that are seen only on Rounds without lives.
	int totaldeaths;

    // Is wp_nochange if not changing.
	weapontype_t	pendingweapon;
	weapontype_t	readyweapon;

	std::array<bool, NUMWEAPONS>      weaponowned;
	std::array<int, NUMAMMO>          ammo;
	std::array<int, NUMAMMO>          maxammo;
	int                               psprnum;
	std::array<pspdef_t, NUMPSPRITES> psprites;     // Overlay view sprites (gun, etc).

	// The gametic we last had authoritative psprites for this player, or
	// PSPRITE_AUTHORITY_NONE if we never have.
	// Used to tell whether their weapon still needs guessing at.
	// Client only
	int                               psprite_authority_tic { PSPRITE_AUTHORITY_NONE };

	// This is the comparator for the psprite latch vs the real data value.
	// We specifically ONLY compare the statenum and not the tics because we don't want to trigger
	// the PlayerPsprite message unless the state number has changed - we're happy to just let the
	// client always dead-reckon the tics.
	struct PspriteEquals
	{
		bool operator()(const PspriteStateType& i_latch, const pspdef_t& i_psp) const
		{
			return i_latch.statenum == i_psp.statenum;
		}
	};

	LatchedItemMonitor<weapontype_t>            pendingweaponMonitor;
	LatchedItemMonitor<weapontype_t>            readyweaponMonitor;
	LatchedItemArrayMonitor<bool, NUMWEAPONS>   weaponOwnedMonitors;
	LatchedItemArrayMonitor<int, NUMAMMO>       ammoMonitors;
	LatchedItemArrayMonitor<int, NUMAMMO>       maxAmmoMonitors;
	LatchedItemArrayMonitor<int, NUMPOWERS>     powerMonitors;
	LatchedItemArrayMonitor<pspdef_t,
	                        NUMPSPRITES,
	                        PspriteStateType,
	                        PspriteEquals>      pspriteMonitors;

    // True if button down last tic.
	bool attackdown = false;
	bool usedown    = false;

	// Bit flags, for cheats and debug.
    // See cheat_t, above.
	uint32_t cheats;

	// Refired shots are less accurate.
	short		refire;

	// For screen flashing (red or bright).
	int			damagecount, bonuscount;

    // Who did damage (NULL for floors/ceilings).
	AActor::AActorPtrCounted attacker;

    // So gun flashes light up areas.
	int			extralight;
										// Current PLAYPAL, ???
	int			fixedcolormap;			//  can be set to REDCOLORMAP for pain, etc.

	int			xviewshift;				// [RH] view shift (for earthquakes)

	int			jumpTics;				// delay the next jump for a moment

	int			death_time;				// [SL] Record time of death to enforce respawn delay if needed
	int			suicidedelay;			// Ch0wW - Time between 2 suicides.
	fixed_t		oldvelocity[3];			// [RH] Used for falling damage

	AActor::AActorPtr camera;			// [RH] Whose eyes this player sees through

	int			air_finished;			// [RH] Time when you start drowning

	int			GameTime;				// [Dash|RD] Length of time that this client has been in the game.
	time_t		JoinTime;				// [Dash|RD] Time this client joined.
    int         ping;                   // [Fly] guess what :)
	int         last_received;

	int         tic;					// client-side gametic last update for player was received

	PlayerSnapshotManager snapshots;	// Previous player positions

	byte		spying;					// [SL] id of player being spynext'd by this player
	bool		spectator;				// [GhostlyDeath] spectating?
//	bool		deadspectator;			// [tm512] spectating as a dead player?
	int			joindelay;			// Number of tics to delay player from rejoining
	int			timeout_callvote;       // [AM] Tic when a vote last finished.
	int			timeout_vote;           // [AM] Tic when a player last voted.

	bool		ready;					// [AM] Player is ready.
	int			timeout_ready;          // [AM] Tic when a player last toggled his ready state.

	argb_t		prefcolor;			// Nes - Preferred color. Server only.

	argb_t		blend_color;			// blend color for the sector the player is in
	bool		doreborn;

	byte        QueuePosition;            //Queue position to join game. 0 means not in queue

	std::unordered_set<uint32_t> requestedNetIdUpdates;   // IDs of mobjs for which this player is requesting an update.

	// zdoom
	int hazardcount;
	byte hazardinterval;

	// For flood protection
	struct LastMessage_s
	{
		dtime_t		Time;
		std::string	Message;
	} LastMessage;

	// Server:  N/A         [todo: server-side voted mute]
	// Client:  The local player explicitly muted this person.
	bool isExplicitlyMuted;

	// Server:  Queue of elevated-priority mobjs to spawn during the player message write operation.
	// Client:  N/A
	std::queue<AActor::AActorPtr>           mobjsToSpawn;   // std::queue because we may not pop everything off this tic.

	// Server:  N/A
	// Client:  The set of mobjs for which we need to request out-of-cycle "ghostbuster" updates.
	std::unordered_set<AActor::AActorPtr>   mobjsToUpdate;

	// Server:  For prioritization of mobj updates from server to client.
	// Client:  For prioritization of mobj "ghostbuster" requests to the server.
	struct ActorDistanceType
	{
		AActor* actorPtr;
		int64_t distanceSquared;

		ActorDistanceType(AActor* i_actorPtr, int64_t i_distanceSquared) : actorPtr(i_actorPtr), distanceSquared(i_distanceSquared) {}
	};
	std::vector<ActorDistanceType> sortedMobjs;
	std::vector<const AActor*>     onDemandMobjs;

	// Client:  Sectors that have gone from non-moving to moving as a result of true prediction ahead of the server.
	// Server:  Sectors that the client has truly predicted going into motion, which will need correction if not actually in motion.
	//          NOTE:  This validation needs to be associated with tic because of the input queueing!
	//                 We do NOT want to validate prematurely lest we create sector hell for them.  For this reason
	//                 the server queues up the validation requests with the Player Inputs, and the one we see
	//                 here is the "active" one that correlates with cmd.
	std::unordered_set<size_t, std::identity> predictedSectorMotionStart;

	// Client:  Indicate that we want the server to send us a PlayerInfo for inventory validation.
	//          Cleared when the command is packed.
	// Server:  If set true, send a reliable PlayerInfo message back to the client.  Cleared when
	//          the PlayerInfo is packed.
	bool playerInfoIsRequested;
	void RequestInventoryCheckFromServer() { playerInfoIsRequested = serverRefreshRequestsAreEnabled; }

	// Client:  Indicates that the netcode should generate requests to the server for on-demand refreshes
	//          for the sake of prediction rollbacks and on-demand mobj updates.
	// Server:  N/A
	bool serverRefreshRequestsAreEnabled;

	hordeInfo_t hordeInfo;

	client_t client;

	struct ticcmd_t netcmds[BACKUPTICS];

	[[nodiscard]] int GetPlayerNumber() const
	{
		return id - 1;
	}

	player_t();

	~player_t();


};

// Bookkeeping on players - state.
typedef std::list<player_t> Players;
inline Players players;

// Player taking events, and displaying.
player_t		&consoleplayer();
// Player displaying. Warning - this returns the nullplayer when freecam is active
player_t		&displayplayer();
player_t		&idplayer(byte id);
player_t		&nameplayer(std::string_view netname);
bool			validplayer(const player_t &ref);

// A helper spawn object.
// One object = 1 spawn
struct HelperSpawns
{
	mobjtype_t helpertype;
	int playerid;
};

extern std::vector<HelperSpawns> helperspawns;

/**
 * @brief A collection of pointers to players, commonly called a "view".
 */
typedef std::vector<player_t*> PlayersView;

/**
 * @brief Results of a PlayerQuery.
*/
struct PlayerResults
{
	/**
	 * @brief Number of results returned.
	 */
	int count;

	/**
	 * @brief Number of results returned per team.
	 */
	int teamCount[NUMTEAMS];

	/**
	 * @brief Total number of players scanned.
	 */
	int total;

	/**
	 * @brief Total number of players per team.
	 */
	int teamTotal[NUMTEAMS];

	/**
	 * @brief A view containing player pointers that satisfy the query.
	 */
	PlayersView players;

	PlayerResults() : count(0), total(0)
	{
		ArrayInit(teamCount, 0);
		ArrayInit(teamTotal, 0);
	}
};

class PlayerQuery
{
	enum SortTypes
	{
		SORT_NONE,
		SORT_FRAGS,
		SORT_LIVES,
		SORT_WINS,
	};

	enum SortFilters
	{
		SFILTER_NONE,
		SFILTER_MAX,
		SFILTER_NOT_MAX,
	};

	bool m_ready;
	bool m_health;
	bool m_lives;
	bool m_notLives;
	team_t m_team;
	SortTypes m_sort;
	SortFilters m_sortFilter;

  public:
	PlayerQuery()
	    : m_ready(false), m_health(false), m_lives(false), m_notLives(false),
	      m_team(TEAM_NONE), m_sort(SORT_NONE), m_sortFilter(SFILTER_NONE)
	{
	}

	/**
	 * @brief Check for ready players only.
	 *
	 * @return A mutated PlayerQuery to chain off of.
	 */
	PlayerQuery& isReady()
	{
		m_ready = true;
		return *this;
	}

	/**
	 * @brief Check for players with health left.
	 *
	 * @return A mutated PlayerQuery to chain off of.
	 */
	PlayerQuery& hasHealth()
	{
		m_health = true;
		return *this;
	}

	/**
	 * @brief Check for players with lives left.
	 *
	 * @return A mutated PlayerQuery to chain off of.
	 */
	PlayerQuery& hasLives()
	{
		m_lives = true;
		return *this;
	}

	/**
	 * @brief Check for players with no lives left.
	 *
	 * @return A mutated PlayerQuery to chain off of.
	 */
	PlayerQuery& notHasLives()
	{
		m_notLives = true;
		return *this;
	}

	/**
	 * @brief Filter players by a specific team.
	 *
	 * @param team Team to filter by.
	 * @return A mutated PlayerQuery to chain off of.
	 */
	PlayerQuery& onTeam(team_t team)
	{
		m_team = team;
		return *this;
	}

	/**
	 * @brief Return players with the top frag count, whatever that may be.
	 *
	 * @return A mutated PlayerQuery to chain off of.
	 */
	PlayerQuery& sortFrags()
	{
		m_sort = SORT_FRAGS;
		return *this;
	}

	/**
	 * @brief Return players with the top lives count, whomever that may be.
	 *
	 * @return A mutated PlayerQuery to chain off of.
	 */
	PlayerQuery& sortLives()
	{
		m_sort = SORT_LIVES;
		return *this;
	}

	/**
	 * @brief Return players with the top win count, whatever that may be.
	 *
	 * @return A mutated PlayerQuery to chain off of.
	 */
	PlayerQuery& sortWins()
	{
		m_sort = SORT_WINS;
		return *this;
	}

	/**
	 * @brief Given a sort, filter so only the top item remains.  In the case
	 *        of a tie, multiple items are returned.
	 *
	 * @return A mutated PlayerQuery to chain off of.
	 */
	PlayerQuery& filterSortMax()
	{
		m_sortFilter = SFILTER_MAX;
		return *this;
	}

	/**
	 * @brief Given a sort, filter so only things other than the top item
	 *        remains.
	 *
	 * @return A mutated PlayerQuery to chain off of.
	 */
	PlayerQuery& filterSortNotMax()
	{
		m_sortFilter = SFILTER_NOT_MAX;
		return *this;
	}

	PlayerResults execute();
};

class SpecQuery
{
	bool m_onlyInQueue;

  public:
	SpecQuery() : m_onlyInQueue(false) { }

	/**
	 * @brief Filter out players who are not in the queue.
	 *
	 * @return A mutated SpecQuery to chain off of.
	 */
	SpecQuery& onlyInQueue()
	{
		m_onlyInQueue = true;
		return *this;
	}

	PlayersView execute();
};

enum
{
	SCORES_CLEAR_WINS = (1<<0),
	SCORES_CLEAR_POINTS = (1<<1),
	SCORES_CLEAR_TOTALPOINTS = (1<<2),
	SCORES_CLEAR_ALL = (0xFF),
};

void P_ClearPlayerCards(player_t& p);
void P_ClearPlayerPowerups(player_t& p);
void P_ClearPlayerScores(player_t& p, byte flags);
size_t P_NumPlayersInGame();
size_t P_NumReadyPlayersInGame();
size_t P_NumPlayersOnTeam(team_t team);

inline constexpr byte nullplayer_id = 0; // invalid player
inline constexpr byte menuplayer_id = 0; // fake player id used by translations for the player setup menu


enum class DisplayingMobj
{
	CONSOLEPLAYER,
	REMOTEPLAYER,
	FREECAM,
};

//
// CommandingState
//
// what object is currently commanding and/or displaying
// note custom setters to allow moving control to another object while enforcing state
// the object taking commands is determined by the displaying field, see NetUpdate
//
struct CommandingState
{
private:
	DisplayingMobj displaying = DisplayingMobj::CONSOLEPLAYER;
	byte consoleplayer_id = 1;  // player taking events
	byte displayplayer_id = 1;  // player being displayed
	byte freecam_id = 0;        // freecam being displayed and controlled, default OFF

public:
	[[nodiscard]] DisplayingMobj whoIsDisplaying() const { return displaying; }
	[[nodiscard]] byte GetConsolePlayerId() const { return consoleplayer_id; }
	[[nodiscard]] byte GetDisplayPlayerId() const { return displayplayer_id; }
	[[nodiscard]] byte GetFreecamId() const { return freecam_id; }

	void SetPlayerIds(byte id)
	{
		consoleplayer_id = id;
		displayplayer_id = id;
		freecam_id = nullplayer_id;
		displaying = DisplayingMobj::CONSOLEPLAYER;
	}

	void ResetDisplayPlayer()
	{
		displayplayer_id = consoleplayer_id;
		freecam_id = nullplayer_id;
		displaying = DisplayingMobj::CONSOLEPLAYER;
	}

	void SetDisplayPlayerId(byte id)
	{
		displayplayer_id = id;
		freecam_id = nullplayer_id;
		displaying = id == consoleplayer_id ? DisplayingMobj::CONSOLEPLAYER
		                                    : DisplayingMobj::REMOTEPLAYER;
	}

	void SetFreecamId(byte id)
	{
		freecam_id = id;
		displayplayer_id = nullplayer_id;
		displaying = DisplayingMobj::FREECAM;
	}

	[[nodiscard]] bool IsPlayer() const
	{
		return (displaying == DisplayingMobj::CONSOLEPLAYER or
		        displaying == DisplayingMobj::REMOTEPLAYER);
	}
	[[nodiscard]] bool IsFreecam() const
	{
		return (displaying == DisplayingMobj::FREECAM);
	}
	[[nodiscard]] bool IsSpying() const
	{
		return (displaying == DisplayingMobj::REMOTEPLAYER);
	}
	[[nodiscard]] bool IsSelf() const
	{
		return (displaying == DisplayingMobj::CONSOLEPLAYER);
	}
};

// cmdstate - what is currently being displayed and controlled?
inline CommandingState cmdstate;

//

// INTERMISSION
// Structure passed e.g. to WI_Start(wb)
//
typedef struct wbplayerstruct_s
{
	bool		in;			// whether the player is in game

	// Player stats, kills, collected items etc.
	int			skills;
	int			sitems;
	int			ssecret;
	int			stime;
	int			fragcount;	// [RH] Cumulative frags for this player
	int			score;		// current score on entry, modified on return

} wbplayerstruct_t;

typedef struct wbstartstruct_s
{
	int			epsd;	// episode # (0-2)

	OLumpName	current;	// [RH] Name of map just finished
	OLumpName	next;	// next level, [RH] actual map name

	OLumpName	lname0;
	OLumpName	lname1;

	int			maxkills;
	int			maxitems;
	int			maxsecret;
	int			maxfrags;

	// the par time
	int			partime;

	// index of this player in game
	unsigned	pnum;

	bool		didsecret = false;
	bool		winner;

	std::vector<wbplayerstruct_s> plyr;
} wbstartstruct_t;

//
// P_IsPlayerOrAvatar
//
// Returns true if thing is a player or an avatar
//
inline bool P_IsPlayerOrAvatar(const AActor& mo)
{
	return mo.player != nullptr || mo.type == MT_AVATAR;
}
