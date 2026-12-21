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
//		Do all the WAD I/O, get map description,
//		set up initial state and misc. LUTs.
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include <stdlib.h>
#include <limits>
#include <utility>
#include <math.h>
#include <set>
#include <zlib.h>
#include <nonstd/scope.hpp>

#include "m_alloc.h"
#include "m_ptrcast.h"
#include "m_vectors.h"
#include "m_argv.h"
#include "z_zone.h"
#include "m_bbox.h"
#include "g_game.h"
#include "i_system.h"
#include "w_wad.h"
#include "p_local.h"
#include "p_acs.h"
#include "s_sound.h"
#include "p_lnspec.h"
#include "v_palette.h"
#include "c_console.h"
#include "p_horde.h"
#include "g_gametype.h"

#include "p_mobj.h"
#include "p_setup.h"
#include "p_hordespawn.h"
#include "p_mapformat.h"

#include "resources/res_main.h"
#include "resources/res_resourcepath.h"
#include "resources/res_texture.h"
#include "g_musinfo.h"
#include "r_sky.h"
#include "p_compdb.h"
#include "p_blockmap.h"
#include "c_dispatch.h"
#include "d_player.h"
#include "d_main.h"


void SV_PreservePlayer(player_t &player);
void P_SpawnMapThing (mapthing2_t& mthing, int position);

namespace {

//
// Local helpers that map the old lump API onto the resource manager.
//
uint32_t P_MapLumpLength(const ResourceId res_id)
{
	return Res_CheckResource(res_id) ? Res_GetResourceSize(res_id) : 0;
}

template <typename T>
T* P_CacheMapLump(const ResourceId res_id, zoneTag_e tag = PU_STATIC)
{
	return const_cast<T*>(Res_LoadResource<T>(res_id, tag));
}

} // namespace
void P_SpawnAvatars();
void P_TranslateTeleportThings();

uint32_t P_TranslateCompatibleLineFlags(const uint32_t flags, const bool reserved);
uint32_t P_TranslateZDoomLineFlags(const uint32_t flags);
void P_SpawnCompatibleSectorSpecial(sector_t* sector);

namespace {
void P_SetupLevelFloorPlane(sector_t *sector);
void P_SetupLevelCeilingPlane(sector_t *sector);
void P_SetupLineSlopes();
void P_SetupThingSlopes(std::span<MapThing> things);
}

void P_InvertPlane(plane_t *plane);
void P_SetupWorldState();
int P_TranslateSectorSpecial(int special);

extern dyncolormap_t NormalLight;
extern AActor* shootthing;

EXTERN_CVAR(g_thingfilter)

bool			g_ValidLevel = false;

//
// MAP related Lookup tables.
// Store VERTEXES, LINEDEFS, SIDEDEFS, etc.
//
int 			numvertexes;
vertex_t*		vertexes;

int 			numsegs;
seg_t*			segs;

int 			numsectors;
sector_t*		sectors;

int 			numsubsectors;
subsector_t*	subsectors;

int 			numnodes;
node_t* 		nodes;

int 			numlines;
line_t* 		lines;

int 			numsides;
side_t* 		sides;

std::vector<int>	originalLightLevels; // Needed for map resets

// [RH] Set true if the map contains a BEHAVIOR lump
bool			HasBehavior = false;

// BLOCKMAP
// Created from axis aligned bounding box
// of the map, a rectangular array of
// blocks of size ...
// Used to speed up collision detection
// by spatial subdivision in 2D.
AActor**		blocklinks;		// for thing chains



// REJECT
// For fast sight rejection.
// Speeds up enemy AI by skipping detailed
//	LineOf Sight calculation.
// Without special effect, this could be
//	used as a PVS lookup as well.
//
byte*			rejectmatrix;
bool			rejectempty;

// Maintain single and multi player starting spots.
std::vector<mapthing2_t>         DeathMatchStarts;
std::vector<mapthing2_t>         playerstarts;
std::vector<VoodooStartInfoType> voodoostarts;

//
// dumpspawns
//
// Prints the player starts and voodoo starts.
//
// Runs on server and client, which should have the same logic.
// Any disagreements is a bug.
//
BEGIN_COMMAND(dumpspawns)
{
	PrintFmt(PRINT_HIGH, "playerstarts ({} entries, sorted by player number)\n",
	         ::playerstarts.size());

	for (size_t i = 0; i < ::playerstarts.size(); i++)
	{
		const mapthing2_t& mt = ::playerstarts[i];

		PrintFmt(PRINT_HIGH, "  [{}] player {} - type {} at {},{} angle {}\n", i,
		         P_GetMapThingPlayerNumber(mt) + 1, mt.type, mt.x, mt.y, mt.angle);
	}

	PrintFmt(PRINT_HIGH, "voodoostarts ({} entries, in lump order)\n",
	         ::voodoostarts.size());

	for (size_t i = 0; i < ::voodoostarts.size(); i++)
	{
		const VoodooStartInfoType& voodoo = ::voodoostarts[i];
		const AActor* mo = voodoo.mobj;

		PrintFmt(PRINT_HIGH, "  [{}] player {} - type {} at {},{} - avatar {}\n", i,
		         P_GetMapThingPlayerNumber(voodoo.mapThing) + 1, voodoo.mapThing.type,
		         voodoo.mapThing.x, voodoo.mapThing.y,
		         mo ? fmt::format("netid {} at {},{}", mo->netid, FIXED2INT(mo->x),
		                          FIXED2INT(mo->y))
		            : std::string("none"));
	}

	if (not::playerstarts.empty())
	{
		PrintFmt(PRINT_HIGH, "who gets what\n");

		for (const player_t& pl : ::players)
		{
			if (not pl.ingame())
				continue;

			const mapthing2_t& start = P_GetPlayerStart(pl.id - 1);
			const size_t index = &start - ::playerstarts.data();

			PrintFmt(PRINT_HIGH, "  {} (id {}) -> playerstarts[{}], the player {} start\n",
			         pl.userinfo.netname, pl.id, index,
			         P_GetMapThingPlayerNumber(start) + 1);
		}
	}
}
END_COMMAND(dumpspawns)

//
// P_GetFirstAvailableSpawn
//
// The first spawn the map offers that a player could be put on.
//
std::optional<mapthing2_t> P_GetFirstAvailableSpawn()
{
	// Sorted by player number, so this is player 1's start where there is one.
	if (not::playerstarts.empty())
		return ::playerstarts.front();

	if (not::DeathMatchStarts.empty())
		return ::DeathMatchStarts.front();

	for (int iTeam = 0; iTeam < NUMTEAMS; iTeam++)
	{
		const std::vector<mapthing2_t>& starts =
		    GetTeamInfo(static_cast<team_t>(iTeam))->Starts;

		if (not starts.empty())
			return starts.front();
	}

	// A map with no starts of any kind.
	return std::nullopt;
}

// Maintain list of helpers to spawn in a given map
std::vector<HelperSpawns> helperspawns;

namespace {

//
// P_LoadVertexes
//
void P_LoadVertexes (const ResourceId lump)
{
	// Determine number of vertices:
	//	total lump length / vertex record length.
	numvertexes = P_MapLumpLength(lump) / sizeof(mapvertex_t);

	// Allocate zone memory for buffer.
	vertexes = Z_Malloc<vertex_t>(numvertexes, PU_LEVEL);

	// Load data into cache.
	const auto* data = P_CacheMapLump<mapvertex_t>(lump, PU_STATIC);

	// Copy and convert vertex coordinates,
	// internal representation as fixed.
	for (int i = 0; i < numvertexes; i++)
	{
		vertexes[i].x = LESHORT(data[i].x) << FRACBITS;
		vertexes[i].y = LESHORT(data[i].y) << FRACBITS;
	}

	// Free buffer memory.
	Res_ReleaseResource(lump);
}

bool P_UseHorizonEffect(const seg_t& seg, bool segs_have_angles = false)
{
	const short horizon_special = map_format.getZDoom() ? Line_Horizon : 337;
	if (seg.linedef && seg.linedef->special == horizon_special)
		return true;

	if (!segs_have_angles)
		return false;

	if (seg.length == 0)
		return false;

	const angle_t physical_angle = R_PointToAngle2(seg.v1->x, seg.v1->y, seg.v2->x, seg.v2->y);
	angle_t diff = seg.angle - physical_angle;

	if (diff > ANG180)
		diff = ANG360 - diff;

	if (diff > ANG(175))
		return true;

	return false;
}

void P_LoadSegsHelper(int side, short angle, int linedef, seg_t *li)
{
	li->angle = (angle)<<16;

	if(linedef < 0 || linedef >= numlines)
		I_Error("P_LoadSegsHelper: invalid linedef {}", linedef);

	line_t* ldef = &lines[linedef];
	li->linedef = ldef;

	li->is_horizon = P_UseHorizonEffect(*li, true);

	if (side != 0 && side != 1)
		side = 1;	// assume invalid value means back

	li->sidedef = &sides[ldef->sidenum[side]];
	li->frontsector = sides[ldef->sidenum[side]].sector;

	// killough 5/3/98: ignore 2s flag if second sidedef missing:
	if (ldef->flags & ML_TWOSIDED && ldef->sidenum[side^1]!=R_NOSIDE)
		li->backsector = sides[ldef->sidenum[side^1]].sector;
	else
	{
		li->backsector = nullptr;
		ldef->flags &= ~ML_TWOSIDED;
	}

	// recalculate seg offsets. values in wads are untrustworthy.
	const vertex_t *from = (side == 0)
	    ? ldef->v1               // right side: offset is from start of linedef
	    : ldef->v2;              // left side: offset is from end of linedef
	const vertex_t *to = li->v1; // end point is start of seg, in both cases

	float dx = FIXED2FLOAT(to->x - from->x);
	float dy = FIXED2FLOAT(to->y - from->y);
	li->offset = FLOAT2FIXED(sqrt(dx * dx + dy * dy));

	dx = FIXED2FLOAT(li->v2->x - li->v1->x);
	dy = FIXED2FLOAT(li->v2->y - li->v1->y);
	li->length = FLOAT2FIXED(sqrt(dx * dx + dy* dy));
}


//
// P_LoadSegs
//
template <typename MapSegType>
void P_LoadSegs(const ResourceId lump)
{
	if (not P_MapLumpLength(lump))
	{
		I_Error(
		    "P_LoadSegs: SEGS lump is empty - levels without nodes are not supported.");
	}

	numsegs = P_MapLumpLength(lump) / sizeof(MapSegType);
	segs = Z_Calloc<seg_t>(numsegs, PU_LEVEL);
	const auto* const data = P_CacheMapLump<MapSegType>(lump, PU_STATIC);

	for (int i = 0; i < numsegs; i++)
	{
		seg_t* const li = segs + i;
		const MapSegType& ml = data[i];
		auto v = OUtil::to_unsigned(LESWAP(ml.v1));

		if (std::cmp_greater_equal(v, numvertexes))
			I_Error("P_LoadSegs: invalid vertex {}", v);
		else
			li->v1 = &vertexes[v];

		v = LESWAP(ml.v2);

		if (std::cmp_greater_equal(v, numvertexes))
			I_Error("P_LoadSegs: invalid vertex {}", v);
		else
			li->v2 = &vertexes[v];

		P_LoadSegsHelper(LESHORT(ml.side), LESHORT(ml.angle), LESHORT(ml.linedef), li);
	}

	Res_ReleaseResource(lump);
}

//
// P_LoadSubsectors
//
template <typename MapSubsectorType>
void P_LoadSubsectors(const ResourceId lump)
{
	if (not P_MapLumpLength(lump))
	{
		I_Error(
		    "P_LoadSubsectors: SSECTORS lump is empty - levels without nodes are not supported.");
	}

	numsubsectors = P_MapLumpLength(lump) / sizeof(MapSubsectorType);
	subsectors = Z_Calloc<subsector_t>(numsubsectors, PU_LEVEL);
	const auto* data = P_CacheMapLump<MapSubsectorType>(lump, PU_STATIC);

	for (int i = 0; i < numsubsectors; i++)
	{
		subsectors[i].numlines = LESWAP(data[i].numsegs);
		subsectors[i].firstline = LESWAP(data[i].firstseg);
	}

	Res_ReleaseResource(lump);
}



//
// P_LoadSectors
//
void P_LoadSectors (const ResourceId lump)
{
	// denis - properly destroy sectors so that smart pointers they contain don't get screwed
	delete[] sectors;
	originalLightLevels.clear();

	numsectors = P_MapLumpLength(lump) / sizeof(mapsector_t);

	// denis - properly construct sectors so that smart pointers they contain don't get screwed
	sectors = new sector_t[numsectors];

	const auto* data = P_CacheMapLump<mapsector_t>(lump, PU_STATIC);

	const int defSeqType = (level.flags & LEVEL_SNDSEQTOTALCTRL) ? 0 : -1;

	const mapsector_t* ms = data;
	sector_t* ss = sectors;
	for (int i = 0; i < numsectors; i++, ss++, ms++)
	{
		ss->floortexz = LESHORT(ms->floorheight)<<FRACBITS;
		ss->ceilingtexz = LESHORT(ms->ceilingheight)<<FRACBITS;
		ss->floor_res_id = Res_GetTextureResourceId(OStringToUpper(ms->floorpic, 8), FLOOR);
		ss->ceiling_res_id = Res_GetTextureResourceId(OStringToUpper(ms->ceilingpic, 8), FLOOR);
		ss->lightlevel = LESHORT(ms->lightlevel);
		originalLightLevels.push_back(LESHORT(ms->lightlevel));
		ss->special = LESHORT(ms->special);
		ss->secretsector = !!(ss->special&SECRET_MASK);
		ss->tag = LESHORT(ms->tag);
		ss->thinglist = NULL;
		ss->touching_thinglist = NULL;		// phares 3/14/98
		ss->seqType = defSeqType;
		ss->nextsec = -1;	//jff 2/26/98 add fields to support locking out
		ss->prevsec = -1;	// stair retriggering until build completes

		// damage
		ss->damageamount = 0;
		ss->damageinterval = 0;
		ss->leakrate = 0;

		// killough 3/7/98:
		ss->floor_xoffs = 0;
		ss->floor_yoffs = 0;	// floor and ceiling flats offsets
		ss->ceiling_xoffs = 0;
		ss->ceiling_yoffs = 0;

		ss->floor_xscale = FRACUNIT;	// [RH] floor and ceiling scaling
		ss->floor_yscale = FRACUNIT;
		ss->ceiling_xscale = FRACUNIT;
		ss->ceiling_yscale = FRACUNIT;

		ss->floor_angle = 0;	// [RH] floor and ceiling rotation
		ss->ceiling_angle = 0;

		ss->base_ceiling_angle = ss->base_ceiling_yoffs =
			ss->base_floor_angle = ss->base_floor_yoffs = 0;

		ss->heightsec = NULL;	// sector used to get floor and ceiling height
		ss->floorlightsec = NULL;	// sector used to get floor lighting
		// killough 3/7/98: end changes

		// killough 4/11/98 sector used to get ceiling lighting:
		ss->ceilinglightsec = NULL;

		// [SL] 2012-01-17 - init the sector's floor and ceiling planes
		// as level planes (constant value of z for all points)
		// Slopes will be setup later
		P_SetupLevelFloorPlane(ss);
		P_SetupLevelCeilingPlane(ss);

		ss->gravity = 1.0f;	// [RH] Default sector gravity of 1.0

		// [RH] Sectors default to white light with the default fade.
		//		If they are outside (have a sky ceiling), they use the outside fog.
		// [SL] no fog is indicated by outsidefog_color == 0xFF, 0, 0, 0
		bool fog = level.outsidefog_color[0] != 0xFF || level.outsidefog_color[1] != 0 ||
					level.outsidefog_color[2] != 0 || level.outsidefog_color[3] != 0;

		if (fog and R_ResourceIdIsSkyFlat(ss->ceiling_res_id))
			ss->colormap = GetSpecialLights(255, 255, 255,
									level.outsidefog_color[1], level.outsidefog_color[2], level.outsidefog_color[3]);
		else
			ss->colormap = &NormalLight;

		ss->sky = 0;

		// killough 8/28/98: initialize all sectors to normal friction
		ss->friction = ORIG_FRICTION;
		ss->movefactor = ORIG_FRICTION_FACTOR;
	}

	Res_ReleaseResource(lump);
}

enum class nodetype_t {
	XNOD,
	ZNOD,
	DEEP,
	XGLN,
	XGL2,
	XGL3,
	ZGLN,
	ZGL2,
	ZGL3,
	STANDARD
};

nodetype_t P_CheckNodeType(const ResourceId lump) {
	byte *data = P_CacheMapLump<byte>(lump, PU_STATIC);

	static constexpr struct {
        std::string_view bytes;
        nodetype_t type;
    } node_types[] = {
        {"xNd4\0\0\0\0", nodetype_t::DEEP},
        {"XNOD", nodetype_t::XNOD},
        {"ZNOD", nodetype_t::ZNOD},
        {"XGLN", nodetype_t::XGLN},
        {"XGL2", nodetype_t::XGL2},
        {"XGL3", nodetype_t::XGL3},
        {"ZGLN", nodetype_t::ZGLN},
        {"ZGL2", nodetype_t::ZGL2},
        {"ZGL3", nodetype_t::ZGL3},
    };

	const auto it = std::find_if(
		std::begin(node_types), std::end(node_types),
		[&](const auto& nodetype) {
			return memcmp(data, nodetype.bytes.data(), nodetype.bytes.size()) == 0;
	});

	if (it != std::end(node_types)) {
		return it->type;
	}

	return nodetype_t::STANDARD;
}

//
// P_LoadNodes
//
template <typename MapNodeType>
void P_LoadNodes(const ResourceId lump)
{
	if (not P_MapLumpLength(lump))
	{
		I_Error(
		    "P_LoadNodes: NODES lump is empty - levels without nodes are not supported.");
	}

	static constexpr size_t headerSize =
		std::is_same_v<MapNodeType, mapnode_deepbsp_t> ? 8 : 0;

	numnodes = (P_MapLumpLength(lump) - headerSize) / sizeof(MapNodeType);
	nodes = static_cast<node_t*>(Z_Malloc(numnodes * sizeof(node_t), PU_LEVEL));
	const byte* data = ptr_cast<const byte>(P_CacheMapLump<MapNodeType>(lump, PU_STATIC));

	const MapNodeType* mn = reinterpret_cast<const MapNodeType*>(data + headerSize);
	node_t* no = nodes;

	for (int i = 0; i < numnodes; i++, no++, mn++)
	{
		no->x = LESHORT(mn->x) << FRACBITS;
		no->y = LESHORT(mn->y) << FRACBITS;
		no->dx = LESHORT(mn->dx) << FRACBITS;
		no->dy = LESHORT(mn->dy) << FRACBITS;
		for (int j = 0; j < 2; j++)
		{
			uint32_t child = LESWAP(mn->children[j]);

			// account for children's promotion to 32 bits
			if constexpr (std::is_same_v<std::remove_extent_t<decltype(MapNodeType::children)>, uint16_t>)
			{
				if (child == 0xffff)
					child = 0xffffffff;
				else if (child & 0x8000)
					child = (child & ~0x8000) | NF_SUBSECTOR;
			}

			no->children[j] = child;

			for (int k = 0; k < 4; k++)
				no->bbox[j][k] = LESHORT(mn->bbox[j][k]) << FRACBITS;
		}
	}

	Res_ReleaseResource(lump);
}

byte* P_DecompressNodes(byte* data, size_t len) {
	int err;

	// first estimate for compression rate:
	// output buffer size == 2.5 * input size
	int outlen = 2.5 * len;
	byte* output = Z_Malloc<byte>(outlen, PU_STATIC);

	// initialize stream state for decompression
	z_stream* zstream = static_cast<z_stream*>(M_Malloc(sizeof(*zstream)));
	memset(zstream, 0, sizeof(*zstream));
	zstream->next_in = data + 4;
	zstream->avail_in = static_cast<uInt>(len - 4);
	zstream->next_out = output;
	zstream->avail_out = outlen;

	if (inflateInit(zstream) != Z_OK)
		I_Error("P_DecompressNodes: Error during ZDBSP nodes decompression initialization!");

	// resize if output buffer runs full
	while ((err = inflate(zstream, Z_SYNC_FLUSH)) == Z_OK)
	{
		int outlen_old = outlen;
		outlen = 2 * outlen_old;
		output = Z_Realloc<byte>(output, outlen, PU_STATIC);
		zstream->next_out = output + outlen_old;
		zstream->avail_out = outlen - outlen_old;
	}

	if (err != Z_STREAM_END)
		I_Error("P_DecompressNodes: Error during ZDBSP nodes decompression!");

	DPrintFmt("P_DecompressNodes: ZDBSP nodes compression ratio {:.3f}\n",
	           static_cast<float>(zstream->total_out)/zstream->total_in);

	if (inflateEnd(zstream) != Z_OK)
		I_Error("P_DecompressNodes: Error during ZDBSP nodes decompression shut-down!");

	M_Free(zstream);
	return output;
}

byte* P_LoadSegs_XNOD(byte* p) {
	numsegs = LELONG(*reinterpret_cast<uint32_t*>(p)); p += 4;
	segs = Z_Calloc<seg_t>(numsegs, PU_LEVEL);

	for (int i = 0; i < numsegs; i++)
	{
		const uint32_t v1 = LELONG(*reinterpret_cast<uint32_t*>(p)); p += 4;
		const uint32_t v2 = LELONG(*reinterpret_cast<uint32_t*>(p)); p += 4;
		const uint16_t ld = LESHORT(*reinterpret_cast<uint16_t*>(p)); p += 2;
		uint8_t side = *reinterpret_cast<uint8_t*>(p); p += 1;

		if (side != 0 && side != 1)
			side = 1;

		seg_t *seg = &segs[i];
		line_t *line = &lines[ld];

		seg->v1 = &vertexes[v1];
		seg->v2 = &vertexes[v2];

		seg->linedef = line;
		seg->sidedef = &sides[line->sidenum[side]];

		seg->frontsector = seg->sidedef->sector;
		if (line->flags & ML_TWOSIDED && line->sidenum[side^1] != R_NOSIDE)
			seg->backsector = sides[line->sidenum[side^1]].sector;
		else
		{
			seg->backsector = nullptr;
			line->flags &= ~ML_TWOSIDED;
		}

		seg->angle = R_PointToAngle2(seg->v1->x, seg->v1->y, seg->v2->x, seg->v2->y);

		seg->is_horizon = P_UseHorizonEffect(*seg);

		// a short version of the offset calculation in P_LoadSegs
		const vertex_t *origin = (side == 0) ? line->v1 : line->v2;
		const float dx = FIXED2FLOAT(seg->v1->x - origin->x);
		const float dy = FIXED2FLOAT(seg->v1->y - origin->y);
		seg->offset = FLOAT2FIXED(sqrt(dx * dx + dy * dy));
	}

	return p;
}

template<typename LineType>
byte* P_LoadSegs_XGL(byte* p)
{
	static_assert(
		std::is_same_v<LineType, uint16_t> || std::is_same_v<LineType, uint32_t>,
		"P_LoadSegs_XGL can only be instantiated with uint16_t or uint32_t"
	);

	numsegs = LELONG(*reinterpret_cast<uint32_t*>(p)); p += 4;
	segs = Z_Calloc<seg_t>(numsegs, PU_LEVEL);

	uint32_t write_index = 0;
	for (int i = 0; i < numsubsectors; i++)
	{
		subsector_t& subsector = subsectors[i];
		subsector.firstline = write_index;
		seg_t* prev_seg = nullptr;
		seg_t* first_seg = nullptr;
		for (uint32_t j = 0; j < subsector.numlines; j++)
		{
			const uint32_t v1 = LELONG(*reinterpret_cast<uint32_t*>(p)); p += 4;
			// const uint32_t partner = LELONG(*reinterpret_cast<uint32_t*>(p)); // unused
			p += 4;
			const LineType ld = LESWAP(*reinterpret_cast<LineType*>(p)); p += sizeof(LineType);
			const uint8_t side = *reinterpret_cast<uint8_t*>(p); p += 1;

			if (ld == std::numeric_limits<LineType>::max())
				continue;

			seg_t* seg = &segs[write_index++];

			if (!first_seg) first_seg = seg;
			if (prev_seg) prev_seg->v2 = seg->v1;
			prev_seg = seg;

			seg->v1 = &vertexes[v1];

			if (ld >= numlines)
			{
				I_Error("P_LoadSegs_XGL: seg {} in subsector {} references a non-existent linedef {}", j, i, ld);
			}

			line_t* line = &lines[ld];
			seg->linedef = line;

			if (side != 0 && side != 1)
			{
				I_Error("P_LoadSegs_XGL: seg in subsector {} references a non-existent sidedef {}", j, i, side);
			}

			seg->sidedef = &sides[line->sidenum[side]];

			if (line->sidenum[side] != NO_INDEX)
			{
				seg->frontsector = sides[line->sidenum[side]].sector;
			}
			else
			{
				seg->frontsector = nullptr;
				DPrintFmt("P_LoadSegs_XGL: front of seg {} in subsector {} has no sidedef\n", j, i);
			}

			if ((line->flags & ML_TWOSIDED) &&
			    (line->sidenum[side ^ 1] != NO_INDEX))
				seg->backsector = sides[line->sidenum[side ^ 1]].sector;
			else
			{
				seg->backsector = nullptr;
				line->flags &= ~ML_TWOSIDED;
			}

			// a short version of the offset calculation in P_LoadSegs
			const vertex_t *origin = (side == 0) ? line->v1 : line->v2;
			const float dx = FIXED2FLOAT(seg->v1->x - origin->x);
			const float dy = FIXED2FLOAT(seg->v1->y - origin->y);
			seg->offset = FLOAT2FIXED(sqrt(dx * dx + dy * dy));
		}

		subsector.numlines = write_index - subsector.firstline;

		if (first_seg && prev_seg)
			prev_seg->v2 = first_seg->v1;

		for (uint32_t j = 0; j < subsector.numlines; j++)
		{
			seg_t* seg = &segs[subsector.firstline + j];

			seg->angle = R_PointToAngle2(seg->v1->x, seg->v1->y, seg->v2->x, seg->v2->y);
			seg->is_horizon = P_UseHorizonEffect(*seg);
		}
	}

	numsegs = write_index;

	return p;
}

//
// P_LoadXNOD - load ZDBSP extended nodes
// returns false if nodes are not extended to fall back to original nodes
//
void P_LoadExtendedNodes(const ResourceId lump, nodetype_t nodetype)
{
	const bool compressed = [&](){
		switch (nodetype)
		{
			case nodetype_t::ZNOD:
			case nodetype_t::ZGLN:
			case nodetype_t::ZGL2:
			case nodetype_t::ZGL3:
				return true;
			default:
				return false;
		}
	}();
	byte *data = P_CacheMapLump<byte>(lump, PU_STATIC);
	byte* data_decompressed = nullptr;

	const auto guard = nonstd::make_scope_exit([&]{
		Res_ReleaseResource(lump);
		Z_Free(data_decompressed);
	});

	byte *p;
	// [EB] decompress compressed nodes
	// adapted from Crispy Doom
	if (compressed)
	{
		p = data_decompressed = P_DecompressNodes(data, P_MapLumpLength(lump));
	}
	else
	{
		p = data + 4; // skip the magic number
	}

	// Load vertices
	const uint32_t numorgvert = LELONG(*reinterpret_cast<uint32_t*>(p)); p += 4;
	const uint32_t numnewvert = LELONG(*reinterpret_cast<uint32_t*>(p)); p += 4;

	vertex_t *newvert = Z_Malloc<vertex_t>(numorgvert + numnewvert, PU_LEVEL);

	memcpy(newvert, vertexes, numorgvert*sizeof(*newvert));
	memset(&newvert[numorgvert], 0, numnewvert * sizeof(*newvert));

	for (uint32_t i = 0; i < numnewvert; i++)
	{
		vertex_t *v = &newvert[numorgvert+i];
		v->x = LELONG(*reinterpret_cast<int32_t*>(p)); p += 4;
		v->y = LELONG(*reinterpret_cast<int32_t*>(p)); p += 4;
	}

	// Adjust linedefs - since we reallocated the vertex array,
	// all vertex pointers in linedefs must be updated

	for (int i = 0; i < numlines; i++)
	{
		lines[i].v1 = newvert + (lines[i].v1 - vertexes);
		lines[i].v2 = newvert + (lines[i].v2 - vertexes);
	}

	// nuke the old list, update globals to point to the new list
	Z_Free(vertexes);
	vertexes = newvert;
	numvertexes = numorgvert + numnewvert;

	// Load subsectors

	numsubsectors = LELONG(*reinterpret_cast<uint32_t*>(p)); p += 4;
	subsectors = Z_Calloc<subsector_t>(numsubsectors, PU_LEVEL);

	uint32_t first_seg = 0;

	for (int i = 0; i < numsubsectors; i++)
	{
		subsectors[i].firstline = first_seg;
		subsectors[i].numlines = LELONG(*reinterpret_cast<uint32_t*>(p)); p += 4;
		first_seg += subsectors[i].numlines;
	}

	// Load segs

	if (nodetype == nodetype_t::XNOD || nodetype == nodetype_t::ZNOD)
		p = P_LoadSegs_XNOD(p);
	else if (nodetype == nodetype_t::XGLN || nodetype == nodetype_t::ZGLN)
		p = P_LoadSegs_XGL<uint16_t>(p);
	else
		p = P_LoadSegs_XGL<uint32_t>(p);

	// Load nodes

	numnodes = LELONG(*reinterpret_cast<uint32_t*>(p)); p += 4;
	nodes = Z_Calloc<node_t>(numnodes, PU_LEVEL);

	for (int i = 0; i < numnodes; i++)
	{
		node_t *node = &nodes[i];

		if (nodetype == nodetype_t::XGL3 || nodetype == nodetype_t::ZGL3)
		{
			node->x = LELONG(*reinterpret_cast<int32_t*>(p)); p += 4;
			node->y = LELONG(*reinterpret_cast<int32_t*>(p)); p += 4;
			node->dx = LELONG(*reinterpret_cast<int32_t*>(p)); p += 4;
			node->dy = LELONG(*reinterpret_cast<int32_t*>(p)); p += 4;
		}
		else
		{
			node->x = LESHORT(*reinterpret_cast<int16_t*>(p))<<FRACBITS; p += 2;
			node->y = LESHORT(*reinterpret_cast<int16_t*>(p))<<FRACBITS; p += 2;
			node->dx = LESHORT(*reinterpret_cast<int16_t*>(p))<<FRACBITS; p += 2;
			node->dy = LESHORT(*reinterpret_cast<int16_t*>(p))<<FRACBITS; p += 2;
		}

		for (int j = 0; j < 2; j++)
		{
			for (int k = 0; k < 4; k++)
			{
				node->bbox[j][k] = LESHORT(*reinterpret_cast<int16_t*>(p))<<FRACBITS; p += 2;
			}
		}

		for (int j = 0; j < 2; j++)
		{
			node->children[j] = LELONG(*reinterpret_cast<uint32_t*>(p)); p += 4;
		}
	}
}

//
// P_LoadThings
//
void P_LoadThings (const ResourceId lump)
{
	const auto* data = P_CacheMapLump<mapthing_t>(lump, PU_STATIC);
	const auto guard = nonstd::make_scope_exit([&]{ Res_ReleaseResource(lump); });
	const size_t count = P_MapLumpLength(lump) / sizeof(mapthing_t);

	P_HordeClearSpawns();
	playerstarts.clear();
	voodoostarts.clear();
	DeathMatchStarts.clear();
	for (int iTeam = 0; iTeam < NUMTEAMS; iTeam++)
		GetTeamInfo(static_cast<team_t>(iTeam))->Starts.clear();

	// [RH] ZDoom now uses Hexen-style maps as its native format. // denis - growwwwl
	//		Since this is the only place where Doom-style Things are ever
	//		referenced, we translate them into a Hexen-style thing.
	for (size_t i = 0; i < count; i++)
	{
		const mapthing_t& mt = data[i];
		// [RH] At this point, monsters unique to Doom II were weeded out
		//		if the IWAD wasn't for Doom II. R_SpawnMapThing() can now
		//		handle these and more cases better, so we just pass it
		//		everything and let it decide what to do with them.

		// [RH] Need to translate the spawn flags to Hexen format.
		auto flags = OFlags<mapthingflag_t>::unsafe_from_int(LESHORT(mt.options));
		if (flags & BTF_RESERVED || demoplayback) flags &= BTF_RESERVED_MASK;
		// difficulty + ambush flags are the same between the two
		auto flags2 = MapThingFlags::unsafe_from_int((flags & mask(BTF_EASY|BTF_MEDIUM|BTF_HARD|BTF_AMBUSH)).to_int());
		flags2 |= MTF_SINGLE|MTF_DEATHMATCH|MTF_COOPERATIVE;
		// spawn it for all classes since these flags can't be set for doom format
		flags2 |= MTF_FIGHTER|MTF_CLERIC|MTF_MAGE;
		if (flags & BTF_NOTSINGLE)
		{
			#ifdef SERVER_APP
			if (G_IsCoopGame())
			{
				if (g_thingfilter == 1)
					flags2 |= MTF_FILTER_COOPWPN;
				else if (g_thingfilter == 2)
					flags2 &= ~MTF_COOPERATIVE;
			}
			else
			#endif
				flags2 &= ~MTF_SINGLE;
		}
		if (flags & BTF_NOTDEATHMATCH)  flags2 &= ~MTF_DEATHMATCH;
		if (flags & BTF_NOTCOOPERATIVE) flags2 &= ~MTF_COOPERATIVE;
		if (flags & BTF_FRIEND)         flags2 |= MTF_FRIENDLY;

		mapthing2_t mt2 = {
			.x = LESHORT(mt.x),
			.y = LESHORT(mt.y),
			.angle = LESHORT(mt.angle),
			.type = LESHORT(mt.type),
			.flags = flags2
		};

		P_SpawnMapThing(mt2, 0);
	}

	// Sort by player number if starts are not in order
	std::ranges::sort(playerstarts, [](const mapthing2_t& p1, const mapthing2_t& p2){
		return P_GetMapThingPlayerNumber(p1) < P_GetMapThingPlayerNumber(p2);
	});

	P_SpawnAvatars();
}

// [RH]
// P_LoadThings2
//
// Same as P_LoadThings() except it assumes Things are
// saved Hexen-style. Position also controls which single-
// player start spots are spawned by filtering out those
// whose first parameter don't match position.
//
void P_LoadThings2 (const ResourceId lump, int position)
{
	auto* data = P_CacheMapLump<mapthing2_t>(lump, PU_STATIC);
	const auto guard = nonstd::make_scope_exit([&]{ Res_ReleaseResource(lump); });
	const size_t count = P_MapLumpLength(lump) / sizeof(mapthing2_t);
	auto things = std::span{data, count};

	P_HordeClearSpawns();
	playerstarts.clear();
	voodoostarts.clear();
	DeathMatchStarts.clear();
	for (int iTeam = 0; iTeam < NUMTEAMS; iTeam++)
		GetTeamInfo(static_cast<team_t>(iTeam))->Starts.clear();

	for (auto& mt : things)
	{
		// [RH] At this point, monsters unique to Doom II were weeded out
		//		if the IWAD wasn't for Doom II. R_SpawnMapThing() can now
		//		handle these and more cases better, so we just pass it
		//		everything and let it decide what to do with them.

		mt.thingid = LESHORT(mt.thingid);
		mt.x = LESHORT(mt.x);
		mt.y = LESHORT(mt.y);
		mt.z = LESHORT(mt.z);
		mt.angle = LESHORT(mt.angle);
		mt.type = LESHORT(mt.type);
		mt.flags = MapThingFlags::unsafe_from_int(LESHORT(mt.flags.to_int()));
	}

	P_SetupThingSlopes(things);

	for (auto& mt : things)
		P_SpawnMapThing(mt, position);

	// Sort by player number if starts are not in order
	std::ranges::sort(playerstarts, [](const mapthing2_t& p1, const mapthing2_t& p2){
		return P_GetMapThingPlayerNumber(p1) < P_GetMapThingPlayerNumber(p2);
	});

	P_SpawnAvatars();
}

//
// P_LoadLineDefs
//
// killough 4/4/98: split into two functions, to allow sidedef overloading
//
// [RH] Actually split into four functions to allow for Hexen and Doom
//		linedefs.
void P_AdjustLine (line_t *ld)
{
	ld->lucency = 255;	// [RH] Opaque by default

	const vertex_t* v1 = ld->v1;
	const vertex_t* v2 = ld->v2;

	ld->dx = v2->x - v1->x;
	ld->dy = v2->y - v1->y;

	if (ld->dx == 0)
		ld->slopetype = ST_VERTICAL;
	else if (ld->dy == 0)
		ld->slopetype = ST_HORIZONTAL;
	else
		ld->slopetype = (FixedDiv (ld->dy , ld->dx) > 0) ? ST_POSITIVE : ST_NEGATIVE;

	if (v1->x < v2->x)
	{
		ld->bbox[BOXLEFT] = v1->x;
		ld->bbox[BOXRIGHT] = v2->x;
	}
	else
	{
		ld->bbox[BOXLEFT] = v2->x;
		ld->bbox[BOXRIGHT] = v1->x;
	}

	if (v1->y < v2->y)
	{
		ld->bbox[BOXBOTTOM] = v1->y;
		ld->bbox[BOXTOP] = v2->y;
	}
	else
	{
		ld->bbox[BOXBOTTOM] = v2->y;
		ld->bbox[BOXTOP] = v1->y;
	}

	// TODO: should this all get moved into map_format.post_process_linedef_special?
	if (map_format.getZDoom())
	{
		// [RH] Set line id (as appropriate) here
		if (ld->special == Line_SetIdentification || ld->special == Teleport_Line ||
		    ld->special == TranslucentLine || ld->special == Scroll_Texture_Model)
		{
			ld->id = ld->args[0];
		}
	}
	else
	{
		if (P_IsThingNoFogTeleportLine(ld->special))
		{
			if (ld->id == 0)
			{
				// Untagged teleporters teleport to tid 1.
				ld->args[0] = 1;
			}
			else
			{
				ld->args[2] = ld->id;
				ld->args[0] = 0;
			}
		}
		else if (ld->special >= OdamexStaticInits &&
		         ld->special < OdamexStaticInits + NUM_STATIC_INITS)
		{
			// An Odamex Static_Init special
			ld->args[0] = ld->id;
			ld->args[1] = ld->special - OdamexStaticInits;
		}
		else if (ld->special >= 340 && ld->special <= 347)
		{
			// [SL] 2012-01-30 - convert to ZDoom Plane_Align special for
			// sloping sectors
			// [Blair] Massage this a bit to work with map_format
			switch (ld->special)
			{
			case 340: // Slope the Floor in front of the line
				ld->args[0] = 1;
				break;
			case 341: // Slope the Ceiling in front of the line
				ld->args[1] = 1;
				break;
			case 342: // Slope the Floor+Ceiling in front of the line
				ld->args[0] = ld->args[1] = 1;
				break;
			case 343: // Slope the Floor behind the line
				ld->args[0] = 2;
				break;
			case 344: // Slope the Ceiling behind the line
				ld->args[1] = 2;
				break;
			case 345: // Slope the Floor+Ceiling behind the line
				ld->args[0] = ld->args[1] = 2;
				break;
			case 346: // Slope the Floor behind+Ceiling in front of the line
				ld->args[0] = 2;
				ld->args[1] = 1;
				break;
			case 347: // Slope the Floor in front+Ceiling behind the line
				ld->args[0] = 1;
				ld->args[1] = 2;
			}
		}
	}

	// denis - prevent buffer overrun
	if(*ld->sidenum == R_NOSIDE)
		return;

	if (map_format.getZDoom())
	{
		// killough 4/4/98: support special sidedef interpretation below
		if ( // [RH] Save Static_Init only if it's interested in the textures
		    ((ld->special == Static_Init && ld->args[1] == Init_Color) ||
		     ld->special != Static_Init))
		{
			sides[*ld->sidenum].special = ld->special;
			sides[*ld->sidenum].tag = ld->args[0];
		}
		else
		{
			sides[*ld->sidenum].special = 0;
		}
	}
	else
	{
		// killough 4/4/98: support special sidedef interpretation below
		if (ld->special >= OdamexStaticInits + 1 ||
		    ld->special <= OdamexStaticInits + NUM_STATIC_INITS)
		{
			sides[*ld->sidenum].special = ld->special;
			sides[*ld->sidenum].tag = ld->args[0];
		}
		else
		{
			sides[*ld->sidenum].special = 0;
		}
	}
}

// killough 4/4/98: delay using sidedefs until they are loaded
void P_FinishLoadingLineDefs (void)
{
	line_t *ld = lines;

	for (int i = numlines, linenum = 0; i--; ld++, linenum++)
	{
		// Substitute sidedef 0 if the front is missing
		if (ld->sidenum[0] == R_NOSIDE)
			ld->sidenum[0] = 0;

		// Clear 2s flag for missing back side
		if (ld->sidenum[1] == R_NOSIDE && !demoplayback)
			ld->flags &= ~ML_TWOSIDED;

		ld->frontsector = sides[ld->sidenum[0]].sector;
		ld->backsector  = ld->sidenum[1]!=R_NOSIDE ? sides[ld->sidenum[1]].sector : nullptr;
		if (ld->sidenum[0] != R_NOSIDE)
			sides[ld->sidenum[0]].linenum = linenum;
		if (ld->sidenum[1] != R_NOSIDE)
			sides[ld->sidenum[1]].linenum = linenum;

		map_format.post_process_linedef_special(ld);
	}
}

void P_LoadLineDefs(const ResourceId lump)
{
	numlines = P_MapLumpLength(lump) / sizeof(maplinedef_t);
	lines = Z_Calloc<line_t>(numlines, PU_LEVEL);
	const auto* data = P_CacheMapLump<maplinedef_t>(lump, PU_STATIC);
	const auto guard = nonstd::make_scope_exit([&]{ Res_ReleaseResource(lump); });

	const bool reservedLine = P_GetLevelCompData(::level.level_fingerprint).reservedLineFlag;

	line_t* ld = lines;
	for (int i = 0; i < numlines; i++, ld++)
	{
		const maplinedef_t *mld = data + i;

		ld->flags = static_cast<uint32_t>(mld->flags);
		ld->special = mld->special;
		ld->id = mld->tag;
		ld->args[0] = 0;
		ld->args[1] = 0;
		ld->args[2] = 0;
		ld->args[3] = 0;
		ld->args[4] = 0;

		ld->flags = P_TranslateCompatibleLineFlags(ld->flags, reservedLine);

		uint16_t v = LESHORT(mld->v1);

		if(v >= numvertexes)
			I_Error("P_LoadLineDefs: invalid vertex {}", v);
		else
			ld->v1 = &vertexes[v];

		v = LESHORT(mld->v2);

		if(v >= numvertexes)
			I_Error("P_LoadLineDefs: invalid vertex {}", v);
		else
			ld->v2 = &vertexes[v];

		ld->sidenum[0] = LESHORT(mld->sidenum[0]);
		ld->sidenum[1] = LESHORT(mld->sidenum[1]);

		if(ld->sidenum[0] >= numsides)
			ld->sidenum[0] = R_NOSIDE;
		if(ld->sidenum[1] >= numsides)
			ld->sidenum[1] = R_NOSIDE;

		P_AdjustLine (ld);
	}
}

// [RH] Same as P_LoadLineDefs() except it uses Hexen-style LineDefs.
void P_LoadLineDefs2 (const ResourceId lump)
{
	numlines = P_MapLumpLength(lump) / sizeof(maplinedef2_t);
	lines = Z_Calloc<line_t>(numlines, PU_LEVEL);
	const auto* data = P_CacheMapLump<maplinedef2_t>(lump, PU_STATIC);

	const maplinedef2_t* mld = data;
	line_t* ld = lines;
	for (int i = 0; i < numlines; i++, mld++, ld++)
	{
		for (int j = 0; j < 5; j++)
			ld->args[j] = mld->args[j];

		ld->flags = LESHORT(mld->flags);
		ld->special = mld->special;

		ld->flags = P_TranslateZDoomLineFlags(ld->flags);

		uint16_t v = LESHORT(mld->v1);

		if(v >= numvertexes)
			I_Error("P_LoadLineDefs2: invalid vertex {}", v);
		else
			ld->v1 = &vertexes[v];

		v = LESHORT(mld->v2);

		if(v >= numvertexes)
			I_Error("P_LoadLineDefs2: invalid vertex {}", v);
		else
			ld->v2 = &vertexes[v];

		ld->sidenum[0] = LESHORT(mld->sidenum[0]);
		ld->sidenum[1] = LESHORT(mld->sidenum[1]);

		if(ld->sidenum[0] >= numsides)
			ld->sidenum[0] = R_NOSIDE;
		if(ld->sidenum[1] >= numsides)
			ld->sidenum[1] = R_NOSIDE;

		P_AdjustLine (ld);
	}

	Res_ReleaseResource(lump);
}

//
// P_LoadSideDefs
//
// killough 4/4/98: split into two functions
void P_LoadSideDefs (const ResourceId lump)
{
	numsides = P_MapLumpLength(lump) / sizeof(mapsidedef_t);
	sides = Z_Calloc<side_t>(numsides, PU_LEVEL);
}


//
// P_GetColorFromTextureName
//
// Converts a texture name to an ARGB8888 value.
// The texture name should contain 4 hexadecimal byte values
// in the following order: alpha, red, green, blue.
//
argb_t P_GetColorFromTextureName(const char* name)
{
	// work around name not being a properly terminated string
	const OLumpName name2 = name;

	unsigned long value = strtoul(name2.c_str(), NULL, 16);

	const int a = (value >> 24) & 0xFF;
	const int r = (value >> 16) & 0xFF;
	const int g = (value >> 8) & 0xFF;
	const int b = value & 0xFF;

	return argb_t(a, r, g, b);
}

// killough 4/4/98: delay using texture names until
// after linedefs are loaded, to allow overloading.
// killough 5/3/98: reformatted, cleaned up

void P_LoadSideDefs2 (const ResourceId lump)
{
	auto* data = P_CacheMapLump<mapsidedef_t>(lump, PU_STATIC);

	for (int i = 0; i < numsides; i++)
	{
		mapsidedef_t* msd = data + i;
		side_t* sd = sides + i;
		sector_t* sec;

		sd->textureoffset = LESHORT(msd->textureoffset)<<FRACBITS;
		sd->rowoffset = LESHORT(msd->rowoffset)<<FRACBITS;
		sd->linenum = -1;
		sd->sector = sec = &sectors[LESHORT(msd->sector)];

		// killough 4/4/98: allow sidedef texture names to be overloaded
		// killough 4/11/98: refined to allow colormaps to work as wall
		// textures if invalid as colormaps but valid as textures.

		map_format.post_process_sidedef_special(sd, msd, sec, i);
	}
	Res_ReleaseResource(lump);
}

//
// P_LoadBlockMap
//
// [RH] Changed this some
//
void P_LoadBlockMap (const ResourceId lump)
{
	blockmap = blockmap_t::load(lump);

	// clear out mobj chains
	blocklinks = Z_Calloc<AActor*>(blockmap.size(), PU_LEVEL);
}

/*
* @brief P_GenerateUniqueMapFingerPrint
*
* Creates a unique map fingerprint used to identify a unique map.
* Based on a few key lumps that makes a map unique.
*
* @param maplumpnum - Lump offset number of the specified map
* If it is, use it as part of the map calculation.
*/
void P_GenerateUniqueMapFingerPrint(const OString& mapname)
{
	unsigned int length = 0;

	typedef std::vector<byte> LevelLumps;
	LevelLumps levellumps;

	static constexpr std::array fingerprint_lumps = {
		"THINGS", "LINEDEFS", "SIDEDEFS", "VERTEXES", "SEGS", "SSECTORS", "SECTORS",
	};

	for (const char* lumpname : fingerprint_lumps)
	{
		const ResourceId res_id = Res_GetMapResourceId(lumpname, mapname);
		if (not Res_CheckResource(res_id))
			continue;

		const uint32_t size = Res_GetResourceSize(res_id);
		const byte* bytes = P_CacheMapLump<const byte>(res_id, PU_STATIC);

		// Note: this replicates the upstream behavior of repeating the first
		// byte of each lump rather than appending the whole lump; changing it
		// would change every map fingerprint and break compat databases.
		levellumps.insert(levellumps.end(), size, *bytes);
		length += size;

		Res_ReleaseResource(res_id);
	}

	fhfprint_t fingerprint = W_FarmHash128(levellumps.data(), length);

	::level.level_fingerprint = fingerprint;
}
//
// P_GroupLines
// Builds sector line lists and subsector sector numbers.
// Finds block bounding boxes for sectors.
//
int P_GroupLines()
{
	// look up sector number for each subsector
	for (int i = 0; i < numsubsectors; i++)
	{
		if (subsectors[i].firstline >= static_cast<unsigned int>(numsegs))
			I_Error("subsector[{}].firstline exceeds numsegs ({})", i, numsegs);
		subsectors[i].sector = segs[subsectors[i].firstline].sidedef->sector;
	}

	// count number of lines in each sector
	int total = 0;
	for (auto& line : R_GetLines())
	{
		total++;
		if (!line.frontsector && line.backsector)
		{
			// swap front and backsectors if a one-sided linedef
			// does not have a front sector
			line.frontsector = line.backsector;
			line.backsector = nullptr;
		}

        if (line.frontsector)
            line.frontsector->linecount++;

		if (line.backsector && line.backsector != line.frontsector)
		{
			line.backsector->linecount++;
			total++;
		}
	}

	// build line tables for each sector
	line_t** linebuffer = Z_Malloc<line_t*>(total, PU_LEVEL);
	sector_t* sector = sectors;
	DBoundingBox bbox;
	for (int i = 0 ; i < numsectors ; i++, sector++)
	{
		bbox.ClearBox ();
		sector->lines = linebuffer;
		for (auto& line : R_GetLines())
		{
			if (line.frontsector == sector || line.backsector == sector)
			{
				*linebuffer++ = &line;
				bbox.AddToBox (line.v1->x, line.v1->y);
				bbox.AddToBox (line.v2->x, line.v2->y);
			}
		}
		if (linebuffer - sector->lines != sector->linecount)
			I_Error("P_GroupLines: miscounted");

		// Set the soundorg to the middle of the bounding box.
		// Distribute the division so that we avoid overflow on the addition.
		sector->soundorg[0] = (bbox.Right() / 2)
		                    + (bbox.Left()  / 2);

		sector->soundorg[1] = (bbox.Top()    / 2)
		                    + (bbox.Bottom() / 2);

		// adjust bounding box to map blocks
		sector->blockbox[BOXTOP] = std::min((bbox.Top()-blockmap.originy()+MAXRADIUS)>>MAPBLOCKSHIFT, blockmap.height() - 1);
		sector->blockbox[BOXBOTTOM] = std::max((bbox.Bottom()-blockmap.originy()-MAXRADIUS)>>MAPBLOCKSHIFT, 0);;
		sector->blockbox[BOXRIGHT] = std::min((bbox.Right()-blockmap.originx()+MAXRADIUS)>>MAPBLOCKSHIFT, blockmap.width() - 1);
		sector->blockbox[BOXLEFT] = std::max((bbox.Left()-blockmap.originx()-MAXRADIUS)>>MAPBLOCKSHIFT, 0);
	}
	return total;
}

//
// P_RemoveSlimeTrails()
//
// killough 10/98
//
// Slime trails are inherent to Doom's coordinate system -- i.e. there is
// nothing that a node builder can do to prevent slime trails ALL of the time,
// because it's a product of the integer coodinate system, and just because
// two lines pass through exact integer coordinates, doesn't necessarily mean
// that they will intersect at integer coordinates. Thus we must allow for
// fractional coordinates if we are to be able to split segs with node lines,
// as a node builder must do when creating a BSP tree.
//
// A wad file does not allow fractional coordinates, so node builders are out
// of luck except that they can try to limit the number of splits (they might
// also be able to detect the degree of roundoff error and try to avoid splits
// with a high degree of roundoff error). But we can use fractional coordinates
// here, inside the engine. It's like the difference between square inches and
// square miles, in terms of granularity.
//
// For each vertex of every seg, check to see whether it's also a vertex of
// the linedef associated with the seg (i.e, it's an endpoint). If it's not
// an endpoint, and it wasn't already moved, move the vertex towards the
// linedef by projecting it using the law of cosines. Formula:
//
//      2        2                         2        2
//    dx  x0 + dy  x1 + dx dy (y0 - y1)  dy  y0 + dx  y1 + dx dy (x0 - x1)
//   {---------------------------------, ---------------------------------}
//                  2     2                            2     2
//                dx  + dy                           dx  + dy
//
// (x0,y0) is the vertex being moved, and (x1,y1)-(x1+dx,y1+dy) is the
// reference linedef.
//
// Segs corresponding to orthogonal linedefs (exactly vertical or horizontal
// linedefs), which comprise at least half of all linedefs in most wads, don't
// need to be considered, because they almost never contribute to slime trails
// (because then any roundoff error is parallel to the linedef, which doesn't
// cause slime). Skipping simple orthogonal lines lets the code finish quicker.
//
// Please note: This section of code is not interchangable with TeamTNT's
// code which attempts to fix the same problem.
//
// Firelines (TM) is a Rezistered Trademark of MBF Productions
//

void P_RemoveSlimeTrails()
{
	byte* hit = Z_Calloc<byte>(numvertexes, PU_LEVEL);

	for (int i = 0; i < numsegs; i++)
	{
		const line_t *l = segs[i].linedef;		// The parent linedef

		// We can ignore orthogonal lines
		if (l->slopetype != ST_VERTICAL && l->slopetype != ST_HORIZONTAL)
		{
			vertex_t *v = segs[i].v1;
			do
			{
				if (!hit[v - vertexes])				// If we haven't processed vertex
				{
					hit[v - vertexes] = 1;			// Mark this vertex as processed
					if (v != l->v1 && v != l->v2)	// Exclude endpoints of linedefs
					{
						// Project the vertex back onto the parent linedef
						const int64_t dx2 = (l->dx >> FRACBITS) * (l->dx >> FRACBITS);
						const int64_t dy2 = (l->dy >> FRACBITS) * (l->dy >> FRACBITS);
						const int64_t dxy = (l->dx >> FRACBITS) * (l->dy >> FRACBITS);
						const int64_t s = dx2 + dy2;
						const fixed_t x0 = v->x, y0 = v->y, x1 = l->v1->x, y1 = l->v1->y;
						v->x = static_cast<fixed_t>((dx2 * x0 + dy2 * x1 + dxy * (y0 - y1)) / s);
						v->y = static_cast<fixed_t>((dy2 * y0 + dx2 * y1 + dxy * (x0 - x1)) / s);
					}
				}  // Obsfucated C contest entry:   :)
			} while ((v != segs[i].v2) && (v = segs[i].v2));
		}
	}

	Z_Free(hit);
}

//
// [RH] P_LoadBehavior
//
void P_LoadBehavior (const ResourceId lumpnum)
{
	byte *behavior = P_CacheMapLump<byte>(lumpnum, PU_LEVEL);

	level.behavior = std::make_unique<FBehavior>(behavior, P_MapLumpLength(lumpnum));

	if (!level.behavior->IsGood ())
	{
		level.behavior.reset();
	}
}

// Hash the sector tags across the sectors and linedefs.
void P_InitTagLists(void)
{
	for (int i = numsectors; --i >= 0; )		// Initially make all slots empty.
		sectors[i].firsttag = -1;
	for (int i = numsectors; --i >= 0; )		// Proceed from last to first sector
	{									// so that lower sectors appear first
		int j = static_cast<unsigned>(sectors[i].tag) % static_cast<unsigned>(numsectors);	// Hash func
		sectors[i].nexttag = sectors[j].firsttag;	// Prepend sector to chain
		sectors[j].firsttag = i;
	}

	// killough 4/17/98: same thing, only for linedefs

	for (int i = numlines; --i >= 0; )			// Initially make all slots empty.
		lines[i].firstid = -1;
	for (int i = numlines; --i >= 0; )        // Proceed from last to first linedef
	{									// so that lower linedefs appear first
		int j = static_cast<unsigned>(lines[i].id) % static_cast<unsigned>(numlines);	// Hash func
		lines[i].nextid = lines[j].firstid;	// Prepend linedef to chain
		lines[j].firstid = i;
	}
}


void P_SetupLevelFloorPlane(sector_t *sector)
{
	if (!sector)
		return;

	sector->floorplane.a = sector->floorplane.b = 0;
	sector->floorplane.c = sector->floorplane.invc = FRACUNIT;
	sector->floorplane.d = -sector->floortexz;
	sector->floorplane.sector = sector;
}

void P_SetupLevelCeilingPlane(sector_t *sector)
{
	if (!sector)
		return;

	sector->ceilingplane.a = sector->ceilingplane.b = 0;
	sector->ceilingplane.c = sector->ceilingplane.invc = -FRACUNIT;
	sector->ceilingplane.d = sector->ceilingtexz;
	sector->ceilingplane.sector = sector;
}

//
// P_SetupPlane()
//
// Takes a line with the special property Plane_Align and its facing sector
// and calculates the planar equation for the slope formed by the floor or
// ceiling of this sector.  The equation coefficients are stored in a plane_t
// structure and saved either to the sector's ceilingplan or floorplane.
//
void P_SetupPlane(sector_t* sec, line_t* line, bool floor)
{
	if (!sec || !line || !line->backsector)
		return;

	// Find the vertex comprising the sector that is farthest from the
	// slope's reference line

	int bestdist = 0;
	line_t** probe = sec->lines;
	vertex_t *refvert = (*sec->lines)->v1;

	for (int i = sec->linecount*2; i > 0; i--)
	{
		vertex_t *vert;

		// Do calculations with only the upper bits, because the lower ones
		// are all zero, and we would overflow for a lot of distances if we
		// kept them around.

		if (i & 1)
			vert = (*probe++)->v2;
		else
			vert = (*probe)->v1;
		const int dist = abs (((line->v1->y - vert->y) >> FRACBITS) * (line->dx >> FRACBITS) -
		                      ((line->v1->x - vert->x) >> FRACBITS) * (line->dy >> FRACBITS));

		if (dist > bestdist)
		{
			bestdist = dist;
			refvert = vert;
		}
	}

	const sector_t* refsec = line->frontsector == sec ? line->backsector : line->frontsector;
	plane_t* srcplane = floor ? &sec->floorplane : &sec->ceilingplane;
	const fixed_t srcheight = floor ? sec->floortexz : sec->ceilingtexz;
	const fixed_t destheight = floor ? refsec->floortexz : refsec->ceilingtexz;

	v3float_t p, v1, v2, cross;
	M_SetVec3f(&p, line->v1->x, line->v1->y, destheight);
	M_SetVec3f(&v1, line->dx, line->dy, 0);
	M_SetVec3f(&v2, refvert->x - line->v1->x, refvert->y - line->v1->y, srcheight - destheight);

	M_CrossProductVec3f(&cross, &v1, &v2);
	M_NormalizeVec3f(&cross, &cross);

	// Fix backward normals
	if ((cross.z < 0 && floor == true) || (cross.z > 0 && floor == false))
	{
		cross.x = -cross.x;
		cross.y = -cross.y;
		cross.z = -cross.z;
	}

	srcplane->a = FLOAT2FIXED(cross.x);
	srcplane->b = FLOAT2FIXED(cross.y);
	srcplane->c = FLOAT2FIXED(cross.z);
	srcplane->invc = FLOAT2FIXED(1.f/cross.z);
	srcplane->d = -FixedMul(srcplane->a, line->v1->x) - FixedMul(srcplane->b, line->v1->y) - FixedMul(srcplane->c, destheight);
}

void P_SetupLineSlopes()
{
	for (line_t& line : R_GetLines())
	{
		if ((map_format.getZDoom() && line.special == Plane_Align) ||
		    (line.special >= 340 && line.special <= 347))
		{
			line.special = 0;
			line.id = line.args[2];

			// Floor plane?
			int align_side = line.args[0] & 3;
			if (align_side == 1)
				P_SetupPlane(line.frontsector, &line, true);
			else if (align_side == 2)
				P_SetupPlane(line.backsector, &line, true);

			// Ceiling plane?
			align_side = line.args[1] & 3;
			if (align_side == 0)
				align_side = (line.args[0] >> 2) & 3;

			if (align_side == 1)
				P_SetupPlane(line.frontsector, &line, false);
			else if (align_side == 2)
				P_SetupPlane(line.backsector, &line, false);
		}
	}
}

void P_CopyPlane(const int tag, sector_t& dest, const bool floor)
{
	const int secnum = P_FindSectorFromTag(tag, -1);
	if (secnum == -1)
		return;

	const sector_t& source = R_GetSectors()[secnum];

	if (floor)
		dest.floorplane = source.floorplane;
	else
		dest.ceilingplane = source.ceilingplane;
};

void P_CopyPlane(const int tag, const fixed_t x, const fixed_t y, const bool floor)
{
	sector_t& dest = *P_PointInSubsector(x, y)->sector;
	P_CopyPlane(tag, dest, floor);
}

void P_CopySlopes()
{
	for (line_t& line : R_GetLines())
	{
		if (not (map_format.getZDoom() and line.special == Plane_Copy))
			continue;

		line.special = 0;
		if (line.args[0])
			P_CopyPlane(line.args[0], *line.frontsector, true);
		if (line.args[1])
			P_CopyPlane(line.args[1], *line.frontsector, false);

		if (not line.backsector)
			continue;

		if (line.args[2])
			P_CopyPlane(line.args[2], *line.backsector, true);
		if (line.args[3])
			P_CopyPlane(line.args[3], *line.backsector, false);

		static constexpr int floor_mask = 0b11;
		static constexpr int ceiling_mask = 0b1100;
		enum
		{
			FloorFrontToBack = 0b01,
			FloorBackToFront = 0b10,
			CeilFrontToBack  = 0b0100,
			CeilBackToFront  = 0b1000,
		};

		// other cases are intentionally ignored
		// NOLINTNEXTLINE(bugprone-switch-missing-default-case)
		switch (line.args[4] & floor_mask)
		{
			case FloorFrontToBack:
				line.backsector->floorplane = line.frontsector->floorplane;
				break;
			case FloorBackToFront:
				line.frontsector->floorplane = line.backsector->floorplane;
				break;
		}

		// NOLINTNEXTLINE(bugprone-switch-missing-default-case)
		switch (line.args[4] & ceiling_mask)
		{
			case CeilFrontToBack:
				line.backsector->ceilingplane = line.frontsector->ceilingplane;
				break;
			case CeilBackToFront:
				line.frontsector->ceilingplane = line.backsector->ceilingplane;
				break;
		}
	}
}

void P_SlopeLineToPoint (const int lineid, const fixed_t x, const fixed_t y, const fixed_t z, const bool floor)
{
	int linenum = -1;
	while ((linenum = P_FindLineFromID(lineid, linenum)) != -1)
	{
		const line_t& line = R_GetLines()[linenum];
		sector_t* sec = P_PointOnLineSide(x, y, &line) == 0 ? line.frontsector : line.backsector;

		if (sec == nullptr)
			continue;

		plane_t& plane = floor ? sec->floorplane : sec->ceilingplane;

		v3double_t p;
		p.x = FIXED2DOUBLE(line.v1->x);
		p.y = FIXED2DOUBLE(line.v1->y);
		p.z = P_PlaneZ(FIXED2DOUBLE(line.v1->x), FIXED2DOUBLE(line.v1->y), &plane);

		v3double_t v1;
		v1.x = FIXED2DOUBLE(line.dx);
		v1.y = FIXED2DOUBLE(line.dy);
		v1.z = P_PlaneZ(FIXED2DOUBLE(line.v2->x), FIXED2DOUBLE(line.v2->y), &plane) - p.z;

		v3double_t v2;
		v2.x = FIXED2DOUBLE(x - line.v1->x);
		v2.y = FIXED2DOUBLE(y - line.v1->y);
		v2.z = FIXED2DOUBLE(z) - p.z;

		v3double_t cross;
		M_CrossProductVec3(&cross, &v1, &v2);
		M_NormalizeVec3(&cross, &cross);

		// Fix backward normals
		if ((cross.z < 0 and floor) or (cross.z > 0 and not floor))
		{
			cross.x = -cross.x;
			cross.y = -cross.y;
			cross.z = -cross.z;
		}

		plane.a = DOUBLE2FIXED(cross.x);
		plane.b = DOUBLE2FIXED(cross.y);
		plane.c = DOUBLE2FIXED(cross.z);
		plane.invc = DOUBLE2FIXED(1.0 / cross.z);
		plane.d = -DOUBLE2FIXED(
			(cross.x * FIXED2DOUBLE(x)) +
			(cross.y * FIXED2DOUBLE(y)) +
			(cross.z * FIXED2DOUBLE(z))
		);
	}
}

void P_SetSlope(plane_t& plane, const int xyang_deg, const int zang_deg,
                const fixed_t x, const fixed_t y, const fixed_t z, const bool floor)
{
	angle_t zang;
	if (zang_deg >= 180) // NOLINT(readability-magic-numbers) - I think 180 degrees is obvious
		zang = ANG180 - ANG(1);
	else if (zang_deg <= 0)
		zang = ANG(1);
	else
		zang = ANG(zang_deg);

	if (not floor)
		zang += ANG180;

	zang >>= ANGLETOFINESHIFT;

	const angle_t xyang = ANG(xyang_deg) >> ANGLETOFINESHIFT;

	v3double_t norm;
	norm.x = FIXED2DOUBLE(finecosine[zang]) *
	         FIXED2DOUBLE(finecosine[xyang]);
	norm.y = FIXED2DOUBLE(finecosine[zang]) *
	         FIXED2DOUBLE(finesine[xyang]);
	norm.z = FIXED2DOUBLE(finesine[zang]);

	M_NormalizeVec3(&norm, &norm);

	plane.a = DOUBLE2FIXED(norm.x);
	plane.b = DOUBLE2FIXED(norm.y);
	plane.c = DOUBLE2FIXED(norm.z);
	plane.invc = DOUBLE2FIXED(1.0 / norm.z);
	plane.d = -DOUBLE2FIXED(
		(norm.x * FIXED2DOUBLE(x)) +
		(norm.y * FIXED2DOUBLE(y)) +
		(norm.z * FIXED2DOUBLE(z))
	);
}

void P_VavoomSlope(sector_t& sec, const int id, fixed_t x, fixed_t y, fixed_t z, const bool floor)
{
	for (const line_t* line : sec.getLines())
	{
		if (line->args[0] != id)
			continue;

		const fixed_t height = floor ?  P_FloorHeight(&sec) : P_CeilingHeight(&sec);

		v3double_t v1;
		v1.x = FIXED2DOUBLE(x - line->v2->x);
		v1.y = FIXED2DOUBLE(y - line->v2->y);
		v1.z = FIXED2DOUBLE(z - height);

		v3double_t v2;
		v2.x = FIXED2DOUBLE(x - line->v1->x);
		v2.y = FIXED2DOUBLE(y - line->v1->y);
		v2.z = FIXED2DOUBLE(z - height);

		v3double_t cross;
		M_CrossProductVec3(&cross, &v1, &v2);

		const auto length = M_LengthVec3(cross);
		if (length == 0.0)
		{
			PrintFmt(PRINT_WARNING, "Slope thing at ({},{}) is directly on target line\n", FIXED2INT(x), FIXED2INT(y));
			return;
		}

		M_NormalizeVec3(&cross, &cross);

		if ((cross.z < 0 and floor) or (cross.z > 0 and not floor))
		{
			cross.x = -cross.x;
			cross.y = -cross.y;
			cross.z = -cross.z;
		}

		plane_t& plane = floor ? sec.floorplane : sec.ceilingplane;
		plane.a = DOUBLE2FIXED(cross.x);
		plane.b = DOUBLE2FIXED(cross.y);
		plane.c = DOUBLE2FIXED(cross.z);
		plane.invc = DOUBLE2FIXED(1.0 / cross.z);
		plane.d = -DOUBLE2FIXED(
			(cross.x * FIXED2DOUBLE(x)) +
			(cross.y * FIXED2DOUBLE(y)) +
			(cross.z * FIXED2DOUBLE(z))
		);

		return;
	}
}

enum
{
	Slope_VavoomFloor           = 1500,
	Slope_VavoomCeiling         = 1501,
	Slope_VavoomVertexFloor     = 1504,
	Slope_VavoomVertexCeiling   = 1505,
	Slope_SlopeFloorPointLine   = 9500,
	Slope_SlopeCeilingPointLine = 9501,
	Slope_SetFloorSlope         = 9502,
	Slope_SetCeilingSlope       = 9503,
	Slope_CopyFloorPlane        = 9510,
	Slope_CopyCeilingPlane      = 9511,
};

void P_SetupVertexSlopes(std::span<MapThing> things)
{
	std::array<std::unordered_map<ptrdiff_t, double>, 2> vt_heights;
	static constexpr auto floor_idx = 0;
	static constexpr auto ceil_idx = 1;

	for (auto& mt : things)
	{
		if (spawn_map.contains(mt.type))
			continue;

		if (mt.type != Slope_VavoomVertexCeiling and mt.type != Slope_VavoomVertexFloor)
			continue;

		for (int i = 0; i < numvertexes; i++)
		{
			if (vertexes[i].x == INT2FIXED(mt.x) and vertexes[i].y == INT2FIXED(mt.y))
			{
				if (mt.type == Slope_VavoomVertexCeiling)
					vt_heights[ceil_idx][i] = mt.z;
				else
					vt_heights[floor_idx][i] = mt.z;
			}
		}

		mt.type = 0;
	}

	// don't bother iterating over all sectors if there's nothing to do
	if (vt_heights[0].empty() and vt_heights[1].empty())
		return;

	for (auto& sec : R_GetSectors())
	{
		if (sec.getLines().size() != 3)
			continue;

		const auto vi1 = sec.getLines()[0]->v1 - vertexes;
		const auto vi2 = sec.getLines()[0]->v2 - vertexes;
		const auto vi3 =
			(sec.getLines()[1]->v1 == sec.getLines()[0]->v1 or sec.getLines()[1]->v1 == sec.getLines()[0]->v2) ?
				sec.getLines()[1]->v2 - vertexes :
				sec.getLines()[1]->v1 - vertexes;

		v3double_t vt1;
		vt1.x = FIXED2DOUBLE(vertexes[vi1].x);
		vt1.y = FIXED2DOUBLE(vertexes[vi1].y);

		v3double_t vt2;
		vt2.x = FIXED2DOUBLE(vertexes[vi2].x);
		vt2.y = FIXED2DOUBLE(vertexes[vi2].y);

		v3double_t vt3;
		vt3.x = FIXED2DOUBLE(vertexes[vi3].x);
		vt3.y = FIXED2DOUBLE(vertexes[vi3].y);

		for (int i = 0; i < 2; i++)
		{
			const bool floor = i == floor_idx;
			const auto h1 = vt_heights[i].find(vi1);
			const auto h2 = vt_heights[i].find(vi2);
			const auto h3 = vt_heights[i].find(vi3);

			if (h1 == vt_heights[i].end() and h2 == vt_heights[i].end() and h3 == vt_heights[i].end())
				continue;

			const auto sector_height = floor ? FIXED2DOUBLE(P_FloorHeight(&sec)) : FIXED2DOUBLE(P_CeilingHeight(&sec));
			vt1.z = h1 != vt_heights[i].end() ? h1->second : sector_height;
			vt2.z = h2 != vt_heights[i].end() ? h2->second : sector_height;
			vt3.z = h3 != vt_heights[i].end() ? h3->second : sector_height;

			v3double_t vec1;
			v3double_t vec2;
			if (P_PointOnLineSide(vertexes[vi3].x, vertexes[vi3].y, sec.getLines()[0]) == 0)
			{
				M_SubVec3(&vec1, &vt2, &vt3);
				M_SubVec3(&vec2, &vt1, &vt3);
			}
			else
			{
				M_SubVec3(&vec1, &vt1, &vt3);
				M_SubVec3(&vec2, &vt2, &vt3);
			}

			v3double_t cross;
			M_CrossProductVec3(&cross, &vec1, &vec2);

			const auto length = M_LengthVec3(cross);
			if (length == 0.0)
				continue;

			M_NormalizeVec3(&cross, &cross);

			if ((cross.z < 0 and floor) or (cross.z > 0 and not floor))
			{
				cross.x = -cross.x;
				cross.y = -cross.y;
				cross.z = -cross.z;
			}

			plane_t& plane = floor ? sec.floorplane : sec.ceilingplane;
			plane.a = DOUBLE2FIXED(cross.x);
			plane.b = DOUBLE2FIXED(cross.y);
			plane.c = DOUBLE2FIXED(cross.z);
			plane.invc = DOUBLE2FIXED(1.0/cross.z);
			plane.d = -DOUBLE2FIXED(
				(cross.x * FIXED2DOUBLE(vertexes[vi3].x)) +
				(cross.y * FIXED2DOUBLE(vertexes[vi3].y)) +
				(cross.z * vt3.z)
			);
		}
	}
}

void P_SetupThingSlopes(std::span<MapThing> things)
{
	for (auto& mt : things)
	{
		// TODO: we really need a better way of handling this
		// so we don't have to keep calling .contains all over
		// modern zdoom converts doom and hexen mapthings to a
		// 3rd separate internal type, and when doing that it
		// checks the spawn map a single time per-mapthing in P_LoadThings(2)
		// though their spawn map stores slightly different information
		// we will need to do the 3rd separate type when we add UDMF support anyways
		if (spawn_map.contains(mt.type))
			continue;

		if (not ((mt.type >= Slope_SlopeFloorPointLine and mt.type <= Slope_SetCeilingSlope) or (mt.type == Slope_VavoomFloor) or (mt.type == Slope_VavoomCeiling)))
			continue;

		const fixed_t x = INT2FIXED(mt.x);
		const fixed_t y = INT2FIXED(mt.y);
		sector_t& sec = *P_PointInSubsector(x, y)->sector;
		plane_t* plane;
		bool floor;
		if (mt.type & 1)
		{
			plane = &sec.ceilingplane;
			floor = false;
		}
		else
		{
			plane = &sec.floorplane;
			floor = true;
		}

		if (mt.type <= Slope_VavoomCeiling)
			P_VavoomSlope(sec, mt.thingid, x, y, INT2FIXED(mt.z), floor);
		else if (mt.type <= Slope_SlopeCeilingPointLine)
			P_SlopeLineToPoint(mt.args[0], x, y, P_PlaneZ(x, y, plane) + INT2FIXED(mt.z), floor);
		else
			P_SetSlope(*plane, mt.angle, mt.args[0], x, y, P_PlaneZ(x, y, plane) + INT2FIXED(mt.z), floor);

		mt.type = 0;
	}
	P_SetupVertexSlopes(things);

	for (auto& mt : things)
	{
		if (spawn_map.contains(mt.type))
			continue;

		if (mt.type == Slope_CopyFloorPlane or
			mt.type == Slope_CopyCeilingPlane)
		{
			P_CopyPlane(mt.args[0], INT2FIXED(mt.x), INT2FIXED(mt.y), mt.type == Slope_CopyFloorPlane);
			mt.type = 0;
		}
	}
}

void P_LoadReject(const ResourceId lumpnum, int totallines)
{
	// [SL] 2011-07-01 - Check to see if the reject table is of the proper size
	// If it's empty, the reject table should be ignored when
	// calling P_CheckSight
	// [EB] and if exists, but is too small, pad it with 0s until its the right size
	const auto lumpsize = P_MapLumpLength(lumpnum);
	const uint32_t correctsize = (numsectors * numsectors + 7) / 8;
	// TODO: if we end up using reject to optimize netcodea and it makes a significant difference,
	// build reject lumps when its completely empty
	if (!demoplayback && lumpsize == 0)
	{
		DPrintFmt("Reject matrix is empty and will be ignored.\n");
		rejectempty = true;
	}
	else if (lumpsize < correctsize)
	{
		DPrintFmt("Reject matrix is not valid. It will be padded to the correct size.\n");
		rejectmatrix = Z_Malloc<byte>(correctsize, PU_LEVEL);
		const byte* rejectdata = P_CacheMapLump<byte>(lumpnum, PU_STATIC);
		memcpy(rejectmatrix, rejectdata, lumpsize);
		Res_ReleaseResource(lumpnum);
		memset(rejectmatrix + lumpsize, 0, correctsize - lumpsize);
		// vanilla doom just reads pass the edge of the reject table if its too small
		// so we replace the start of the padding with what would likely have been in memory
		// when playing on MS-DOS
		if (demoplayback) {
			uint32_t rejectpad[4] =
			{
				0,       // Size
				0,       // Part of z_zone block header
				50,      // PU_LEVEL
				0x1d4a11 // DOOM_CONST_ZONEID
			};

			rejectpad[0] = ((totallines * 4 + 3) & ~3) + 24;
			byte* dest = rejectmatrix + lumpsize;

			for (uint32_t i = 0; i < (correctsize - lumpsize) && i < sizeof(rejectpad); i++)
			{
				uint32_t byte_num = i % 4;
				*dest = (rejectpad[i / 4] >> (byte_num * 8)) & 0xff;
				dest++;
			}
		}
	}
	else
	{
		rejectmatrix = P_CacheMapLump<byte>(lumpnum, PU_LEVEL);
	}
}

void P_ValidateMap(const OString& mapname)
{
	// TODO: this will need to be updated for UDMF and/or an internal nodebuilder
	// UDMF has a different set of lumps, and a nodebuilder could create some of the missing lumps
	const auto checkMapLump = [&mapname](const char* name) {
		if (not Res_CheckResource(Res_GetMapResourceId(name, mapname)))
			I_Error("{} lump is missing for map {}\n", name, level.mapname);
	};

	checkMapLump("THINGS"  );
	checkMapLump("LINEDEFS");
	checkMapLump("SIDEDEFS");
	checkMapLump("VERTEXES");
	checkMapLump("SEGS"    );
	checkMapLump("SSECTORS");
	checkMapLump("NODES"   );
	checkMapLump("SECTORS" );
	checkMapLump("REJECT"  );
	checkMapLump("BLOCKMAP");
}

} // namespace


//
// P_FitNodeBox
//
// Widens box to cover every seg vertex under child, fitting the boxes of the
// nodes beneath it on the way.
//
void P_FitNodeBox(unsigned int child, fixed_t* box)
{
	if (child & NF_SUBSECTOR)
	{
		const subsector_t& sub = subsectors[child == std::numeric_limits<unsigned int>::max() ? 0 : child & ~NF_SUBSECTOR];
		for (unsigned int i = 0; i < sub.numlines; i++)
		{
			const seg_t& seg = segs[sub.firstline + i];
			for (const vertex_t* v : { seg.v1, seg.v2 })
			{
				box[BOXLEFT] = std::min(box[BOXLEFT], v->x);
				box[BOXRIGHT] = std::max(box[BOXRIGHT], v->x);
				box[BOXBOTTOM] = std::min(box[BOXBOTTOM], v->y);
				box[BOXTOP] = std::max(box[BOXTOP], v->y);
			}
		}
		return;
	}

	node_t& node = nodes[child];
	for (int side = 0; side < 2; side++)
	{
		P_FitNodeBox(node.children[side], node.bbox[side]);

		box[BOXLEFT] = std::min(box[BOXLEFT], node.bbox[side][BOXLEFT]);
		box[BOXRIGHT] = std::max(box[BOXRIGHT], node.bbox[side][BOXRIGHT]);
		box[BOXBOTTOM] = std::min(box[BOXBOTTOM], node.bbox[side][BOXBOTTOM]);
		box[BOXTOP] = std::max(box[BOXTOP], node.bbox[side][BOXTOP]);
	}
}

//
// P_FitNodeBoundingBoxes
//
// Widens every node's child bounding boxes to contain the seg vertices beneath
// them.
//
void P_FitNodeBoundingBoxes()
{
	if (numnodes <= 0)
		return;

	std::array<fixed_t, 4> root;
	root[BOXTOP] = std::numeric_limits<fixed_t>::min();
	root[BOXBOTTOM] = std::numeric_limits<fixed_t>::max();
	root[BOXLEFT] = std::numeric_limits<fixed_t>::max();
	root[BOXRIGHT] = std::numeric_limits<fixed_t>::min();

	P_FitNodeBox(numnodes - 1, root.data());
}

//
// P_SetupLevel
//
extern polyblock_t **PolyBlockMap;

// [RH] position indicates the start spot to spawn at
void P_SetupLevel (const OString& lumpname, int position)
{
	level.total_monsters = level.respawned_monsters = level.total_items = level.total_secrets =
		level.killed_monsters = level.found_items = level.found_secrets =
		wminfo.maxfrags = 0;
	level.level_fingerprint.clear();
	wminfo.partime = 180;

	if (not savegamerestore)
	{
		for (auto& player : players)
		{
			player.killcount = player.secretcount = player.itemcount = 0;
		}
	}

	// Initial height of PointOfView will be set by player think.
	consoleplayer().viewz = 1;

	// Make sure all sounds are stopped before Z_FreeTags.
	if (not savegamerestore)
	{
		S_Start ();
	}
	else
	{
		// When loading from a snapshot, we stop the sound effects but leave the music going.
		// Once we get through level setup, we decide whether to stop, start, or continue the
		// music based on the snapshot content.
		S_StopAllChannels();
	}

	S_ClearMusInfo();

	// [RH] Clear all ThingID hash chains.
	AActor::ClearTIDHashes ();
	AActor::ClearActorLists();

	// [RH] clear out the mid-screen message
	C_MidPrint (NULL);

	PolyBlockMap = NULL;

	// [AM] So shootthing isn't a wild pointer on map swtich.
	shootthing = NULL;

	DThinker::DestroyAllThinkers ();
	Res_ReleaseLevelResources();
	Z_FreeTags (PU_LEVEL, PU_LEVELMAX);
	g_ValidLevel = false;		// [AM] False until the level is loaded.
	NormalLight.next = NULL;	// [RH] Z_FreeTags frees all the custom colormaps

	// [AM] Every new level starts with fresh netids.
	P_ClearAllNetIds();

	P_ClearHelpers();

	// UNUSED W_Profile ();

	// find map lumps through the resource manager
	const OString mapname(OStringToUpper(lumpname));

	const ResourceId things_res_id   = Res_GetMapResourceId("THINGS", mapname);
	const ResourceId linedefs_res_id = Res_GetMapResourceId("LINEDEFS", mapname);
	const ResourceId sidedefs_res_id = Res_GetMapResourceId("SIDEDEFS", mapname);
	const ResourceId vertexes_res_id = Res_GetMapResourceId("VERTEXES", mapname);
	const ResourceId segs_res_id     = Res_GetMapResourceId("SEGS", mapname);
	const ResourceId ssectors_res_id = Res_GetMapResourceId("SSECTORS", mapname);
	const ResourceId nodes_res_id    = Res_GetMapResourceId("NODES", mapname);
	const ResourceId sectors_res_id  = Res_GetMapResourceId("SECTORS", mapname);
	const ResourceId reject_res_id   = Res_GetMapResourceId("REJECT", mapname);
	const ResourceId blockmap_res_id = Res_GetMapResourceId("BLOCKMAP", mapname);
	const ResourceId behavior_res_id = Res_GetMapResourceId("BEHAVIOR", mapname);

	// [RH] Check if this map is Hexen-style.
	//		LINEDEFS and THINGS need to be handled accordingly.
	//		If it is, we also need to distinguish between projectile cross and hit
	HasBehavior = Res_CheckResource(behavior_res_id);
	//oldshootactivation = !HasBehavior;

	// note: most of this ordering is important

	// [RH] Load in the BEHAVIOR lump
	if (level.behavior != NULL)
	{
		level.behavior.reset();
	}

	// [Blair] Create map fingerprint
	P_GenerateUniqueMapFingerPrint(mapname);

	// [EB] check that all lumps are present and in the correct order
	// so we can give useful error messages
	P_ValidateMap(mapname);

	if (HasBehavior)
	{
		P_LoadBehavior (behavior_res_id);
		map_format.P_ApplyZDoomMapFormat();
	}
	else
	{
		map_format.P_ApplyDefaultMapFormat();
	}

    level.time = 0;

	P_LoadVertexes (vertexes_res_id);
	P_LoadSectors (sectors_res_id);
	P_LoadSideDefs (sidedefs_res_id);
	if (!HasBehavior)
		P_LoadLineDefs (linedefs_res_id);
	else
		P_LoadLineDefs2 (linedefs_res_id);	// [RH] Load Hexen-style linedefs
	P_LoadSideDefs2 (sidedefs_res_id);
	P_FinishLoadingLineDefs ();
	P_LoadBlockMap (blockmap_res_id);

	const nodetype_t nodetype = P_MapLumpLength(nodes_res_id) > 0 ?
	                            P_CheckNodeType(nodes_res_id) :
	                            P_CheckNodeType(ssectors_res_id);

	// Extended and GL nodes store their split vertices in fixed point, already on
	// their linedefs, where vanilla nodes round them to whole map units.
	bool extendednodes = false;

	switch (nodetype) {
		case nodetype_t::XNOD:
		case nodetype_t::ZNOD:
			P_LoadExtendedNodes(nodes_res_id, nodetype);
			extendednodes = true;
			break;

		case nodetype_t::XGLN:
		case nodetype_t::ZGLN:
		case nodetype_t::XGL2:
		case nodetype_t::ZGL2:
		case nodetype_t::XGL3:
		case nodetype_t::ZGL3:
			P_LoadExtendedNodes(ssectors_res_id, nodetype);
			extendednodes = true;
			break;

		case nodetype_t::DEEP:
			P_LoadSubsectors<mapsubsector_deepbsp_t>(ssectors_res_id);
			P_LoadNodes<mapnode_deepbsp_t>(nodes_res_id);
			P_LoadSegs<mapseg_deepbsp_t>(segs_res_id);
			break;

		default:
			P_LoadSubsectors<mapsubsector_t>(ssectors_res_id);
			P_LoadNodes<mapnode_t>(nodes_res_id);
			P_LoadSegs<mapseg_t>(segs_res_id);
	}

	P_LoadReject(reject_res_id, P_GroupLines());

	// [SL] don't move seg vertices if compatibility is cruical. Extended nodes
	// have no slime trails to remove: their split vertices were never rounded off
	// their linedefs.
	if (not demoplayback and not extendednodes)
		P_RemoveSlimeTrails();

	// After the slime trail fix, which moves seg vertices.
	P_FitNodeBoundingBoxes();

	P_SetupLineSlopes();

    po_NumPolyobjs = 0;

	P_InitTagLists();   // killough 1/30/98: Create xref tables for tags

	P_ClearSkyPickers();
	P_ClearStackLinks();

	if (!HasBehavior)
		P_LoadThings (things_res_id);
	else
		P_LoadThings2 (things_res_id, position);	// [RH] Load Hexen-style things

	// Sky pickers and stacked-sector pairs can only be resolved once every
	// SkyViewpoint / stack point has spawned.
	P_ResolveSkyPickers();
	P_ResolveStackLinks();

	P_CopySlopes();

	if (!HasBehavior)
		P_TranslateTeleportThings(); // [RH] Assign teleport destination TIDs

    PO_Init ();

    if (serverside)
    {
		for (auto& player : players)
		{
			SV_PreservePlayer(player);

			if (player.ingame())
			{
				// if deathmatch, randomly spawn the active players
				// denis - this function checks for deathmatch internally
				G_DeathMatchSpawnPlayer(player);
			}
		}
    }

	// clear special respawning queue
	itemrespawnque = {};

	// killough 3/26/98: Spawn icon landings:
	P_SpawnBrainTargets();

	// set up world state
	P_SetupWorldState();

	P_SetupHelpers();

	// build subsector connect matrix
	//	UNUSED P_ConnectSubsectors ();

#ifdef CLIENT_APP
	// preload graphics
	if (precache)
		R_PrecacheLevel ();
#endif

	// [AM] Level is now safely loaded.
	g_ValidLevel = true;

	// Don't make up for the time the load took by running tics faster.
	D_DiscardElapsedTime();
}

// c++11 semantics moves vector on return
static std::vector<spriteinfo_t*> P_GetSpriteInfos ()
{
	std::vector<spriteinfo_t*> infos;
	for(auto it = sprnames.begin();it != sprnames.end();++it)
	{
		spriteinfo_t* spriteinfo = Z_Malloc<spriteinfo_t>(PU_STATIC);
		spriteinfo->sprite = Z_StrDup(it->second.data(), PU_STATIC);
		spriteinfo->spritenum = it->first;
		infos.push_back(spriteinfo);
	}
	std::sort(infos.begin(), infos.end(), [](spriteinfo_t* lhs, spriteinfo_t* rhs) {
		return lhs->spritenum < rhs->spritenum;
	});
	return infos;
}

//
// P_Init
//
void P_Init (void)
{
	P_InitSwitchList ();
	Res_ReadAnimationDefinitions ();
	// code below ASSUMES the sprites are in-order rather than passing an order down-ward
	std::vector<spriteinfo_t*> infos = P_GetSpriteInfos ();
	R_InitSprites(infos);
	InitTeamInfo();
	P_InitHorde();
}

//
// P_SetTransferHeightBlends
//
// Reads the texture name from the mapsidedef for the given side. If the
// texture name matches the name of a valid Boom colormap lump, the
// sidedef's texture value is cleared and the colormap's blend color
// value is used for the appropriate sector blend. If the texture name
// is an ARGB value in hexadecimal, that value is used for the appropriate
// sector blend.
//
void P_SetTransferHeightBlends(side_t* sd, const mapsidedef_t* msd)
{
	sector_t* sec = &sectors[LESHORT(msd->sector)];

	// for each of the texture tiers (bottom, middle, and top)
	for (int i = 0; i < 3; i++)
	{
		ResourceId* res_id_ptr = nullptr;
		argb_t* blend_color;
		OString texture_name;

		if (i == 0)				// bottom textures
		{
			res_id_ptr = &sd->bottomtexture;
			blend_color = &sec->bottommap;
			texture_name = OStringToUpper(msd->bottomtexture, 8);
		}
		else if (i == 1)		// mid textures
		{
			res_id_ptr = &sd->midtexture;
			blend_color = &sec->midmap;
			texture_name = OStringToUpper(msd->midtexture, 8);
		}
		else					// top textures
		{
			res_id_ptr = &sd->toptexture;
			blend_color = &sec->topmap;
			texture_name = OStringToUpper(msd->toptexture, 8);
		}

		*blend_color = argb_t(0, 255, 255, 255);
		*res_id_ptr = ResourceId::INVALID_ID;

		const int colormap_index = R_ColormapNumForName(texture_name.c_str());
		if (colormap_index != 0)
		{
			*blend_color = R_BlendForColormap(colormap_index);
		}
		else
		{
			*res_id_ptr = Res_GetTextureResourceId(texture_name, WALL, false);
			if (not Res_CheckResource(*res_id_ptr))
			{
				if (strnicmp(texture_name.c_str(), "WATERMAP", 8) == 0)
					*blend_color = argb_t(0x80, 0, 0x4F, 0xA5);
				else
					*blend_color = P_GetColorFromTextureName(texture_name.c_str());
			}
		}
	}
}

//

void P_SetTextureNoErr(ResourceId* texture, unsigned int *color, const OString& name)
{
	*texture = Res_GetTextureResourceId(name, WALL, false);
	if (not Res_CheckResource(*texture))
	{
		*texture = ResourceId::INVALID_ID;

		// Res_GetTextureResourceId treats "-" as no texture,
		// and parsing it as hex would turn blank tiers on Static_Init
		// lines into a black light color (0 brightness sectors).
		if (name.size() == 1 and name.c_str()[0] == '-')
			return;

		char name2[9];
		char *stop;
		strncpy (name2, name.c_str(), 8);
		name2[8] = 0;
		*color = strtoul (name2, &stop, 16);
	}
}

CVAR_FUNC_IMPL(sv_intermissionlimit)
{
	if (G_IsCoopGame() && var < 10) {
		var.Set(10.0);	// Force to 10 seconds minimum
	} else if (var < 1) {
		var.RestoreDefault();
	}

	level.inttimeleft = var;
}
