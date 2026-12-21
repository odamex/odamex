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
//		Game completion, final screen animation.
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include "f_finale.h"

#include <ctype.h>
#include <math.h>

#include "i_music.h"
#include "z_zone.h"
#include "i_video.h"
#include "v_video.h"
#include "v_text.h"
#include "v_font.h"
#include "s_sound.h"
#include "gstrings.h"
#include "r_state.h"
#include "hu_stuff.h"
#include "resources/res_main.h"
#include "resources/res_texture.h"

#include "gi.h"

static IWindowSurface* cast_surface = NULL;

// Draw finale flats/textures on a
// (320 < patch_width)x(200 < patch_height)
// canvas and scale them.
// Also used for endpics
static IWindowSurface* finale_surface = NULL;

// Draw the bunny scroll on 2 surfaces
// and clip them against the screen
static IWindowSurface* bunny1_surface = NULL;
static IWindowSurface* bunny2_surface = NULL;

// Stage of animation:
//	0 = text, 1 = art screen, 2 = character cast
unsigned int	finalestage;

int	finalecount;

static int finale_height;
static int finale_width;

#define TEXTSPEED		2
#define TEXTWAIT		250

enum finale_lump_t
{
	FINALE_NONE,
	FINALE_FLAT,
	FINALE_GRAPHIC,
};

std::string finaletext;
OLumpName finalelump;
finale_lump_t finalelumptype = FINALE_NONE;

void	F_StartCast();
void	F_CastTicker();
bool	F_CastResponder(const event_t&ev);
void	F_CastDrawer();


//
// F_GetCWidth
//
// Returns the width of the area that the intermission screen will be
// drawn to. The intermisison screen should be 4:3, except in 320x200 mode.
// Except with widescreen assets
//
static int F_GetCWidth()
{
	const int surface_width = I_GetPrimarySurface()->getWidth();
	const int surface_height = I_GetPrimarySurface()->getHeight();

	// Using widescreen assets? It may go off screen.
	// Preserve the aspect ratio and make the box big
	// Maybe too big? (it will be cropped if so)
	if (finale_width > 320)
	{
		return I_GetAspectCorrectWidth(surface_height, finale_height, finale_width);
	}

	if (I_IsProtectedResolution(I_GetVideoWidth(), I_GetVideoHeight()))
		return surface_width;

	if (surface_width * 3 >= surface_height * 4)
		return surface_height * 4 / 3;
	else
		return surface_width;
}

//
// F_GetWidth
//
// Returns the width of the area that the intermission screen will be
// drawn to. The intermisison screen should be 4:3, except in 320x200 mode.
//
static int F_GetWidth()
{
	const int surface_width = I_GetPrimarySurface()->getWidth();
	const int surface_height = I_GetPrimarySurface()->getHeight();

	if (I_IsProtectedResolution(I_GetVideoWidth(), I_GetVideoHeight()))
		return surface_width;

	if (surface_width * 3 >= surface_height * 4)
		return surface_height * 4 / 3;
	else
		return surface_width;
}


//
// F_GetHeight
//
// Returns the height of the area that the intermission screen will be
// drawn to. The intermisison screen should be 4:3, except in 320x200 mode.
//
static int F_GetHeight()
{
	const int surface_width = I_GetPrimarySurface()->getWidth();
	const int surface_height = I_GetPrimarySurface()->getHeight();

	if (I_IsProtectedResolution(I_GetVideoWidth(), I_GetVideoHeight()))
		return surface_height;

	if (surface_width * 3 >= surface_height * 4)
		return surface_height;
	else
		return surface_width * 3 / 4;
}


//
// F_StartFinale
//
void F_StartFinale(finale_options_t& options)
{
	::gameaction = ga_nothing;
	::gamestate = GS_FINALE;
	::viewactive = false;

	// Okay - IWAD dependend stuff.
	// This has been changed severly, and
	//	some stuff might have changed in the process.
	// [RH] More flexible now (even more severe changes)
	//  finaleflat, finaletext, and music are now
	//  determined in G_WorldDone() based on data in
	//  a level_info_t and a cluster_info_t.

	if (options.music.empty())
	{
		::currentmusic = ::gameinfo.finaleMusic.c_str();
		S_ChangeMusic(::currentmusic, !::gameinfo.noLoopFinaleMusic);
	}
	else
	{
		::currentmusic = options.music.c_str();
		S_ChangeMusic(::currentmusic, !::gameinfo.noLoopFinaleMusic);
	}

	if (!options.pic.empty())
	{
		::finalelumptype = FINALE_GRAPHIC;
		::finalelump = options.pic;
	}
	else if (!options.flat.empty())
	{
		::finalelumptype = FINALE_FLAT;
		::finalelump = options.flat;
	}
	else
	{
		::finalelumptype = FINALE_FLAT;
		::finalelump = gameinfo.finaleFlat;
	}

	if (!options.text.empty())
	{
		::finaletext = options.text;
	}
	else
	{
		::finaletext = "In the quiet following your last battle,\n"
			"you suddenly get the feeling that something is\n"
			"...missing.  Like there was supposed to be intermission\n"
			" text here, but somehow it couldn't be found.\n"
			"\n"
			"No matter.  You ready your weapon and continue on \n"
			"into the chaos.";
	}

	::finalestage = 0;
	::finalecount = 0;
	S_StopAllChannels();
}



//
// F_ShutdownFinale
//
// Frees any memory allocated specifically for the finale
//
void F_ShutdownFinale()
{
	I_FreeSurface(cast_surface);
	I_FreeSurface(finale_surface);
	I_FreeSurface(bunny1_surface);
	I_FreeSurface(bunny2_surface);
}


bool F_Responder(const event_t& event)
{
	if (finalestage == 2)
		return F_CastResponder(event);

	return false;
}


//
// F_Ticker
//
void F_Ticker()
{
	// denis - do this serverside only
	// check for skipping
	// [RH] Non-commercial can be skipped now, too
	if (serverside && finalecount > 50 && finalestage != 1) {
		// go on to the next level
		// [RH] or just reveal the entire message if we're still ticking it
		Players::iterator it = players.begin();
		for (;it != players.end();++it)
			if (it->cmd.buttons)
				break;

		if (it != players.end())
		{
			/*if (finalecount < (signed)(strlen (finaletext)*TEXTSPEED))
			{
				finalecount = strlen (finaletext)*TEXTSPEED;
			}
			else
			{*/
				if (!strnicmp (level.nextmap.c_str(), "EndGame", 7))
				{
					if (level.nextmap[7] == 'C')
					{
						F_StartCast ();
					}
					else
					{
						finalecount = 0;
						finalestage = 1;
						wipegamestate = GS_FORCEWIPE;
						if (level.nextmap[7] == '3')
							S_StartMusic ("d_bunny");
					}
				}
				else
				{
					gameaction = ga_worlddone;
				}
			//}
		}
	}

	// advance animation
	finalecount++;

	if (finalestage == 2)
	{
		F_CastTicker();
	}
}



//
// F_TextWrite
//

void F_TextWrite ()
{
	if (not V_FontsReady() or not ::menu_font)
		return;

	// erase the entire screen to a tiled background
	IWindowSurface* primary_surface = I_GetPrimarySurface();
	primary_surface->clear();		// ensure black background in matted modes

	const int width = F_GetWidth();
	const int height = F_GetHeight();

	// Draw screenblocks to a 320x200 surface and scale it based on viewport height
	// If it doesn't reach the side edges of viewport or over, scale it via
	// top of surface and spill over the bottom and right
	int screenblockHeight = height;
	int screenblockWidth = I_GetAspectCorrectWidth(screenblockHeight, 200.0f, 320);

	const int x = (primary_surface->getWidth() - screenblockWidth) / 2;
	const int y = (primary_surface->getHeight() - height) / 2;

	switch (finalelumptype)
	{
	case FINALE_GRAPHIC:
	{
		const ResourceId res_id = Res_GetTextureResourceId(
		    OStringToUpper(W_CheckWidescreenPatch(finalelump).c_str()), GRAPHICS, false);
		if (Res_CheckResource(res_id))
		{
			screen->DrawTextureFullScreen(Res_CacheTexture(res_id, PU_CACHE), true);
		}
		break;
	}
	case FINALE_FLAT:
	{
		const ResourceId res_id =
		    Res_GetTextureResourceId(OStringToUpper(finalelump.c_str()), FLOOR, false);
		if (Res_CheckResource(res_id))
		{
			I_FreeSurface(finale_surface);
			finale_surface = I_AllocateSurface(VIRTUAL_WIDTH, VIRTUAL_HEIGHT, 8);

			finale_surface->lock();

			finale_surface->getDefaultCanvas()->FlatFill(
			    Res_CacheTexture(res_id, PU_CACHE), 0, 0, VIRTUAL_WIDTH, VIRTUAL_HEIGHT);

			primary_surface->blitcrop(finale_surface, 0, 0, VIRTUAL_WIDTH, VIRTUAL_HEIGHT,
			    x, y, screenblockWidth, screenblockHeight);

			finale_surface->unlock();
		}
		break;
	}
	default:
		break;
	}

	V_MarkRect(x, y, width, height);

	// draw some of the text onto the screen
	const int cx = gameinfo.textScreenX;
	const int cy = gameinfo.textScreenY;
	const char* ch = finaletext.c_str();

	if (finalecount < gameinfo.textScreenY + 1)
		return;

	int count = (finalecount - 10) / TEXTSPEED;

	std::string visible;
	for ( ; count; count-- )
	{
		const char c = *ch++;
		if (c == '\0')
			break;
		visible += c;
	}

	screen->DrawFontTextCleanMove(::menu_font, CR_RED, cx, cy, visible.c_str());
}

//
// Final DOOM 2 animation
// Casting by id Software.
//	 in order of appearance
//
typedef struct
{
	const char		*name;
	mobjtype_t	type;
} castinfo_t;

castinfo_t castorder[] = {
	{NULL, MT_POSSESSED},
	{NULL, MT_SHOTGUY},
	{NULL, MT_CHAINGUY},
	{NULL, MT_TROOP},
	{NULL, MT_SERGEANT},
	{NULL, MT_SKULL},
	{NULL, MT_HEAD},
	{NULL, MT_KNIGHT},
	{NULL, MT_BRUISER},
	{NULL, MT_BABY},
	{NULL, MT_PAIN},
	{NULL, MT_UNDEAD},
	{NULL, MT_FATSO},
	{NULL, MT_VILE},
	{NULL, MT_SPIDER},
	{NULL, MT_CYBORG},
	{NULL, MT_PLAYER},

	{NULL, MT_UNKNOWNTHING}
};

static int 		castnum;
static int 		casttics;
static state_t*	caststate;
static bool	 	castdeath;
static int 		castframes;
static int 		castonmelee;
static bool	 	castattacking;


//
// F_StartCast
//
extern	gamestate_t 	wipegamestate;


void F_StartCast()
{
	// [RH] Set the names for the cast
	castorder[0].name = GStrings(CC_ZOMBIE);
	castorder[1].name = GStrings(CC_SHOTGUN);
	castorder[2].name = GStrings(CC_HEAVY);
	castorder[3].name = GStrings(CC_IMP);
	castorder[4].name = GStrings(CC_DEMON);
	castorder[5].name = GStrings(CC_LOST);
	castorder[6].name = GStrings(CC_CACO);
	castorder[7].name = GStrings(CC_HELL);
	castorder[8].name = GStrings(CC_BARON);
	castorder[9].name = GStrings(CC_ARACH);
	castorder[10].name = GStrings(CC_PAIN);
	castorder[11].name = GStrings(CC_REVEN);
	castorder[12].name = GStrings(CC_MANCU);
	castorder[13].name = GStrings(CC_ARCH);
	castorder[14].name = GStrings(CC_SPIDER);
	castorder[15].name = GStrings(CC_CYBER);
	castorder[16].name = GStrings(CC_HERO);

	wipegamestate = GS_FORCEWIPE;
	castnum = 0;
	caststate = &states[mobjinfo[castorder[castnum].type].seestate];
	casttics = caststate->tics;
	castdeath = false;
	finalestage = 2;
	castframes = 0;
	castonmelee = 0;
	castattacking = false;
	S_ChangeMusic("d_evil", true);

	if (!cast_surface)
		cast_surface = I_AllocateSurface(320, 200, 8);
}


//
// F_CastTicker
//
void F_CastTicker()
{
	if (--casttics > 0)
		return; 				// not time to change state yet

	if (caststate->tics == -1 || caststate->nextstate == S_NULL)
	{
		// switch from deathstate to next monster
		castnum++;
		castdeath = false;
		if (castorder[castnum].name == NULL)
			castnum = 0;
		if (mobjinfo[castorder[castnum].type].seesound)
		{
			static constexpr int atten = ATTN_NONE;
			S_Sound (CHAN_VOICE, mobjinfo[castorder[castnum].type].seesound, 1, atten);
		}
		caststate = &states[mobjinfo[castorder[castnum].type].seestate];
		castframes = 0;
	}
	else
	{
		const char *sfx;

		// just advance to next state in animation
		if (caststate == &states[S_PLAY_ATK1])
			goto stopattack;	// Oh, gross hack!

		const int st = caststate->nextstate;

		caststate = &states[st];
		castframes++;

		// sound hacks....
		switch (st)
		{
		  case S_PLAY_ATK1: 	sfx = "weapons/sshotf"; break;
		  case S_POSS_ATK2: 	sfx = "grunt/attack"; break;
		  case S_SPOS_ATK2: 	sfx = "shotguy/attack"; break;
		  case S_VILE_ATK2: 	sfx = "vile/start"; break;
		  case S_SKEL_FIST2:	sfx = "skeleton/swing"; break;
		  case S_SKEL_FIST4:	sfx = "skeleton/melee"; break;
		  case S_SKEL_MISS2:	sfx = "skeleton/attack"; break;
		  case S_FATT_ATK8:
		  case S_FATT_ATK5:
		  case S_FATT_ATK2: 	sfx = "fatso/attack"; break;
		  case S_CPOS_ATK2:
		  case S_CPOS_ATK3:
		  case S_CPOS_ATK4: 	sfx = "chainguy/attack"; break;
		  case S_TROO_ATK3: 	sfx = "imp/attack"; break;
		  case S_SARG_ATK2: 	sfx = "demon/melee"; break;
		  case S_BOSS_ATK2:
		  case S_BOS2_ATK2:
		  case S_HEAD_ATK2: 	sfx = "caco/attack"; break;
		  case S_SKULL_ATK2:	sfx = "skull/melee"; break;
		  case S_SPID_ATK2:
		  case S_SPID_ATK3: 	sfx = "spider/attack"; break;
		  case S_BSPI_ATK2: 	sfx = "baby/attack"; break;
		  case S_CYBER_ATK2:
		  case S_CYBER_ATK4:
		  case S_CYBER_ATK6:	sfx = "weapons/rocklf"; break;
		  case S_PAIN_ATK3: 	sfx = "skull/melee"; break;
		  default: sfx = nullptr; break;
		}

		if (sfx) {
			S_StopAllChannels ();
			S_Sound (CHAN_WEAPON, sfx, 1, ATTN_NONE);
		}
	}

	if (castframes == 12)
	{
		// go into attack frame
		castattacking = true;
		if (castonmelee)
			caststate = &states[mobjinfo[castorder[castnum].type].meleestate];
		else
			caststate = &states[mobjinfo[castorder[castnum].type].missilestate];
		castonmelee ^= 1;
		if (caststate == &states[S_NULL])
		{
			if (castonmelee)
				caststate = &states[mobjinfo[castorder[castnum].type].meleestate];
			else
				caststate = &states[mobjinfo[castorder[castnum].type].missilestate];
		}
	}

	if (castattacking)
	{
		if (castframes == 24
			||	caststate == &states[mobjinfo[castorder[castnum].type].seestate] )
		{
		  stopattack:
			castattacking = false;
			castframes = 0;
			caststate = &states[mobjinfo[castorder[castnum].type].seestate];
		}
	}

	casttics = caststate->tics;
	if (casttics == -1)
		casttics = 15;
}


//
// F_CastResponder
//

bool F_CastResponder(const event_t& ev)
{
	if (ev.type != ev_keydown)
		return false;

	if (castdeath)
		return true;					// already in dying frames

	// go into death frame
	castdeath = true;
	caststate = &states[mobjinfo[castorder[castnum].type].deathstate];
	casttics = caststate->tics;
	castframes = 0;
	castattacking = false;
	if (mobjinfo[castorder[castnum].type].deathsound)
		S_Sound (CHAN_VOICE, mobjinfo[castorder[castnum].type].deathsound, 1, ATTN_NONE);

	return true;
}

//
// F_CastDrawer
//
void F_CastDrawer()
{
	IWindowSurface* primary_surface = I_GetPrimarySurface();
	primary_surface->clear();		// ensure black background in matted modes

	const Texture* background_texture =
	    Res_CacheTexture(W_CheckWidescreenPatch("BOSSBACK"), PATCH);

	// 320x200 pixels are drawn 20% taller than they are wide.
	const int aspect_stretch = background_texture->height() / 5;
	finale_width = background_texture->width();
	finale_height = background_texture->height() + aspect_stretch;

	I_FreeSurface(cast_surface);
	cast_surface =
	    I_AllocateSurface(background_texture->width(), background_texture->height(), 8);

	// draw the background to the surface
	cast_surface->lock();

	cast_surface->getDefaultCanvas()->DrawTexture(background_texture, 0, 0);

	// draw the current frame in the middle of the screen
	const spritedef_t* sprdef = &sprites[caststate->sprite];
	const spriteframe_t* sprframe = &sprdef->spriteframes[caststate->frame & FF_FRAMEMASK];

	const Texture* sprite_patch = Res_CacheTexture(sprframe->resource[0]);

	const int cast_height = cast_surface->getHeight();
	const int dest_width = sprite_patch->mWidth * cast_height / 200;
	const int dest_height = sprite_patch->mHeight * cast_height / 200;
	const int sprite_x = cast_surface->getWidth() / 2;
	const int sprite_y = 170 * cast_height / 200;

	if (sprframe->flip[0])
		cast_surface->getDefaultCanvas()->DrawPatchFlippedStretched(sprite_patch,
				sprite_x, sprite_y, dest_width, dest_height);
	else
		cast_surface->getDefaultCanvas()->DrawPatchStretched(sprite_patch,
				sprite_x, sprite_y, dest_width, dest_height);

	const int width = F_GetCWidth();
	const int height = F_GetHeight();
	const int x = (primary_surface->getWidth() - width) / 2;
	const int y = (primary_surface->getHeight() - height) / 2;

	primary_surface->blitcrop(cast_surface, 0, 0, finale_width, finale_height, x, y, width, height);

	cast_surface->unlock();

	if (V_FontsReady() and ::menu_font)
	{
		// The name sits at y 180 of the 320x200 cast screen.
		const int name_y = y + (height * 180 / VIRTUAL_HEIGHT);
		screen->DrawFontText(::menu_font, CR_RED,
			x + ((width - ::menu_font->getTextWidth(castorder[castnum].name)) / 2),
			name_y,
			castorder[castnum].name);
	}
}


//
// F_BunnyScroll
//
// Rewritten to use 2 canvases and create the scroll
// by cropping the 2 canvas positions to the screen.
void F_BunnyScroll()
{
	static int	laststage;

	const Texture* p1 = W_CachePatch(W_CheckWidescreenPatch("PFUB1"));
	const Texture* p2 = W_CachePatch(W_CheckWidescreenPatch("PFUB2"));

	I_FreeSurface(bunny1_surface);
	I_FreeSurface(bunny2_surface);

	IWindowSurface* primary_surface = I_GetPrimarySurface();

	int surface_width  = primary_surface->getWidth(),
	    surface_height = primary_surface->getHeight();

	primary_surface->clear();

	// Support widescreen bunny scroll
	// PFUB2 and PFUB1 should be the same width

	int bunnywidth = p1->width();
	int bunnyheight = p1->height() + (p1->height() / 5);

	bunny1_surface = I_AllocateSurface(p1->width(), p1->height(), 8);
	bunny2_surface = I_AllocateSurface(p2->width(), p2->height(), 8);

	DCanvas* c1 = bunny1_surface->getDefaultCanvas();
	DCanvas* c2 = bunny2_surface->getDefaultCanvas();

	bunny1_surface->lock();
	c1->DrawPatch(p1, 0, 0);
	bunny1_surface->unlock();

	bunny2_surface->lock();
	c2->DrawPatch(p2, 0, 0);
	bunny2_surface->unlock();

	int bunnyextra = bunnywidth - 320;

	float aspect_scale_ratio = static_cast<float>(surface_height) / static_cast<float>(bunnyheight);
	int frame_width = aspect_scale_ratio * bunnywidth;
	int frame_height = surface_height;

	// The two patches are one panorama: p2 left, p1 right, overlapping by the
	// widescreen extension so widescreen art does not repeat its extra columns.
	int bunnyoverlap = bunnyextra * aspect_scale_ratio;
	int panorama_width = (frame_width * 2) - bunnyoverlap;

	// At 32:9 a pair of aspect-correct frames does not span the screen, and then no
	// scroll position covers it. Scale up until the panorama does, the same way
	// R_InitializeScreenblocksCanvas handles a border that falls short.
	if (panorama_width < surface_width)
	{
		const float cover_ratio =
		    static_cast<float>(surface_width) / static_cast<float>(panorama_width);
		frame_width = frame_width * cover_ratio;
		frame_height = frame_height * cover_ratio;
		bunnyoverlap = bunnyoverlap * cover_ratio;
		panorama_width = (frame_width * 2) - bunnyoverlap;
	}

	const int bunny1_h = bunny1_surface->getHeight();
	const int bunny2_h = bunny2_surface->getHeight();
	const int src1_h = bunny1_h * surface_height / frame_height;
	const int src2_h = bunny2_h * surface_height / frame_height;
	const int src1_y = (bunny1_h - src1_h) / 2;
	const int src2_y = (bunny2_h - src2_h) / 2;

	// Does this actually do anything?
	V_MarkRect (0, 0, I_GetSurfaceWidth(), I_GetSurfaceHeight());

	// We draw both canvases, overlapping where FPUB1 and 2
	// overlap. We calculate X on both images, and scroll
	// based on where we are in finalecount

	int scrolled = 320 - (finalecount - 230) / 2;
	if (scrolled > 320)
		scrolled = 320;
	if (scrolled < 0)
		scrolled = 0;

	// One interpolation of the panorama's left edge, flush-right to flush-left,
	// with no special-cased end states -- those disagreed with the formula leading
	// into them, so the last frame teleported.
	const int p2x = (surface_width - panorama_width) * scrolled / 320;
	const int p1x = p2x + frame_width - bunnyoverlap;

	bunny1_surface->lock();
	bunny2_surface->lock();
	primary_surface->blitcrop(bunny1_surface, 0, src1_y, bunny1_surface->getWidth(),
	   src1_h, p1x, 0, frame_width,
	   surface_height);
	primary_surface->blitcrop(bunny2_surface, 0, src2_y, bunny2_surface->getWidth(),
	   src2_h, p2x, 0, frame_width,
	   surface_height);
	bunny1_surface->unlock();
	bunny2_surface->unlock();

	if (finalecount < 1130)
	{
		return;
	}
	if (finalecount < 1180)
	{
		// Center END0, which is 13 by 8 characters of 8x8 pixels.
		const Texture* end_texture = Res_CacheTexture("END0", PATCH);
		const int end_x = (VIRTUAL_WIDTH - (13 * 8)) / 2;
		const int end_y = (VIRTUAL_HEIGHT - (8 * 8)) / 2;
		screen->DrawTextureIndirect(end_texture, end_x, end_y);
		laststage = 0;
		return;
	}

	int stage = (finalecount - 1180) / 5;
	if (stage > 6)
		stage = 6;
	if (stage > laststage)
	{
		S_Sound(CHAN_WEAPON, "weapons/pistol", 1, ATTN_NONE);
		laststage = stage;
	}

	OLumpName name = fmt::format("END{}", stage);
	screen->DrawPatchIndirect(W_CachePatch(name), (320-13*8)/2, (200-8*8)/2);
}

//
// F_DrawEndPic
//
// Draws an endpic on the finale canvas.
// If using a normal 320x200 endpic,
// It will be scaled to fit the viewport.
//
// If using a widescreen endpic, it will
// be scaled keeping aspect ratio to fill
// the screen and may be too wide for the
// viewport. It will be cropped in that case.
//
void F_DrawEndPic(const OLumpName& page)
{
	IWindowSurface* primary_surface = I_GetPrimarySurface();
	primary_surface->clear(); // ensure black background in matted modes

	const Texture* background_patch = W_CachePatch(W_CheckWidescreenPatch(page));

	finale_width = background_patch->width();
	finale_height = background_patch->height() + (background_patch->height() / 5);

	I_FreeSurface(finale_surface);
	finale_surface = I_AllocateSurface(background_patch->width(), background_patch->height(), 8);

	const int width = F_GetCWidth();
	const int height = primary_surface->getHeight();

	const int x = (primary_surface->getWidth() - width) / 2;
	const int y = (primary_surface->getHeight() - height) / 2;

	// draw the background to the surface
	finale_surface->lock();

	finale_surface->getDefaultCanvas()->DrawPatch(background_patch, 0, 0);

	primary_surface->blitcrop(finale_surface, 0, 0, finale_width, finale_height, x, y,
	   width, height);

	finale_surface->unlock();
}


//
// F_Drawer
//
void F_Drawer (void)
{
	switch (finalestage)
	{
		case 0:
			F_TextWrite ();
			break;

		case 1:
			switch (level.nextmap[7])
			{
				default:
				case '1':
				{
					const OLumpName& page = !level.endpic.empty() ? level.endpic : gameinfo.finalePage[0];

					F_DrawEndPic(page);
					break;
				}
				case '2':
				{
					F_DrawEndPic(gameinfo.finalePage[1]);
					break;
				}
				case '3':
				{
					F_BunnyScroll ();
					break;
				}
				case '4':
				{
					F_DrawEndPic(gameinfo.finalePage[2]);
					break;
				}
			}
			break;

		case 2:
			F_CastDrawer ();
			break;
	}
}
