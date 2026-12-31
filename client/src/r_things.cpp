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
//		Refresh of things, i.e. objects represented by sprites.
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include "m_alloc.h"

#include "m_random.h"

#include "m_argv.h"

#include "i_system.h"
#include "w_wad.h"

#include "r_local.h"
#include "r_interp.h"
#include "r_voxel.h"
#include "p_local.h"

#include "c_console.h"

#include "v_video.h"
#include "v_frameprofile.h"

#include "cmdlib.h"
#include "s_sound.h"

#include "m_vectors.h"

extern fixed_t FocalLengthX, FocalLengthY;

// prefetch hint, used to soften the pointer chase over a sector's
// thing list
#if defined(_MSC_VER) && (defined(_M_IX86) || defined(_M_X64))
	#include <xmmintrin.h>
	#define R_PREFETCH(p) _mm_prefetch(reinterpret_cast<const char*>(p), _MM_HINT_T0)
#elif defined(__GNUC__) || defined(__clang__)
	#define R_PREFETCH(p) __builtin_prefetch(p)
#else
	#define R_PREFETCH(p) ((void)0)
#endif

#define MINZ							(FRACUNIT*4)
#define BASEYCENTER 					(100)

//
// Sprite rotation 0 is facing the viewer,
//	rotation 1 is one angle turn CLOCKWISE around the axis.
// This is not the same as the angle,
//	which increases counter clockwise (protractor).
//
fixed_t 		pspritexscale;
fixed_t			pspriteyscale;
fixed_t 		pspritexiscale;
//fixed_t		sky1scale;			// [RH] Sky 1 scale factor
									// [ML] 5/11/06 - Removed sky2
int*			spritelights;

fixed_t bobx;
fixed_t boby;

#define MAX_SPRITE_FRAMES 29		// [RH] Macro-ized as in BOOM.
#define SPRITE_NEEDS_INFO	limits::MAXINT

EXTERN_CVAR (r_drawplayersprites)
EXTERN_CVAR (r_softinvulneffect)
EXTERN_CVAR (r_particles)
EXTERN_CVAR (r_drawnetcredibility)

//
// INITIALIZATION FUNCTIONS
//

// variables used to look up
//	and range check thing_t sprites patches

static tallpost_t* spriteposts[MAXWIDTH];

// [RH] particle globals
extern int				NumParticles;
extern int				ActiveParticles;
extern int				InactiveParticles;
extern particle_t		*Particles;
std::vector<uint16_t>		ParticlesInSubsec;



//
// GAME FUNCTIONS
//
vissprite_t		*vissprite_p;
int 			newvissprite;



//
// R_ClearSprites
// Called at frame start.
//

// last sprite def looked up by R_ProjectSprite
static int32_t projspritenum;
static const spritedef_t* projsprdef;

// frame-constant interpolation flag, so R_ProjectSprite doesn't make a
// singleton call per sprite
static bool projlerp;

void R_ClearSprites()
{
	vissprite_p = firstvissprite;

	projspritenum = -1;
	projsprdef = NULL;
	projlerp = OInterpolation::getInstance().enabled();
}


//
// R_NewVisSprite
//
vissprite_t *R_NewVisSprite()
{
	if (vissprite_p == lastvissprite) {
		int firstvisspritenum = firstvissprite - vissprites;
		int prevvisspritenum = vissprite_p - vissprites;

		MaxVisSprites *= 2;
		vissprites = static_cast<vissprite_t*>(M_Realloc(vissprites, MaxVisSprites * sizeof(vissprite_t)));
		lastvissprite = &vissprites[MaxVisSprites];
		firstvissprite = &vissprites[firstvisspritenum];
		vissprite_p = &vissprites[prevvisspritenum];
		DPrintFmt("MaxVisSprites increased to {}\n", MaxVisSprites);
	}

	vissprite_p++;
	return vissprite_p-1;
}


//
// R_BlastSpriteColum
// Used for sprites
// Masked means: partly transparent, i.e. stored
//	in posts/runs of opaque pixels.
//
int*			mfloorclip;
int*			mceilingclip;

fixed_t 		spryscale;
fixed_t 		sprtopscreen;

void R_BlastSpriteColumn(void (*drawfunc)())
{
	tallpost_t* post = dcol.post;

	while (!post->end())
	{
		// calculate unclipped screen coordinates for post
		const int topscreen = sprtopscreen + spryscale * post->topdelta;

		dcol.yl = topscreen >> FRACBITS;
		dcol.yh = (topscreen + spryscale * post->length) >> FRACBITS;

		dcol.yl = std::max({dcol.yl, mceilingclip[dcol.x], 0});
		dcol.yh = std::min(dcol.yh, mfloorclip[dcol.x] - 1);

		dcol.texturefrac = dcol.texturemid - (post->topdelta << FRACBITS)
			+ (dcol.yl * dcol.iscale) - FixedMul(centeryfrac - (FRACUNIT / 2), dcol.iscale);

		if (dcol.texturefrac < 0)
		{
			int cnt = R_PixelCeil(-dcol.texturefrac, dcol.iscale);
			dcol.yl += cnt;
			dcol.texturefrac += cnt * dcol.iscale;
		}

		const fixed_t endfrac = dcol.texturefrac + (dcol.yh - dcol.yl) * dcol.iscale;
		const fixed_t maxfrac = post->length << FRACBITS;

		if (endfrac >= maxfrac)
		{
			int cnt = R_PixelCeil(endfrac - maxfrac + 1, dcol.iscale);
			dcol.yh -= cnt;
		}

		dcol.source = post->data();

		if (dcol.yl >= 0 && dcol.yh < viewheight && dcol.yl <= dcol.yh)
			drawfunc();

		post = post->next();
	}
}

void SpriteColumnBlaster()
{
	R_BlastSpriteColumn(colfunc);
}

EXTERN_CVAR(sv_showplayerpowerups)

//
// R_DrawVisSprite
//	mfloorclip and mceilingclip should also be set.
//
void R_DrawVisSprite (vissprite_t *vis, int x1, int x2)
{
	bool fuzz_effect = false;
	bool translated = false;
	bool lucent = false;

	if (vis->yscale <= 0)
		return;

	dcol.textureheight = 256 << FRACBITS;

	if (vis->spectator)
		return;

	if (vis->patch == NO_PARTICLE)
	{
		const FrameTimerScope timer(FrameTimer::PARTICLES);
		R_DrawParticle(vis);
		return;
	}

	// [AM] Ensure that we're not going to fall off the side of the patch.
	const short patchWidth = W_CachePatch(vis->patch, PU_CACHE)->width();
	const int start = vis->startfrac >> FRACBITS;
	if (start < 0 || start > patchWidth)
	{
		return;
	}

	const int enditers = vis->x2 - vis->x1;
	const int end = (vis->startfrac + (enditers * vis->xiscale)) >> FRACBITS;
	if (end < 0 || end > patchWidth)
	{
		return;
	}

	dcol.colormap = vis->colormap;

	if (vis->translation)
	{
		translated = true;
		dcol.translation = vis->translation;
	}
	else if (vis->mobjflags & MF_TRANSLATION)
	{
		// [RH] MF_TRANSLATION is still available for DeHackEd patches that
		//		used it, but the prefered way to change a thing's colors
		//		is now with the palette field.
		translated = true;
		dcol.translation = translationref_t(translationtables + (MAXPLAYERS-1)*256 +
			( (vis->mobjflags & mask(MF_TRANSLATION)).to_int() >> (MF_TRANSSHIFT-8) ));
	}
	int id = vis->mo && vis->mo->player ? vis->mo->player->id : 0;

	// Add powerup colormaps
	// invis overrides all
	if (vis->statusflags & SF_INVIS)
	{
		vis->mobjflags |= MF_SHADOW;
	}
	else if (sv_showplayerpowerups > 0)
	{
		if (vis->statusflags & SF_INVULN)
		{
			// draw invuln palette on vissprite only
			// and don't include sector colored lighting because it creates strange
			// colors.
			const palette_t* pal = V_GetDefaultPalette();
			dcol.colormap = shaderef_t(&pal->maps, INVERSECOLORMAP);
		}
		else if (vis->statusflags & SF_BERSERK)
		{
			// draw a red palette on the vissprite
			// but only if the fist is out.
			if (vis->mo && vis->mo->player && vis->mo->player->readyweapon == wp_fist)
			{
				dcol.translation = translationref_t(&::redtable[id][0]);
			}
		}
		else if (vis->statusflags & SF_IRONFEET)
		{
			// draw a green palette on the vissprite
			dcol.translation = translationref_t(&::greentable[id][0]);
		}
	}

	if (vis->mobjflags & MF_SHADOW)
	{
		// [RH] I use MF_SHADOW to recognize fuzz effect now instead of
		//		a NULL colormap. This allow proper substition of
		//		translucency with light levels if desired. The original
		//		code used colormap == NULL to indicate shadows.
		dcol.translevel = FRACUNIT/5;
		fuzz_effect = true;
	}
	else if (vis->translucency < FRACUNIT)
	{	// [RH] draw translucent column
		lucent = true;
		dcol.translevel = vis->translucency;
	}

	// [SL] Select the set of drawing functions to use
	R_ResetDrawFuncs();

	if (fuzz_effect)
		R_SetFuzzDrawFuncs();
	else if (lucent && translated)
		R_SetTranslatedLucentDrawFuncs();
	else if (lucent)
		R_SetLucentDrawFuncs();
	else if (translated)
		R_SetTranslatedDrawFuncs();

	dcol.iscale = 0xffffffffu / static_cast<unsigned>(vis->yscale);
	dcol.texturemid = vis->texturemid;
	spryscale = vis->yscale;
	sprtopscreen = centeryfrac - FixedMul(dcol.texturemid, spryscale);

	// [SL] set up the array that indicates which patch column to use for each screen column
	fixed_t colfrac = vis->startfrac;
	for (int x = vis->x1; x <= vis->x2; x++)
	{
		spriteposts[x] = R_GetPatchColumn(vis->patch, colfrac >> FRACBITS);
		colfrac += vis->xiscale;
	}

#if 0
	if ((colfrac - vis->xiscale) >> FRACBITS != end)
	{
		PrintFmt(PRINT_WARNING, "Bad vissprite bounds check! (pw:{}  ex:{}  act:{})\n",
		         patchWidth, end, colfrac >> FRACBITS);
	}
#endif

	// TODO: change from negonearray to actual top of sprite
	R_RenderColumnRange(vis->x1, vis->x2, negonearray, viewheightarray,
			spriteposts, SpriteColumnBlaster, false, 0);

	R_ResetDrawFuncs();
}


//
// R_GenerateVisSprite
//
// Helper function that creates a vissprite_t and projects the given world
// coordinates onto the screen. Returns NULL if the projection is completely
// clipped off the screen.
//
static vissprite_t* R_GenerateVisSprite(const sector_t* sector, int fakeside,
		fixed_t x, fixed_t y, fixed_t z, fixed_t tx, fixed_t ty,
		fixed_t height, fixed_t width,
		fixed_t topoffs, fixed_t sideoffs, bool flip)
{
	// translate the sprite edges from world-space to camera-space
	// and store in t1 & t2
	fixed_t t1xold;

	v2fixed_t t1, t2;
	if (flip)
		t1.x = t1xold = tx - (width - sideoffs);
	else
		t1.x = t1xold = tx - sideoffs;
	t2.x = t1.x + width;
	t1.y = t2.y = ty;

	// clip the sprite to the left & right screen edges
	int32_t lclip, rclip;
	if (!R_ClipLineToFrustum(&t1, &t2, NEARCLIP, lclip, rclip))
		return NULL;

	// calculate how much of the sprite was clipped from the left side
	R_ClipLine(&t1, &t2, lclip, rclip, &t1, &t2);
	fixed_t clipped_offset = t1.x - t1xold;

	fixed_t gzt = z + topoffs;
	fixed_t gzb = z;

	// Run a less taxing calculation to get the x/y scale of the sprite.
	fixed_t xscale = FixedDiv(FocalLengthX, ty);

	// project the sprite edges to determine which columns the sprite occupies
	int x1 = FIXED2INT(centerxfrac + FixedMul(t1.x, xscale));
	int x2 = FIXED2INT(centerxfrac + FixedMul(t2.x, xscale)) - 1;
	if (!R_CheckProjectionX(x1, x2))
		return NULL;

	fixed_t yscale = FixedDiv(FocalLengthY, ty);

	// Entirely above the top of the screen or below the bottom?
	int y1 = FIXED2INT(centeryfrac - FixedMul(gzt - viewz, yscale));
	int y2 = FIXED2INT(centeryfrac - FixedMul(gzb - viewz, yscale)) - 1;
	if (!R_CheckProjectionY(y1, y2))
		return NULL;

	// killough 3/27/98: exclude things totally separated
	// from the viewer, by either water or fake ceilings
	// killough 4/11/98: improve sprite clipping for underwater/fake ceilings
	sector_t* heightsec = sector->heightsec;

	if (heightsec && heightsec->MoreFlags & SECF_IGNOREHEIGHTSEC)
		heightsec = NULL;

	if (heightsec)	// only clip things which are in special sectors
	{
		if (fakeside == FAKED_AboveCeiling)
		{
			if (gzt < P_CeilingHeight(heightsec))
				return NULL;
		}
		else if (fakeside == FAKED_BelowFloor)
		{
			if (gzb >= P_FloorHeight(heightsec))
				return NULL;
		}
		else
		{
			if (gzt < P_FloorHeight(heightsec))
				return NULL;
			if (gzb >= P_CeilingHeight(heightsec))
				return NULL;
		}
	}

	// store information in a vissprite
	vissprite_t *vis = R_NewVisSprite();

	// killough 3/27/98: save sector for special clipping later
	vis->heightsec = heightsec;

	vis->xscale = xscale;
	vis->yscale = yscale;
	vis->gx = x;
	vis->gy = y;
	vis->gzb = gzb;
	vis->gzt = gzt;
	vis->texturemid = gzt - viewz;
	vis->x1 = x1;
	vis->x2 = x2;
	vis->y1 = y1;
	vis->y2 = y2;
	vis->depth = ty;
	vis->FakeFlat = fakeside;
	vis->colormap = basecolormap;
	vis->spectator = false;
	vis->voxel = nullptr;

	fixed_t iscale = FixedDiv(ty, FocalLengthX);
	if (flip)
	{
		vis->startfrac = width - 1 - clipped_offset;
		vis->xiscale = -iscale;
	}
	else
	{
		vis->startfrac = clipped_offset;
		vis->xiscale = iscale;
	}

	return vis;
}

void R_DrawHitBox(const AActor* thing)
{
	v3fixed_t vertices[8];
	static constexpr byte color = 0x80;

	// bottom front left
	vertices[0].x = thing->x - thing->radius;
	vertices[0].y = thing->y + thing->radius;
	vertices[0].z = thing->z;

	// bottom front right
	vertices[1].x = thing->x + thing->radius;
	vertices[1].y = thing->y + thing->radius;
	vertices[1].z = thing->z;

	// bottom back left
	vertices[2].x = thing->x - thing->radius;
	vertices[2].y = thing->y - thing->radius;
	vertices[2].z = thing->z;

	// bottom back right
	vertices[3].x = thing->x + thing->radius;
	vertices[3].y = thing->y - thing->radius;
	vertices[3].z = thing->z;

	// top front left
	vertices[4].x = thing->x - thing->radius;
	vertices[4].y = thing->y + thing->radius;
	vertices[4].z = thing->z + thing->height;

	// top front right
	vertices[5].x = thing->x + thing->radius;
	vertices[5].y = thing->y + thing->radius;
	vertices[5].z = thing->z + thing->height;

	// top back left
	vertices[6].x = thing->x - thing->radius;
	vertices[6].y = thing->y - thing->radius;
	vertices[6].z = thing->z + thing->height;

	// top back right
	vertices[7].x = thing->x + thing->radius;
	vertices[7].y = thing->y - thing->radius;
	vertices[7].z = thing->z + thing->height;

	// draw bottom square
	R_DrawLine(&vertices[0], &vertices[1], color);
	R_DrawLine(&vertices[0], &vertices[2], color);
	R_DrawLine(&vertices[2], &vertices[3], color);
	R_DrawLine(&vertices[1], &vertices[3], color);

	// draw top square
	R_DrawLine(&vertices[4], &vertices[5], color);
	R_DrawLine(&vertices[4], &vertices[6], color);
	R_DrawLine(&vertices[6], &vertices[7], color);
	R_DrawLine(&vertices[5], &vertices[7], color);

	// connect the top and bottom squares
	R_DrawLine(&vertices[0], &vertices[4], color);
	R_DrawLine(&vertices[1], &vertices[5], color);
	R_DrawLine(&vertices[2], &vertices[6], color);
	R_DrawLine(&vertices[3], &vertices[7], color);
}



//
// R_ProjectSprite
// Generates a vissprite for a thing if it might be visible.
//
void R_ProjectSprite(AActor *thing, int fakeside)
{
	int 				lump;
	unsigned int		rot;
	bool 				flip;

	if (!thing)
		return;

	if (!thing->subsector)
		return;

	if (!thing->subsector->sector)
		return;

	if (thing->flags2 & MF2_DONTDRAW || thing->translucency == 0 ||
		(thing->player && thing->player->spectator))
		return;

	// [SL] interpolate the position of thing
	// except if paused and using freecam
	fixed_t thingx, thingy, thingz;

	if (projlerp and
	    P_AproxDistance2(thing, thing->prevx, thing->prevy) < 128*FRACUNIT and
	    not (paused and cmdstate.IsFreecam()))
	{
		// the actor probably did not teleport
		// interpolate between previous and current position
		thingx = thing->prevx + FixedMul(render_lerp_amount, thing->x - thing->prevx);
		thingy = thing->prevy + FixedMul(render_lerp_amount, thing->y - thing->prevy);
		thingz = thing->prevz + FixedMul(render_lerp_amount, thing->z - thing->prevz);
	}
	else
	{
		// the actor just teleported
		// do not interpolate
		thingx = thing->x;
		thingy = thing->y;
		thingz = thing->z;
	}

	// Ceiling hangers keep their original sprite position regardless of
	// co_realactorheight, even though their hitbox is flush with the ceiling.
	thingz -= P_CeilingHangSpriteOffset(thing);

	// Clip sprites that are definitely out of view.
	fixed_t camx, camy;

	// too far from the camera to draw anyway if its distance is greater than ~32767
	// fracunits.
	if (R_RotateToViewSafe(static_cast<int64_t>(thingx) - viewx, static_cast<int64_t>(thingy) - viewy, camx, camy))
		return;

	if (camy < NEARCLIP)
		return;

	if (abs(camx) > (camy << 2) + 512 * FRACUNIT)
		return;

	// Cache the last sprite def lookup - crowds of identical monsters hit
	// this constantly.
	if (thing->sprite != projspritenum || projsprdef == NULL)
	{
		auto it = sprites.find(thing->sprite);

#ifdef RANGECHECK
		if (it == sprites.end())
		{
			DPrintFmt("R_ProjectSprite: thing ({}: {}): invalid sprite number {}\n on ", thing->type, thing->info->name, thing->sprite);
			return;
		}
#endif

		projsprdef = &it->second;
		projspritenum = thing->sprite;
	}

	const spritedef_t* sprdef = projsprdef;

#ifdef RANGECHECK
	if ( (thing->frame & FF_FRAMEMASK) >= sprdef->numframes )
	{
		DPrintFmt("R_ProjectSprite: thing ({}: {}): invalid sprite frame {} : {}\n ", thing->type, thing->info->name, thing->sprite, thing->frame);
		return;
	}
#endif

	const spriteframe_t* sprframe = &sprdef->spriteframes[thing->frame & FF_FRAMEMASK];

	// decide which patch to use for sprite relative to player
	if (sprframe->rotate)
	{
		const angle_t ang = R_PointToAngle(thingx, thingy);

		// choose a different rotation based on player view
		if (sprframe->lump[0] == sprframe->lump[1])
		{
			rot = (ang - thing->angle + static_cast<angle_t>(ANG45 / 2) * 9) >> 28;
		}
		else
		{
			rot = (ang - thing->angle + static_cast<angle_t>(ANG45 / 2) * 9 - static_cast<angle_t>(ANG180 / 16)) >> 28;
		}

		lump = sprframe->lump[rot];
		flip = sprframe->flip[rot];
	}
	else
	{
		// use single rotation for all views
		lump = sprframe->lump[rot = 0];
		flip = sprframe->flip[0];
	}

	if (lump == -1) {
		char frame = (thing->frame & FF_FRAMEMASK) + 'A';
		I_Error("Frame {} for sprite {} could not be found.", frame, sprnames[thing->sprite]);
	}

	if (sprframe->width[rot] == SPRITE_NEEDS_INFO)
	{
		R_CacheSprite (sprdef);	// [RH] speeds up game startup time
	}

	sector_t* sector = thing->subsector->sector;
	fixed_t topoffs = sprframe->topoffset[rot];
	fixed_t sideoffs = sprframe->offset[rot];

	fixed_t height = sprframe->height[rot];
	fixed_t width = sprframe->width[rot];

	vissprite_t* vis = R_GenerateVisSprite(sector, fakeside, thingx, thingy, thingz, camx, camy, height, width, topoffs, sideoffs, flip);

	if (vis == NULL)
		return;

	vis->mobjflags = thing->flags;
	vis->statusflags = thing->statusflags;
	vis->spectator = (thing->oflags & MFO_SPECTATOR).to_bool();
	vis->translation = thing->translation;		// [RH] thing translation table
	vis->translucency = thing->translucency;
	vis->patch = lump;
	vis->mo = thing;
	VX_ProjectVoxel(thing, thing->frame & FF_FRAMEMASK, vis);

	// get light level
	if (fixedlightlev)
	{
		vis->colormap = basecolormap.with(fixedlightlev);
	}
	else if (fixedcolormap.isValid())
	{
		// fixed map
		vis->colormap = fixedcolormap;
	}
	else if (!foggy && (thing->frame & FF_FULLBRIGHT))
	{
		// full bright
		vis->colormap = basecolormap;	// [RH] Use basecolormap
	}
	else if (!foggy && thing->oflags & MFO_FULLBRIGHT)
	{
		// full bright
		vis->colormap = basecolormap;
	}
	else
	{
		// diminished light
		int index = (vis->yscale*lightscalexmul)>>LIGHTSCALESHIFT;	// [RH]
		index = std::clamp(index, 0, MAXLIGHTSCALE - 1);

		vis->colormap = basecolormap.with(spritelights[index]);	// [RH] Use basecolormap
	}

	if (r_drawnetcredibility)
	{
		particle_t particle;
		particle.x = vis->gx;
		particle.y = vis->gy;
		particle.z = vis->gzt;

		particle.size   = 16;
		particle.sprite = NO_PARTICLE;
		particle.trans  = 0xFF;

		// The following color numbers are sourced from https://doomwiki.org/wiki/PLAYPAL
		// It would be nice if we had some sort of enumeration instead...
		constexpr int PITCH_BLACK            = 0;
		constexpr int EYE_BLAZING_RED        = 175;
		constexpr int NUCLEAR_HOT_MAGENTA    = 251;
		constexpr int SKY_BLUE               = 195;
		constexpr int WEATHERED_YELLOW_BEIGE = 228;
		constexpr int HIGH_VIS_SAFETY_ORANGE = 216;

		if (vis->mo->credibility.IsChallenged())
		{
			particle.color = PITCH_BLACK;
		}
		else
		{
			switch (vis->mo->credibility.Get())
			{
				case CredibilityEnum::NOT_CREDIBLE:     particle.color = EYE_BLAZING_RED;           break;
				case CredibilityEnum::ALWAYS_CREDIBLE:  particle.color = NUCLEAR_HOT_MAGENTA;       break;
				case CredibilityEnum::FULLY_CREDIBLE:   particle.color = SKY_BLUE;                  break;
				case CredibilityEnum::SEMI_CREDIBLE:    particle.color = WEATHERED_YELLOW_BEIGE;    break;

				// The following doesn't really make sense.  It's just here to get the safety of a compiler
				// warning to appear if the enumerals change and we don't update this section of code.
				case CredibilityEnum::CREDIBILITY_LEVEL_COUNT:  particle.color = HIGH_VIS_SAFETY_ORANGE;    break;
			}
		}

		R_ProjectParticle(&particle, sector, fakeside);
	}
}


//
// R_AddSprites
// During BSP traversal, this adds sprites by sector.
//
// killough 9/18/98: add lightlevel as parameter, fixing underwater lighting
void R_AddSprites (sector_t *sec, int lightlevel, int fakeside)
{
	// BSP is traversed by subsector.
	// A sector might have been split into several
	//	subsectors during BSP building.
	// Thus we check whether it was already added.
	if (sec->validcount == validcount)
		return;

	const FrameTimerScope timer(FrameTimer::ADD_SPRITES);

	// Well, now it will be done.
	sec->validcount = validcount;

	int lightnum = (lightlevel >> LIGHTSEGSHIFT) + (foggy ? 0 : extralight);

	if (lightnum < 0)
		spritelights = scalelight[0];
	else if (lightnum >= LIGHTLEVELS)
		spritelights = scalelight[LIGHTLEVELS-1];
	else
		spritelights = scalelight[lightnum];

	// Handle all things in sector.
	for (AActor* thing = sec->thinglist; thing; thing = thing->snext)
	{
		// start pulling the next actor into cache while this one projects
		if (AActor* next = thing->snext)
		{
			R_PREFETCH(reinterpret_cast<const char*>(next));
			R_PREFETCH(reinterpret_cast<const char*>(next) + 64);
		}

		R_ProjectSprite (thing, fakeside);
	}
}


//
// R_DrawPSprite
//
void R_DrawPSprite(const pspdef_t& psp, ActorFlags1 flags)
{
	vissprite_t 		avis;

	const state_t* st = psp.state();
	if (!st)
		return;

	// decide which patch to use
	auto it = sprites.find(st->sprite);
#ifdef RANGECHECK
	if (it == sprites.end()) {
		DPrintFmt("R_DrawPSprite: invalid sprite number {}\n", st->sprite);
		return;
	}
#endif
	const spritedef_t* sprdef = &it->second;
#ifdef RANGECHECK
	if ( (st->frame & FF_FRAMEMASK) >= sprdef->numframes) {
		DPrintFmt("R_DrawPSprite: invalid sprite frame {} : {}\n", st->sprite, st->frame);
		return;
	}
#endif
	const spriteframe_t* sprframe = &sprdef->spriteframes[ st->frame & FF_FRAMEMASK ];

	const int32_t lump = sprframe->lump[0];
	const bool flip = sprframe->flip[0];

	if (sprframe->width[0] == SPRITE_NEEDS_INFO)
		R_CacheSprite (sprdef);	// [RH] speeds up game startup time

	// calculate edges of the shape
	fixed_t tx = bobx - ((320 / 2) << FRACBITS);

	tx -= sprframe->offset[0];	// [RH] Moved out of spriteoffset[]
	const int32_t x1 = (centerxfrac + FixedMul (tx, pspritexscale)) >>FRACBITS;

	// off the right side
	if (x1 > viewwidth)
		return;

	tx += sprframe->width[0];	// [RH] Moved out of spritewidth[]
	const int32_t x2 = ((centerxfrac + FixedMul (tx, pspritexscale)) >>FRACBITS) - 1;

	// off the left side
	if (x2 < 0)
		return;

	// store information in a vissprite
	vissprite_t* vis = &avis;
	vis->mobjflags = flags;
	vis->statusflags = camera->player && camera->player->mo ? camera->player->mo->statusflags : 0;

	// [RH] +0x6000 helps it meet the screen bottom
	//		at higher resolutions while still being in
	//		the right spot at 320x200.
	// denis - bump to 0x9000
	static constexpr fixed_t WEAPONTWEAK = 0x9000;

	vis->texturemid = (BASEYCENTER << FRACBITS) + FRACUNIT / 2 -
		(boby + WEAPONTWEAK - sprframe->topoffset[0]);	// [RH] Moved out of spritetopoffset[]
	vis->x1 = x1 < 0 ? 0 : x1;
	vis->x2 = x2 >= viewwidth ? viewwidth-1 : x2;
	vis->xscale = pspritexscale;
	vis->yscale = pspriteyscale;
	vis->translation = translationref_t();		// [RH] Use default colors
	vis->translucency = r_drawplayersprites * FRACUNIT;
	vis->mo = NULL;
	vis->spectator = false;

	if (flip)
	{
		vis->xiscale = -pspritexiscale;
		vis->startfrac = sprframe->width[0]-1;	// [RH] Moved out of spritewidth[]
	}
	else
	{
		vis->xiscale = pspritexiscale;
		vis->startfrac = 0;
	}

	if (vis->x1 > x1)
		vis->startfrac += vis->xiscale*(vis->x1-x1);

	vis->patch = lump;

	if (fixedlightlev)
	{
		vis->colormap = basecolormap.with(fixedlightlev);
	}
	else if (fixedcolormap.isValid())
	{
		// fixed color
		vis->colormap = fixedcolormap;
	}
	else if (st->frame & FF_FULLBRIGHT)
	{
		// full bright
		vis->colormap = basecolormap;	// [RH] use basecolormap
	}
	else
	{
		// local light
		vis->colormap = basecolormap.with(spritelights[MAXLIGHTSCALE-1]);	// [RH] add basecolormap
	}
	if (vis->statusflags & SF_INVIS)
	{
		// shadow draw
		vis->mobjflags = MF_SHADOW;
	}

	if (r_softinvulneffect)
	{
		if (vis->statusflags & SF_INVULN)
		{
			// draw invuln palette on vissprite only
			// and don't include sector colored lighting because it creates strange colors.
			const palette_t* pal = V_GetDefaultPalette();
			vis->colormap = shaderef_t(&pal->maps, INVERSECOLORMAP);
		}
	}

	// Don't display the weapon sprite if using spectating without spynext
	if (consoleplayer().spectator and cmdstate.IsSelf())
		return;

	R_DrawVisSprite (vis, vis->x1, vis->x2);
}

EXTERN_CVAR(r_thingsectorlight)

//
// R_DrawPlayerSprites
//
void R_DrawPlayerSprites()
{
	const FrameTimerScope timer(FrameTimer::PLAYER_SPRITES);

	static sector_t tempsec;
	int			floorlight, ceilinglight;

	if(!camera || !camera->subsector)
		return;

	if (!r_drawplayersprites ||
		!camera->player ||
		(consoleplayer().cheats & CF_CHASECAM))
		return;

	const sector_t* sec = R_FakeFlat(viewsector, &tempsec, &floorlight,
	                                 &ceilinglight, false);

	// [RH] set foggy flag
	foggy = level.fadeto_color[0] || level.fadeto_color[1] || level.fadeto_color[2] || level.fadeto_color[3]
				|| sec->colormap->fade;

	// [RH] set basecolormap
	basecolormap = sec->colormap->maps;

	// get light level
	const int lightnum = ((r_thingsectorlight ? (floorlight + ceilinglight) / 2 : sec->lightlevel) >> LIGHTSEGSHIFT)
	               + (foggy ? 0 : extralight);

	if (lightnum < 0)
		spritelights = scalelight[0];
	else if (lightnum >= LIGHTLEVELS)
		spritelights = scalelight[LIGHTLEVELS-1];
	else
		spritelights = scalelight[lightnum];

	// clip to screen bounds
	mfloorclip = viewheightarray;
	mceilingclip = negonearray;

	{
		const int centerhack = centery;
		const fixed_t centerfrachack = centeryfrac;

		centery = (viewheight >> 1) + 1;	// Ch0wW : Fix for the weapon sprite's offset.
		centeryfrac = centery << FRACBITS;

		// add all active psprites
		for (const auto& psp : camera->player->psprites)
		{
			if (psp.statenum != S_NULL)
				R_DrawPSprite(psp, ActorFlags1::none_set());
		}

		centery = centerhack;
		centeryfrac = centerfrachack;
	}
}




//
// R_SortVisSprites
//
// [RH] The old code for this function used a bubble sort, which was far less
//		than optimal with large numbers of sprties. I changed it to use the
//		stdlib qsort() function instead, and now it is a *lot* faster; the
//		more vissprites that need to be sorted, the better the performance
//		gain compared to the old function.
// [EB] Now uses std::sort, hopefully slightly faster, but definitely easier to read
//

static std::vector<vissprite_t*> spritesorter;

void R_SortVisSprites()
{
	const FrameTimerScope timer(FrameTimer::SORT_SPRITES);

	const int vsprcount = vissprite_p - firstvissprite;

	if (!vsprcount)
	{
		spritesorter.clear();
		return;
	}

	spritesorter.reserve(MaxVisSprites);
	spritesorter.resize(vsprcount);

	vissprite_t* spr = firstvissprite;
	for (int i = 0; i < vsprcount; i++, spr++)
		spritesorter[i] = spr;

	const auto comparator = [](const vissprite_t* v1, const vissprite_t* v2) -> bool
	{
		const bool samedepth = v1->depth == v2->depth;
		return samedepth ? v1->gzt > v2->gzt : v1->depth < v2->depth;
	};

	std::sort(spritesorter.begin(), spritesorter.end(), comparator);
}


//
// R_DrawSprite
//
void R_DrawSprite (vissprite_t *spr)
{
	const FrameTimerScope timer(FrameTimer::DRAW_SPRITE);

	static int			cliptop[MAXWIDTH];
	static int			clipbot[MAXWIDTH];

	int topclip = 0;
	int botclip = viewheight;

	// [RH] Quickly reject sprites with bad x ranges.
	if (spr->x1 > spr->x2)
		return;

	// killough 3/27/98:
	// Clip the sprite against deep water and/or fake ceilings.
	// [RH] rewrote this to be based on which part of the sector is really visible

	if (spr->heightsec && !(spr->heightsec->MoreFlags & SECF_IGNOREHEIGHTSEC))
	{
		if (spr->FakeFlat != FAKED_AboveCeiling)
		{
			fixed64_t h = P_FloorHeight(spr->heightsec);
			h = (FIXED2FIXED64(centeryfrac) - FixedMul64(FIXED2FIXED64(h - viewz), FIXED2FIXED64(spr->yscale))) >> FRACBITS64;

			if (spr->FakeFlat == FAKED_BelowFloor)
			{ // seen below floor: clip top
				if (h > topclip)
					topclip = std::min<int>(h, viewheight);
			}
			else
			{ // seen in the middle: clip bottom
				if (h < botclip)
					botclip = std::max<int>(0, h);
			}
		}
		if (spr->FakeFlat != FAKED_BelowFloor)
		{
			fixed64_t h = P_CeilingHeight(spr->heightsec);
			h = (FIXED2FIXED64(centeryfrac) - FixedMul64(FIXED2FIXED64(h - viewz), FIXED2FIXED64(spr->yscale))) >> FRACBITS64;

			if (spr->FakeFlat == FAKED_AboveCeiling)
			{ // seen above ceiling: clip bottom
				if (h < botclip)
					botclip = std::max<int>(0, h);
			}
			else
			{ // seen in the middle: clip top
				if (h > topclip)
					topclip = std::min<int>(h, viewheight);
			}
		}
	}

	// initialize the clipping arrays
	int i = spr->x2 - spr->x1 + 1;
	int* clip1 = clipbot + spr->x1;
	int* clip2 = cliptop + spr->x1;
	do
	{
		*clip1++ = botclip;
		*clip2++ = topclip;
	} while (--i);

	// Scan drawsegs from end to start for obscuring segs.
	// The first drawseg that has a greater scale is the clip seg.

	// Modified by Lee Killough:
	// (pointer check was originally nonportable
	// and buggy, by going past LEFT end of array):

	for (drawseg_t* ds = ds_p ; ds-- > firstdrawseg ; )  // new -- killough
	{
		// determine if the drawseg obscures the sprite
		if (ds->x1 > spr->x2 || ds->x2 < spr->x1 ||
			(!(ds->silhouette & SIL_BOTH) && !ds->midposts) )
		{
			// does not cover sprite
			continue;
		}

		const int r1 = std::max<int>(ds->x1, spr->x1);
		const int r2 = std::min<int>(ds->x2, spr->x2);

		const fixed_t segscale1 = std::max<fixed_t>(ds->scale1, ds->scale2);
		const fixed_t segscale2 = std::min<fixed_t>(ds->scale1, ds->scale2);

		// check if the seg is in front of the sprite
		if (!(!ds->curline) && (segscale1 < spr->yscale ||
			(segscale2 < spr->yscale && !R_PointOnSegSide(spr->gx, spr->gy, ds->curline))))
		{
			// masked mid texture?
			if (ds->midposts)
				R_RenderMaskedSegRange(ds, r1, r2);
			// seg is behind sprite
			continue;
		}

		// clip this piece of the sprite
		// killough 3/27/98: optimized and made much shorter

		for (int x = r1; x <= r2; x++)
		{
			if (ds->silhouette & SIL_BOTTOM && clipbot[x] > ds->sprbottomclip[x])
				clipbot[x] = ds->sprbottomclip[x];
			if (ds->silhouette & SIL_TOP && cliptop[x] < ds->sprtopclip[x])
				cliptop[x] = ds->sprtopclip[x];
		}
	}

	// all clipping has been performed, so draw the sprite
	mfloorclip = clipbot;
	mceilingclip = cliptop;
	if (spr->voxel != nullptr)
		VX_DrawVoxel(spr);
	else
		R_DrawVisSprite (spr, spr->x1, spr->x2);

	#if 0
	EXTERN_CVAR (r_drawhitboxes)
	if (r_drawhitboxes && spr->mo)
		R_DrawHitBox(spr->mo);
	#endif
}


//
// R_DrawMasked
//
void R_DrawMasked (void)
{
	const FrameTimerScope timer(FrameTimer::MASKED);

	drawseg_t		 *ds;

	R_SortVisSprites ();

	for (auto& vis : std::views::reverse(spritesorter))
	{
		R_DrawSprite(vis);
	}

	// render any remaining masked mid textures

	// Modified by Lee Killough:
	// (pointer check was originally nonportable
	// and buggy, by going past LEFT end of array):

	//		for (ds=ds_p-1 ; ds >= drawsegs ; ds--)    old buggy code

	for (ds=ds_p ; ds-- > firstdrawseg ; )	// new -- killough
		if (ds->midposts)
			R_RenderMaskedSegRange(ds, ds->x1, ds->x2);

	// draw the psprites on top of everything
	R_DrawPlayerSprites();
}

void R_InitParticles (void)
{
	const char *i;

	if ((i = Args.CheckValue ("-numparticles")))
		NumParticles = atoi (i);
	if (NumParticles == 0)
		NumParticles = 4000;
	else if (NumParticles < 100)
		NumParticles = 100;

	if(Particles)
		delete[] Particles;

	Particles = new particle_t[NumParticles * sizeof(particle_t)];
	R_ClearParticles ();
}

void R_ClearParticles (void)
{
	int i;

	memset (Particles, 0, NumParticles * sizeof(particle_t));
	ActiveParticles = NO_PARTICLE;
	InactiveParticles = 0;
	for (i = 0; i < NumParticles-1; i++)
		Particles[i].next = i + 1;

	Particles[i].next = NO_PARTICLE;
}

void R_FindParticleSubsectors ()
{
	const FrameTimerScope timer(FrameTimer::PARTICLE_SUBSECTORS);

	// fill the buffer with NO_PARTICLE
	ParticlesInSubsec.assign(numsubsectors, NO_PARTICLE);

	if (!r_particles)
		return;

	for (int i = ActiveParticles; i != NO_PARTICLE; i = Particles[i].next)
	{
		subsector_t *ssec = R_PointInSubsector(Particles[i].x, Particles[i].y);
		int ssnum = ssec - subsectors;

		Particles[i].nextinsubsector = ParticlesInSubsec[ssnum];
		ParticlesInSubsec[ssnum] = i;
	}
}

void R_ProjectParticle (particle_t *particle, const sector_t *sector, int fakeside)
{
	if (sector == NULL)
		return;

	fixed_t x = particle->x;
	fixed_t y = particle->y;
	fixed_t z = particle->z;
	fixed_t height = particle->size * (FRACUNIT / 4);
	fixed_t width = particle->size * (FRACUNIT / 4);
	fixed_t topoffs = height;
	fixed_t sideoffs = width >> 1;

	if (particle->sprite != NO_PARTICLE)
	{
		patch_t* patch = W_CachePatch(particle->sprite);
		height = patch->height() << FRACBITS;
		width = patch->width() << FRACBITS;
		topoffs = patch->topoffset();
		sideoffs = patch->leftoffset();
	}

	// translate the particle's position into camera space
	fixed_t tx, ty;
	if (R_RotateToViewSafe(static_cast<int64_t>(x) - viewx, static_cast<int64_t>(y) - viewy, tx, ty))
		return;

	vissprite_t* vis = R_GenerateVisSprite(sector, fakeside, x, y, z, tx, ty, height, width, topoffs, sideoffs, false);

	if (vis == NULL)
		return;

	vis->translation = translationref_t();
	vis->translucency = 65535;
	vis->statusflags = 0;
	vis->mo = NULL;
	vis->spectator = false;
	vis->mobjflags.clear();
	vis->translucency = (particle->trans + 1) << 8;

	if (particle->sprite == NO_PARTICLE)
	{
		vis->startfrac = particle->color;
		vis->patch = NO_PARTICLE;
	}
	else
	{
		vis->patch = particle->sprite;
	}

	// get light level
	if (fixedcolormap.isValid())
	{
		vis->colormap = fixedcolormap;
	}
	else
	{
		shaderef_t map;

		if (vis->heightsec == NULL || vis->FakeFlat == FAKED_Center)
			map = sector->colormap->maps;
		else
			map = vis->heightsec->colormap->maps;

		if (fixedlightlev)
		{
			vis->colormap = map.with(fixedlightlev);
		}
		else
		{
			int index = (vis->yscale*lightscalexmul)>>(LIGHTSCALESHIFT-1);
			int lightnum = (sector->lightlevel >> LIGHTSEGSHIFT) + (foggy ? 0 : extralight);

			index = std::clamp(index, 0, MAXLIGHTSCALE - 1);
			lightnum = std::clamp(lightnum, 0, LIGHTLEVELS - 1);

			vis->colormap = map.with(scalelight[lightnum][index]);
		}
	}
}

void R_DrawParticle(vissprite_t* vis)
{
	// Don't bother clipping each individual column
	const int x1 = vis->x1;
	const int x2 = vis->x2;
	const int y1 = std::max({vis->y1, mceilingclip[x1], mceilingclip[x2]});
	const int y2 = std::min({vis->y2, mfloorclip[x1] - 1, mfloorclip[x2] - 1});

	dspan.x1 = vis->x1;
	dspan.x2 = vis->x2;
	dspan.colormap = vis->colormap;
	dspan.translevel = vis->translucency;
	// vis->startfrac holds palette color index
	dspan.color = vis->startfrac;

	for (dspan.y = y1; dspan.y <= y2; dspan.y++)
		R_FillTranslucentSpan();
}
