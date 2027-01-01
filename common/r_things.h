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
//	Rendering of moving objects, sprites.
//
//-----------------------------------------------------------------------------


#pragma once

#include "r_sprites.h"

#include <span>

inline constexpr uint16_t NO_PARTICLE = 0xffff;

inline constexpr ResourceId NO_PARTICLE_SPRITE(NO_PARTICLE);

// [RH] Particle details
// Expanded to be able to use patches/textures for particle effects
// A value-initialized particle_t{} is a cleared particle with no sprite.
struct particle_t {
	fixed_t	x,y,z;
	fixed_t velx,vely,velz;
	fixed_t accx,accy,accz;
	ResourceId	sprite = NO_PARTICLE_SPRITE; // new
	byte	ttl;
	byte	trans;
	byte	size;
	byte	fade;
	int		color;
	uint16_t next;
	uint16_t nextinsubsector;
};

extern int	NumParticles;
extern int	ActiveParticles;
extern int	InactiveParticles;
extern particle_t *Particles;
extern std::vector<uint16_t> ParticlesInSubsec;

inline particle_t *NewParticle()
{
	particle_t *result = nullptr;
	if (clientside && InactiveParticles != NO_PARTICLE) {
		result = Particles + InactiveParticles;
		InactiveParticles = result->next;
		result->next = ActiveParticles;
		ActiveParticles = result - Particles;
	}
	return result;
}
struct rendercontext_t;

void R_InitParticles ();
void R_ClearParticles ();
void R_DrawParticle(rendercontext_t& ctx, const vissprite_t*);
void R_BlastDenseColumn(rendercontext_t& ctx, int64_t topscreen, int64_t bottomscreen,
                        void (*drawfunc)(rendercontext_t&));
void R_ProjectParticle (rendercontext_t& ctx, const particle_t *, const sector_t* sector, int fakeside);
void R_FindParticleSubsectors();

extern fixed_t		pspritexscale;
extern fixed_t		pspriteyscale;
extern fixed_t		pspritexiscale;

extern vissprite_t* closestNonCredibleVisSprite;

void R_BeginSpriteClaims();

void R_DrawPlayerSprites(rendercontext_t& ctx);
void R_SortVisSprites(const rendercontext_t& ctx, std::span<rendercontext_t* const> gather = {});
void R_AddSprites(rendercontext_t& ctx, const sector_t *sec, int lightlevel, int fakeside);
void R_AddParticles(rendercontext_t& ctx, int num, int fakeside);
void R_ClearSprites(rendercontext_t& ctx);
void R_DrawMasked(rendercontext_t& ctx, std::span<rendercontext_t* const> gather = {});
fixed_t P_CalculateWeaponBobX(player_t& player, float scale_amount);
fixed_t P_CalculateWeaponBobY(player_t& player, float scale_amount);
