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
//	Status bar code.
//	Does the face/direction indicator animatin.
//	Does palette indicators as well (red pain/berserk, bright pickup)
//
//-----------------------------------------------------------------------------

#pragma once

// Forward declaration
struct event_t;

#include <array>

#include "com_misc.h"
#include "doomdef.h"
#include "w_wad.h"
#include "resources/res_texture.h"

// [RH] Turned these into variables
// Size of statusbar.
// Now ([RH] truly) sensitive for scaling.
extern int ST_HEIGHT;
extern int ST_WIDTH;
extern int ST_X;
extern int ST_Y;

short ST_StatusBarWidth(int surface_width, int surface_height);
int ST_StatusBarHeight(int surface_width, int surface_height);
int ST_StatusBarX(int surface_width, int surface_height);
int ST_StatusBarY(int surface_width, int surface_height);

void ST_ForceRefresh();

// for st_lib.cpp
extern const Texture* negminus;

// for st_new.cpp. ST_FACE_COUNT is st_stuff.cpp's ST_NUMFACES: its definition
// of faces stops matching this declaration if the two drift apart.
constexpr size_t ST_FACE_COUNT = 42;
constexpr size_t ST_NUMDIGITS = 10; // patches for 0-9
extern std::array<const Texture*, ST_NUMDIGITS> tallnum;
extern std::array<const Texture*, ST_FACE_COUNT> faces;
extern std::array<const Texture*, NUMCARDS + (NUMCARDS / 2)> keys;

//
// STATUS BAR
//

// Called by main loop.
bool ST_Responder(const event_t& ev);

// Called by main loop.
void ST_Ticker();

// Called by main loop.
void ST_Drawer();

// Called when the console player is spawned on each level.
void ST_Start();

// Called by startup code.
void ST_Init();

void ST_Shutdown();

namespace hud {

// Clear the centered message column's claims for a new frame.
void ResetMessageColumn();

void drawNetdemo();

// [ML] New Odamex fullscreen HUD
void OdamexHUD();

// [AM] Draw obituary and event toasts.
void DrawToasts();

// [AM] Tick toasts - removing old ones.
void ToastTicker();

// [AM] Push a toast to the screen.
void PushToast(const toast_t& toast);

// [AM] HUD for showing level state
void LevelStateHUD();

// HUD showing Multi Kill messages.
void MultiKillHud();

// HUD showing Spree messages.
void SpreeHud();

// [AM] Spectator HUD
void SpectatorHUD();

// [AM] HUD drawn with the Doom Status Bar.
void DoomHUD();

// HUD when spying the freecam
void FreecamHUD();
}
