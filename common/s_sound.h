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
//	The not so system specific sound interface.
//
//-----------------------------------------------------------------------------

#pragma once

#include <map>

#include "m_fixed.h"

#include "resources/res_main.h"

constexpr int MAX_SNDNAME = 63;

class AActor;
class FArchive;
class player_t;

//
// SoundFX struct.
//
struct sfxinfo_t
{
	char name[MAX_SNDNAME + 1]; // [RH] Sound name defined in SNDINFO
	unsigned normal;            // Normal sample handle
	unsigned looping;           // Looping sample handle
	void* data;

	size_t link;
	enum { NO_LINK = 0xffffffff };

	ResourceId	res_id;

	unsigned int ms;					// [RH] length of sfx in milliseconds
	unsigned int next, index;			// [RH] For hashing
	unsigned int frequency;				// [RH] Preferred playback rate
	unsigned int length;				// [RH] Length of the sound in bytes
	bool israndom; // [DE] Whether or not this is an alias for a set of random sounds
};

enum class amb_type_t
{
	NONE,
    POINT,
    WORLD,
};

enum class amb_mode_t
{
	NONE,
    CONTINUOUS,
    RANDOM,
    PERIODIC,
};

inline struct AmbientSound {
	amb_type_t	type;		// Ambient sound type
	amb_mode_t	mode;		// Ambient sound mode
	int			periodmin;	// # of tics between repeats
	int			periodmax;	// max # of tics for random ambients
	float		volume;		// relative volume of sound
	float		attenuation; // Used for distance scaling
	char		sound[MAX_SNDNAME+1]; // Logical name of sound to play
} Ambients[256];

// the complete set of sound effects
inline std::vector<sfxinfo_t> S_sfx;

// map of every sound id for sounds that have randomized variants
inline std::map<size_t, std::vector<size_t>> S_rnd;

// Initializes sound stuff, including volume
// Sets channels, SFX and music volume,
//	allocates channel buffer, sets S_sfx lookup.
//
void S_Init(float sfxVolume, float musicVolume);
void S_Deinit();

// Per level startup code.
// Kills playing sounds at start of level,
//	determines music if any, changes music.
//
void S_Stop();
void S_Start();

// Start sound for thing at <ent>
void S_Sound(int channel, const char* name, float volume, int attenuation);
void S_Sound(const AActor* ent, int channel, const char* name, float volume, int attenuation);
void S_Sound(const fixed_t* pt, int channel, const char* name, float volume, int attenuation);
void S_Sound(fixed_t x, fixed_t y, int channel, const char* name, float volume,
             int attenuation);
void S_PlatSound(const fixed_t* pt, int channel, const char* name, float volume,
                 int attenuation); // [Russell] - Hack to stop multiple plat stop sounds
void S_LoopedSound(const AActor* ent, int channel, const char* name, float volume,
                   int attenuation);
void S_LoopedSound(const fixed_t* pt, int channel, const char* name, float volume,
                   int attenuation);
void S_SoundID(int channel, int sfxid, float volume, int attenuation);
void S_SoundID(fixed_t x, fixed_t y, int channel, int sound_id, float volume,
               int attenuation);
void S_SoundID(const AActor* ent, int channel, int sfxid, float volume, int attenuation);
void S_SoundID(const fixed_t* pt, int channel, int sfxid, float volume, int attenuation);
void S_LoopedSoundID(const AActor* ent, int channel, int sfxid, float volume, int attenuation);
void S_LoopedSoundID(const fixed_t* pt, int channel, int sfxid, float volume, int attenuation);

// sound channels
// channel 0 never willingly overrides
// other channels (1-8) always override a playing sound on that channel
#define CHAN_AUTO 0
#define CHAN_WEAPON 1
#define CHAN_VOICE 2
#define CHAN_ITEM 3
#define CHAN_BODY 4
#define CHAN_ANNOUNCER 5
#define CHAN_GAMEINFO 6
#define CHAN_INTERFACE 7
#define CHAN_AMBIENT 8

// modifier flags
//#define CHAN_NO_PHS_ADD		8	// send to all clients, not just ones in PHS (ATTN 0 will
//also do this) #define CHAN_RELIABLE			16	// send by reliable message, not
//datagram

// sound attenuation values
#define ATTN_NONE 0 // full volume the entire level
#define ATTN_NORM 1
#define ATTN_IDLE 2
#define ATTN_STATIC 3 // diminish very rapidly with distance

// Stops a sound emanating from one of an entity's channels
void S_StopSound(const AActor* ent, int channel);
void S_StopSound(const fixed_t* pt, int channel);
void S_StopSound(const fixed_t* pt);

// Stop sound for all channels
void S_StopAllChannels();

void S_StopAmbientSound();
void S_PauseSound();
void S_ResumeSound();

// Is the sound playing on one of the entity's channels?
bool S_GetSoundPlayingInfo(const AActor* ent, int sound_id);
bool S_GetSoundPlayingInfo(const fixed_t* pt, int sound_id);

// Moves all sounds from one mobj to another
void S_RelinkSound(const AActor* from, const AActor* to);

// Start music using <music_name>
void S_StartMusic(const char* music_name);

// Start music using <music_name>, and set whether looping, and what MOD order to start from
void S_ChangeMusic(std::string music_name, bool looping, int order = 0);

// Stops the music fer sure.
void S_StopMusic();

// Stop and resume music, during game PAUSE.
void S_PauseMusic();
void S_ResumeMusic();

void P_SerializeMusic(FArchive& arc);

//
// Updates music & sounds
//
void S_UpdateSounds(const AActor* listener);
void S_UpdateMusic();

void S_SetMusicVolume(float volume);
void S_SetSfxVolume(float volume);

// [RH] Activates an ambient sound. Called when the thing is added to the map.
//		(0-biased)
void S_ActivateAmbient(AActor* mobj, int ambient);

// [RH] S_sfx "maintenance" routines
void S_ParseSndInfo();

void S_HashSounds();
int S_FindSound(const char* logicalname);
int S_FindSoundByResourceId(const ResourceId res_id);
size_t S_AddSound(const char* logicalname, const char* lumpname); // Add sound by lumpname
size_t S_AddSoundLump(const char* logicalname, const ResourceId res_id); // Add sound by ResourceId
void S_AddRandomSound(size_t owner, std::vector<size_t>& list);
void S_ClearSoundLumps();

void UV_SoundAvoidPlayer(const AActor* mo, byte channel, const char* name, byte attenuation);

// [RH] Prints sound debug info to the screen.
//		Modelled after Hexen's noise cheat.
void S_NoiseDebug();

// The following functions work seamlessly on local clients and networked games.

#if SERVER_APP
#include "sv_sound.h"
#endif

inline static void S_NetSound(const AActor* mo, byte channel, const char* name, const byte attenuation)
{
#if SERVER_APP
	SV_Sound(mo, channel, name, attenuation);
#elif defined(CLIENT_APP)
	S_Sound(mo, channel, name, 1, attenuation);
#endif
}

inline static void S_PlayerSound(player_t* pl, const AActor* mo, const byte channel, const char* name,
                          const byte attenuation)
{
#if SERVER_APP
	SV_Sound(*pl, mo, channel, name, attenuation);
#elif defined(CLIENT_APP)
	S_Sound(mo, channel, name, 1, attenuation);
#endif
}
