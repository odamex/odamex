// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// Copyright (C) 2012 by Alex Mayfield.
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
//   HUD elements.  Holds 'variable' information for the HUD such
//   as player data, formatted text strings and patches.
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include <algorithm>
#include <ranges>
#include <sstream>

#include "c_bind.h"
#include "c_dispatch.h"
#include "cl_demo.h"
#include "m_fixed.h" // This should probably go into d_netinf.h
#include "d_netinf.h"
#include "d_player.h"
#include "g_gametype.h"
#include "g_deathspot.h"
#include "g_levelstate.h"
#include "hu_drawers.h"
#include "p_ctf.h"
#include "v_font.h"
#include "v_text.h"
#include "i_video.h"
#include "cmdlib.h"

size_t P_NumPlayersInGame(void);
argb_t CL_GetPlayerColor(const player_t&);
AActor::AActorPtr& CL_GetDisplayMobj();

extern NetDemo netdemo;
extern fixed_t FocalLengthX;
extern byte* Ranges;

extern lumpHandle_t line_leftempty;
extern lumpHandle_t line_leftfull;
extern lumpHandle_t line_centerempty;
extern lumpHandle_t line_centerleft;
extern lumpHandle_t line_centerright;
extern lumpHandle_t line_centerfull;
extern lumpHandle_t line_rightempty;
extern lumpHandle_t line_rightfull;

EXTERN_CVAR (sv_fraglimit)
EXTERN_CVAR (sv_gametype)
EXTERN_CVAR (sv_maxclients)
EXTERN_CVAR (sv_maxplayers)
EXTERN_CVAR (sv_maxplayersperteam)
EXTERN_CVAR (sv_scorelimit)
EXTERN_CVAR (sv_timelimit)
EXTERN_CVAR(sv_warmup)
EXTERN_CVAR (g_lives)
EXTERN_CVAR (g_rounds)
EXTERN_CVAR (g_spawnatdeathspot)
EXTERN_CVAR (sv_forcerespawn)
EXTERN_CVAR (sv_forcerespawntime)
EXTERN_CVAR (sv_spawndelaytime)
EXTERN_CVAR(g_winlimit)

EXTERN_CVAR(hud_scale)
EXTERN_CVAR(hud_targetnames)
EXTERN_CVAR(hud_targethealth_debug)
EXTERN_CVAR(sv_allowtargetnames)
EXTERN_CVAR(hud_timer)
EXTERN_CVAR(cl_shotclock)
EXTERN_CVAR(cl_shotclocksecondsleft)

size_t P_NumPlayersInGame();
size_t P_NumPlayersOnTeam(team_t team);

namespace hud {

// Player sorting functions
static bool cmpFrags(const player_t* arg1, const player_t* arg2)
{
	return arg2->fragcount < arg1->fragcount;
}

static bool cmpDamage(const player_t* arg1, const player_t* arg2)
{
	return arg2->monsterdmgcount < arg1->monsterdmgcount;
}

//static bool cmpKills(const player_t* arg1, const player_t* arg2) // unused
//{
//	return arg2->killcount < arg1->killcount;
//}

static bool cmpPoints(const player_t* arg1, const player_t* arg2)
{
	return arg2->points < arg1->points;
}

static bool cmpRoundWins(const player_t* arg1, const player_t* arg2)
{
	return arg2->roundwins < arg1->roundwins;
}

static bool cmpLives(const player_t* arg1, const player_t* arg2)
{
	return arg2->lives < arg1->lives;
}

static bool cmpQueue(const player_t* arg1, const player_t* arg2)
{
	return arg1->QueuePosition < arg2->QueuePosition;
}

// Returns true if a player is ingame.
bool ingamePlayer(const player_t& player)
{
	return (player.ingame() && player.spectator == false);
}

// Returns true if a player is ingame and on a specific team
bool inTeamPlayer(const player_t& player, const byte team)
{
	return (player.ingame() && player.userinfo.team == team &&
	        player.spectator == false);
}

// Returns true if a player is a spectator
bool spectatingPlayer(const player_t& player)
{
	return (not player.ingame() or player.spectator);
}

// Returns a sorted player list.  Calculates at most once a gametic.
const PlayersView& sortedPlayers()
{
	static int sp_tic = -1;
	static PlayersView sortedplayers;
	static PlayersView inGame;
	static PlayersView specInQueue;
	static PlayersView specNormal;

	if (sp_tic == ::gametic)
		return sortedplayers;

	sortedplayers.clear();
	inGame.clear();
	specInQueue.clear();
	specNormal.clear();

	for (auto& player : players)
	{
		if (!player.ingame())
			continue;

		if (player.spectator)
		{
			if (player.QueuePosition > 0)
			{
				specInQueue.push_back(&player);
			}
			else
			{
				specNormal.push_back(&player);
			}
		}
		else
		{
			inGame.push_back(&player);
		}
	}

	if (G_IsCoopGame())
	{
		std::sort(inGame.begin(), inGame.end(), cmpDamage);
	}
	else if (sv_gametype == GM_DM)
	{
		if (G_IsLivesGame())
		{
			if (G_IsRoundsGame())
			{
				std::sort(inGame.begin(), inGame.end(), cmpRoundWins);
			}
			else
			{
				std::sort(inGame.begin(), inGame.end(), cmpLives);
			}
		}
		else
		{
			std::sort(inGame.begin(), inGame.end(), cmpFrags);
		}
	}
	else
	{
		std::sort(inGame.begin(), inGame.end(), cmpFrags);
		if (sv_gametype == GM_CTF)
		{
			std::sort(inGame.begin(), inGame.end(), cmpPoints);
		}
	}

	std::sort(specInQueue.begin(), specInQueue.end(), cmpQueue);

	for (auto& player : inGame)
		sortedplayers.push_back(player);

	for (auto& player : specInQueue)
		sortedplayers.push_back(player);

	for (auto& player : specNormal)
		sortedplayers.push_back(player);

	sp_tic = gametic;
	return sortedplayers;
}

// Return a text color based on a ping.
int pingTextColor(unsigned short ping) {
	if (ping <= 80) {
		return CR_GREEN;
	} else if (ping <= 160) {
		return CR_GOLD;
	} else if (ping <= 240) {
		return CR_ORANGE;
	}
	return CR_RED;
}

// generate an ordinal suffix from an integer (1 -> "st", 2 -> "nd", etc)
// used in HelpText() to display position in queue
static const char *ordinal(int n)
{
	n %= 100;

	if (n > 10 && n < 20)
		return "th";

	switch (n % 10) {
		case 1: return "st";
		case 2: return "nd";
		case 3: return "rd";
		default: return "th";
	}
}

/**
 * @brief Tics below the threshold where a countdown shows tenths, or zero for
 * whole seconds.
 *
 * Zero is what TicsToShortTime wants when the shot clock is switched off, so
 * the same value drives every countdown on the HUD.
 */
int ShotClockTics()
{
	if (not::cl_shotclock)
		return 0;

	return ::cl_shotclocksecondsleft.asInt() * TICRATE;
}

/**
 * @brief Render a HUD countdown, gaining tenths once the shot clock says so.
 *
 * Whole seconds on their own round UP, so the count never claims less time than
 * is left and never sits on zero for a second before the event.
 * Once tenths  are in play everything rounds DOWN instead, so each value holds
 * for its own share of time and the handover from whole seconds lands on "x.9".
 */
std::string CountdownText(const int tics)
{
	const int shotclock = ShotClockTics();

	return TicsToShortTime(tics, shotclock, shotclock <= 0);
}

/**
 * @brief The right noun for a rendered count - "1 second", "0 seconds".
 */
const char* SecondsWord(const std::string& count)
{
	return count == "1" ? " second" : " seconds";
}

/**
 * @brief Render the levelstate countdown - match start, preround, next round.
 *
 * Bare number, no unit: the lines it lands in supply their own wording.
 */
std::string Countdown()
{
	return CountdownText(::levelstate.getCountdownTics());
}

/**
 * @brief Name the key bound to a command, lit green while it is being held.
 *
 * The action is looked up from the command itself, so the colour can never
 * end up tracking a different key than the one being named.
 */
std::string KeyPrompt(const char* command)
{
	// Actions are registered without the leading +/- of the command.
	const char* action = command;
	if (*action == '+' or *action == '-')
		action++;

	const int bit = GetActionBit(MakeKey(action));
	const bool held = bit >= 0 and ::Actions[bit];

	return fmt::sprintf("%s%s" TEXTCOLOR_NORMAL, held ? TEXTCOLOR_GREEN : TEXTCOLOR_GOLD,
	                    ::Bindings.GetKeynameFromCommand(command));
}

/**
 * @brief Return a "help" string.
 */
std::string HelpText()
{
	int queuePos = consoleplayer().QueuePosition;

	std::string joinmsg;
	JoinResult join = G_CanJoinGame();
	switch (join)
	{
	case JOIN_ENDGAME:
		joinmsg = "Game is ending";
		break;
	case JOIN_GAMEFULL:
		joinmsg = "Game is full";
		break;
	case JOIN_JOINTIMER:
		joinmsg = "Too late to join round";
		break;
	default:
		break;
	}

	if (join != JOIN_OK)
	{
		if (queuePos > 0)
		{
			return fmt::sprintf("%s - " TEXTCOLOR_GREEN "%d%s" TEXTCOLOR_NORMAL " in line",
			                    joinmsg, queuePos, ordinal(queuePos));
		}

		return fmt::sprintf("%s - Press %s to queue", joinmsg, KeyPrompt("+use"));
	}

	if (G_CanShowJoinTimer())
	{
		const std::string left =
		    CountdownText(::levelstate.getJoinTicsLeft());

		return fmt::sprintf("Press %s to join - " TEXTCOLOR_GREEN
		                    "%s" TEXTCOLOR_NORMAL "%s left",
		                    KeyPrompt("+use"), left, SecondsWord(left));
	}

	return fmt::sprintf("Press %s to join", KeyPrompt("+use"));
}

/**
 * @brief Say why a dead player cannot go back to where they fell.
 *
 * Only reached for a blocked verdict, so the clear cases have no wording.
 */
const char* BlockedText(const deathSpotBlock_t block)
{
	switch (block)
	{
	case DEATHSPOT_BLOCKED_DEADLY:
		return "Death spot blocked - insta kill floor";
	case DEATHSPOT_BLOCKED_NOROOM:
		return "Death spot blocked - no room to spawn";
	case DEATHSPOT_BLOCKED_PLAYER:
		return "Death spot blocked - player in the way";
	default:
		return "Death spot blocked - object in the way";
	}
}

/**
 * @brief Return the lines telling a dead player how to get back into the game,
 *        or nothing at all if they're in no position to respawn.
 */
std::vector<std::string> RespawnText()
{
	std::vector<std::string> lines;

	const player_t& plyr = consoleplayer();

	if (not::multiplayer)
		return lines;

	// This is about our own corpse, not whoever we happen to be looking
	// through - a dead player spying a teammate still wants to know this.
	// Spectators can't respawn at all, so they get the join prompt instead.
	if (plyr.playerstate != PST_DEAD or plyr.spectator)
		return lines;

	// Out of lives - there is nothing you can do.
	if (::g_lives and plyr.lives <= 0)
		return lines;

	// While the spawn delay is running the use key does nothing, so the wait
	// replaces the prompt rather than joining it.
	const int delay_tics = static_cast<int>(::sv_spawndelaytime * TICRATE);
	const int delay_left = plyr.death_time + delay_tics - ::level.time;

	const int force_left = plyr.death_time +
	                       static_cast<int>(::sv_forcerespawntime * TICRATE) - ::level.time;

	if (delay_tics > 0 and delay_left >= 0)
	{
		// A forced respawn ignores the delay, so if it lands first then that,
		// not the delay, is when the player actually gets up.
		int wait_left = delay_left;

		if (::sv_forcerespawn and force_left < wait_left)
			wait_left = force_left;

		const std::string wait = CountdownText(wait_left);

		lines.push_back(fmt::sprintf("Wait " TEXTCOLOR_GREEN "%s" TEXTCOLOR_NORMAL
		                             "%s to respawn",
		                             wait, SecondsWord(wait)));
		return lines;
	}

	const deathSpotBlock_t deathspot =
	    ::g_spawnatdeathspot ? G_CheckDeathSpot(plyr) : DEATHSPOT_NOSPOT;
	const bool deathspotblocked = G_IsDeathSpotBlocked(deathspot);

	// Someone or something is standing on the spot, so there is no point
	// offering the key that would put us there - say what it is instead.
	if (deathspotblocked)
	{
		lines.push_back(std::string(TEXTCOLOR_RED) + BlockedText(deathspot));
	}
	else
	{
		std::string spawnline =
		    fmt::sprintf("Press %s to respawn", KeyPrompt("+use"));

		spawnline += ::g_spawnatdeathspot ? " at death spot" : "";

		lines.push_back(spawnline);
	}

	if (::sv_forcerespawn)
	{
		const std::string wait = CountdownText(force_left);
		if (deathspotblocked)
		{
			lines.push_back(fmt::sprintf("Respawning normally in " TEXTCOLOR_GREEN "%s" TEXTCOLOR_NORMAL
			                             "%s",
			                             wait, SecondsWord(wait)));
		}
		else
		{
			lines.push_back(fmt::sprintf("Or wait " TEXTCOLOR_GREEN "%s" TEXTCOLOR_NORMAL
			                             "%s",
			                             wait, SecondsWord(wait)));
		}
	}

	if (::g_spawnatdeathspot)
	{
		lines.push_back(fmt::sprintf("Press %s + %s to respawn normally",
		                             KeyPrompt("+speed"), KeyPrompt("+use")));
	}

	return lines;
}

/**
 * @brief Draw the respawn prompt into a bottom-centered stack of lines.
 *
 * @param y Height of the stack so far.
 * @return New height of the stack - unchanged if there was nothing to say.
 */
int DrawRespawnText(int y)
{
	const std::vector<std::string> lines = RespawnText();

	// The stack grows upwards from the bottom edge, so walk the lines backwards
	// to leave them reading top-down with the plain respawn first.
	for (const std::string& line : std::views::reverse(lines))
	{
		hud::DrawTextMono(0, y, ::hud_scale, hud::X_CENTER, hud::Y_BOTTOM,
		                  hud::X_CENTER, hud::Y_BOTTOM, line.c_str(), CR_GREY);
		y += hud::GetLineHeight(::hud_scale) + 1;
	}

	return y;
}

/**
 * @brief Return a string that contains the name of the player being spectated,
 *        or a blank string if you are looking out of your own viewpoint.
 */
std::string SpyPlayerName()
{
	const player_t& plyr = displayplayer();

	if ((plyr.id == cmdstate.GetConsolePlayerId() and not demoplayback) or cmdstate.IsFreecam())
	{
		return "";
	}

	const char* color = TEXTCOLOR_GREY;
	if (G_IsTeamGame())
	{
		color = GetTeamInfo(plyr.userinfo.team)->TextColor.c_str();
	}

	return fmt::sprintf("%s%s", color, plyr.userinfo.netname);
}

/**
 * @brief Whether the HUD timer is currently showing a shot clock.
 *
 * No lower bound on the time left - once it runs out the clock stays on tenths
 * reading 00:00.0, rather than dropping the digit.
 */
bool TimerIsShotClock()
{
	if (ShotClockTics() <= 0 or gamestate != GS_LEVEL)
		return false;

	if (sv_timelimit <= 0.0f or (level.flags & LEVEL_LOBBYSPECIAL))
		return false;

	// Warmup runs its own countdown and is not part of the match.
	if (::levelstate.getState() == LevelState::WARMUP or
	    ::levelstate.getState() == LevelState::WARMUP_COUNTDOWN or
	    ::levelstate.getState() == LevelState::WARMUP_FORCED_COUNTDOWN)
	{
		return false;
	}

	const int shotclock = ShotClockTics();

	return shotclock > 0 and (G_GetEndingTic() - level.time) < shotclock;
}

/**
 * @brief Return a string that contains the amount of time left in the map,
 *        or a blank string if there is no timer needed.  Can also display
 *        warmup information if it exists.
 *
 * @return Time to render.
 */
std::string Timer()
{
	const char* color = TEXTCOLOR_NORMAL;

	if (sv_timelimit <= 0.0f)
	{
		return "";
	}

	// Do NOT display if in a lobby
	if (level.flags & LEVEL_LOBBYSPECIAL)
	{
		return "";
	}


	OTimespan tspan;
	if (::levelstate.getState() == LevelState::WARMUP ||
		::levelstate.getState() == LevelState::WARMUP_COUNTDOWN ||
		::levelstate.getState() == LevelState::WARMUP_FORCED_COUNTDOWN )
	{
		int timeleft = G_GetEndingTic()-1;
		TicsToTime(tspan, timeleft, true);
	}
	else
	{
		const int timeleft = G_GetEndingTic() - level.time;

		// If we're in the danger zone flip the color.
		constexpr int WARNING_SECONDS = 60;
		const int warning = G_GetEndingTic() - (WARNING_SECONDS * TICRATE);
		if (level.time > warning)
		{
			color = TEXTCOLOR_BRICK;
		}

		// Show a tenths place.
		if (TimerIsShotClock())
		{
			// Both directions round down, so every value gets its full share of
			// screen time and the handover from mm:ss lands on x.9.
			if (hud_timer == 2)
				return fmt::sprintf("%s%s", color, TicsToClockTenths(level.time));

			return fmt::sprintf("%s%s", color, TicsToClockTenths(timeleft));
		}

		if (hud_timer == 2)
		{
			// Timer counts up.
			TicsToTime(tspan, level.time);
		}
		else if (hud_timer == 1)
		{
			// Timer counts down.
			TicsToTime(tspan, timeleft, ShotClockTics() <= 0);
		}
	}

	std::string str;
	if (tspan.hours)
	{
		str = fmt::sprintf("%s%02d:%02d:%02d", color, tspan.hours, tspan.minutes, tspan.seconds);
	}
	else
	{
		str = fmt::sprintf("%s%02d:%02d", color, tspan.minutes, tspan.seconds);
	}
	return str;
}

/**
 * @brief Draw the HUD timer, centred, into a bottom-anchored stack.
 *
 * @param y     Height of the stack so far.
 * @param color Color to draw with.
 */
void DrawTimerText(const int y, const int color, const fontface_t face)
{
	const std::string str = Timer();

	// A shot clock changes every tick of the clock, so give it a fixed pitch.
	if (TimerIsShotClock())
	{
		hud::DrawTextMono(0, y, ::hud_scale, hud::X_CENTER, hud::Y_BOTTOM,
		                  hud::X_CENTER, hud::Y_BOTTOM, str.c_str(), color, false, face);
		return;
	}

	hud::DrawText(0, y, ::hud_scale, hud::X_CENTER, hud::Y_BOTTOM, hud::X_CENTER,
	              hud::Y_BOTTOM, str.c_str(), color, false, face);
}

std::string IntermissionTimer()
{
	if (gamestate != GS_INTERMISSION)
	{
		return "";
	}

	int timeleft = level.inttimeleft * TICRATE;

	if (timeleft < 0)
		timeleft = 0;

	OTimespan tspan;
	TicsToTime(tspan, timeleft);

	std::string str;
	if (tspan.hours)
	{
		str = fmt::sprintf("%02d:%02d:%02d", tspan.hours, tspan.minutes, tspan.seconds);
	}
	else
	{
		str = fmt::sprintf("%02d:%02d", tspan.minutes, tspan.seconds);
	}
	return str;
}

/**
 * @brief Return a "spread" of personal frags or team points that the current
 *        player or team is ahead or behind by.
 *
 * @return Colored string to render in the HUD.
 */
std::string PersonalSpread()
{
	player_t& plyr = displayplayer();

	if (G_IsFFAGame())
	{
		// Seek the highest number of rounds or frags.
		PlayerQuery pq = PlayerQuery().filterSortMax();
		if (g_rounds && !G_IsMatchDuelGame())
			pq.sortWins();
		else
			pq.sortFrags();
		PlayerResults max_players = pq.execute();

		if (max_players.total <= 1)
		{
			// With only one player, this is the only reasonable thing to show.
			return TEXTCOLOR_GREY "+0";
		}

		if (max_players.count < 1)
		{
			// How did we get here?
			return TEXTCOLOR_GREY "+0";
		}

		// The interesting thing changes based on rounds.

		int top_number = g_rounds && !G_IsMatchDuelGame()
		                     ? max_players.players.at(0)->roundwins
		                     : max_players.players.at(0)->fragcount;

		int plyr_number =
		    g_rounds && !G_IsMatchDuelGame() ? plyr.roundwins : plyr.fragcount;

		if (max_players.players.size() > 1 && top_number == plyr_number)
		{
			// Share the throne with someone else.
			return TEXTCOLOR_GREY "+0";
		}

		if (max_players.players.at(0)->id == plyr.id)
		{
			// Do a second query without a filter.
			PlayerQuery pq = PlayerQuery().filterSortNotMax();
			if (g_rounds && !G_IsMatchDuelGame())
				pq.sortWins();
			else
				pq.sortFrags();
			PlayerResults other_players = pq.execute();

			// The interesting thing changes based on rounds.
			int next_number = g_rounds && !G_IsMatchDuelGame()
			                      ? other_players.players.at(0)->roundwins
			                      : other_players.players.at(0)->fragcount;

			// Player is on top.
			int diff = plyr_number - next_number;
			return fmt::sprintf(TEXTCOLOR_GREEN "+%d", diff);
		}

		// Player is behind.
		int diff = top_number - plyr_number;
		return fmt::sprintf(TEXTCOLOR_BRICK "-%d", diff);
	}
	else if (G_IsTeamGame())
	{
		const TeamInfo& plyr_team = *GetTeamInfo(plyr.userinfo.team);
		if (plyr_team.Team >= NUMTEAMS)
		{
			// Something has gone sideways.
			return "";
		}

		// Seek the highest amount of wins or score.
		TeamQuery tq = TeamQuery().filterSortMax();
		if (g_rounds)
			tq.sortWins();
		else
			tq.sortScore();
		TeamsView max_teams = tq.execute();

		if (max_teams.size() < 1)
		{
			// How did we get here?
			return TEXTCOLOR_GREY "+0";
		}

		// The interesting thing changes based on rounds.
		int top_number = g_rounds ? max_teams.at(0)->RoundWins : max_teams.at(0)->Points;
		int plyr_number = g_rounds ? plyr_team.RoundWins : plyr_team.Points;

		if (max_teams.size() > 1 && top_number == plyr_number)
		{
			// Share the throne with someone else.
			return TEXTCOLOR_GREY "+0";
		}

		if (max_teams.at(0)->Team == plyr_team.Team)
		{
			// Do a second query without a filter.
			tq = TeamQuery().filterSortNotMax();
			if (g_rounds)
				tq.sortWins();
			else
				tq.sortScore();
			TeamsView other_teams = tq.execute();

			// The interesting thing changes based on rounds.
			int next_number =
			    g_rounds ? other_teams.at(0)->RoundWins : other_teams.at(0)->Points;

			// Player team is on top.
			int diff = plyr_number - next_number;
			return fmt::sprintf(TEXTCOLOR_GREEN "+%d", diff);
		}

		// Player team is behind.
		int diff = top_number - plyr_number;
		return fmt::sprintf(TEXTCOLOR_BRICK "-%d", diff);
	}

	// We're not in an appropriate gamemode.
	return "";
}

/**
 * @brief Return a string that contains the current team score or personal
 *        frags of the individual player.  Optionally returns the "limit"
 *        as well.
 *
 * @return Colorized string to render to the HUD.
 */
std::string PersonalScore()
{
	std::string str;
	const player_t& plyr = displayplayer();

	if (G_IsTeamGame())
	{
		const TeamInfo& plyr_team = *GetTeamInfo(plyr.userinfo.team);
		if (G_IsRoundsGame())
		{
			if (g_winlimit)
			{
				str = fmt::sprintf("%s%d/%d", plyr_team.TextColor,
				                   plyr_team.RoundWins, g_winlimit.asInt());
			}
			else
			{
				str = fmt::sprintf("%s%d", plyr_team.TextColor, plyr.roundwins);
			}
		}
		else
		{
			if (G_UsesFraglimit() && sv_fraglimit > 0)
			{
				str = fmt::sprintf("%s%d/%d", plyr_team.TextColor, plyr_team.Points,
				                   sv_fraglimit.asInt());
			}
			else if (!G_UsesFraglimit() && sv_scorelimit > 0)
			{
				str = fmt::sprintf("%s%d/%d", plyr_team.TextColor, plyr_team.Points,
				                   sv_scorelimit.asInt());
			}
			else
			{
				str = fmt::sprintf("%s%d", plyr_team.TextColor, plyr.fragcount);
			}
		}
	}
	else if (G_IsFFAGame())
	{
		if (G_IsRoundsGame() && !G_IsMatchDuelGame())
		{
			if (g_winlimit)
			{
				str = fmt::sprintf(TEXTCOLOR_GREY "%d/%d", plyr.roundwins,
				                   g_winlimit.asInt());
			}
			else
			{
				str = fmt::sprintf(TEXTCOLOR_GREY "%d", plyr.roundwins);
			}
		}
		else
		{
			if (sv_fraglimit)
			{
				str = fmt::sprintf(TEXTCOLOR_GREY "%d/%d", plyr.fragcount,
				                   sv_fraglimit.asInt());
			}
			else
			{
				str = fmt::sprintf(TEXTCOLOR_GREY "%d", plyr.fragcount);
			}
		}
	}

	return str;
}

/**
 * @brief Return a string that contains the current player's round placement
 * expressed in a short, colorized string.
 *
 * @return Colorized string to render to the HUD.
 */
std::string PersonalMatchDuelPlacement()
{
	std::string str;
	const player_t& plyr = displayplayer();

	if (g_winlimit)
	{
		str = fmt::sprintf(TEXTCOLOR_GREY "%d/%d W", plyr.roundwins,
				           g_winlimit.asInt());
	}
	else
	{
		str = fmt::sprintf(TEXTCOLOR_GREY "%d W", plyr.roundwins);
	}

	return str;
}

// Return the amount of time elapsed in a netdemo.
std::string NetdemoElapsed() {
	if (not netdemo.isInPlayback()) {
		return "";
	}

	int timeelapsed = netdemo.calculateTimeElapsed();
	uint8_t hours = timeelapsed / 3600;

	timeelapsed -= hours * 3600;
	uint8_t minutes = timeelapsed / 60;

	timeelapsed -= minutes * 60;
	uint8_t seconds = timeelapsed;

	if (hours) {
		return fmt::format("{:02d}:{:02d}:{:02d}", hours, minutes, seconds);
	} else {
		return fmt::format("{:02d}:{:02d}", minutes, seconds);
	}
}

// Return current map number/total maps in demo
std::string NetdemoMaps() {
	std::vector<int> maptimes = netdemo.getMapChangeTimes();

	// Single map demo
	if (maptimes.empty()) {
		return "";
	}

	std::ostringstream buffer;
	size_t current_map = 1;

	// See if we're in a tic past one of the map change times.
	for (size_t i = 0;i < maptimes.size();i++) {
		if (maptimes[i] <= netdemo.calculateTimeElapsed()) {
			current_map = (i + 1);
		}
	}

	buffer << current_map << "/" << maptimes.size();
	return buffer.str();
}

// Returns clients connected / max clients.
std::string ClientsSplit() {
	std::ostringstream buffer;

	buffer << players.size() << "/" << sv_maxclients;
	return buffer.str();
}

// Returns players connected / max players.
std::string PlayersSplit() {
	std::ostringstream buffer;

	buffer << P_NumPlayersInGame() << "/" << sv_maxplayers;
	return buffer.str();
}

// Returns the number of players on a team
int CountTeamPlayers(byte team)
{
	const PlayersView& sortPlayers = sortedPlayers();
	return std::count_if(sortPlayers.cbegin(), sortPlayers.cend(), [team](const player_t* player) { return inTeamPlayer(*player, team); });
}

// Returns the number of spectators on a team
int CountSpectators()
{
	const PlayersView& sortPlayers = sortedPlayers();
	return std::count_if(sortPlayers.cbegin(), sortPlayers.cend(), [](const player_t* player) { return spectatingPlayer(*player); });
}

std::string TeamPlayers(int& color, byte team)
{
	color = V_GetTextColor(GetTeamInfo(static_cast<team_t>(team))->TextColor);

	return fmt::format("{:d}", CountTeamPlayers(team));
}

std::string TeamName(int& color, byte team)
{
	TeamInfo* teamInfo = GetTeamInfo(static_cast<team_t>(team));
	color = V_GetTextColor(teamInfo->TextColor);
	std::string name = teamInfo->ColorStringUpper;
	return name.append(" TEAM");
}

std::string TeamFrags(int& color, byte team)
{
	if (CountTeamPlayers(team) == 0) {
		color = CR_GREY;
		return "---";
	}

	color = V_GetTextColor(GetTeamInfo(static_cast<team_t>(team))->TextColor);

	int fragcount = 0;
	for (const auto& player : sortedPlayers()) {
		if (inTeamPlayer(*player, team)) {
			fragcount += player->fragcount;
		}
	}

	std::ostringstream buffer;
	buffer << fragcount;
	return buffer.str();
}

std::string TeamPoints(int& color, byte team) {
	if (team >= NUMTEAMS) {
		color = CR_GREY;
		return "---";
	}

	TeamInfo* teamInfo = GetTeamInfo(static_cast<team_t>(team));
	color = V_GetTextColor(teamInfo->TextColor);

	std::ostringstream buffer;
	buffer << teamInfo->Points;
	return buffer.str();
}

/**
 * @brief Calculate the number of team lives for the HUD.
 *
 * @param str Output string buffer.
 * @param color Output color.
 * @param team Team to construct for.
*/
void TeamLives(std::string& str, int& color, byte team)
{
	if (team >= NUMTEAMS)
	{
		color = CR_GREY;
		str = "---";
		return;
	}

	TeamInfo* teamInfo = GetTeamInfo(static_cast<team_t>(team));
	color = V_GetTextColor(teamInfo->TextColor);

	PlayerResults results = PlayerQuery().hasLives().onTeam(static_cast<team_t>(team)).execute();
	int lives = 0;
	for (const auto& player : results.players)
		lives += player->lives;

	str = fmt::format("{}", lives);
}

std::string TeamKD(int& color, byte team) {
	if (CountTeamPlayers(team) == 0) {
		color = CR_GREY;
		return "---";
	}

	color = V_GetTextColor(GetTeamInfo(static_cast<team_t>(team))->TextColor);

	int killcount = 0;
	unsigned int deathcount = 0;
	for (const auto& player : sortedPlayers()) {
		if (inTeamPlayer(*player, team)) {
			killcount += player->fragcount;
			deathcount += player->deathcount;
		}
	}

	std::ostringstream buffer;
	buffer.precision(2);
	buffer << std::fixed;
	float kd;
	if (deathcount == 0)
		kd = static_cast<float>(killcount) / 1.0f;
	else {
		kd = static_cast<float>(killcount) / static_cast<float>(deathcount);
	}
	buffer << kd;
	return buffer.str();
}

std::string TeamPing(int& color, byte team) {
	if (CountTeamPlayers(team) == 0) {
		color = CR_GREY;
		return "---";
	}

	unsigned int ping = 0;
	for (const auto& player : sortedPlayers()) {
		if (inTeamPlayer(*player, team)) {
			ping += player->ping;
		}
	}

	ping = ping / CountTeamPlayers(team);
	color = pingTextColor(ping);

	std::ostringstream buffer;
	buffer << ping;
	return buffer.str();
}

//// NEW-STYLE "ELEMENTS" ////

// "Elemants" are actually all-in-one drawable packages.  There are two types
// of elements: plain old elements and ElementArrays, which draw the same thing
// multiple times.  I'm still trying to figure out the interface for these though.

void EleBar(const int x, const int y, const int w, const float scale,
            const x_align_t x_align, const y_align_t y_align, const x_align_t x_origin,
            const y_align_t y_origin, const float pct, const EColorRange color)
{
	const Texture*  centerfull = W_ResolvePatchHandle(::line_centerfull);

	// We assume that all parts of the bar are identical width.
	const int UNIT_WIDTH = centerfull->mWidth;

	// Number of things to draw.
	const int UNITS = w / UNIT_WIDTH;

	if (UNITS <= 2)
	{
		// We want at least one bar of progress, since the far left/right
		// ends are short-circuited.
		return;
	}

	std::vector<lumpHandle_t> lineHandles;
	lineHandles.reserve(UNITS);
	for (int i = 0; i < UNITS; i++)
	{
		if (i == 0)
		{
			if (pct <= (0.0 + FLT_EPSILON))
			{
				// Completely empty.
				lineHandles.push_back(::line_leftempty);
			}
			else
			{
				// The smallest amount of progress.
				lineHandles.push_back(::line_leftfull);
			}
		}
		else if (i == UNITS - 1)
		{
			if (pct >= (1.0 - FLT_EPSILON))
			{
				// Completely full.
				lineHandles.push_back(::line_rightfull);
			}
			else
			{
				// Anything short of 100% - epsilon.
				lineHandles.push_back(::line_rightempty);
			}
		}
		else
		{
			// i0 is short-circuited, so remove it.
			const int idx = i - 1;

			// Each unit
			const float scaled = pct * (UNITS - 2);

			if (scaled < static_cast<float>(idx) + 0.5f)
			{
				// Empty.
				lineHandles.push_back(::line_centerempty);
			}
			else if (scaled < static_cast<float>(idx) + 1.0f)
			{
				// Half full.
				lineHandles.push_back(::line_centerleft);
			}
			else
			{
				// Full.
				lineHandles.push_back(::line_centerfull);
			}
		}
	}

	// Draw the finished bar.  Passing through the X-Align leads to the bar
	// being drawn backwards, so we have to draw the bar in reverse.
	int drawX;
	if (x_align == hud::X_RIGHT)
	{
		drawX = x + ((static_cast<int>(lineHandles.size()) - 1) * UNIT_WIDTH);
	}
	else
	{
		drawX = x;
	}

	for (const auto& handle : lineHandles)
	{
		hud::DrawTranslatedPatch(drawX, y, scale, x_align, y_align, x_origin, y_origin,
		                         W_ResolvePatchHandle(handle), ::Ranges + (static_cast<ptrdiff_t>(color) * 256));

		if (x_align == hud::X_RIGHT)
		{
			drawX -= UNIT_WIDTH;
		}
		else
		{
			drawX += UNIT_WIDTH;
		}
	}
}

// How far to move a color swatch h units tall, in real pixels, so that it
// is centered on the capitals of a name drawn at the same y.
int swatchNudge(const uint16_t h, const float scale)
{
	const int x_scale = std::max(1, static_cast<int>(scale * CleanXfac));
	const int y_scale = std::max(1, static_cast<int>(scale * CleanYfac));
	const OFont* font = V_GetFaceFont(FACE_SMALL, x_scale);

	return (font->getCapHeight() - (h * y_scale)) / 2;
}

// Draw a list of player colors in the game.  Lines up with player names.
void EAPlayerColors(int x, int y,
                    const unsigned short w, const unsigned short h,
                    const float scale,
                    const x_align_t x_align, const y_align_t y_align,
                    const x_align_t x_origin, const y_align_t y_origin,
                    const short padding, const short limit)
{
	const int nudge = swatchNudge(h, scale);

	byte drawn = 0;
	for (const auto& player : sortedPlayers())
	{
		// Make sure we're not overrunning our limit.
		if (limit != 0 && drawn >= limit)
			break;

		if (ingamePlayer(*player))
		{
			argb_t playercolor = CL_GetPlayerColor(*player);
			hud::Clear(x, y, w, h, scale, x_align, y_align, x_origin, y_origin,
			           playercolor, nudge);

			y += h + padding;
			drawn += 1;
		}
	}
}

// Draw a list of player colors on a team.  Lines up with player names.
void EATeamPlayerColors(int x, int y,
                        const unsigned short w, const unsigned short h,
                        const float scale,
                        const x_align_t x_align, const y_align_t y_align,
                        const x_align_t x_origin, const y_align_t y_origin,
                        const short padding, const short limit,
                        const byte team)
{
	const int nudge = swatchNudge(h, scale);

	byte drawn = 0;
	for (const auto& player : sortedPlayers())
	{
		// Make sure we're not overrunning our limit.
		if (limit != 0 && drawn >= limit)
			break;

		if (inTeamPlayer(*player, team))
		{
			argb_t playercolor = CL_GetPlayerColor(*player);
			hud::Clear(x, y, w, h, scale, x_align, y_align, x_origin, y_origin,
			           playercolor, nudge);

			y += h + padding;
			drawn += 1;
		}
	}
}

// Draw a list of players in the game.
void EAPlayerNames(int x, int y, const float scale,
                   const x_align_t x_align, const y_align_t y_align,
                   const x_align_t x_origin, const y_align_t y_origin,
                   const short padding, const short limit,
                   const bool force_opaque) {
	byte drawn = 0;
	for (const auto& player : sortedPlayers())
	{
		// Make sure we're not overrunning our limit.
		if (limit != 0 && drawn >= limit) {
			break;
		}

		if (ingamePlayer(*player)) {
			int color = CR_GREY;
			if (player->id == displayplayer().id)
			{
				color = CR_GOLD;
			}
			else if (g_lives && player->lives <= 0)
			{
				color = CR_DARKGRAY;
			}
			hud::DrawText(x, y, scale, x_align, y_align, x_origin, y_origin,
			              player->userinfo.netname.c_str(), color, force_opaque);

			y += 7 + padding;
			drawn += 1;
		}
	}
}

static EColorRange GetTeamPlayerColor(player_t* player)
{
	if (sv_gametype == GM_CTF)
	{
		for (int i = 0; i < NUMTEAMS; i++)
		{
			if (player->flags[i])
				return static_cast<EColorRange>(V_GetTextColor(GetTeamInfo(static_cast<team_t>(i))->TextColor));
		}
	}

	if (player->ready)
		return CR_GREEN;
	else if (player->id == displayplayer().id)
		return CR_GOLD;
	else if (g_lives && player->lives <= 0)
		return CR_DARKGRAY;

	return CR_GREY;
}

// Draw a list of players on a team.
void EATeamPlayerNames(int x, int y, const float scale,
                       const x_align_t x_align, const y_align_t y_align,
                       const x_align_t x_origin, const y_align_t y_origin,
                       const short padding, const short limit,
                       const byte team, const bool force_opaque) {
	byte drawn = 0;
	for (const auto& player : sortedPlayers())
	{
		// Make sure we're not overrunning our limit.
		if (limit != 0 && drawn >= limit) {
			break;
		}

		if (inTeamPlayer(*player, team)) {
			int color = CR_GREY;
			if (G_IsTeamGame())
			{
				color = GetTeamPlayerColor(player);
			}
			else if(player->id == displayplayer().id)
			{
				color = CR_GOLD;
			}
			hud::DrawText(x, y, scale, x_align, y_align, x_origin, y_origin,
			              player->userinfo.netname.c_str(), color, force_opaque);
			y += 7 + padding;
			drawn += 1;
		}
	}
}

// Draw a list of spectators.
void EASpectatorNames(int x, int y, const float scale,
                      const x_align_t x_align, const y_align_t y_align,
                      const x_align_t x_origin, const y_align_t y_origin,
                      const short padding, short skip, const short limit,
                      const bool force_opaque) {
	byte drawn = 0;
	std::vector<player_t*> sortPlayers = sortedPlayers();
	for (const auto& player : sortedPlayers())
	{
		// Make sure we're not overrunning our limit.
		if (limit != 0 && drawn >= limit)
			break;

		if (spectatingPlayer(*player)) {
			if (skip <= 0) {
				int color = CR_GREY;
				if (G_IsTeamGame()) {
					if (player->ready) {
						color = CR_GREEN;
					} else if (player->id == displayplayer().id) {
						color = CR_GOLD;
					}
				} else {
					if (player->id == displayplayer().id) {
						color = CR_GOLD;
					}
				}
				std::string drawName = player->userinfo.netname;
				if (player->QueuePosition)
				{
					std::string buffer = fmt::format("{:d}. {}", player->QueuePosition, player->userinfo.netname);
					hud::DrawText(x, y, scale, x_align, y_align, x_origin, y_origin,
						buffer.c_str(), color, force_opaque);
				}
				else
				{
					hud::DrawText(x, y, scale, x_align, y_align, x_origin, y_origin,
						player->userinfo.netname.c_str(), color, force_opaque);
				}
				y += 7 + padding;
				drawn += 1;
			} else {
				skip -= 1;
			}
		}
	}
}

// Draw a list of round wins in the game.  Lines up with player names.
void EAPlayerRoundWins(int x, int y, const float scale, const x_align_t x_align,
                       const y_align_t y_align, const x_align_t x_origin,
                       const y_align_t y_origin, const short padding, const short limit,
                       const bool force_opaque)
{
	byte drawn = 0;
	for (const auto& player : sortedPlayers())
	{
		// Make sure we're not overrunning our limit.
		if (limit != 0 && drawn >= limit)
		{
			break;
		}

		if (ingamePlayer(*player))
		{
			std::string buffer = fmt::sprintf("%d", player->roundwins);

			hud::DrawText(x, y, scale, x_align, y_align, x_origin, y_origin,
			              buffer.c_str(), CR_GREY, force_opaque);
			y += 7 + padding;
			drawn += 1;
		}
	}
}

// Draw a list of lives in the game.  Lines up with player names.
void EAPlayerLives(int x, int y, const float scale, const x_align_t x_align,
                   const y_align_t y_align, const x_align_t x_origin,
                   const y_align_t y_origin, const short padding, const short limit,
                   const bool force_opaque)
{
	byte drawn = 0;
	for (const auto& player : sortedPlayers())
	{
		// Make sure we're not overrunning our limit.
		if (limit != 0 && drawn >= limit)
		{
			break;
		}

		if (ingamePlayer(*player))
		{
			std::string buffer = fmt::sprintf("%d", player->lives);

			hud::DrawText(x, y, scale, x_align, y_align, x_origin, y_origin,
			              buffer.c_str(), CR_GREY, force_opaque);
			y += 7 + padding;
			drawn += 1;
		}
	}
}

// Draw a list of lives on a team.  Lines up with player names.
void EATeamPlayerLives(int x, int y, const float scale, const x_align_t x_align,
                       const y_align_t y_align, const x_align_t x_origin,
                       const y_align_t y_origin, const short padding, const short limit,
                       const byte team, const bool force_opaque)
{
	byte drawn = 0;
	for (const auto& player : sortedPlayers())
	{
		// Make sure we're not overrunning our limit.
		if (limit != 0 && drawn >= limit)
		{
			break;
		}

		if (inTeamPlayer(*player, team))
		{
			std::string buffer = fmt::sprintf("%d", player->lives);

			hud::DrawText(x, y, scale, x_align, y_align, x_origin, y_origin,
			              buffer.c_str(), CR_GREY, force_opaque);
			y += 7 + padding;
			drawn += 1;
		}
	}
}

// Draw a list of frags in the game.  Lines up with player names.
void EAPlayerFrags(int x, int y, const float scale,
                   const x_align_t x_align, const y_align_t y_align,
                   const x_align_t x_origin, const y_align_t y_origin,
                   const short padding, const short limit,
                   const bool force_opaque) {
	byte drawn = 0;

	for (const auto& player : sortedPlayers())
	{
		// Make sure we're not overrunning our limit.
		if (limit != 0 && drawn >= limit) {
			break;
		}

		if (ingamePlayer(*player)) {
			std::ostringstream buffer;
			buffer << player->fragcount;

			hud::DrawText(x, y, scale, x_align, y_align, x_origin, y_origin,
			              buffer.str().c_str(), CR_GREY, force_opaque);
			y += 7 + padding;
			drawn += 1;
		}
	}
}

// Draw a list of frags on a team.  Lines up with player names.
void EATeamPlayerFrags(int x, int y, const float scale,
                       const x_align_t x_align, const y_align_t y_align,
                       const x_align_t x_origin, const y_align_t y_origin,
                       const short padding, const short limit,
                       const byte team, const bool force_opaque) {
	byte drawn = 0;
	int frags = 0;

	for (const auto& player : sortedPlayers())
	{
		// Make sure we're not overrunning our limit.
		if (limit != 0 && drawn >= limit) {
			break;
		}

		if (G_IsRoundsGame() && G_IsLivesGame())
		{
			frags = player->totalpoints;
		}
		else
		{
			frags = player->fragcount;
		}


		if (inTeamPlayer(*player, team)) {
			std::ostringstream buffer;
			buffer << frags;

			hud::DrawText(x, y, scale, x_align, y_align, x_origin, y_origin,
			              buffer.str().c_str(), CR_GREY, force_opaque);
			y += 7 + padding;
			drawn += 1;
		}
	}
}

// Draw a list of kills in the game.  Lines up with player names.
void EAPlayerDamage(int x, int y, const float scale, const x_align_t x_align,
                    const y_align_t y_align, const x_align_t x_origin,
                    const y_align_t y_origin, const short padding, const short limit,
                    const bool force_opaque)
{
	byte drawn = 0;
	for (const auto& player : sortedPlayers())
	{
		// Make sure we're not overrunning our limit.
		if (limit != 0 && drawn >= limit)
		{
			break;
		}

		if (ingamePlayer(*player))
		{
			std::ostringstream buffer;
			buffer << player->monsterdmgcount;

			hud::DrawText(x, y, scale, x_align, y_align, x_origin, y_origin,
			              buffer.str().c_str(), CR_GREY, force_opaque);
			y += 7 + padding;
			drawn += 1;
		}
	}
}

// Draw a list of kills in the game.  Lines up with player names.
void EAPlayerKills(int x, int y, const float scale,
                   const x_align_t x_align, const y_align_t y_align,
                   const x_align_t x_origin, const y_align_t y_origin,
                   const short padding, const short limit,
                   const bool force_opaque) {
	byte drawn = 0;
	for (const auto& player : sortedPlayers())
	{
		// Make sure we're not overrunning our limit.
		if (limit != 0 && drawn >= limit) {
			break;
		}

		if (ingamePlayer(*player)) {
			std::ostringstream buffer;
			buffer << player->killcount;

			hud::DrawText(x, y, scale, x_align, y_align, x_origin, y_origin,
			              buffer.str().c_str(), CR_GREY, force_opaque);
			y += 7 + padding;
			drawn += 1;
		}
	}
}

// Draw a list of deaths in the game.  Lines up with player names.
void EAPlayerDeaths(int x, int y, const float scale,
                    const x_align_t x_align, const y_align_t y_align,
                    const x_align_t x_origin, const y_align_t y_origin,
                    const short padding, const short limit,
                    const bool force_opaque) {
	byte drawn = 0;
	int deaths = 0;
	for (const auto& player : sortedPlayers())
	{
		// Make sure we're not overrunning our limit.
		if (limit != 0 && drawn >= limit) {
			break;
		}

		if (G_IsRoundsGame() && !G_IsDuelGame())
		{
			deaths = player->totaldeaths;
		}
		else
		{
			deaths = player->deathcount;
		}


		if (ingamePlayer(*player)) {
			std::ostringstream buffer;
			buffer << deaths;

			hud::DrawText(x, y, scale, x_align, y_align, x_origin, y_origin,
			              buffer.str().c_str(), CR_GREY, force_opaque);
			y += 7 + padding;
			drawn += 1;
		}
	}
}

// Draw a list of points on a team.  Lines up with player names.
void EATeamPlayerPoints(int x, int y, const float scale,
                        const x_align_t x_align, const y_align_t y_align,
                        const x_align_t x_origin, const y_align_t y_origin,
                        const short padding, const short limit,
                        const byte team, const bool force_opaque) {
	byte drawn = 0;
	int points = 0;

	for (const auto& player : sortedPlayers())
	{
		// Make sure we're not overrunning our limit.
		if (limit != 0 && drawn >= limit) {
			break;
		}

		if (G_IsRoundsGame())
		{
			points = player->totalpoints;
		}
		else
		{
			points = player->points;
		}

		if (inTeamPlayer(*player, team)) {
			std::ostringstream buffer;
			buffer << points;

			hud::DrawText(x, y, scale, x_align, y_align, x_origin, y_origin,
			              buffer.str().c_str(), CR_GREY, force_opaque);
			y += 7 + padding;
			drawn += 1;
		}
	}
}

// Draw a list of K/D ratios in the game.  Lines up with player names.
// FIXME: Nothing in the player struct holds player kills, so we use
//        frags instead.
void EAPlayerKD(int x, int y, const float scale,
                const x_align_t x_align, const y_align_t y_align,
                const x_align_t x_origin, const y_align_t y_origin,
                const short padding, const short limit,
                const bool force_opaque) {
	byte drawn = 0;
	for (const auto& player : sortedPlayers())
	{
		// Make sure we're not overrunning our limit.
		if (limit != 0 && drawn >= limit) {
			break;
		}

		if (ingamePlayer(*player)) {
			std::ostringstream buffer;
			buffer.precision(2);
			buffer << std::fixed;
			float kd;
			if (player->deathcount == 0)
				kd = static_cast<float>(player->fragcount) / 1.0f;
			else {
				kd = static_cast<float>(player->fragcount) / static_cast<float>(player->deathcount);
			}
			buffer << kd;

			hud::DrawText(x, y, scale, x_align, y_align, x_origin, y_origin,
			              buffer.str().c_str(), CR_GREY, force_opaque);
			y += 7 + padding;
			drawn += 1;
		}
	}
}

// Draw a list of K/D ratios on a team.  Lines up with player names.
// FIXME: Nothing in the player struct holds player kills, so we use
//        frags instead.
void EATeamPlayerKD(int x, int y, const float scale,
                    const x_align_t x_align, const y_align_t y_align,
                    const x_align_t x_origin, const y_align_t y_origin,
                    const short padding, const short limit,
                    const byte team, const bool force_opaque) {
	byte drawn = 0;
	for (const auto& player : sortedPlayers())
	{
		// Make sure we're not overrunning our limit.
		if (limit != 0 && drawn >= limit) {
			break;
		}

		if (inTeamPlayer(*player, team)) {
			std::ostringstream buffer;
			buffer.precision(2);
			buffer << std::fixed;
			float kd;
			if (player->deathcount == 0)
				kd = static_cast<float>(player->fragcount) / 1.0f;
			else {
				kd = static_cast<float>(player->fragcount) / static_cast<float>(player->deathcount);
			}
			buffer << kd;

			hud::DrawText(x, y, scale, x_align, y_align, x_origin, y_origin,
			              buffer.str().c_str(), CR_GREY, force_opaque);
			y += 7 + padding;
			drawn += 1;
		}
	}
}

// Draw a list of player times in the game (in minutes).  Lines up with
// player names.
void EAPlayerTimes(int x, int y, const float scale,
                   const x_align_t x_align, const y_align_t y_align,
                   const x_align_t x_origin, const y_align_t y_origin,
                   const short padding, const short limit,
                   const bool force_opaque) {
	byte drawn = 0;
	for (const auto& player : sortedPlayers())
	{
		// Make sure we're not overrunning our limit.
		if (limit != 0 && drawn >= limit) {
			break;
		}

		if (ingamePlayer(*player)) {
			std::ostringstream buffer;
			buffer << player->GameTime / 60;

			hud::DrawText(x, y, scale, x_align, y_align, x_origin, y_origin,
			              buffer.str().c_str(), CR_GREY, force_opaque);
			y += 7 + padding;
			drawn += 1;
		}
	}
}

// Draw a list of player times on a team (in minutes).  Lines up with
// player names.
void EATeamPlayerTimes(int x, int y, const float scale,
                       const x_align_t x_align, const y_align_t y_align,
                       const x_align_t x_origin, const y_align_t y_origin,
                       const short padding, const short limit,
                       const byte team, const bool force_opaque) {
	byte drawn = 0;
	for (const auto& player : sortedPlayers())
	{
		// Make sure we're not overrunning our limit.
		if (limit != 0 && drawn >= limit) {
			break;
		}

		if (inTeamPlayer(*player, team)) {
			std::ostringstream buffer;
			buffer << player->GameTime / 60;

			hud::DrawText(x, y, scale, x_align, y_align, x_origin, y_origin,
			              buffer.str().c_str(), CR_GREY, force_opaque);
			y += 7 + padding;
			drawn += 1;
		}
	}
}

// Draw a list of pings in the game.  Lines up with player names.
void EAPlayerPings(int x, int y, const float scale,
                   const x_align_t x_align, const y_align_t y_align,
                   const x_align_t x_origin, const y_align_t y_origin,
                   const short padding, const short limit,
                   const bool force_opaque) {
	byte drawn = 0;
	for (const auto& player : sortedPlayers())
	{
		// Make sure we're not overrunning our limit.
		if (limit != 0 && drawn >= limit) {
			break;
		}

		if (ingamePlayer(*player)) {
			std::ostringstream buffer;
			buffer << player->ping;

			hud::DrawText(x, y, scale, x_align, y_align, x_origin, y_origin,
			              buffer.str().c_str(), pingTextColor(player->ping),
			              force_opaque);
			y += 7 + padding;
			drawn += 1;
		}
	}
}

// Draw a list of pings on a team.  Lines up with player names.
void EATeamPlayerPings(int x, int y, const float scale,
                       const x_align_t x_align, const y_align_t y_align,
                       const x_align_t x_origin, const y_align_t y_origin,
                       const short padding, const short limit,
                       const byte team, const bool force_opaque) {
	byte drawn = 0;
	for (const auto& player : sortedPlayers())
	{
		// Make sure we're not overrunning our limit.
		if (limit != 0 && drawn >= limit) {
			break;
		}

		if (inTeamPlayer(*player, team)) {
			std::ostringstream buffer;
			buffer << player->ping;

			hud::DrawText(x, y, scale, x_align, y_align, x_origin, y_origin,
			              buffer.str().c_str(), pingTextColor(player->ping),
			              force_opaque);
			y += 7 + padding;
			drawn += 1;
		}
	}
}

// Draw a list of spectator pings.  Lines up with spectators given the same
// skip and limit.
void EASpectatorPings(int x, int y, const float scale,
                      const x_align_t x_align, const y_align_t y_align,
                      const x_align_t x_origin, const y_align_t y_origin,
                      const short padding, short skip, const short limit,
                      const bool force_opaque) {
	byte drawn = 0;
	for (const auto& player : sortedPlayers())
	{
		// Make sure we're not overrunning our limit.
		if (limit != 0 && drawn >= limit) {
			break;
		}

		if (spectatingPlayer(*player)) {
			if (skip <= 0) {
				std::ostringstream buffer;
				buffer << player->ping;

				hud::DrawText(x, y, scale, x_align, y_align, x_origin, y_origin,
				              buffer.str().c_str(), pingTextColor(player->ping),
				              force_opaque);
				y += 7 + padding;
				drawn += 1;
			} else {
				skip -= 1;
			}
		}
	}
}

// Target structure.
typedef struct {
	player_t* PlayPtr;
	int Distance;
	int Color;
} TargetInfo_t;

// Draw a list of targets.  Thanks to GhostlyDeath for the original function.
void EATargets(int x, int y, const float scale,
               const x_align_t x_align, const y_align_t y_align,
               const x_align_t x_origin, const y_align_t y_origin,
               const short padding, const short limit,
               const bool force_opaque) {
	if (gamestate != GS_LEVEL) {
		// We're not in the game.
		return;
	}

	const AActor* displaymobj = CL_GetDisplayMobj();

	if (not displaymobj)
	{
		// For some reason, the displayed object doesn't have a mobj, so
		// if we let this function run we're going to crash.
		return;
	}

	if (!hud_targetnames) {
		// We don't want to see target names.
		return;
	}

	const bool netdemoplaying = ::netdemo.isInPlayback();
	std::vector<TargetInfo_t> Targets;
	const float fov = 45.0f;
	const fixed_t distance = 512 * FRACUNIT;

	// What players should be drawn?
	for (auto& player : players)
	{
		if (player.spectator || !(player.mo) || player.mo->health <= 0)
			continue;

		// We don't care about the player whose eyes we are looking through.
		if (player.id == cmdstate.GetDisplayPlayerId())
			continue;

		if (not P_ActorInFOV(displaymobj, player.mo, fov, distance))
			continue;

		// The server doesn't want us to see enemy target names.
		if (cmdstate.IsPlayer()
			and not netdemoplaying
			and not ::sv_allowtargetnames
			and not consoleplayer().spectator
			and not P_AreTeammates(displayplayer(), player))
		{
			continue;
		}

		// Pick a decent color for the player name.
		int color;
		if (G_IsTeamGame()) {
			// In teamgames, we want to use team colors for targets.
			color = V_GetTextColor(GetTeamInfo(player.userinfo.team)->TextColor.c_str());
		} else {
			color = CR_GREY;
		}

		// Ok, make the temporary player info then add it
		TargetInfo_t temp = {
			&player,
			P_AproxDistance2(displaymobj, player.mo) >> FRACBITS,
			color
		};
		Targets.push_back(temp);
	}

	// GhostlyDeath -- Now Sort (hopefully I got my selection sort working!)
	for (size_t i = 0; i < Targets.size(); i++) {
		for (size_t j = i + 1; j < Targets.size(); j++) {
			if (Targets[j].Distance < Targets[i].Distance) {
				player_t* PlayPtr = Targets[i].PlayPtr;
				int Distance = Targets[i].Distance;
				int Color = Targets[i].Color;
				Targets[i].PlayPtr = Targets[j].PlayPtr;
				Targets[i].Distance = Targets[j].Distance;
				Targets[i].Color = Targets[j].Color;
				Targets[j].PlayPtr = PlayPtr;
				Targets[j].Distance = Distance;
				Targets[j].Color = Color;
			}
		}
	}

	// [AM] New ElementArray drawing function
	byte drawn = 0;
	for (const auto& target : Targets)
	{
		// Make sure we're not overrunning our limit.
		if (limit != 0 && drawn >= limit)
		{
			break;
		}

		if (target.PlayPtr == &(consoleplayer()) and not cmdstate.IsFreecam())
		{
			// You're looking at yourself.
			hud::DrawText(x, y, scale, x_align, y_align, x_origin, y_origin, "You",
			              target.Color);
		}
		else
		{
			// Figure out if we should be showing this player's health.
			std::string nameplate;
			if (netdemoplaying || (::hud_targethealth_debug &&
			                       P_AreTeammates(*target.PlayPtr, consoleplayer())))
			{
				int health = target.PlayPtr->health;

				const char* color;
				if (health < 25)
					color = TEXTCOLOR_RED;
				else if (health < 50)
					color = TEXTCOLOR_ORANGE;
				else if (health < 75)
					color = TEXTCOLOR_GOLD;
				else if (health < 110)
					color = TEXTCOLOR_GREEN;
				else
					color = TEXTCOLOR_LIGHTBLUE;

				nameplate = fmt::sprintf("%s %s%d",
				          target.PlayPtr->userinfo.netname, color, health);
			}
			else
			{
				nameplate = target.PlayPtr->userinfo.netname;
			}
			hud::DrawText(x, y, scale, x_align, y_align, x_origin, y_origin,
			              nameplate.c_str(), target.Color);
		}

		y += 7 + padding;
		drawn += 1;
	}
}

}
