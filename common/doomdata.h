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
//  all external data is defined here
//  most of the data is loaded into different structures at run time
//  some internal structures shared by many modules are here
//
//-----------------------------------------------------------------------------

#pragma once

#include <array>
#include "flags.h"
#include "doomtype.h"

//
// Map level types.
// The following data structures define the persistent format
// used in the lumps of the WAD files.
//

// Lump order in a map WAD: each map needs a couple of lumps
// to provide a complete scene geometry description.
enum
{
	ML_LABEL, 			// A separator, name, ExMx or MAPxx
	ML_THINGS,			// Monsters, items
	ML_LINEDEFS,		// LineDefs, from editing
	ML_SIDEDEFS,		// SideDefs, from editing
	ML_VERTEXES,		// Vertices, edited and BSP splits generated
	ML_SEGS,			// LineSegs, from LineDefs split by BSP
	ML_SSECTORS,		// SubSectors, list of LineSegs
	ML_NODES, 			// BSP nodes
	ML_SECTORS,			// Sectors, from editing
	ML_REJECT,			// LUT, sector-sector visibility
	ML_BLOCKMAP,		// LUT, motion clipping, walls/grid element
	ML_BEHAVIOR			// [RH] Hexen-style scripts. If present, THINGS
						//		and LINEDEFS are also Hexen-style.
};


// A single Vertex.
struct mapvertex_t
{
	short		x;
	short		y;
};

// A SideDef, defining the visual appearance of a wall,
// by setting textures and offsets.
struct mapsidedef_t
{
	short	textureoffset;
	short	rowoffset;
	char	toptexture[8];
	char	bottomtexture[8];
	char	midtexture[8];
	short	sector;	// Front sector, towards viewer.
};

// A LineDef, as used for editing, and as input to the BSP builder.
struct maplinedef_t
{
	unsigned short	v1;
	unsigned short	v2;
	short	flags;
	short	special;
	short	tag;
	// sidenum[1] will be -1 if one sided
	short		sidenum[2];
};

// A ZDoom style LineDef, from the Doom Wiki.
// The arguments of a Hexen-format special.
inline constexpr int NUM_SPECIAL_ARGS = 5;

struct maplinedef2_t
{
	unsigned short	v1;
	unsigned short	v2;
	short	flags;
	byte	special;
	byte	args[5];
	// sidenum[1] will be -1 if one sided
	short		sidenum[2];
};

//
// LineDef attributes.
//

#define ML_BLOCKING			0x0001	// solid, is an obstacle
#define ML_BLOCKMONSTERS	0x0002	// blocks monsters only
#define ML_TWOSIDED			0x0004	// backside will not be present at all if not two sided

// If a texture is pegged, the texture will have
// the end exposed to air held constant at the
// top or bottom of the texture (stairs or pulled
// down things) and will move with a height change
// of one of the neighbor sectors.
// Unpegged textures always have the first row of
// the texture at the top pixel of the line for both
// top and bottom textures (use next to windows).


#define ML_DONTPEGTOP		0x0008	// upper texture unpegged
#define ML_DONTPEGBOTTOM	0x0010	// lower texture unpegged
#define ML_SECRET			0x0020	// don't map as two sided: IT'S A SECRET!
#define ML_SOUNDBLOCK		0x0040	// don't let sound cross two of these
#define ML_DONTDRAW 		0x0080	// don't draw on the automap
#define ML_MAPPED			0x0100	// set if already drawn in automap

// jff 3/21/98 Set if line absorbs use by player
// allow multiple push/switch triggers to be used on one push
#define ML_PASSUSE			0x0200

// Reserved by EE
// SoM 9/02/02: 3D Middletexture flag!
#define ML_3DMIDTEX			0x0400

// haleyjd 05/02/06: Although it was believed until now that a reserved line
// flag was unnecessary, a problem with Ultimate DOOM E2M7 has disproven this
// theory. It has roughly 1000 linedefs with 0xFE00 masked into the flags, so
// making the next line flag reserved and using it to toggle off ALL extended
// flags will preserve compatibility for such maps. I have been told this map
// is one of the first ever created, so it may have something to do with that.
#define ML_RESERVED				0x0800

// [Blair] MBF21 Line flags
#define ML_BLOCKLANDMONSTERS	0x1000

#define ML_BLOCKPLAYERS			0x2000

// Hexen/ZDoom stuff

#define ML_MONSTERSCANACTIVATE	0x4000 // zdoom
#define ML_BLOCKEVERYTHING		0x8000 // zdoom

#define ML_REPEATSPECIAL		0x00010000 // special is repeatable

#define ML_SPAC_CROSS			0x00020000 // hexen activation
#define ML_SPAC_USE				0x00040000 // hexen activation
#define ML_SPAC_MCROSS			0x00080000 // hexen activation
#define ML_SPAC_IMPACT			0x00100000 // hexen activation
#define ML_SPAC_PUSH			0x00200000 // hexen activation
#define ML_SPAC_PCROSS			0x00400000 // hexen activation
#define ML_SPAC_USETHROUGH		0x00800000 // SPAC_USE, but passes it through
#define ML_SPAC_CROSSTHROUGH	0x01600000 // SPAC_CROSS, but passes it through

#define ML_SPAC_SHIFT		10
#define ML_SPAC_MASK (ML_SPAC_CROSS|ML_SPAC_USE|ML_SPAC_MCROSS|ML_SPAC_IMPACT|ML_SPAC_PUSH|ML_SPAC_PCROSS|ML_SPAC_USETHROUGH|ML_SPAC_CROSSTHROUGH)
#define GET_SPAC(flags)		((flags&ML_SPAC_MASK)>>ML_SPAC_SHIFT)

// hexen
#define HML_REPEATSPECIAL	0x0200 // special is repeatable
#define HML_SPAC_SHIFT		10
#define HML_SPAC_MASK		0x1c00
#define GET_HSPAC(flags)	((flags & HML_SPAC_MASK) >> HML_SPAC_SHIFT)

// zdoom
#define ZML_MONSTERSCANACTIVATE 0x2000 // Monsters and players can activate
#define ZML_BLOCKPLAYERS		0x4000 // Blocks players
#define ZML_BLOCKEVERYTHING		0x8000 // Blocks everything

#if defined(_MSC_VER) || defined(__GNUC__) || defined(__clang__)
#pragma pack(push, 1)
#endif

// Sector definition, from editing
struct mapsector_t
{
	short	floorheight;
	short	ceilingheight;
	char	floorpic[8];
	char	ceilingpic[8];
	short	lightlevel;
	short	special;
	short	tag;
};

// SubSector, as generated by BSP
struct mapsubsector_t
{
	uint16_t numsegs;
	uint16_t firstseg;	// index of first one, segs are stored sequentially
};

struct mapsubsector_deepbsp_t
{
    uint16_t numsegs;
    uint32_t firstseg;
};

// LineSeg, generated by splitting LineDefs
// using partition lines selected by BSP builder.
struct mapseg_t
{
	short	v1;
	short	v2;
	short	angle;
	short	linedef;
	short	side;
	short	offset;
};

struct mapseg_deepbsp_t
{
    int v1;
    int v2;
    unsigned short angle;
    unsigned short linedef;
    short side;
    unsigned short offset;
};

// BSP node structure.

struct mapnode_t
{
  // Partition line from (x,y) to x+dx,y+dy)
	short		x;
	short		y;
	short		dx;
	short		dy;

  // Bounding box for each child,
  // clip against view frustum.
	short		bbox[2][4];

  // If top bit is set, it's a subsector,
  // else it's a node of another subtree.
	unsigned short	children[2];

};

struct mapnode_deepbsp_t
{
    short x;
    short y;
    short dx;
    short dy;
    short bbox[2][4];
    int children[2];
};


// [RH] MapThing flags.

enum class mapthing2flag_t : int16_t
{
	MTF_EASY           = 0x0001, // Thing will appear on easy skill setting
	MTF_MEDIUM         = 0x0002, // Thing will appear on medium skill setting
	MTF_HARD           = 0x0004, // Thing will appear on hard skill setting
	MTF_AMBUSH         = 0x0008, // Thing is deaf

	MTF_DORMANT        = 0x0010, // Thing is dormant (use Thing_Activate)
	MTF_FIGHTER        = 0x0020,
	MTF_CLERIC         = 0x0040,
	MTF_MAGE           = 0x0080,
	MTF_SINGLE         = 0x0100, // Thing appears in single-player games
	MTF_COOPERATIVE    = 0x0200, // Thing appears in cooperative games
	MTF_DEATHMATCH     = 0x0400, // Thing appears in deathmatch games

	MTF_FRIENDLY       = 0x2000, // zdoom

	// Custom MapThing Flags
	// TODO: get this out of the flags
	// when we're loading hexen format maps, we load these flags directly as an integer
	// from the THINGS lump, so who knows how this bit might be set there
	// this is the same bit as zdooms MTF_SHADOW
	// also, this is only getting used in P_LoadThings, but not P_LoadThings2, so g_thingfilter
	// probably doesn't even work properly on hexen format maps
	MTF_FILTER_COOPWPN = 0x0800, // Weapon thing is filtered with g_thingfilter 1.
	                             // (Hate this method but it works...)

	// if modifying this enum, make sure to update the
	// enable_bitflag_operators below to return the highest bit variant
};

using enum mapthing2flag_t;
constexpr mapthing2flag_t enable_bitflag_operators(mapthing2flag_t) { return MTF_FRIENDLY; };
using MapThingFlags = OFlags<mapthing2flag_t>;

// we're using this in mapthing2_t where it gets loaded from raw bytes
// have to make sure it's 16 bits
static_assert(sizeof(MapThingFlags) == sizeof(mapthing2flag_t));

// BOOM and DOOM compatible versions of some of the above

enum class mapthingflag_t : int16_t
{
	BTF_EASY           = 0x0001, // Thing will appear on easy skill setting
	BTF_MEDIUM         = 0x0002, // Thing will appear on medium skill setting
	BTF_HARD           = 0x0004, // Thing will appear on hard skill setting
	BTF_AMBUSH         = 0x0008, // Thing is deaf

	BTF_NOTSINGLE      = 0x0010, // (TF_COOPERATIVE|TF_DEATHMATCH)
	BTF_NOTDEATHMATCH  = 0x0020, // (TF_SINGLE|TF_COOPERATIVE)
	BTF_NOTCOOPERATIVE = 0x0040, // (TF_SINGLE|TF_DEATHMATCH)
	BTF_FRIEND         = 0x0080, // mbf
	BTF_RESERVED       = 0x0100, // mbf reserved bit
	// if modifying this enum, make sure to update the
	// enable_bitflag_operators below to return the highest bit variant
};

using enum mapthingflag_t;

constexpr mapthingflag_t enable_bitflag_operators(mapthingflag_t) { return BTF_RESERVED; };

inline constexpr auto BTF_RESERVED_MASK = mask(BTF_EASY|BTF_MEDIUM|BTF_HARD|BTF_AMBUSH|BTF_NOTSINGLE);

// Thing definition, position, orientation and type,
// plus skill/visibility flags and attributes.
// Thing for Doom.
struct mapthing_t
{
	int16_t x;
	int16_t y;
	int16_t angle;
	int16_t type;
	int16_t options;
};

// forward declaration
class FArchive;

// [RH] Hexen-compatible MapThing.
struct mapthing2_t
{
	uint16_t            thingid = 0;
	int16_t             x       = 0;
	int16_t             y       = 0;
	int16_t             z       = 0;
	int16_t             angle   = 0;
	int16_t             type    = 0;
	MapThingFlags       flags   = MapThingFlags::none_set();
	byte                special = 0;
	std::array<byte, NUM_SPECIAL_ARGS> args = {};

	bool operator==(const mapthing2_t& other) const = default;

	void Serialize (FArchive &);
};

using MapThing = mapthing2_t;

#define NO_INDEX (static_cast<unsigned short>(-1))

#define NO_CRUSH	-1
#define DOOM_CRUSH	10

//
// Texture definition.
// Each texture is composed of one or more patches,
// with patches being lumps stored in the WAD.
// The lumps are referenced by number, and patched
// into the rectangular texture space using origin
// and possibly other attributes.
//
struct mappatch_t
{
	short	originx;
	short	originy;
	short	patch;
	short	stepdir;
	short	colormap;
};

//
// Texture definition.
// A DOOM wall texture is a list of patches
// which are to be combined in a predefined order.
//
struct  maptexture_t
{
	char		name[8];
	uint16_t	masked;				// [RH] Unused
	byte		scalex;				// [RH] Scaling (8 is normal)
	byte		scaley;				// [RH] Same as above
	short		width;
	short		height;
	byte		columndirectory[4];	// OBSOLETE
	short		patchcount;
	mappatch_t	patches[1];
};

#if defined(_MSC_VER) || defined(__GNUC__) || defined(__clang__)
#pragma pack(pop)
#endif
