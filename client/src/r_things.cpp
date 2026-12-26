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

#include "r_context.h"

#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>

#include "m_alloc.h"

#include "m_random.h"

#include "m_argv.h"

#include "i_system.h"
#include "w_wad.h"
#include "z_zone.h"
#include "resources/res_main.h"
#include "resources/res_texture.h"

#include "r_local.h"
#include "r_interp.h"
#include "r_voxel.h"
#include "p_local.h"

#include "c_console.h"
#include "c_dispatch.h"

#include "v_video.h"

#include "cmdlib.h"
#include "s_sound.h"

#include "m_vectors.h"
#include "r_intrin.h"

extern fixed_t FocalLengthX, FocalLengthY;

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


// [RH] particle globals
extern int				NumParticles;
extern int				ActiveParticles;
extern int				InactiveParticles;
extern particle_t		*Particles;
std::vector<uint16_t>		ParticlesInSubsec;



//
//
// GAME FUNCTIONS
//



//
// R_InitVisSprites
//
// Allocates the context's vissprite pool.
//
void R_InitVisSprites(rendercontext_t& ctx)
{
	spritecontext_t& sprite = ctx.sprite;

	sprite.maxvissprites = 128;	// [RH] This is the initial default value. It grows as needed.

	M_Free(sprite.vissprites);

	sprite.firstvissprite = sprite.vissprites =
		static_cast<vissprite_t*>(M_Malloc(sprite.maxvissprites * sizeof(vissprite_t)));
	sprite.lastvissprite = &sprite.vissprites[sprite.maxvissprites];
}

//
// R_InitVisSprites
//
void R_InitVisSprites()
{
	R_InitVisSprites(::rctx);
}

//
// R_ClearSprites
// Called at frame start.
//
void R_ClearSprites(rendercontext_t& ctx)
{
	ctx.sprite.vissprite_p = ctx.sprite.firstvissprite;

	ctx.sprite.projspritenum = -1;
	ctx.sprite.projsprdef = nullptr;
	ctx.sprite.projlerp = OInterpolation::getInstance().enabled();
}


//
// R_NewVisSprite
//
vissprite_t *R_NewVisSprite(rendercontext_t& ctx)
{
	if (ctx.sprite.vissprite_p == ctx.sprite.lastvissprite) {
		const int firstvisspritenum = ctx.sprite.firstvissprite - ctx.sprite.vissprites;
		const int prevvisspritenum = ctx.sprite.vissprite_p - ctx.sprite.vissprites;

		ctx.sprite.maxvissprites *= 2;
		ctx.sprite.vissprites = static_cast<vissprite_t*>(M_Realloc(ctx.sprite.vissprites, ctx.sprite.maxvissprites * sizeof(vissprite_t)));
		ctx.sprite.lastvissprite = &ctx.sprite.vissprites[ctx.sprite.maxvissprites];
		ctx.sprite.firstvissprite = &ctx.sprite.vissprites[firstvisspritenum];
		ctx.sprite.vissprite_p = &ctx.sprite.vissprites[prevvisspritenum];
		DPrintFmt("ctx.sprite.maxvissprites increased to {}\n", ctx.sprite.maxvissprites);
	}

	ctx.sprite.vissprite_p++;
	return ctx.sprite.vissprite_p-1;
}


//
// R_BlastSpriteColum
// Used for sprites
// Masked means: partly transparent, i.e. stored
//	in posts/runs of opaque pixels.
//

//
// R_BlastDenseColumn
//
// Draws one dense texture column whose top and bottom edges project to the
// fixed-point screen rows topscreen and bottomscreen. A row is drawn when its
// pixel center falls between the edges, and it samples the texel under that
// center, matching the nearest-row rounding of R_FillWallHeightArray.
//
void R_BlastDenseColumn(rendercontext_t& ctx, int64_t topscreen, int64_t bottomscreen,
                        void (*drawfunc)(rendercontext_t&))
{
	drawcolumn_t& dcol = ctx.draw.dcol;
	static constexpr int64_t half = FRACUNIT / 2;

	// first row whose center is at or below the top edge, and last row
	// whose center is above the bottom edge
	int64_t yl = (topscreen - half + FRACUNIT - 1) >> FRACBITS;
	int64_t yh = ((bottomscreen - half + FRACUNIT - 1) >> FRACBITS) - 1;

	yl = std::max<int64_t>({yl, ctx.sprite.mceilingclip[dcol.x], 0});
	yh = std::min<int64_t>(yh, ctx.sprite.mfloorclip[dcol.x] - 1);

	if (yl > yh)
		return;

	// sample the texel under the center of the first drawn row
	const int64_t iscale = dcol.iscale;
	int64_t texturefrac = ((((yl << FRACBITS) + half) - topscreen) * iscale) >> FRACBITS;
	texturefrac = std::max<int64_t>(texturefrac, 0);

	const int64_t maxfrac = dcol.textureheight;
	if (texturefrac >= maxfrac)
		return;

	// clamp the texture coordinates so out-of-range rows are not drawn
	const int64_t endfrac = texturefrac + ((yh - yl) * iscale);
	if (endfrac >= maxfrac)
	{
		const int64_t cnt = (endfrac - maxfrac + iscale) / iscale;
		yh -= cnt;
	}

	if (yl >= 0 and yh < viewheight and yl <= yh)
	{
		dcol.yl = static_cast<int>(yl);
		dcol.yh = static_cast<int>(yh);
		dcol.texturefrac = static_cast<fixed_t>(texturefrac);
		drawfunc(ctx);
	}
}

void R_BlastSpriteColumn(rendercontext_t& ctx, void (*drawfunc)(rendercontext_t&))
{
	const int64_t topscreen = ctx.sprite.sprtopscreen;
	const int64_t bottomscreen = topscreen + FixedMulWide(ctx.sprite.spryscale, ctx.draw.dcol.textureheight);

	R_BlastDenseColumn(ctx, topscreen, bottomscreen, drawfunc);
}


void SpriteColumnBlaster(rendercontext_t& ctx)
{
	R_BlastSpriteColumn(ctx, ctx.draw.colfunc);
}


EXTERN_CVAR(sv_showplayerpowerups)
EXTERN_CVAR(sv_allowmovebob)
EXTERN_CVAR(cl_movebob)

//
// R_DrawVisSprite
//	mfloorclip and mceilingclip should also be set.
//
void R_DrawVisSprite(rendercontext_t& ctx, vissprite_t *vis, int /*x1*/, int /*x2*/)
{
	bool fuzz_effect = false;
	bool translated = false;
	bool lucent = false;

	if (vis->yscale <= 0)
		return;

	if (vis->spectator)
		return;

	if (vis->res_id == NO_PARTICLE_SPRITE)
	{
		R_DrawParticle(ctx, vis);
		return;
	}

	// [AM] Ensure that we're not going to fall off the side of the patch.
	const int patchWidth = vis->texture->mWidth;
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

	ctx.draw.dcol.colormap = vis->colormap;

	if (vis->translation)
	{
		translated = true;
		ctx.draw.dcol.translation = vis->translation;
	}
	else if (vis->mobjflags & MF_TRANSLATION)
	{
		// [RH] MF_TRANSLATION is still available for DeHackEd patches that
		//		used it, but the prefered way to change a thing's colors
		//		is now with the palette field.
		translated = true;
		ctx.draw.dcol.translation = translationref_t(translationtables + (static_cast<ptrdiff_t>(MAXPLAYERS-1)*256) +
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
			ctx.draw.dcol.colormap = shaderef_t(&pal->maps, INVERSECOLORMAP);
		}
		else if (vis->statusflags & SF_BERSERK)
		{
			// draw a red palette on the vissprite
			// but only if the fist is out.
			if (vis->mo && vis->mo->player && vis->mo->player->readyweapon == wp_fist)
			{
				ctx.draw.dcol.translation = translationref_t(&::redtable[id][0]);
			}
		}
		else if (vis->statusflags & SF_IRONFEET)
		{
			// draw a green palette on the vissprite
			ctx.draw.dcol.translation = translationref_t(&::greentable[id][0]);
		}
	}

	if (vis->mobjflags & MF_SHADOW)
	{
		// [RH] I use MF_SHADOW to recognize fuzz effect now instead of
		//		a NULL colormap. This allow proper substition of
		//		translucency with light levels if desired. The original
		//		code used colormap == NULL to indicate shadows.
		fuzz_effect = true;
	}
	else if (vis->translucency < FRACUNIT)
	{	// [RH] draw translucent column
		lucent = true;
		ctx.draw.dcol.translevel = vis->translucency;
	}

	// [SL] Select the set of drawing functions to use
	R_ResetDrawFuncs(ctx);

	if (fuzz_effect)
		R_SetFuzzDrawFuncs(ctx);
	else if (lucent && translated)
		R_SetTranslatedLucentDrawFuncs(ctx);
	else if (lucent)
		R_SetLucentDrawFuncs(ctx);
	else if (translated)
		R_SetTranslatedDrawFuncs(ctx);


	const Texture* texture = vis->texture;
	ctx.draw.dcol.textureheight = texture->mHeight << FRACBITS;
	ctx.draw.dcol.texturedata = texture->mData;
	ctx.draw.dcol.argbtexturedata = texture->mARGBData;
	ctx.draw.dcol.masktexturedata = texture->mMask;

	ctx.draw.dcol.masked = true;
	ctx.draw.dcol.iscale = R_ScaleToIScale(vis->yscale);
	ctx.draw.dcol.texturemid = vis->texturemid;
	ctx.sprite.spryscale = vis->yscale;
	ctx.sprite.sprtopscreen = centeryfrac - FixedMulWide(ctx.draw.dcol.texturemid, ctx.sprite.spryscale);

	// [SL] set up the array that indicates which patch column to use for each screen column
	fixed_t colfrac = vis->startfrac;
	for (int x = vis->x1; x <= vis->x2; x++)
	{
		ctx.sprite.spriteposts[x] = texture->getColumn(colfrac >> FRACBITS);
		colfrac += vis->xiscale;
	}

	R_RenderColumnRange(ctx, vis->x1, vis->x2, negonearray, viewheightarray, ctx.sprite.spriteposts.data(), SpriteColumnBlaster, false, 0);

	R_ResetDrawFuncs(ctx);
}


namespace {

//
// R_GenerateVisSprite
//
// Helper function that creates a vissprite_t and projects the given world
// coordinates onto the screen. Returns NULL if the projection is completely
// clipped off the screen -- unless keepoffscreen, for a thing that may be drawn
// as a voxel, whose model can reach the screen when the flat sprite does not.
// Then onscreen says whether the flat sprite does.
//
vissprite_t* R_GenerateVisSprite(rendercontext_t& ctx, const sector_t* sector, int fakeside,
		fixed_t x, fixed_t y, fixed_t z, fixed_t tx, fixed_t ty,
		fixed_t height, fixed_t width,
		fixed_t topoffs, fixed_t sideoffs, bool flip,
		bool keepoffscreen = false, bool* onscreen = nullptr)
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
	bool visible = R_ClipLineToFrustum(&t1, &t2, NEARCLIP, lclip, rclip);
	if (not visible and not keepoffscreen)
		return NULL;

	// calculate how much of the sprite was clipped from the left side
	if (visible)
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
	{
		visible = false;
		if (not keepoffscreen)
			return nullptr;
	}

	fixed_t yscale = FixedDiv(FocalLengthY, ty);

	// Entirely above the top of the screen or below the bottom?
	const int64_t topscreen = centeryfrac - FixedMulWide(gzt - viewz, yscale);
	const int64_t bottomscreen = topscreen + FixedMulWide(height, yscale);
	int y1 = static_cast<int>(
	    std::clamp<int64_t>((topscreen + (FRACUNIT / 2) - 1) >> FRACBITS, -1, viewheight));
	int y2 = static_cast<int>(
	    std::clamp<int64_t>(((bottomscreen + (FRACUNIT / 2) - 1) >> FRACBITS) - 1, -1, viewheight));
	if (!R_CheckProjectionY(y1, y2))
	{
		visible = false;
		if (not keepoffscreen)
			return nullptr;
	}

	if (onscreen)
		*onscreen = visible;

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
	vissprite_t *vis = R_NewVisSprite(ctx);

	// killough 3/27/98: save sector for special clipping later
	vis->heightsec = heightsec;

	vis->xscale = FixedDiv(FocalLengthX, ty);
	vis->yscale = FixedDiv(FocalLengthY, ty);
	vis->xiscale = FixedDiv(ty, FocalLengthX);
	vis->startfrac = clipped_offset;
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
	vis->spectator = false;
	vis->res_id = ResourceId::INVALID_ID;
	vis->texture = nullptr;
	vis->colormap = ctx.draw.basecolormap;
	vis->voxel = nullptr;

	if (flip)
	{
		vis->startfrac = width - 1 - vis->startfrac;
		vis->xiscale *= -1;
	}

	return vis;
}

} // namespace

void R_DrawHitBox(const rendercontext_t& ctx, const AActor* thing)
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

	// NOLINTBEGIN(readability-magic-numbers) - the corners of the box
	// draw bottom square
	R_DrawLine(ctx, &vertices[0], &vertices[1], color);
	R_DrawLine(ctx, &vertices[0], &vertices[2], color);
	R_DrawLine(ctx, &vertices[2], &vertices[3], color);
	R_DrawLine(ctx, &vertices[1], &vertices[3], color);

	// draw top square
	R_DrawLine(ctx, &vertices[4], &vertices[5], color);
	R_DrawLine(ctx, &vertices[4], &vertices[6], color);
	R_DrawLine(ctx, &vertices[6], &vertices[7], color);
	R_DrawLine(ctx, &vertices[5], &vertices[7], color);

	// connect the top and bottom squares
	R_DrawLine(ctx, &vertices[0], &vertices[4], color);
	R_DrawLine(ctx, &vertices[1], &vertices[5], color);
	R_DrawLine(ctx, &vertices[2], &vertices[6], color);
	R_DrawLine(ctx, &vertices[3], &vertices[7], color);
	// NOLINTEND(readability-magic-numbers)
}



//
// R_ProjectSprite
// Generates a vissprite for a thing if it might be visible.
//
void R_ProjectSprite(rendercontext_t& ctx, AActor *thing, int fakeside)
{
	if (not thing or not thing->subsector or not thing->subsector->sector)
		return;

	if (thing->flags2 & MF2_DONTDRAW || thing->translucency == 0 ||
		(thing->player && thing->player->spectator))
		return;

	// [SL] interpolate the position of thing
	// except if paused and using freecam
	fixed_t thingx, thingy, thingz;

	if (ctx.sprite.projlerp and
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
	if (thing->sprite != ctx.sprite.projspritenum or ctx.sprite.projsprdef == nullptr)
	{
		auto it = sprites.find(thing->sprite);

#ifdef RANGECHECK
		if (it == sprites.end())
		{
			DPrintFmt("R_ProjectSprite: thing ({}: {}): invalid sprite number {}\n on ", thing->type, thing->info->name, thing->sprite);
			return;
		}
#endif

		ctx.sprite.projsprdef = &it->second;
		ctx.sprite.projspritenum = thing->sprite;
	}

	const spritedef_t* sprdef = ctx.sprite.projsprdef;

#ifdef RANGECHECK
	if ((thing->frame & FF_FRAMEMASK) >= sprdef->numframes)
	{
		DPrintFmt("R_ProjectSprite: thing ({}: {}): invalid sprite frame {} : {}\n ", thing->type, thing->info->name, thing->sprite, thing->frame);
		return;
	}
#endif

	const spriteframe_t* sprframe = &sprdef->spriteframes[thing->frame & FF_FRAMEMASK];

	unsigned int rot = 0;
	// choose a different rotation based on player view (if supported by the sprite)
	if (sprframe->rotate)
	{
		const angle_t ang = R_PointToAngle(thingx, thingy);

		// 16-angle sprite rotations: the top four bits of the angle pick one.
		constexpr int ROTATION_SHIFT = 28;
		// The same offset as vanilla's 8 rotations.
		const angle_t bias = static_cast<angle_t>(ANG45 / 2) * 9;
		if (sprframe->resource[0] == sprframe->resource[1])
		{
			rot = (ang - thing->angle + bias) >> ROTATION_SHIFT;
		}
		else
		{
			rot = (ang - thing->angle + bias - static_cast<angle_t>(ANG180 / 16)) >>
			      ROTATION_SHIFT;
		}
	}

	const ResourceId res_id = sprframe->resource[rot];

	if (res_id == ResourceId::INVALID_ID)
	{
		char frame = (thing->frame & FF_FRAMEMASK) + 'A';
		I_Error("Frame {} for sprite {} could not be found.", frame, sprnames[thing->sprite]);
	}

	if (sprframe->width[rot] == SPRITE_NEEDS_INFO)
	{
		R_CacheSprite(sprdef);	// [RH] speeds up game startup time
	}

	const Texture* texture = Res_CacheTexture(res_id);

	const bool flip = sprframe->flip[rot];
	const sector_t* sector = thing->subsector->sector;
	const fixed_t topoffs = texture->mOffsetY << FRACBITS;
	const fixed_t sideoffs = texture->mOffsetX << FRACBITS;
	const fixed_t height = texture->mHeight << FRACBITS;
	const fixed_t width = texture->mWidth << FRACBITS;

	const int frame = thing->frame & FF_FRAMEMASK;
	const bool hasvoxel = VX_HasVoxel(thing, frame);
	bool onscreen = true;
	vissprite_t* vis = R_GenerateVisSprite(ctx, sector, fakeside, thingx, thingy, thingz, camx, camy,
	                                       height, width, topoffs, sideoffs, flip, hasvoxel, &onscreen);

	if (vis == NULL)
		return;

	vis->mobjflags = thing->flags;
	vis->statusflags = thing->statusflags;
	vis->spectator = (thing->oflags & MFO_SPECTATOR).to_bool();
	vis->translation = thing->translation;		// [RH] thing translation table
	vis->translucency = thing->translucency;
	vis->res_id = res_id;
	vis->texture = texture;
	vis->mo = thing;
	if (not VX_ProjectVoxel(ctx, thing, frame, vis) and not onscreen)
	{
		// neither the voxel nor the flat sprite reaches the screen, so give the
		// vissprite back
		ctx.sprite.vissprite_p--;
		return;
	}

	// get light level
	if (fixedlightlev)
	{
		vis->colormap = ctx.draw.basecolormap.with(fixedlightlev);
	}
	else if (fixedcolormap.isValid())
	{
		// fixed map
		vis->colormap = fixedcolormap;
	}
	else if (not ctx.bsp.foggy and (thing->frame & FF_FULLBRIGHT))
	{
		// full bright
		vis->colormap = ctx.draw.basecolormap;	// [RH] Use basecolormap
	}
	else if (not ctx.bsp.foggy and thing->oflags & MFO_FULLBRIGHT)
	{
		// full bright
		vis->colormap = ctx.draw.basecolormap;
	}
	else
	{
		// diminished light
		int index = (vis->yscale*lightscalexmul)>>LIGHTSCALESHIFT;	// [RH]
		index = std::clamp(index, 0, MAXLIGHTSCALE - 1);

		vis->colormap = ctx.draw.basecolormap.with(ctx.sprite.spritelights[index]);	// [RH] Use basecolormap
	}

	if (r_drawnetcredibility)
	{
		particle_t particle;
		particle.x = vis->gx;
		particle.y = vis->gy;
		particle.z = vis->gzt;

		particle.size   = 16;
		particle.sprite = NO_PARTICLE_SPRITE;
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

		R_ProjectParticle(ctx, &particle, sector, fakeside);
	}
}

namespace {

//
// Sector sprite claims
//
// Each slice traverses the world on its own, so several can reach the same
// sector. Its sprites have to be projected exactly once per view -- the masked
// pass then has every slice draw the union of all slices' sprites, clamped to
// its own columns -- so the first slice to reach a sector claims it.
//
// A claim is the current stamp: bumping the stamp releases every claim at once.
// This replaces the sector_t::validcount guard, which would have had the
// renderer writing level data from several threads.
//
// Particles are listed by subsector rather than sector, so they are claimed
// by subsector, with the same stamp.
//
std::vector<std::atomic<uint32_t>> sectorclaims;
size_t sectorclaimcount;
std::vector<std::atomic<uint32_t>> subsectorclaims;
size_t subsectorclaimcount;
uint32_t sectorclaimstamp;

void R_GrowClaims(std::vector<std::atomic<uint32_t>>& claims, size_t& count, size_t want)
{
	if (count >= want)
		return;

	count = want;
	claims = std::vector<std::atomic<uint32_t>>(count);
	for (size_t i = 0; i < count; i++)
		claims[i].store(0, std::memory_order_relaxed);
}

} // namespace

void R_BeginSpriteClaims()
{
	R_GrowClaims(sectorclaims, sectorclaimcount, static_cast<size_t>(numsectors));
	R_GrowClaims(subsectorclaims, subsectorclaimcount, static_cast<size_t>(numsubsectors));

	// on wrapping, clear every claim so no stale one can match
	if (++sectorclaimstamp == 0)
	{
		for (size_t i = 0; i < sectorclaimcount; i++)
			sectorclaims[i].store(0, std::memory_order_relaxed);
		for (size_t i = 0; i < subsectorclaimcount; i++)
			subsectorclaims[i].store(0, std::memory_order_relaxed);
		sectorclaimstamp = 1;
	}
}

namespace {

bool R_Claim(std::atomic<uint32_t>& claim)
{
	uint32_t seen = claim.load(std::memory_order_relaxed);
	if (seen == sectorclaimstamp)
		return false;

	// only one slice wins the exchange
	return claim.compare_exchange_strong(seen, sectorclaimstamp, std::memory_order_relaxed);
}

bool R_ClaimSectorSprites(const sector_t* sec)
{
	return R_Claim(sectorclaims[sec - sectors]);
}

} // namespace

//
// R_AddParticles
//
// Projects the particles in subsector num, once per view like R_AddSprites.
//
void R_AddParticles(rendercontext_t& ctx, int num, int fakeside)
{
	if (ParticlesInSubsec[num] == NO_PARTICLE)
		return;

	if (not R_Claim(subsectorclaims[num]))
		return;

	for (uint16_t i = ParticlesInSubsec[num]; i != NO_PARTICLE; i = Particles[i].nextinsubsector)
		R_ProjectParticle(ctx, Particles + i, subsectors[num].sector, fakeside);
}

//
// R_AddSprites
// During BSP traversal, this adds sprites by sector.
//
// killough 9/18/98: add lightlevel as parameter, fixing underwater lighting
//
void R_AddSprites (rendercontext_t& ctx, const sector_t *sec, int lightlevel, int fakeside)
{
	// BSP is traversed by subsector.
	// A sector might have been split into several
	// subsectors during BSP building -- and with slices, reached by several
	// of them.
	// Only the first to get here projects its sprites.
	if (not R_ClaimSectorSprites(sec))
		return;

	const int lightnum = (lightlevel >> LIGHTSEGSHIFT) + (ctx.bsp.foggy ? 0 : extralight);

	if (lightnum < 0)
		ctx.sprite.spritelights = scalelight[0];
	else if (lightnum >= LIGHTLEVELS)
		ctx.sprite.spritelights = scalelight[LIGHTLEVELS-1];
	else
		ctx.sprite.spritelights = scalelight[lightnum];

	// Handle all things in sector.
	for (AActor* thing = sec->thinglist; thing; thing = thing->snext)
	{
		// start pulling the next actor into cache while this one projects
		if (AActor* next = thing->snext)
		{
			R_PREFETCH(reinterpret_cast<const char*>(next));
			R_PREFETCH(reinterpret_cast<const char*>(next) + 64);
		}

		R_ProjectSprite (ctx, thing, fakeside);
	}
}


//
// R_DrawPSprite
//
void R_DrawPSprite(rendercontext_t& ctx, const pspdef_t& psp, ActorFlags1 flags)
{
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
	if ((st->frame & FF_FRAMEMASK) >= sprdef->numframes) {
		DPrintFmt("R_DrawPSprite: invalid sprite frame {} : {}\n", st->sprite, st->frame);
		return;
	}
#endif
	const spriteframe_t* sprframe = &sprdef->spriteframes[st->frame & FF_FRAMEMASK];
	const ResourceId res_id = sprframe->resource[0];
	const Texture* texture = Res_CacheTexture(res_id);
	const bool flip = sprframe->flip[0];

	const fixed_t topoffs = texture->mOffsetY << FRACBITS;
	const fixed_t sideoffs = texture->mOffsetX << FRACBITS;
	const fixed_t width = texture->mWidth << FRACBITS;

	// calculate the positional offset due to weapon bobbing
	const fixed_t sx = ctx.sprite.bobx;
	const fixed_t sy = ctx.sprite.boby;

	// calculate edges of the shape
	fixed_t tx = sx - ((VIRTUAL_WIDTH / 2) << FRACBITS) - sideoffs;
	const int x1 = (centerxfrac + FixedMul(tx, pspritexscale)) >> FRACBITS;

	if (x1 > viewwidth)		// off the right side
		return;

	tx += width;
	const int x2 = ((centerxfrac + FixedMul(tx, pspritexscale)) >> FRACBITS) - 1;

	if (x2 < 0)		// off the left side
		return;

	// store information in a vissprite
	vissprite_t vis;
	vis.res_id = res_id;
	vis.texture = texture;
	vis.mobjflags = flags;
	vis.statusflags = camera->player and camera->player->mo ? camera->player->mo->statusflags : 0;

	// [RH] +0x6000 helps it meet the screen bottom
	//		at higher resolutions while still being in
	//		the right spot at 320x200.
	// denis - bump to 0x9000
	static constexpr fixed_t WEAPONTWEAK = 0x9000;

	vis.texturemid = (BASEYCENTER << FRACBITS) + (FRACUNIT / 2) - (sy + WEAPONTWEAK - topoffs);
	vis.x1 = x1 < 0 ? 0 : x1;
	vis.x2 = x2 >= viewwidth ? viewwidth-1 : x2;
	vis.xscale = pspritexscale;
	vis.yscale = pspriteyscale;
	vis.xiscale = pspritexiscale;
	vis.startfrac = 0;
	vis.translation = translationref_t();		// [RH] Use default colors
	vis.translucency = r_drawplayersprites * FRACUNIT;
	vis.mo = nullptr;
	vis.spectator = false;

	if (flip)
	{
		vis.startfrac = width - 1;
		vis.xiscale *= -1;
	}

	if (vis.x1 > x1)
		vis.startfrac += vis.xiscale * (vis.x1-x1);

	if (fixedlightlev)
	{
		vis.colormap = ctx.draw.basecolormap.with(fixedlightlev);
	}
	else if (fixedcolormap.isValid())
	{
		// fixed color
		vis.colormap = fixedcolormap;
	}
	else if (st->frame & FF_FULLBRIGHT)
	{
		// full bright
		vis.colormap = ctx.draw.basecolormap;	// [RH] use basecolormap
	}
	else
	{
		// local light
		vis.colormap = ctx.draw.basecolormap.with(ctx.sprite.spritelights[MAXLIGHTSCALE-1]);	// [RH] add basecolormap
	}
	if (vis.statusflags & SF_INVIS)
	{
		// shadow draw
		vis.mobjflags = MF_SHADOW;
	}

	if (r_softinvulneffect)
	{
		if (vis.statusflags & SF_INVULN)
		{
			// draw invuln palette on vissprite only
			// and don't include sector colored lighting because it creates strange colors.
			const palette_t* pal = V_GetDefaultPalette();
			vis.colormap = shaderef_t(&pal->maps, INVERSECOLORMAP);
		}
	}

	// Don't display the weapon sprite if using spectating without spynext
	if (consoleplayer().spectator and cmdstate.IsSelf())
		return;

	R_DrawVisSprite(ctx, &vis, vis.x1, vis.x2);
}

EXTERN_CVAR(r_thingsectorlight)

//
// R_DrawPlayerSprites
//
void R_DrawPlayerSprites(rendercontext_t& ctx)
{
	static sector_t tempsec;
	int			floorlight, ceilinglight;

	if(!camera || !camera->subsector)
		return;

	if (!r_drawplayersprites ||
		!camera->player ||
		(consoleplayer().cheats & CF_CHASECAM))
		return;

	const sector_t* sec = R_FakeFlat(ctx, viewsector, &tempsec, &floorlight,
	                                 &ceilinglight, false);

	// Set foggy flag
	ctx.bsp.foggy = R_SectorIsFoggy(sec);

	// [RH] set basecolormap
	ctx.draw.basecolormap = sec->colormap->maps;

	// get light level
	const int lightnum = ((r_thingsectorlight ? (floorlight + ceilinglight) / 2 : sec->lightlevel) >> LIGHTSEGSHIFT)
	               + (ctx.bsp.foggy ? 0 : extralight);

	if (lightnum < 0)
		ctx.sprite.spritelights = scalelight[0];
	else if (lightnum >= LIGHTLEVELS)
		ctx.sprite.spritelights = scalelight[LIGHTLEVELS-1];
	else
		ctx.sprite.spritelights = scalelight[lightnum];

	// clip to screen bounds
	ctx.sprite.mfloorclip = viewheightarray;
	ctx.sprite.mceilingclip = negonearray;

	{
		const int centerhack = centery;
		const fixed_t centerfrachack = centeryfrac;

		centery = (viewheight >> 1) + 1;	// Ch0wW : Fix for the weapon sprite's offset.
		centeryfrac = centery << FRACBITS;

		// add all active psprites
		for (const auto& psp : camera->player->psprites)
		{
			if (psp.statenum != S_NULL)
				R_DrawPSprite(ctx, psp, ActorFlags1::none_set());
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

namespace {
thread_local std::vector<vissprite_t*> spritesorter;
} // namespace

void R_SortVisSprites(const rendercontext_t& ctx, std::span<rendercontext_t* const> gather)
{
	spritesorter.clear();

	const auto gatherpool = [](const rendercontext_t& from)
	{
		for (vissprite_t* spr = from.sprite.firstvissprite; spr < from.sprite.vissprite_p; spr++)
			spritesorter.push_back(spr);
	};

	// A sprite overhanging into a slice that never reached its sector still
	// has to draw there, so a view's pass takes every rendering slice's sprites.
	if (not gather.empty())
	{
		for (const rendercontext_t* from : gather)
			gatherpool(*from);
	}
	else
	{
		gatherpool(ctx);
	}

	if (spritesorter.empty())
		return;

	// Exact ties fall back to identity, so the order cannot depend on which
	// slice happened to project a sprite -- with threads that varies by timing,
	// and two sprites at one spot would trade places frame to frame.
	const auto comparator = [](const vissprite_t* v1, const vissprite_t* v2) -> bool
	{
		if (v1->depth != v2->depth)
			return v1->depth < v2->depth;
		if (v1->gzt != v2->gzt)
			return v1->gzt > v2->gzt;
		if (v1->mo != v2->mo)
			return std::less<>()(v1->mo, v2->mo);
		if (v1->x1 != v2->x1)
			return v1->x1 < v2->x1;
		return v1->startfrac < v2->startfrac;
	};

	std::sort(spritesorter.begin(), spritesorter.end(), comparator);
}


// ----------------------------------------------------------------------------
//
// Sprite occlusion statistics
//
// ----------------------------------------------------------------------------

namespace
{

struct SpriteClipStats
{
	uint64_t	frames;
	uint64_t	drawsegs;   // summed over frames
	uint64_t	clipsegs;   // ... of those, the ones that can clip a sprite
	uint64_t	sprites;    // summed over frames
	uint64_t	scanned;    // clipseg entries visited by R_DrawSprite
	uint64_t	overlapped; // ... that overlap the sprite's columns
	uint32_t	peak_drawsegs;
	uint32_t	peak_clipsegs;
	uint32_t	peak_sprites;
};

// per thread: the stats command reports the main thread's slice
thread_local SpriteClipStats spriteclip_stats;


//
// clipextent_t
//
// A drawseg's screen extent, held apart from drawseg_t so R_DrawSprite's
// reject test streams 4 bytes per candidate instead of pulling a 72-byte
// drawseg through the cache to read two of its fields.
//
struct clipextent_t
{
	int16_t  x1;
	int16_t  x2;
};

static_assert(MAXWIDTH <= 32767, "clipextent_t holds screen columns in int16_t");

thread_local std::vector<clipextent_t> clipseg_extents;
thread_local std::vector<drawseg_t*>   clipseg_drawsegs;


//
// R_BuildClipSegs
//
// Collects the drawsegs that can clip a sprite, newest first so the scan
// visits them in the same order a backwards walk of the drawseg array would.
//
void R_BuildClipSegs(const rendercontext_t& ctx)
{
	clipseg_extents.clear();
	clipseg_drawsegs.clear();

	const auto count = static_cast<size_t>(ctx.bsp.ds_p - ctx.bsp.firstdrawseg);
	clipseg_extents.reserve(count);
	clipseg_drawsegs.reserve(count);

	for (drawseg_t* ds = ctx.bsp.ds_p ; ds-- > ctx.bsp.firstdrawseg ; )
	{
		// a drawseg with no silhouette and no masked midtexture can neither
		// clip a sprite nor be drawn by one
		if (not (ds->silhouette & SIL_BOTH) and not ds->midposts)
			continue;

		const clipextent_t extent = { .x1 = static_cast<int16_t>(ds->x1), .x2 = static_cast<int16_t>(ds->x2) };
		clipseg_extents.push_back(extent);
		clipseg_drawsegs.push_back(ds);
	}
}

} // namespace


//
// R_DrawSprite
//
void R_DrawSprite (rendercontext_t& ctx, const vissprite_t *shared)
{
	static int			cliptop[MAXWIDTH];
	static int			clipbot[MAXWIDTH];

	int topclip = 0;
	int botclip = viewheight;

	// Every slice draws every sprite, and each clamps it differently, so the
	// clamp works on a private copy -- the sprite may sit in another slice's
	// pool.
	vissprite_t local = *shared;
	vissprite_t* const spr = &local;

	// Clip sprites against the slice boundaries, since the drawsegs
	// to clip against it don't exist in this context.
	if (spr->x1 < ctx.slice_start)
	{
		if (spr->res_id != NO_PARTICLE_SPRITE)
			spr->startfrac += spr->xiscale * (ctx.slice_start - spr->x1);
		spr->x1 = ctx.slice_start;
	}
	spr->x2 = std::min(spr->x2, ctx.slice_stop);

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
	//
	// The scan walks the clipseg extents rather than the drawsegs themselves -
	// the vast majority of candidates are rejected on their screen extent
	// alone, and only the survivors are worth a drawseg's worth of cache.

	const size_t clipsegcount = clipseg_extents.size();
	const clipextent_t* const extents = clipseg_extents.data();
	drawseg_t* const* const clipdrawsegs = clipseg_drawsegs.data();

	const int sprx1 = spr->x1;
	const int sprx2 = spr->x2;

	spriteclip_stats.scanned += clipsegcount;

	for (size_t seg = 0; seg < clipsegcount; seg++)
	{
		// determine if the drawseg obscures the sprite
		if (extents[seg].x1 > sprx2 or extents[seg].x2 < sprx1)
			continue; // does not cover sprite

		spriteclip_stats.overlapped++;

		drawseg_t* const ds = clipdrawsegs[seg];

		const int r1 = std::max<int>(ds->x1, spr->x1);
		const int r2 = std::min<int>(ds->x2, spr->x2);

		const fixed_t segscale1 = std::max<fixed_t>(ds->sortscale1, ds->sortscale2);
		const fixed_t segscale2 = std::min<fixed_t>(ds->sortscale1, ds->sortscale2);

		// check if the seg is in front of the sprite
		if (!(!ds->curline) && (segscale1 < spr->yscale ||
			(segscale2 < spr->yscale && !R_PointOnSegSide(spr->gx, spr->gy, ds->curline))))
		{
			// masked mid texture?
			if (ds->midposts)
				R_RenderMaskedSegRange(ctx, ds, r1, r2);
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
	ctx.sprite.mfloorclip = clipbot;
	ctx.sprite.mceilingclip = cliptop;
	if (spr->voxel != nullptr)
		VX_DrawVoxel(ctx, spr);
	else
		R_DrawVisSprite (ctx, spr, spr->x1, spr->x2);

	#if 0
	EXTERN_CVAR (r_drawhitboxes)
	if (r_drawhitboxes && spr->mo)
		R_DrawHitBox(ctx, spr->mo);
	#endif
}


//
// R_DrawMasked
//
void R_DrawMasked (rendercontext_t& ctx, std::span<rendercontext_t* const> gather)
{
	drawseg_t		 *ds;

	R_SortVisSprites (ctx, gather);
	R_BuildClipSegs(ctx);

	{
		const auto segcount = static_cast<uint32_t>(ctx.bsp.ds_p - ctx.bsp.firstdrawseg);
		const auto clipcount = static_cast<uint32_t>(clipseg_extents.size());
		const auto sprcount = static_cast<uint32_t>(spritesorter.size());

		spriteclip_stats.frames++;
		spriteclip_stats.drawsegs += segcount;
		spriteclip_stats.clipsegs += clipcount;
		spriteclip_stats.sprites += sprcount;
		spriteclip_stats.peak_drawsegs = std::max(spriteclip_stats.peak_drawsegs, segcount);
		spriteclip_stats.peak_clipsegs = std::max(spriteclip_stats.peak_clipsegs, clipcount);
		spriteclip_stats.peak_sprites = std::max(spriteclip_stats.peak_sprites, sprcount);
	}

	for (auto& vis : std::views::reverse(spritesorter))
	{
		R_DrawSprite(ctx, vis);
	}

	// render any remaining masked mid textures

	// Modified by Lee Killough:
	// (pointer check was originally nonportable
	// and buggy, by going past LEFT end of array):

	//		for (ds=ds_p-1 ; ds >= drawsegs ; ds--)    old buggy code

	for (ds=ctx.bsp.ds_p ; ds-- > ctx.bsp.firstdrawseg ; )	// new -- killough
		if (ds->midposts)
			R_RenderMaskedSegRange(ctx, ds, ds->x1, ds->x2);
}


//
// drawsegstats
//
// Reports the sprite clip scan's cost since the last call, then resets.
//
BEGIN_COMMAND(drawsegstats)
{
	const SpriteClipStats& s = spriteclip_stats;

	if (s.frames == 0)
	{
		PrintFmt(PRINT_HIGH, "drawsegstats: nothing rendered since the last reset\n");
		return;
	}

	const auto frames = static_cast<double>(s.frames);
	const double scanned = static_cast<double>(s.scanned) / frames;
	const double overlap = s.scanned ?
	    100.0 * static_cast<double>(s.overlapped) / static_cast<double>(s.scanned) : 0.0;

	PrintFmt(PRINT_HIGH, "drawsegstats over {} frames:\n", s.frames);
	PrintFmt(PRINT_HIGH, "  ctx.bsp.drawsegs/frame   avg {:.0f}   peak {}\n",
	    static_cast<double>(s.drawsegs) / frames, s.peak_drawsegs);
	PrintFmt(PRINT_HIGH, "  clipsegs/frame   avg {:.0f}   peak {}\n",
	    static_cast<double>(s.clipsegs) / frames, s.peak_clipsegs);
	PrintFmt(PRINT_HIGH, "  sprites/frame    avg {:.0f}   peak {}\n",
	    static_cast<double>(s.sprites) / frames, s.peak_sprites);
	PrintFmt(PRINT_HIGH, "  clip scan        avg {:.0f} entries/frame, {:.1f}% overlap a sprite\n",
	    scanned, overlap);
	constexpr double BYTES_PER_MB = 1024.0 * 1024.0;
	PrintFmt(PRINT_HIGH, "  scan traffic     {:.2f} MB/frame at {} bytes per entry\n",
	    scanned * static_cast<double>(sizeof(clipextent_t)) / BYTES_PER_MB,
	    static_cast<uint32_t>(sizeof(clipextent_t)));

	spriteclip_stats = SpriteClipStats();
}
END_COMMAND(drawsegstats)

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

	Particles = new particle_t[NumParticles];
	R_ClearParticles ();
}

void R_ClearParticles (void)
{
	int i;

	std::fill_n(Particles, NumParticles, particle_t{});
	ActiveParticles = NO_PARTICLE;
	InactiveParticles = 0;
	for (i = 0; i < NumParticles-1; i++)
		Particles[i].next = i + 1;

	Particles[i].next = NO_PARTICLE;
}

void R_FindParticleSubsectors ()
{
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

void R_ProjectParticle (rendercontext_t& ctx, const particle_t *particle, const sector_t *sector, int fakeside)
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

	if (particle->sprite != NO_PARTICLE_SPRITE)
	{
		const Texture* tex = Res_CacheTexture(particle->sprite);
		height = tex->mHeight << FRACBITS;
		width = tex->mWidth << FRACBITS;
		topoffs = tex->mOffsetY << FRACBITS;
		sideoffs = tex->mOffsetX << FRACBITS;
	}

	// translate the particle's position into camera space
	fixed_t tx, ty;
	if (R_RotateToViewSafe(static_cast<int64_t>(x) - viewx, static_cast<int64_t>(y) - viewy, tx, ty))
		return;

	vissprite_t* vis = R_GenerateVisSprite(ctx, sector, fakeside, x, y, z, tx, ty, height, width, topoffs, sideoffs, false);

	if (vis == NULL)
		return;

	vis->translation = translationref_t();
	vis->statusflags = 0;
	vis->mo = NULL;
	vis->spectator = false;
	vis->mobjflags.clear();
	vis->translucency = (particle->trans + 1) << 8;

	if (particle->sprite == NO_PARTICLE_SPRITE)
	{
		vis->startfrac = particle->color;
		vis->res_id = NO_PARTICLE_SPRITE;
		vis->texture = nullptr;
		vis->translucency = FRACUNIT - 1;
	}
	else
	{
		vis->res_id = particle->sprite;
		vis->texture = Res_CacheTexture(vis->res_id);
		vis->startfrac = 0;
		vis->translucency = (particle->trans + 1) << 8;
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
			int lightnum = (sector->lightlevel >> LIGHTSEGSHIFT) + (ctx.bsp.foggy ? 0 : extralight);

			index = std::clamp(index, 0, MAXLIGHTSCALE - 1);
			lightnum = std::clamp(lightnum, 0, LIGHTLEVELS - 1);

			vis->colormap = map.with(scalelight[lightnum][index]);
		}
	}
}

void R_DrawParticle(rendercontext_t& ctx, const vissprite_t* vis)
{
	// Don't bother clipping each individual column
	const int x1 = vis->x1;
	const int x2 = vis->x2;
	const int y1 = std::max({vis->y1, ctx.sprite.mceilingclip[x1], ctx.sprite.mceilingclip[x2]});
	const int y2 = std::min({vis->y2, ctx.sprite.mfloorclip[x1] - 1, ctx.sprite.mfloorclip[x2] - 1});

	ctx.draw.dspan.x1 = vis->x1;
	ctx.draw.dspan.x2 = vis->x2;
	ctx.draw.dspan.colormap = vis->colormap;
	ctx.draw.dspan.translevel = vis->translucency;
	// vis->startfrac holds palette color index
	ctx.draw.dspan.color = vis->startfrac;

	for (ctx.draw.dspan.y = y1; ctx.draw.dspan.y <= y2; ctx.draw.dspan.y++)
		R_FillTranslucentSpan(ctx);
}
