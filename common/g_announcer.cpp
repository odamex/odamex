// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// $Id: 3c01e3a3da701b2b04c5fb73ed4849867fa1ebe5 $
//
// Copyright (C) 1998-2006 by Randy Heit (ZDoom).
// Copyright (C) 2006-2025 by The Odamex Team.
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
//   Handles the loading of data from all ONCRINFO lumps,
//   as well as static functions to handle announcer events.
//
//-----------------------------------------------------------------------------

#include "odamex.h"

#include "w_wad.h"
#include "oscanner.h"
#include "gstrings.h"
#include "g_announcer.h"
#include "g_gametype.h"
#include "g_levelstate.h"
#include "s_sound.h"
#include "p_horde.h"
#include "p_tick.h"

namespace
{
constexpr int MS_PER_SECOND = 1000;
constexpr int FIVE_MINUTES_IN_SECONDS = 5 * SECONDS_PER_MINUTE;
} // namespace

AnnouncerManager& AnnouncerManager::getInstance()
{
	static AnnouncerManager instance;
	return instance;
}

AnnouncerManager::AnnouncerManager() = default;

AnnouncerManager::~AnnouncerManager() = default;

void AnnouncerManager::reset()
{
	announcerDict.clear();
	loadedAnnouncer = Announcer_s();
	clearQueue();
}

bool AnnouncerManager::isAnnouncerLoaded(const std::string& announcer) const
{
	return announcerDict.contains(announcer);
}

bool AnnouncerManager::namedTokenExists(const std::string& tokenName)
{
	// Build a list of all tokens if we haven't already.
	if (allTokens.empty())
	{
		allTokens.insert(allTokens.end(), announcerCTFTokens.begin(), announcerCTFTokens.end());
		allTokens.insert(allTokens.end(), announcerHordeTokens.begin(), announcerHordeTokens.end());
		allTokens.insert(allTokens.end(), announcerSurvivalTokens.begin(), announcerSurvivalTokens.end());
		allTokens.insert(allTokens.end(), announcerCountdownTokens.begin(), announcerCountdownTokens.end());
		allTokens.insert(allTokens.end(), announcerTimeWarningsTokens.begin(), announcerTimeWarningsTokens.end());
		allTokens.insert(allTokens.end(), announcerFirstBloodTokens.begin(), announcerFirstBloodTokens.end());
		allTokens.insert(allTokens.end(), announcerFragTrackingTokens.begin(), announcerFragTrackingTokens.end());
		allTokens.insert(allTokens.end(), announcerLeadTrackingTokens.begin(), announcerLeadTrackingTokens.end());
		allTokens.insert(allTokens.end(), announcerResultTrackingTokens.begin(), announcerResultTrackingTokens.end());
	}

	return std::ranges::find(allTokens, tokenName) != allTokens.end();
}

std::string AnnouncerManager::getLeftAnnouncer(const std::string& currentAnnouncer) const
{
	if (announcerDict.empty())
	{
		return "";
	}
	if (announcerDict.size() == 1)
	{
		return announcerDict.begin()->first;
	}

	const auto it = announcerDict.find(currentAnnouncer);

	if (it == announcerDict.end())
	{
		return announcerDict.begin()->first;
	}
	if (it == announcerDict.begin())
	{
		// Wrap around to the end
		return std::prev(announcerDict.end())->first;
	}

	return std::prev(it)->first;
}

std::string AnnouncerManager::getRightAnnouncer(const std::string& currentAnnouncer) const
{
	if (announcerDict.empty())
	{
		return "";
	}
	if (announcerDict.size() == 1)
	{
		return announcerDict.begin()->first;
	}
	auto it = announcerDict.find(currentAnnouncer);
	if (it == announcerDict.end())
	{
		return announcerDict.begin()->first;
	}

	it = std::next(it);

	if (it == announcerDict.end())
	{
		// Wrap around to the beginning
		return announcerDict.begin()->first;
	}

	return it->first;
}

const AnnouncerMetaData_s& AnnouncerManager::getAnnouncerMetadata(const std::string& announcer)
{
	const auto it = announcerDict.find(announcer);
	if (it != announcerDict.end())
	{
		return it->second.metadata;
	}
	return emptyMetadata;
}

void AnnouncerManager::loadAnnouncerDefaults()
{
	Announcer_s defaultAnnouncer;

	AnnouncerMetaData_s metadata = AnnouncerMetaData_s();

	metadata.name = "Official Odamex Announcer";
	metadata.description = "The official Odamex announcer pack.";
	metadata.author = "Manc";

	// Fill in default sounds
	// Possessive CTF Announcements
	defaultAnnouncer.soundDict.emplace(ANN_YOURFLAGTAKEN, "vox/your/flag/take");
	defaultAnnouncer.soundDict.emplace(ANN_ENEMYFLAGTAKEN, "vox/enemy/flag/take");
	defaultAnnouncer.soundDict.emplace(ANN_YOURFLAGDROPPED, "vox/your/flag/drop");
	defaultAnnouncer.soundDict.emplace(ANN_ENEMYFLAGDROPPED, "vox/enemy/flag/drop");
	defaultAnnouncer.soundDict.emplace(ANN_YOURFLAGISBEINGRETURNED, "vox/your/flag/manualreturn");
	defaultAnnouncer.soundDict.emplace(ANN_ENEMYFLAGISBEINGRETURNED, "vox/enemy/flag/manualreturn");
	defaultAnnouncer.soundDict.emplace(ANN_YOURFLAGRETURNED, "vox/your/flag/return");
	defaultAnnouncer.soundDict.emplace(ANN_ENEMYFLAGRETURNED, "vox/enemy/flag/return");
	defaultAnnouncer.soundDict.emplace(ANN_YOURTEAMSCORES, "vox/your/score");
	defaultAnnouncer.soundDict.emplace(ANN_ENEMYTEAMSCORES, "vox/enemy/score");

	// Team Based CTF Announcements
	defaultAnnouncer.soundDict.emplace(ANN_REDFLAGTAKEN, "vox/red/flag/take");
	defaultAnnouncer.soundDict.emplace(ANN_BLUEFLAGTAKEN, "vox/blue/flag/take");
	defaultAnnouncer.soundDict.emplace(ANN_GREENFLAGTAKEN, "vox/green/flag/take");
	defaultAnnouncer.soundDict.emplace(ANN_REDFLAGDROPPED, "vox/red/flag/drop");
	defaultAnnouncer.soundDict.emplace(ANN_BLUEFLAGDROPPED, "vox/blue/flag/drop");
	defaultAnnouncer.soundDict.emplace(ANN_GREENFLAGDROPPED, "vox/green/flag/drop");
	defaultAnnouncer.soundDict.emplace(ANN_REDFLAGISBEINGRETURNED, "vox/red/flag/manualreturn");
	defaultAnnouncer.soundDict.emplace(ANN_BLUEFLAGISBEINGRETURNED, "vox/blue/flag/manualreturn");
	defaultAnnouncer.soundDict.emplace(ANN_GREENFLAGISBEINGRETURNED, "vox/green/flag/manualreturn");
	defaultAnnouncer.soundDict.emplace(ANN_REDFLAGRETURNED, "vox/red/flag/return");
	defaultAnnouncer.soundDict.emplace(ANN_BLUEFLAGRETURNED, "vox/blue/flag/return");
	defaultAnnouncer.soundDict.emplace(ANN_GREENFLAGRETURNED, "vox/green/flag/return");
	defaultAnnouncer.soundDict.emplace(ANN_REDTEAMSCORES, "vox/red/score");
	defaultAnnouncer.soundDict.emplace(ANN_BLUETEAMSCORES, "vox/blue/score");
	defaultAnnouncer.soundDict.emplace(ANN_GREENTEAMSCORES, "vox/green/score");

	// Horde Mode Announcements
	defaultAnnouncer.soundDict.emplace(ANN_HORDEBOSSSPAWN, "vox/horde/bossspawn");
	defaultAnnouncer.soundDict.emplace(ANN_LASTPLAYERALIVE, "vox/lastplayeralive");
	defaultAnnouncer.soundDict.emplace(ANN_REVIVEDPLAYER, "vox/horde/revivedplayer");

	// General Announcements
	defaultAnnouncer.soundDict.emplace(ANN_FIVEMINUTEWARNING, "vox/fiveminutewarning");
	defaultAnnouncer.soundDict.emplace(ANN_ONEMINUTEWARNING, "vox/oneminutewarning");
	defaultAnnouncer.soundDict.emplace(ANN_THREEFRAGSLEFT, "vox/threefragsleft");
	defaultAnnouncer.soundDict.emplace(ANN_TWOFRAGSLEFT, "vox/twofragsleft");
	defaultAnnouncer.soundDict.emplace(ANN_ONEFRAGLEFT, "vox/onefragleft");
	defaultAnnouncer.soundDict.emplace(ANN_FIVE, "vox/five");
	defaultAnnouncer.soundDict.emplace(ANN_FOUR, "vox/four");
	defaultAnnouncer.soundDict.emplace(ANN_THREE, "vox/three");
	defaultAnnouncer.soundDict.emplace(ANN_TWO, "vox/two");
	defaultAnnouncer.soundDict.emplace(ANN_ONE, "vox/one");
	defaultAnnouncer.soundDict.emplace(ANN_FIGHT, "vox/fight");
	defaultAnnouncer.soundDict.emplace(ANN_PLAYERELIMINATED, "vox/playereliminated");
	defaultAnnouncer.soundDict.emplace(ANN_FIRSTBLOOD, "vox/firstblood");

	// Lead Change Announcements
	defaultAnnouncer.soundDict.emplace(ANN_YOUHAVETHELEAD, "vox/youhavethelead");
	defaultAnnouncer.soundDict.emplace(ANN_YOULOSTTHELEAD, "vox/youlostthelead");
	defaultAnnouncer.soundDict.emplace(ANN_YOUTIEDFORTHELEAD, "vox/youtiedforthelead");

	// Match Result Announcements
	defaultAnnouncer.soundDict.emplace(ANN_YOUWIN, "vox/youwin");
	defaultAnnouncer.soundDict.emplace(ANN_YOULOSE, "vox/youlose");
	defaultAnnouncer.soundDict.emplace(ANN_YOUTIED, "vox/youtied");

	// Multi Kill Announcements
	defaultAnnouncer.soundDict["multi 2"] = "vox/multi/doublekill";
	defaultAnnouncer.soundDict["multi 3"] = "vox/multi/triplekill";
	defaultAnnouncer.soundDict["multi 4"] = "vox/multi/multikill";
	defaultAnnouncer.soundDict["multi 5"] = "vox/multi/ultrakill";
	defaultAnnouncer.soundDict["multi 6"] = "vox/multi/overkill";
	defaultAnnouncer.soundDict["multi 7"] = "vox/multi/megakill";
	defaultAnnouncer.soundDict["multi 8"] = "vox/multi/monsterkill";
	defaultAnnouncer.soundDict["multi 9"] = "vox/multi/mythickill";
	defaultAnnouncer.soundDict["multi 10"] = "vox/multi/killionaire";
	defaultAnnouncer.soundDict["multi 11"] = "vox/multi/terminator";

	// Spree Announcements
	defaultAnnouncer.soundDict["spree 1"] = "vox/spree/killingspree";
	defaultAnnouncer.soundDict["spree 2"] = "vox/spree/rampage";
	defaultAnnouncer.soundDict["spree 3"] = "vox/spree/dominating";
	defaultAnnouncer.soundDict["spree 4"] = "vox/spree/unstoppable";
	defaultAnnouncer.soundDict["spree 5"] = "vox/spree/untouchable";
	defaultAnnouncer.soundDict["spree 6"] = "vox/spree/legendary";

	defaultAnnouncer.metadata = metadata;

	announcerDict[metadata.name] = defaultAnnouncer;

	loadedAnnouncer = announcerDict[metadata.name];
}

std::string AnnouncerManager::getTokenForEvent(const std::string_view event)
{
	const auto it = loadedAnnouncer.soundDict.find(std::string(event));
	if (it != loadedAnnouncer.soundDict.end())
	{
		return it->second;
	}
	return "";
}

void AnnouncerManager::loadAnnouncerByName(const std::string& announcer)
{
	const auto it = announcerDict.find(announcer);
	if (it != announcerDict.end())
	{
		loadedAnnouncer = it->second;
	}
	else
	{
		// Load default announcer if nothing is found.
		if (announcerDict.empty())
		{
			loadAnnouncerDefaults();
		}
		else
		{
			loadedAnnouncer = announcerDict.begin()->second;
		}
	}
}

void AnnouncerManager::loadAnnouncers(const std::unordered_map<std::string, Announcer_s>& newAnnouncers)
{
	for (auto& it : newAnnouncers)
	{
		if (not announcerDict.contains(it.first))
		{
			announcerDict[it.first] = it.second;
		}
		else
		{
			// Merge existing announcer with new one.
			Announcer_s& existingAnnouncer = announcerDict[it.first];
			// Update metadata
			existingAnnouncer.metadata = it.second.metadata;
			// Merge sound dictionaries
			for (auto& soundIt : it.second.soundDict)
			{
				existingAnnouncer.soundDict[soundIt.first] = soundIt.second;
			}
		}
	}
}

void AnnouncerManager::playAndSetDelay(const std::string& soundName)
{
	S_Sound(CHAN_ANNOUNCER, soundName.c_str(), 1, ATTN_NONE);

	// Look up the sound's duration and convert to tics for the delay.
	const int sfxId = S_FindSound(soundName.c_str());
	if (sfxId != -1)
	{
		const unsigned int ms = S_sfx[sfxId].ms;
		delayTicsRemaining = static_cast<int>((ms * TICRATE) / MS_PER_SECOND);
	}
	else
	{
		// Fallback: use a reasonable default delay if we can't find the sound info.
		delayTicsRemaining = TICRATE; // 1 second
	}
}

void AnnouncerManager::queueSound(const std::string& soundName)
{
	if (delayTicsRemaining <= 0 and soundQueue.empty())
	{
		// Nothing playing, play immediately.
		playAndSetDelay(soundName);
	}
	else
	{
		soundQueue.push(soundName);
	}
}

void AnnouncerManager::tick()
{
	if (delayTicsRemaining > 0)
		delayTicsRemaining--;

	if (delayTicsRemaining <= 0 and not soundQueue.empty())
	{
		const std::string nextSound = soundQueue.front();
		soundQueue.pop();
		playAndSetDelay(nextSound);
	}
}

void AnnouncerManager::clearQueue()
{
	std::queue<std::string>().swap(soundQueue);
	delayTicsRemaining = 0;
}

void AnnouncerManager::setPendingSpree(int level, const std::string& announcerSound,
                                       const std::string& gameSfx)
{
	if (level > pendingSpreeLevel)
	{
		pendingSpreeLevel = level;
		pendingSpreeAnnouncerSound = announcerSound;
		pendingSpreeGameSfx = gameSfx;
	}
}

void AnnouncerManager::setPendingMultiKill(int level, const std::string& announcerSound,
                                           const std::string& gameSfx)
{
	if (level > pendingMultiKillLevel)
	{
		pendingMultiKillLevel = level;
		pendingMultiKillAnnouncerSound = announcerSound;
		pendingMultiKillGameSfx = gameSfx;
	}
}

void AnnouncerManager::flushPendingSounds()
{
	if (pendingSpreeLevel >= 0)
	{
		if (not pendingSpreeGameSfx.empty() and S_FindSound(pendingSpreeGameSfx.c_str()) != -1)
			S_Sound(CHAN_GAMEINFO, pendingSpreeGameSfx.c_str(), 1, ATTN_NONE);

		if (not pendingSpreeAnnouncerSound.empty() and
		    S_FindSound(pendingSpreeAnnouncerSound.c_str()) != -1)
			S_Sound(CHAN_ANNOUNCER, pendingSpreeAnnouncerSound.c_str(), 1, ATTN_NONE);
	}

	if (pendingMultiKillLevel >= 0)
	{
		if (not pendingMultiKillGameSfx.empty() and
		    S_FindSound(pendingMultiKillGameSfx.c_str()) != -1)
			S_Sound(CHAN_GAMEINFO, pendingMultiKillGameSfx.c_str(), 1, ATTN_NONE);

		if (not pendingMultiKillAnnouncerSound.empty() and
		    S_FindSound(pendingMultiKillAnnouncerSound.c_str()) != -1)
			S_Sound(CHAN_ANNOUNCER, pendingMultiKillAnnouncerSound.c_str(), 1, ATTN_NONE);
	}

	clearPendingSounds();
}

void AnnouncerManager::clearPendingSounds()
{
	pendingSpreeLevel = -1;
	pendingSpreeAnnouncerSound.clear();
	pendingSpreeGameSfx.clear();

	pendingMultiKillLevel = -1;
	pendingMultiKillAnnouncerSound.clear();
	pendingMultiKillGameSfx.clear();
}

void AnnouncerManager::resetAnnouncements()
{
	resetFragWarnings();
	resetFightAnnouncement();
	resetCountdownAnnouncements();
	resetFirstBloodAnnouncement();
	resetLeadTracking();
	clearPendingSounds();
	clearQueue();
}

void P_FlushPendingAnnouncerSounds()
{
	if (not ::clientside)
		return;

	AnnouncerManager::getInstance().flushPendingSounds();
}

void P_TickAnnouncerQueue()
{
	if (not ::clientside)
		return;

	AnnouncerManager::getInstance().tick();
}

void AnnouncerManager::resetFragWarnings()
{
	fragWarning3Announced = false;
	fragWarning2Announced = false;
	fragWarning1Announced = false;
}

void AnnouncerManager::announceFragWarning3()
{
	fragWarning3Announced = true;
	const std::string sound = getTokenForEvent(ANN_THREEFRAGSLEFT);
	if (not sound.empty() and S_FindSound(sound.c_str()) != -1)
		S_Sound(CHAN_ANNOUNCER, sound.c_str(), 1, ATTN_NONE);
}

void AnnouncerManager::announceFragWarning2()
{
	fragWarning2Announced = true;
	fragWarning3Announced = true;
	const std::string sound = getTokenForEvent(ANN_TWOFRAGSLEFT);
	if (not sound.empty() and S_FindSound(sound.c_str()) != -1)
		S_Sound(CHAN_ANNOUNCER, sound.c_str(), 1, ATTN_NONE);
}

void AnnouncerManager::announceFragWarning1()
{
	fragWarning1Announced = true;
	fragWarning2Announced = true;
	fragWarning3Announced = true;
	const std::string sound = getTokenForEvent(ANN_ONEFRAGLEFT);
	if (not sound.empty() and S_FindSound(sound.c_str()) != -1)
		S_Sound(CHAN_ANNOUNCER, sound.c_str(), 1, ATTN_NONE);
}

void AnnouncerManager::announceFiveMinuteWarning()
{
	const std::string sound = getTokenForEvent(ANN_FIVEMINUTEWARNING);
	if (not sound.empty() and S_FindSound(sound.c_str()) != -1)
		S_Sound(CHAN_ANNOUNCER, sound.c_str(), 1, ATTN_NONE);
}

void AnnouncerManager::announceOneMinuteWarning()
{
	const std::string sound = getTokenForEvent(ANN_ONEMINUTEWARNING);
	if (not sound.empty() and S_FindSound(sound.c_str()) != -1)
		S_Sound(CHAN_ANNOUNCER, sound.c_str(), 1, ATTN_NONE);
}

EXTERN_CVAR(sv_fraglimit)

#ifdef CLIENT_APP
EXTERN_CVAR(snd_announcefragtracking)
#endif

void P_CheckFragWarnings()
{
	// Only play sounds on the client
	if (not ::clientside)
		return;

#ifdef CLIENT_APP
	if (not snd_announcefragtracking)
		return;
#endif

	if (not G_UsesFraglimit() or sv_fraglimit <= 0)
		return;

	// Find the leading score (player or team)
	int leadingScore = 0;

	AnnouncerManager& instance = AnnouncerManager::getInstance();

	if (G_IsTeamGame())
	{
		TeamsView tv = TeamQuery().sortScore().filterSortMax().execute();
		if (not tv.empty())
			leadingScore = tv.front()->Points;
	}
	else
	{
		PlayerResults pr = PlayerQuery().sortFrags().filterSortMax().execute();
		if (pr.count > 0)
			leadingScore = pr.players.front()->fragcount;
	}

	const int fragsRemaining = sv_fraglimit.asInt() - leadingScore;

	if (fragsRemaining > 3)
	{
		// Reset warnings when more than 3 frags away
		instance.resetFragWarnings();
	}
	else if (fragsRemaining == 3 and not instance.hasFragWarning3BeenAnnounced())
	{
		instance.announceFragWarning3();
	}
	else if (fragsRemaining == 2 and not instance.hasFragWarning2BeenAnnounced())
	{
		instance.announceFragWarning2();
	}
	else if (fragsRemaining == 1 and not instance.hasFragWarning1BeenAnnounced())
	{
		instance.announceFragWarning1();
	}
}

EXTERN_CVAR(sv_timelimit)

#ifdef CLIENT_APP
EXTERN_CVAR(snd_announcetimewarnings)
#endif

void P_CheckTimeWarnings()
{
	// Only play sounds on the client
	if (not ::clientside)
		return;

	// Only during active gameplay
	if (::levelstate.getState() != LevelState::INGAME)
		return;

	if (sv_timelimit <= 0.0f)
		return;

#ifdef CLIENT_APP
	if (not snd_announcetimewarnings)
		return;
#endif

	// Only run once per second
	if (not P_AtInterval(TICRATE))
		return;

	AnnouncerManager& instance = AnnouncerManager::getInstance();

	// Calculate remaining time in seconds
	const int endingTic = G_GetEndingTic();
	const int remainingTics = endingTic - ::level.time;
	const int remainingSeconds = remainingTics / TICRATE;

	// Check for 5 minute warning (299 seconds, so it announces when the clock reads 5:00)
	if (remainingSeconds == FIVE_MINUTES_IN_SECONDS - 1)
	{
		instance.announceFiveMinuteWarning();
	}
	// Check for 1 minute warning (59 seconds, so it announces when the clock hits 1:00)
	else if (remainingSeconds == SECONDS_PER_MINUTE - 1)
	{
		instance.announceOneMinuteWarning();
	}
}

EXTERN_CVAR(g_lives)

#ifdef CLIENT_APP
EXTERN_CVAR(snd_announcecountdown)
#endif

void P_CheckFightAnnouncement()
{
	// Only play sounds on the client
	if (not ::clientside or not ::multiplayer)
		return;

	// Don't announce fight if we're a spectator
	if (consoleplayer().spectator)
		return;

#ifdef CLIENT_APP
	if (not snd_announcecountdown)
		return;
#endif

	AnnouncerManager& instance = AnnouncerManager::getInstance();

	// Check if we've already announced
	if (instance.hasFightBeenAnnounced())
		return;

	// Check if it's time to announce (when level.time reaches ingame start time)
	const int ingameStartTime = ::levelstate.getIngameStartTime();

	if (::levelstate.getState() != LevelState::INGAME)
		return;

	// Start of the round happened 3 seconds ago and we didn't announce?
	// Forget about it
	if (::level.time > ingameStartTime + (3 * TICRATE))
	{
		instance.setFightAnnounced();
		return;
	}

	if (::level.time < ingameStartTime)
		return;

	instance.setFightAnnounced();
	const std::string sound = instance.getTokenForEvent(ANN_FIGHT);
	if (not sound.empty() and S_FindSound(sound.c_str()) != -1)
		S_Sound(CHAN_ANNOUNCER, sound.c_str(), 1, ATTN_NONE);
}

void P_CheckCountdownAnnouncements()
{
	// Only play sounds on the client
	if (not ::clientside or not ::multiplayer)
		return;

	// Don't announce fight if we're a spectator
	if (consoleplayer().spectator)
		return;

#ifdef CLIENT_APP
	if (not snd_announcecountdown)
		return;
#endif

	AnnouncerManager& instance = AnnouncerManager::getInstance();

	// If we got reset to warmup (player chickened out)
	// Reset the countdown so we hear it again.
	const LevelState::States levelstate = ::levelstate.getState();
	if (levelstate == LevelState::WARMUP)
	{
		instance.resetCountdownAnnouncements();
	}

	// Don't announce end game or end round countdowns.
	if (levelstate == LevelState::ENDGAME_COUNTDOWN or
	    levelstate == LevelState::ENDROUND_COUNTDOWN)
	{
		return;
	}

	const int countdownTics = ::levelstate.getCountdownTics();
	const int countdown     = (countdownTics + TICRATE - 1) / TICRATE;

	// Check if this countdown has already been announced
	if (instance.hasCountdownBeenAnnounced(countdown))
		return;

	// Get the appropriate sound token
	std::string_view token;
	// NOLINTBEGIN(readability-magic-numbers) - the numbers are the countdown seconds
	switch (countdown)
	{
	case 5: token = ANN_FIVE; break;
	case 4: token = ANN_FOUR; break;
	case 3: token = ANN_THREE; break;
	case 2: token = ANN_TWO; break;
	case 1: token = ANN_ONE; break;
	default: return;
	}
	// NOLINTEND(readability-magic-numbers)

	instance.setCountdownAnnounced(countdown);
	const std::string sound = instance.getTokenForEvent(token);
	if (not sound.empty() and S_FindSound(sound.c_str()) != -1)
		S_Sound(CHAN_ANNOUNCER, sound.c_str(), 1, ATTN_NONE);
}

#ifdef CLIENT_APP
EXTERN_CVAR(snd_announcesurvival)
#endif

void P_CheckPlayerEliminatedAnnouncement(const player_t* player)
{
	// Only play sounds on the client
	if (not ::clientside or not ::multiplayer)
		return;

#ifdef CLIENT_APP
	if (not snd_announcesurvival)
		return;
#endif

	if (not player)
		return;

	// Only announce if lives are enabled and the player is out of lives
	if (not (g_lives and player->lives <= 0))
		return;

	// Only announce for the display player
	if (player->id != cmdstate.GetDisplayPlayerId())
		return;

	const std::string sound = AnnouncerManager::getInstance().getTokenForEvent(ANN_PLAYERELIMINATED);
	if (not sound.empty() and S_FindSound(sound.c_str()) != -1)
		S_Sound(CHAN_ANNOUNCER, sound.c_str(), 1, ATTN_NONE);
}

#ifdef CLIENT_APP
EXTERN_CVAR(snd_announceleadtracking)
#endif

namespace
{
// Helper function to determine current lead state for the display player
bool P_GetDisplayPlayerLeadState(bool& outHasLead, bool& outIsTied)
{
	outHasLead = false;
	outIsTied = false;

	const player_t& displayPlayer = idplayer(cmdstate.GetDisplayPlayerId());

	// Make sure the display player is valid and in the game
	if (not validplayer(displayPlayer) or not displayPlayer.ingame() or displayPlayer.spectator)
		return false;

	if (G_IsTeamGame())
	{
		if (G_IsLivesGame() and sv_gametype != GM_CTF)
		{
			// Team game with lives - check team lives
			TeamsView tv = TeamQuery().sortLives().filterSortMax().execute();
			if (tv.empty())
				return false;
			if (tv.size() > 1)
			{
				outIsTied = true;
				for (const auto& team : tv)
				{
					if (team->Team == displayPlayer.userinfo.team)
					{
						outHasLead = true;
						break;
					}
				}
			}
			else
			{
				outHasLead = (tv.front()->Team == displayPlayer.userinfo.team);
			}
		}
		else
		{
			// Team game - check team scores
			TeamsView tv = TeamQuery().sortScore().filterSortMax().execute();
			if (tv.empty())
				return false;
			if (tv.size() > 1)
			{
				outIsTied = true;
				for (const auto& team : tv)
				{
					if (team->Team == displayPlayer.userinfo.team)
					{
						outHasLead = true;
						break;
					}
				}
			}
			else
			{
				outHasLead = (tv.front()->Team == displayPlayer.userinfo.team);
			}
		}
	}
	else
	{
		if (G_IsLivesGame())
		{
			// FFA game with lives - check individual lives
			PlayerResults pr = PlayerQuery().sortLives().filterSortMax().execute();
			if (pr.count == 0)
				return false;
			if (pr.count > 1)
			{
				outIsTied = true;
				for (const auto& player : pr.players)
				{
					if (player->id == cmdstate.GetDisplayPlayerId())
					{
						outHasLead = true;
						break;
					}
				}
			}
			else
			{
				outHasLead = (pr.players.front()->id == cmdstate.GetDisplayPlayerId());
			}
		}
		else
		{
			// FFA game - check individual frags
			PlayerResults pr = PlayerQuery().sortFrags().filterSortMax().execute();
			if (pr.count == 0)
				return false;
			if (pr.count > 1)
			{
				outIsTied = true;
				for (const auto& player : pr.players)
				{
					if (player->id == cmdstate.GetDisplayPlayerId())
					{
						outHasLead = true;
						break;
					}
				}
			}
			else
			{
				outHasLead = (pr.players.front()->id == cmdstate.GetDisplayPlayerId());
			}
		}
	}

	return true;
}
} // namespace

// Call this BEFORE a score change to capture current lead state
void P_CaptureLeadState()
{
	// Only on client
	if (not ::clientside or not ::multiplayer)
		return;

	// No lead announcements in coop game modes
	if (G_IsCoopGame())
		return;

	// Only check during active gameplay
	if (::levelstate.getState() != LevelState::INGAME)
	{
		AnnouncerManager::getInstance().resetLeadTracking();
		return;
	}

	AnnouncerManager& instance = AnnouncerManager::getInstance();

	bool hasLead = false;
	bool isTied = false;

	if (P_GetDisplayPlayerLeadState(hasLead, isTied))
	{
		instance.setDisplayPlayerHasLead(hasLead);
		instance.setLeadTied(isTied);
	}
}

// Call this AFTER a score change to check for lead changes and announce
void P_CheckLeadChangeAnnouncement()
{
	// Only play sounds on the client
	if (not ::clientside or not ::multiplayer)
		return;

#ifdef CLIENT_APP
	if (not snd_announceleadtracking)
		return;
#endif

	// No lead announcements in coop game modes
	if (G_IsCoopGame())
		return;

	// Only check during active gameplay
	if (::levelstate.getState() != LevelState::INGAME)
		return;

	AnnouncerManager& instance = AnnouncerManager::getInstance();

	// Get the previous state (captured before score change)
	const bool previouslyHadLead = instance.doesDisplayPlayerHaveLead();
	const bool previouslyTied = instance.isLeadTied();

	// Get current state (after score change)
	bool newHasLead = false;
	bool newIsTied = false;

	if (not P_GetDisplayPlayerLeadState(newHasLead, newIsTied))
		return;

	std::string sound;

	if (newHasLead and not previouslyHadLead)
	{
		// Gained the lead
		if (newIsTied)
			sound = instance.getTokenForEvent(ANN_YOUTIEDFORTHELEAD);
		else
			sound = instance.getTokenForEvent(ANN_YOUHAVETHELEAD);
	}
	else if (not newHasLead and previouslyHadLead)
	{
		// Lost the lead
		sound = instance.getTokenForEvent(ANN_YOULOSTTHELEAD);
	}
	else if (newHasLead and previouslyHadLead)
	{
		// Still has the lead - check for tie status changes
		if (newIsTied and not previouslyTied)
			sound = instance.getTokenForEvent(ANN_YOUTIEDFORTHELEAD);
		else if (not newIsTied and previouslyTied)
			sound = instance.getTokenForEvent(ANN_YOUHAVETHELEAD);
	}

	// Update stored state for next comparison
	instance.setDisplayPlayerHasLead(newHasLead);
	instance.setLeadTied(newIsTied);

	// Play announcement if we have one
	if (not sound.empty() and S_FindSound(sound.c_str()) != -1)
		instance.queueSound(sound);
}

#ifdef CLIENT_APP
EXTERN_CVAR(snd_announcefirstblood)
#endif

void P_CheckFirstBloodAnnouncement(const player_t& killer)
{
	// Only play sounds on the client
	if (not ::clientside or not ::multiplayer)
		return;

#ifdef CLIENT_APP
	if (not snd_announcefirstblood)
		return;
#endif

	AnnouncerManager& instance = AnnouncerManager::getInstance();

	// No first blood unless in active gameplay
	if (::levelstate.getState() != LevelState::INGAME)
		return;

	// Check if already announced this game
	if (instance.hasFirstBloodBeenAnnounced())
		return;

	// Only play in non-duel deathmatch games
	if ((sv_gametype != GM_DM and sv_gametype != GM_TEAMDM) or G_IsDuelGame())
		return;

	const PlayerResults pr = PlayerQuery().sortFrags().filterSortMax().execute();
	const PlayerResults opr = PlayerQuery().sortFrags().filterSortNotMax().execute();

	if (pr.count == 0)
		return;

	const player_t* firstBlooder = nullptr;

	for (auto& player : pr.players)
	{
		// Find if one player has one frag
		if (player->fragcount > 1)
		{
			// We missed first blood
			instance.setFirstBloodAnnounced();
			return;
		}
		if (player->fragcount == 1)
		{
			// Potential first blood
			if (firstBlooder)
			{
				// Two players with one frag means we missed first blood
				instance.setFirstBloodAnnounced();
				return;
			}

			firstBlooder = player;
		}
	}

	if (not firstBlooder)
	{
		// No player with 1 frag? Try again later.
		return;
	}

	// If everyone else has 0 frags or lower, we can call first blood.
	if (opr.count == 0)
	{
		// Where'd everyone go?
		instance.setFirstBloodAnnounced();
		return;
	}

	for (auto& player : opr.players)
	{
		if (player->fragcount > 0)
		{
			// We missed first blood
			instance.setFirstBloodAnnounced();
			return;
		}
	}

	if (firstBlooder != &killer)
	{
		instance.setFirstBloodAnnounced();
		return;
	}

	instance.setFirstBloodAnnounced();
	const std::string sound = instance.getTokenForEvent(ANN_FIRSTBLOOD);
	if (not sound.empty() and S_FindSound(sound.c_str()) != -1)
		instance.queueSound(sound);
}

void P_CheckLastPlayerAliveAnnouncement()
{
	// Only play sounds on the client
	if (not ::clientside)
		return;

	// Only in games with lives
	if (not g_lives)
		return;

	// Must be in active gameplay
	if (::levelstate.getState() != LevelState::INGAME)
		return;

	if (G_IsCoopGame())
	{
		// Check how many players have lives
		PlayerResults pr = PlayerQuery().hasLives().execute();

		// In coop, reset if more than 1 player has lives
		if (pr.count > 1)
			return;
		// Need exactly 1 player with lives
		if (pr.count != 1 or P_NumPlayersInGame() <= 1)
			return;
		// Check if the last player alive is the display player
		if (pr.players.front()->id != cmdstate.GetConsolePlayerId())
			return;
	}
	else if (G_IsTeamGame())
	{
		const player_t& player = consoleplayer();

		if (not validplayer(player) or not player.ingame())
			return;

		const PlayerResults livingplayers =
		    PlayerQuery().onTeam(player.userinfo.team).hasLives().execute();

		// Either teammates are still alive, or the last player alive is not the console
		// player.
		if (livingplayers.count != 1 or
		    livingplayers.players.front()->id != cmdstate.GetConsolePlayerId())
		{
			return;
		}
	}
	else
	{
		// Only announce player alive messages for coop and team games
		return;
	}

	const std::string sound = AnnouncerManager::getInstance().getTokenForEvent(ANN_LASTPLAYERALIVE);
	if (not sound.empty() and S_FindSound(sound.c_str()) != -1)
		S_Sound(CHAN_ANNOUNCER, sound.c_str(), 1, ATTN_NONE);
}
