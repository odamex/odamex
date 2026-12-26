// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// Copyright (C) 2023 by Andrew Apted.
// Copyright (C) 2026 by The Odamex Team.
//
// Software voxel rendering based on the original work by Andrew Apted,
// https://gitlab.com/andwj/voxel-rend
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
//  Software voxel rendering.
//
//-----------------------------------------------------------------------------

#include "odamex.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <deque>
#include <filesystem>
#include <limits>
#include <numbers>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "cmdlib.h"
#include "m_bbox.h"
#include "m_fileio.h"
#include "oscanner.h"
#include "r_context.h"
#include "r_interp.h"
#include "r_local.h"
#include "r_voxel.h"
#include "resources/res_main.h"
#include "z_zone.h"

EXTERN_CVAR(r_voxels)
EXTERN_CVAR(r_voxeldir)
EXTERN_CVAR(sv_allowvoxels)
extern fixed_t FocalLengthX;
extern fixed_t FocalLengthY;

namespace
{
constexpr int VX_MAX_FRAMES = 29;
constexpr int VX_BACKSLASH_FRAME = 27;
constexpr size_t VX_SPRITE_NAME_LENGTH = 4;
constexpr size_t VX_FRAME_NAME_LENGTH = 5;
constexpr size_t KVX_HEADER_PREFIX_SIZE = 28;
constexpr size_t KVX_HEADER_SIZE = 40;
constexpr size_t KVX_PALETTE_SIZE = 768;
constexpr size_t KVX_MAX_X_OFFSETS = 260;
constexpr double VX_DEGREES_PER_CIRCLE = 360.0;
constexpr double VX_DEGREES_PER_HALF_CIRCLE = 180.0;
constexpr double VX_MAX_VIEWER_PITCH_DEGREES = 89.0;
constexpr double VX_ANGLE_UNITS_PER_CIRCLE = 4294967296.0;
constexpr fixed_t VX_MINZ = 1 * FRACUNIT;
constexpr fixed_t VX_MAX_DIST = 2048 * FRACUNIT;
constexpr fixed_t VX_NEAR_RADIUS = 512 * FRACUNIT;
constexpr fixed_t VX_Z_OFFSET = -3 * FRACUNIT;
constexpr angle_t VX_MAX_VIEWER_YAW = ANG45;
constexpr fixed_t VX_MAX_PITCH_SLOPE = FRACUNIT / 3;
constexpr double VX_MIN_PITCH_DZ = static_cast<double>(FRACUNIT) / 8.0;
constexpr double VX_NEAR_VERTICAL_HORIZ = static_cast<double>(FRACUNIT) / 4.0;

struct VoxelModel
{
	int x_size = 0;
	int y_size = 0;
	int z_size = 0;
	fixed_t x_pivot = 0;
	fixed_t y_pivot = 0;
	fixed_t z_pivot = 0;
	bool fromLocalDirectory = false;
	std::vector<int> offsets;
	std::vector<byte> data;
};
} // namespace

// A projected voxel model for the current view.
struct voxelvis_t
{
	const VoxelModel* model = nullptr;
	angle_t angle = 0;
	// View-space position of the model's top-left (x = 0, y = 0) corner.
	fixed_t topLeftX = 0;
	fixed_t topLeftY = 0;
	// Model rotation relative to the view direction.
	fixed_t cosine = 0;
	fixed_t sine = 0;
	fixed_t pitchSlope = 0;
};

namespace
{
struct VoxelRenderOptions
{
	std::string voxelName;
	angle_t angleOffset = 0;
	fixed_t xOffset = 0;
	fixed_t yOffset = 0;
	fixed_t zOffset = 0;
	int placedSpin = 0;
	int droppedSpin = 0;
	bool hasPlacedSpin = false;
	bool hasDroppedSpin = false;
	fixed_t viewerPitchSlopeLimit = 0;
	bool useActorPitch = false;
	bool fromVoxelDef = false;
};

enum VoxelFace
{
	F_LEFT = 0x01,
	F_RIGHT = 0x02,
	F_BACK = 0x04,
	F_FRONT = 0x08,
	F_TOP = 0x10,
	F_BOTTOM = 0x20,
};

std::unordered_map<uint64_t, VoxelModel> g_voxels;
std::unordered_map<uint64_t, VoxelRenderOptions> g_voxelOptions;
// Each slice's projections for the current view, indexed by
// rendercontext_t::index. A slice only ever adds to its own, so the slices can
// project at the same time; the masked pass reads every slice's.
std::array<std::deque<voxelvis_t>, MAXRENDERSLICES> g_visibleVoxels;	// NOLINT(bugprone-throwing-static-initialization) - allocates at startup, where failure is fatal anyway
std::string g_voxelDir;
std::unordered_map<std::string, std::string> g_voxelFiles;

// The viewer's position in the model's own coordinates, for the voxel being
// drawn.
struct VoxelEye
{
	fixed_t x = 0;
	fixed_t y = 0;
};

uint64_t FrameKey(const int32_t spritenum, const int frame)
{
	return (static_cast<uint64_t>(static_cast<uint32_t>(spritenum)) << 32) |
	       static_cast<uint64_t>(static_cast<uint8_t>(frame));
}

angle_t VX_DegreesToAngle(double degrees)
{
	const double unit = std::fmod(degrees, VX_DEGREES_PER_CIRCLE);
	const double wrapped = unit < 0.0 ? (unit + VX_DEGREES_PER_CIRCLE) : unit;
	return static_cast<angle_t>(
	    static_cast<uint64_t>(wrapped * VX_ANGLE_UNITS_PER_CIRCLE / VX_DEGREES_PER_CIRCLE) &
	    std::numeric_limits<uint32_t>::max());
}

fixed_t VX_AngleToSlope(int angle)
{
	if (angle > ANG90)
		return finetangent[0];
	if (angle <= -ANG90)
		return finetangent[(FINEANGLES / 2) - 1];
	return finetangent[(ANG90 - static_cast<angle_t>(angle)) >> ANGLETOFINESHIFT];
}

fixed_t VX_MomentumToSlope(const AActor* thing)
{
	if (not thing)
		return 0;

	const auto mx = static_cast<double>(thing->momx);
	const auto my = static_cast<double>(thing->momy);
	const auto mz = static_cast<double>(thing->momz);
	if (std::abs(mz) < VX_MIN_PITCH_DZ)
		return 0;

	const double horiz = std::sqrt((mx * mx) + (my * my));
	if (horiz < VX_NEAR_VERTICAL_HORIZ)
		return mz > 0.0 ? VX_MAX_PITCH_SLOPE : -VX_MAX_PITCH_SLOPE;

	const double slope = mz / std::max(horiz, 1.0);
	const double fixedSlope = slope * static_cast<double>(FRACUNIT);
	return static_cast<fixed_t>(std::clamp(fixedSlope,
	                                       -static_cast<double>(VX_MAX_PITCH_SLOPE),
	                                       static_cast<double>(VX_MAX_PITCH_SLOPE)));
}

fixed_t VX_ActorPitchSlope(const AActor* thing)
{
	if (not thing)
		return 0;
	if (thing->pitch != 0)
		return VX_AngleToSlope(static_cast<int>(thing->pitch));

	// Inferring pitch from vertical displacement makes floating monsters and
	// bobbing pickups snap and shears their voxel rows apart. Only missiles need
	// trajectory-derived pitch; other actors remain rigid and let position
	// interpolation provide smooth vertical motion.
	return thing->flags & MF_MISSILE ? VX_MomentumToSlope(thing) : 0;
}

enum class VoxelRotationMode
{
	ActorAngle,
	FaceView,
	Spin,
};

struct VoxelRotation
{
	VoxelRotationMode mode = VoxelRotationMode::ActorAngle;
	int spin = 0;
};

bool VX_IsSphericalPowerup(const AActor* thing)
{
	switch (thing->sprite)
	{
	case SPR_PINS:
	case SPR_PINV:
	case SPR_SOUL:
	case SPR_MEGA:
		return true;
	default:
		return false;
	}
}

VoxelRotation VX_RotationForThing(const AActor* thing, const VoxelRenderOptions* opts)
{
	const bool dropped = bool(thing->flags & MF_DROPPED);
	if (opts)
	{
		const bool hasSpin = dropped ? opts->hasDroppedSpin : opts->hasPlacedSpin;
		const int spin = dropped ? opts->droppedSpin : opts->placedSpin;
		if (hasSpin)
			return {.mode = spin == 0 ? VoxelRotationMode::ActorAngle
			                          : VoxelRotationMode::Spin,
			        .spin = spin};
	}

	// These spherical pickups look distorted unless they point at the viewer's
	// actual position instead of merely matching the camera's view angle.
	if (VX_IsSphericalPowerup(thing))
		return {.mode = VoxelRotationMode::FaceView, .spin = 0};

	// Dropped items should retain sprite-like presentation. Check this before
	// the weapon list so dropped weapons do not spin.
	if (dropped)
		return {.mode = VoxelRotationMode::FaceView, .spin = 0};

	// Match Woof's rotating placed-weapon list.
	switch (thing->sprite)
	{
	case SPR_SHOT:
	case SPR_MGUN:
	case SPR_LAUN:
	case SPR_PLAS:
	case SPR_BFUG:
	case SPR_CSAW:
	case SPR_SGN2:
		return {.mode = VoxelRotationMode::Spin, .spin = 4};
	default:
		break;
	}

	if (thing->flags & MF_SPECIAL)
		return {.mode = VoxelRotationMode::FaceView, .spin = 0};

	return {.mode = VoxelRotationMode::ActorAngle, .spin = 0};
}

angle_t VX_ItemRotationAngle(const int degreesPerTic)
{
	// Interpolate the fraction of the current tic so spinning remains smooth at
	// uncapped frame rates. Negative values rotate in the opposite direction.
	// Keep the fraction fixed while gameplay is paused, including freecam.
	const fixed_t amount = not paused and OInterpolation::getInstance().enabled()
	                           ? render_lerp_amount
	                           : FRACUNIT;
	const double time = static_cast<double>(level.time) +
	                    (static_cast<double>(amount) / FRACUNIT);
	return VX_DegreesToAngle(time * degreesPerTic);
}

angle_t VX_ViewerFacingAngle(const fixed_t x, const fixed_t y)
{
	const angle_t viewFacing = viewangle + ANG180;
	const angle_t viewerFacing = R_PointToAngle(x, y) + ANG180;
	const auto delta = static_cast<int32_t>(viewerFacing - viewFacing);
	const auto limit = static_cast<int32_t>(VX_MAX_VIEWER_YAW);
	return viewFacing + static_cast<angle_t>(std::clamp(delta, -limit, limit));
}

fixed_t VX_ViewerPitchSlope(const fixed_t x, const fixed_t y, const fixed_t centerz,
                            const fixed_t limit)
{
	const double dx = static_cast<double>(viewx) - x;
	const double dy = static_cast<double>(viewy) - y;
	const double dz = static_cast<double>(viewz) - centerz;
	const double distance = std::sqrt((dx * dx) + (dy * dy));
	if (distance < 1.0)
		return dz >= 0.0 ? limit : -limit;

	const double slope = dz / distance * FRACUNIT;
	return static_cast<fixed_t>(
	    std::clamp(slope, -static_cast<double>(limit), static_cast<double>(limit)));
}

int VX_FrameIndexForChar(char frameChar)
{
	const auto raw = static_cast<unsigned char>(frameChar);
	const auto up = static_cast<unsigned char>(std::toupper(raw));
	// VOXELDEF uses '^' as a parser-safe alias for the frame after '[' ('\\').
	if (up == '^')
		return VX_BACKSLASH_FRAME;
	const int frame = static_cast<int>(up) - static_cast<int>('A');
	if (frame < 0 or frame >= VX_MAX_FRAMES)
		return -1;
	return frame;
}

// TODO: is this needed separate from ParseNum? that properly checks range errors unlike this
bool VX_ParseNumberToken(const std::string& token, double& out)
{
	char* end = nullptr;
	out = std::strtod(token.c_str(), &end);
	return end != nullptr and * end == '\0';
}

bool VX_ReadNumber(OScanner& os, double& out)
{
	os.mustScan();
	std::string token = os.getToken();
	if (token == "-")
	{
		os.mustScan();
		token = "-" + os.getToken();
	}

	if (not VX_ParseNumberToken(token, out))
	{
		os.warning("Expected numeric value, got '{}'.", token);
		return false;
	}

	return true;
}

void VX_ParseOptions(OScanner& os, VoxelRenderOptions& opts)
{
	while (os.scan())
	{
		if (os.compareToken("}"))
			return;

		const std::string token = os.getToken();
		const std::string option = StdStringToLower(token);
		if (option == "angleoffset")
		{
			os.mustScan();
			if (not os.compareToken("="))
			{
				os.warning("Expected '=' after AngleOffset.");
				continue;
			}
			double degrees = 0.0;
			if (VX_ReadNumber(os, degrees))
				opts.angleOffset = VX_DegreesToAngle(degrees);
			continue;
		}
		if (option == "xoffset" or option == "yoffset" or option == "zoffset")
		{
			os.mustScan();
			if (not os.compareToken("="))
			{
				os.warning("Expected '=' after {}.", token);
				continue;
			}

			double value = 0.0;
			if (not VX_ReadNumber(os, value))
				continue;
			const auto offset = static_cast<fixed_t>(value * FRACUNIT);
			if (option == "xoffset")
				opts.xOffset = offset;
			else if (option == "yoffset")
				opts.yOffset = offset;
			else
				opts.zOffset = offset;
			continue;
		}
		if (option == "spin" or option == "placedspin" or option == "droppedspin")
		{
			os.mustScan();
			if (not os.compareToken("="))
			{
				os.warning("Expected '=' after {}.", token);
				continue;
			}

			double value = 0.0;
			if (not VX_ReadNumber(os, value))
				continue;
			const int speed = static_cast<int>(value);
			if (option == "spin" or option == "placedspin")
			{
				opts.placedSpin = speed;
				opts.hasPlacedSpin = true;
			}
			if (option == "spin" or option == "droppedspin")
			{
				opts.droppedSpin = speed;
				opts.hasDroppedSpin = true;
			}
			continue;
		}
		if (option == "faceviewerpitch")
		{
			os.mustScan();
			if (not os.compareToken("="))
			{
				os.warning("Expected '=' after FaceViewerPitch.");
				continue;
			}

			double degrees = 0.0;
			if (VX_ReadNumber(os, degrees))
			{
				degrees = std::clamp(std::abs(degrees), 0.0, VX_MAX_VIEWER_PITCH_DEGREES);
				opts.viewerPitchSlopeLimit = static_cast<fixed_t>(
				    std::tan(degrees * std::numbers::pi / VX_DEGREES_PER_HALF_CIRCLE) *
				    FRACUNIT);
			}
			continue;
		}
		if (option == "useactorpitch")
		{
			opts.useActorPitch = true;
			continue;
		}
		if (option == "scale")
		{
			os.mustScan();
			if (not os.compareToken("="))
			{
				os.warning("Expected '=' after Scale.");
				continue;
			}

			double value = 0.0;
			if (VX_ReadNumber(os, value))
				os.warning("VOXELDEF option '{}' is not supported and will be ignored.",
				           token);
			continue;
		}
		if (option == "pitchfrommomentum" or option == "useactorroll" or
		    option == "overridepalette")
		{
			os.warning("VOXELDEF option '{}' is not supported and will be ignored.",
			           token);
			continue;
		}

		os.warning("Unknown VOXELDEF option '{}'.", token);
		if (os.scan())
		{
			if (not os.compareToken("}") and os.compareToken("="))
				os.mustScan();
			else
				os.unScan();
		}
	}

	os.warning("Unterminated VOXELDEF option block.");
}

void VX_ParseVoxelDefLump(const ResourceId res_id)
{
	const unsigned len = Res_GetResourceSize(res_id);
	const char* data = len ? Res_LoadResource<char>(res_id, PU_CACHE) : nullptr;
	if (not data or len == 0)
		return;

	const OScannerConfig config = {
	    .lumpName = "VOXELDEF", // lumpName
	    .semiComments = false,  // semiComments
	    .cComments = true,      // cComments
	    .hashComments = false,  // hashComments
	};
	OScanner os = OScanner::openBuffer(config, data, data + len);

	std::unordered_map<std::string, int32_t> spriteByName;
	spriteByName.reserve(sprnames.size());
	for (const auto& [spritenum, spriteName] : sprnames)
		spriteByName[StdStringToUpper(spriteName)] = spritenum;

	while (os.scan())
	{
		std::vector<std::pair<int32_t, int>> targets;
		for (;;)
		{
			std::string token = os.getToken();
			if (token == "=")
				break;

			// OScanner separates bracket punctuation from identifiers. Recombine the
			// final three Doom sprite-frame characters before treating a bare
			// four-character sprite name as an all-frames mapping.
			if (token.size() == VX_SPRITE_NAME_LENGTH and os.scan())
			{
				const std::string suffix = os.getToken();
				if (suffix == "[" or suffix == "^" or suffix == "]")
					token += suffix;
				else
					os.unScan();
			}

			const std::string spriteRef = StdStringToUpper(token);
			if (spriteRef.size() != VX_SPRITE_NAME_LENGTH and
			    spriteRef.size() != VX_FRAME_NAME_LENGTH)
			{
				os.warning("Invalid sprite token '{}' in VOXELDEF entry.", token);
			}
			else
			{
				const std::string spriteName = spriteRef.substr(0, VX_SPRITE_NAME_LENGTH);
				const auto sit = spriteByName.find(spriteName);
				if (sit == spriteByName.end())
				{
					os.warning("Unknown sprite '{}' in VOXELDEF.", spriteName);
				}
				else if (spriteRef.size() == 4)
				{
					for (int frame = 0; frame < VX_MAX_FRAMES; frame++)
						targets.emplace_back(sit->second, frame);
				}
				else
				{
					const int frame = VX_FrameIndexForChar(spriteRef[4]);
					if (frame < 0)
						os.warning("Invalid sprite frame '{}' in VOXELDEF token '{}'.",
						           spriteRef[4], token);
					else
						targets.emplace_back(sit->second, frame);
				}
			}

			if (not os.scan())
				return;
		}

		os.mustScan();
		if (not os.isQuotedString())
		{
			os.warning("Expected quoted voxel name after '='.");
			continue;
		}

		VoxelRenderOptions opts;
		opts.voxelName = os.getToken();
		opts.fromVoxelDef = true;

		if (os.scan())
		{
			if (os.compareToken("{"))
				VX_ParseOptions(os, opts);
			else
				os.unScan();
		}
		if (opts.voxelName.empty() or
		    opts.voxelName.find_first_of("/\\:") != std::string::npos or
		    opts.voxelName.find('\0') != std::string::npos or
		    opts.voxelName.find("..") != std::string::npos)
		{
			os.warning("Invalid voxel name '{}' in VOXELDEF.", opts.voxelName);
			continue;
		}

		for (const auto& [spritenum, frame] : targets)
			g_voxelOptions[FrameKey(spritenum, frame)] = opts;
	}
}

void VX_ParseVoxelDefs()
{
	const ResourceIdList res_ids = Res_GetAllResourceIds(ResourcePath("/GLOBAL/VOXELDEF"));
	for (const ResourceId res_id : res_ids)
		VX_ParseVoxelDefLump(res_id);
}

int VX_PaletteIndex(const byte* pal, int r, int g, int b)
{
	int best = 0;
	int best_dist = std::numeric_limits<int>::max();

	for (int i = 0; i < 256; i++)
	{
		const int dr = r - static_cast<int>(*pal++);
		const int dg = g - static_cast<int>(*pal++);
		const int db = b - static_cast<int>(*pal++);
		const int dist = (dr * dr) + (dg * dg) + (db * db);

		if (dist < best_dist)
		{
			best = i;
			best_dist = dist;
		}
	}

	return best;
}

void VX_CreateRemapTable(const byte* src, std::array<byte, 256>& table)
{
	const byte* pal = Res_LoadResource<byte>(Res_GetResourceId("PLAYPAL", NS_GLOBAL), PU_CACHE);

	for (int c = 0; c < 256; c++)
	{
		const int r = static_cast<int>(*src++) << 2;
		const int g = static_cast<int>(*src++) << 2;
		const int b = static_cast<int>(*src++) << 2;
		table[c] = static_cast<uint8_t>(VX_PaletteIndex(pal, r, g, b));
	}
}

bool VX_RemapSlabColors(VoxelModel& v, int x, int y, const std::array<byte, 256>& table)
{
	const int A = v.offsets[(y * v.x_size) + x];
	const int B = v.offsets[((y + 1) * v.x_size) + x];
	if (A < 0 or B < A or static_cast<size_t>(B) > v.data.size())
		return false;

	auto slab = static_cast<size_t>(A);
	const auto end = static_cast<size_t>(B);

	while (slab < end)
	{
		if (end - slab < 3)
			return false;
		const byte len = v.data[slab + 1];
		slab += 3; // top, length, face
		if (static_cast<size_t>(len) > end - slab)
			return false;

		for (int i = 0; std::cmp_less(i , len); i++, slab++)
			v.data[slab] = table[v.data[slab]];
	}
	return true;
}

// Read little-endian integers from a KVX buffer.
//
// The value is copied out with memcpy rather than read through a cast
// because reading a byte buffer through a pointer to a different type
// breaks strict aliasing, and p is not guaranteed to be aligned for the
// integer type.
//
// Both are undefined behavior, and misaligned loads can fault
// on some platforms, so it's done this way to be portable.
int32_t VX_ReadLong(const byte* p)
{
	int32_t value = 0;
	memcpy(&value, p, sizeof(value));
	return LELONG(value);
}

uint16_t VX_ReadShort(const byte* p)
{
	uint16_t value = 0;
	memcpy(&value, p, sizeof(value));
	return LESHORT(value);
}

bool VX_Decode(const byte* bytes, size_t length, VoxelModel& out)
{
	if (length < KVX_HEADER_SIZE + KVX_PALETTE_SIZE)
		return false;

	const byte* p = bytes;
	p += 4; // num_bytes

	out.x_size = VX_ReadLong(p);
	p += 4;
	out.y_size = VX_ReadLong(p);
	p += 4;
	out.z_size = VX_ReadLong(p);
	p += 4;
	if (out.x_size <= 0 or out.y_size <= 0 or out.z_size <= 0)
		return false;
	if (out.x_size > 255 or out.y_size > 255 or out.z_size > 255)
		return false;
	const size_t tableBytes =
	    KVX_HEADER_PREFIX_SIZE + ((static_cast<size_t>(out.x_size) + 1) * 4) +
	    (static_cast<size_t>(out.x_size) * (static_cast<size_t>(out.y_size) + 1) * 2);
	if (tableBytes > length - KVX_PALETTE_SIZE)
		return false;

	// Pivots are stored as 24.8 fixed point.
	// To get to the 16.16 precision that fixed_t is, we must
	// get all 4 bytes and then left shift by 8 bits.
	// We cast to uint32_t first to avoid left shifting
	// negative signs, which is UB.
	out.x_pivot = static_cast<fixed_t>(static_cast<uint32_t>(VX_ReadLong(p)) << 8);
	p += 4;
	out.y_pivot = static_cast<fixed_t>(static_cast<uint32_t>(VX_ReadLong(p)) << 8);
	p += 4;
	out.z_pivot = static_cast<fixed_t>(static_cast<uint32_t>(VX_ReadLong(p)) << 8);
	p += 4;

	std::array<int, KVX_MAX_X_OFFSETS> xoffsets{};
	for (int x = 0; x <= out.x_size; x++)
	{
		xoffsets[x] = VX_ReadLong(p);
		p += 4;
		if (xoffsets[x] < 0 or std::cmp_greater(xoffsets[x], length))
			return false;
	}

	const int num_offsets = out.x_size * (out.y_size + 1);
	out.offsets.resize(num_offsets);

	int min_offset = std::numeric_limits<int>::max();
	int max_offset = 0;
	for (int x = 0; x < out.x_size; x++)
	{
		for (int y = 0; y <= out.y_size; y++)
		{
			int offset = VX_ReadShort(p);
			p += 2;
			offset += xoffsets[x];
			out.offsets[(y * out.x_size) + x] = offset;
			min_offset = std::min(min_offset, offset);
			max_offset = std::max(max_offset, offset);
		}
	}

	const int data_size = max_offset - min_offset;
	if (data_size <= 0)
		return false;
	if (std::cmp_less(min_offset ,tableBytes - KVX_HEADER_PREFIX_SIZE))
		return false;

	for (int& offset : out.offsets)
		offset -= min_offset;

	const size_t data_start = KVX_HEADER_PREFIX_SIZE + static_cast<size_t>(min_offset);
	if (data_start > length - KVX_PALETTE_SIZE or
	    static_cast<size_t>(data_size) > length - KVX_PALETTE_SIZE - data_start)
		return false;

	out.data.resize(data_size);
	memcpy(out.data.data(), bytes + data_start, data_size);

	std::array<byte, 256> remap_table{};
	VX_CreateRemapTable(bytes + (length - KVX_PALETTE_SIZE), remap_table);

	for (int x = 0; x < out.x_size; x++)
	{
		for (int y = 0; y < out.y_size; y++)
		{
			if (not VX_RemapSlabColors(out, x, y, remap_table))
				return false;
		}
	}

	return true;
}

// Resolve r_voxeldir the same way as other user files: absolute paths and
// paths starting with ./ or ../ are used as-is, anything else is relative to
// the user's write directory rather than the current working directory.
std::string VX_ResolveVoxelDir()
{
	std::string dir = r_voxeldir.str();
	if (dir.empty())
		dir = "voxels";

	return M_CleanPath(M_GetUserFileName(dir));
}

// Scan the voxel dir for files and cache them by their uppercased filename.
// This exhibits the same behavior as looking for WAD filenames on linux
// and windows.
// Only runs once per load (wad change, etc) because listing directories is expensive.
void VX_ScanVoxelDir()
{
	g_voxelFiles.clear();
	if (not M_DirectoryExists(g_voxelDir))
		return;

	try
	{
		for (const auto& entry : std::filesystem::directory_iterator(g_voxelDir))
		{
			if (entry.is_directory())
				continue;

			const std::string filename = entry.path().filename().string();
			g_voxelFiles.emplace(StdStringToUpper(filename), filename);
		}
	}
	catch (const std::filesystem::filesystem_error& e)
	{
		PrintFmt(PRINT_WARNING, "VX_Init: could not read {}: {}\n", g_voxelDir,
		         e.what());
	}
}

// Return the path of the .kvx file for voxelName, or an empty string.
// Never touches disk, because hammering the filesystem once per
// needed sprite frame is expensive.
std::string VX_FindVoxelFile(std::string voxelName)
{
	// Doom's frame after '[' is a backslash, which is a path separator on
	// Windows, so file names use VOXELDEF's '^' alias for it instead.
	if (voxelName.size() == VX_FRAME_NAME_LENGTH and voxelName.back() == '\\')
		voxelName.back() = '^';

	const auto it = g_voxelFiles.find(StdStringToUpper(voxelName + ".kvx"));
	if (it == g_voxelFiles.end())
		return "";

	return M_JoinPath(g_voxelDir, it->second);
}

bool VX_LoadByName(const int32_t spritenum, const int frame, const std::string& voxelName,
                   const VoxelRenderOptions& opts)
{
	std::string resolvedVoxelName = voxelName;
	// VOXELDEF uses '^' as the printable alias for Doom's post-'[' '\\'
	// frame. Apply the same alias to the referenced KVX name, whose lump uses
	// the literal backslash character.
	if (resolvedVoxelName.size() == VX_FRAME_NAME_LENGTH and
	    resolvedVoxelName.back() == '^')
		resolvedVoxelName.back() = '\\';
	const std::string lumpName = StdStringToUpper(resolvedVoxelName);

	// Voxels in loaded resource files: a WAD's VX_START/VX_END markers or an
	// archive's voxels/ directory. The newest resource file wins.
	const ResourceId res_id = Res_GetResourceId(OString(lumpName), NS_VOXELS, true);
	if (Res_CheckResource(res_id))
	{
		const unsigned len = Res_GetResourceSize(res_id);
		if (len == 0)
			return false;

		const byte* bytes = Res_LoadResource<byte>(res_id, PU_CACHE);

		VoxelModel model;
		if (not bytes or not VX_Decode(bytes, len, model))
		{
			PrintFmt(PRINT_WARNING, "VX_Load: failed to decode lump {}\n", lumpName);
			return false;
		}

		g_voxels[FrameKey(spritenum, frame)] = std::move(model);
		g_voxelOptions[FrameKey(spritenum, frame)] = opts;
		return true;
	}

	// Server-provided WAD resources take precedence above and remain usable even
	// when local voxel replacements are disabled.
	const std::string filename = VX_FindVoxelFile(resolvedVoxelName);
	if (filename.empty())
		return false;

	byte* buffer = nullptr;
	const size_t len = M_ReadFile(filename, &buffer);
	if (not buffer or len == 0)
		return false;

	VoxelModel model;
	const bool ok = VX_Decode(buffer, len, model);
	Z_Free(buffer);

	if (not ok)
	{
		PrintFmt(PRINT_WARNING, "VX_Load: failed to decode {}\n", filename);
		return false;
	}

	model.fromLocalDirectory = true;
	g_voxels[FrameKey(spritenum, frame)] = std::move(model);
	g_voxelOptions[FrameKey(spritenum, frame)] = opts;
	return true;
}

bool VX_Load(const int32_t spritenum, const std::string& spriteName, const int frame)
{
	const uint64_t key = FrameKey(spritenum, frame);
	const auto dit = g_voxelOptions.find(key);
	if (dit != g_voxelOptions.end() and dit->second.fromVoxelDef)
	{
		if (VX_LoadByName(spritenum, frame, dit->second.voxelName, dit->second))
			return true;

		PrintFmt(PRINT_WARNING,
		         "VX_Load: VOXELDEF entry '{}' for {}{} was not found, falling back.\n",
		         dit->second.voxelName, spriteName, char('A' + frame));
	}

	VoxelRenderOptions fallback;
	fallback.voxelName = fmt::format("{}{}", spriteName, char('A' + frame));
	fallback.fromVoxelDef = false;
	return VX_LoadByName(spritenum, frame, fallback.voxelName, fallback);
}

const VoxelModel* VX_GetModel(const int32_t spritenum, const int frame)
{
	const auto it = g_voxels.find(FrameKey(spritenum, frame));
	return it == g_voxels.end() ? nullptr : &it->second;
}

const VoxelRenderOptions* VX_GetOptions(const int32_t spritenum, const int frame)
{
	const auto it = g_voxelOptions.find(FrameKey(spritenum, frame));
	return it == g_voxelOptions.end() ? nullptr : &it->second;
}

// The fixed-point scale between s0 at screen x x0 and s1 at x1, at x.
fixed_t VX_LerpScale(const fixed_t s0, const fixed_t s1, const int64_t x0, const int64_t x1,
                     const int64_t x)
{
	if (x1 == x0)
		return s0;
	const int64_t t = ((x - x0) << FRACBITS) / (x1 - x0);
	return static_cast<fixed_t>(s0 + FixedMulWide(static_cast<int64_t>(s1) - s0, t));
}

void VX_DrawSolidShadedColumn(rendercontext_t& ctx, const vissprite_t* spr, const int screenX,
                              const int yl, const int yh, const byte color)
{
	if (yl > yh)
		return;

	drawcolumn_t& dcol = ctx.draw.dcol;

	byte src = color;
	dcol.x = screenX;
	dcol.yl = yl;
	dcol.yh = yh;
	dcol.iscale = 0;
	dcol.texturefrac = 0;
	dcol.colormap = spr->colormap;
	dcol.source = &src;

	if (spr->translation)
	{
		dcol.translation = spr->translation;
		R_DrawTranslatedColumn(ctx);
	}
	else
	{
		R_DrawColumn(ctx);
	}
}

void VX_DrawColumn(rendercontext_t& ctx, const vissprite_t* spr, const VoxelEye& eye, int x, int y)
{
	drawcolumn_t& dcol = ctx.draw.dcol;

	const auto* vv = spr->voxel;
	const auto* v = vv->model;

	const int ofs1 = v->offsets[(y * v->x_size) + x];
	const int ofs2 = v->offsets[((y + 1) * v->x_size) + x];
	if (not(ofs1 < ofs2))
		return;

	int qu_x = 2;
	if (eye.x < (x << FRACBITS))
		qu_x = 0;
	else if (eye.x < ((x + 1) << FRACBITS))
		qu_x = 1;

	int qu_y = 2;
	if (eye.y < (y << FRACBITS))
		qu_y = 0;
	else if (eye.y < ((y + 1) << FRACBITS))
		qu_y = 1;
	const int quadrant = (qu_y * 3) + qu_x;
	if (quadrant == 4)
		return;

	const fixed_t c = vv->cosine;
	const fixed_t s = vv->sine;

	std::array<fixed_t, 4> tx{};
	std::array<fixed_t, 4> ty{};
	tx[0] = vv->topLeftX + (x * c) + (y * s);
	ty[0] = vv->topLeftY + (x * s) - (y * c);
	tx[1] = tx[0] + s;
	ty[1] = ty[0] - c;
	tx[2] = tx[1] + c;
	ty[2] = ty[1] + s;
	tx[3] = tx[0] + c;
	ty[3] = ty[0] + s;

	static const std::array<int, 9> A_corners = {3, 3, 2, 0, -1, 2, 0, 1, 1};
	int idx = A_corners[quadrant];

	const fixed_t Ax0 = tx[idx];
	const fixed_t Ay = ty[idx];
	idx = (idx + 1) & 3;
	const fixed_t Bx0 = tx[idx];
	const fixed_t By = ty[idx];
	idx = (idx + 1) & 3;
	const fixed_t Cx0 = tx[idx];
	const fixed_t Cy = ty[idx];
	idx = (idx + 1) & 3;
	const fixed_t Dx0 = tx[idx];
	const fixed_t Dy = ty[idx];

	if (By < VX_MINZ or Ay < VX_MINZ or Cy < VX_MINZ or Dy < VX_MINZ)
		return;

	const fixed_t A_xscale = FixedDiv(FocalLengthX, Ay);
	const fixed_t B_xscale = FixedDiv(FocalLengthX, By);
	const fixed_t C_xscale = FixedDiv(FocalLengthX, Cy);
	const fixed_t D_xscale = FixedDiv(FocalLengthX, Dy);
	const fixed_t A_yscale = FixedDiv(FocalLengthY, Ay);
	const fixed_t B_yscale = FixedDiv(FocalLengthY, By);
	const fixed_t C_yscale = FixedDiv(FocalLengthY, Cy);
	const fixed_t D_yscale = FixedDiv(FocalLengthY, Dy);

	const int64_t Ax = centerxfrac + FixedMulWide(Ax0, A_xscale);
	const int64_t Bx = centerxfrac + FixedMulWide(Bx0, B_xscale);
	const int64_t Cx = centerxfrac + FixedMulWide(Cx0, C_xscale);
	const int64_t Dx = centerxfrac + FixedMulWide(Dx0, D_xscale);

	static const std::array<byte, 9> A_faces = {F_BACK,  F_BACK, F_RIGHT, F_LEFT, 0,
	                                            F_RIGHT, F_LEFT, F_FRONT, F_FRONT};
	static const std::array<byte, 9> B_faces = {F_LEFT, 0,       F_BACK, 0,      0,
	                                            0,      F_FRONT, 0,      F_RIGHT};
	const byte A_face = A_faces[quadrant];
	const byte B_face = B_faces[quadrant];

	const bool shadow =
	    bool(spr->mobjflags & MF_SHADOW) or bool(spr->statusflags & SF_INVIS);
	const fixed_t local_y = (y << FRACBITS) - v->y_pivot;
	const fixed_t columnTilt = FixedMul(local_y, vv->pitchSlope);

	// Only the sprite's own columns: a corner close to the camera can project
	// a long way off the screen.
	const int64_t ux_start = std::max<int64_t>(((Ax - 1) | (FRACUNIT - 1)) + 1,
	                                           static_cast<int64_t>(spr->x1) << FRACBITS);
	const int64_t ux_stop = std::min<int64_t>(std::max(Bx, Cx),
	                                          static_cast<int64_t>(spr->x2 + 1) << FRACBITS);

	for (int64_t ux = ux_start; ux < ux_stop; ux += FRACUNIT)
	{
		const int screenX = static_cast<int>(ux >> FRACBITS);
		const fixed_t clip_y1 = (ctx.sprite.mceilingclip[screenX] + 1) << FRACBITS;
		const fixed_t clip_y2 = (ctx.sprite.mfloorclip[screenX] << FRACBITS) - 1;
		if (clip_y2 <= clip_y1)
			continue;

		const fixed_t scale = ux > Bx ? VX_LerpScale(B_yscale, C_yscale, Bx, Cx, ux)
		                              : VX_LerpScale(A_yscale, B_yscale, Ax, Bx, ux);
		if (scale <= 0)
			continue;

		const fixed_t iscale = FixedDiv(FRACUNIT, scale);

		const byte* slab = &v->data[ofs1];
		const byte* end = &v->data[ofs2];

		for (; slab < end;)
		{
			const byte top = *slab++;
			const byte len = *slab++;
			const byte face = *slab++;
			if (len == 0)
				continue;

			const fixed_t top_z = spr->gzt - viewz + columnTilt - (top << FRACBITS);
			const int64_t uy0 = centeryfrac - FixedMulWide(top_z, scale);
			const fixed_t uy1 = static_cast<fixed_t>(std::clamp<int64_t>(uy0, clip_y1, clip_y2));
			const fixed_t uy2 = static_cast<fixed_t>(std::clamp<int64_t>(
			    uy0 + (static_cast<int64_t>(len) * scale), clip_y1, clip_y2));

			// Some viewing angles have no second visible side.  In those cases,
			// rounding can put the center screen column just past Bx; keep using
			// the primary face instead of dropping that column and leaving a seam.
			const byte visible_face = ux > Bx and B_face != 0 ? B_face : A_face;
			const bool has_side =
			    (face & visible_face) != 0 and uy1 < clip_y2 and uy2 > clip_y1;
			if (shadow)
			{
				if (has_side)
				{
					dcol.x = screenX;
					dcol.yl = uy1 >> FRACBITS;
					dcol.yh = uy2 >> FRACBITS;
					if (dcol.yl <= dcol.yh)
						R_DrawFuzzColumn(ctx);
				}
				slab += len;
				continue;
			}

			const bool has_top = (face & F_TOP) != 0 and top_z < 0;
			const bool has_bottom =
			    (face & F_BOTTOM) != 0 and top_z > (static_cast<int>(len) << FRACBITS);

			fixed_t wscale = 0;
			if (has_top or has_bottom)
			{
				if (ux > Cx)
					wscale = VX_LerpScale(C_yscale, B_yscale, Cx, Bx, ux);
				else if (ux > Dx)
					wscale = VX_LerpScale(D_yscale, C_yscale, Dx, Cx, ux);
				else
					wscale = VX_LerpScale(A_yscale, D_yscale, Ax, Dx, ux);
			}

			if (has_top)
			{
				int64_t uy = centeryfrac - FixedMulWide(top_z, wscale);
				uy = ((uy - 1) | (FRACUNIT - 1)) + 1;
				uy = std::clamp<int64_t>(uy, clip_y1, clip_y2);

				VX_DrawSolidShadedColumn(ctx, spr, screenX, static_cast<int>(uy >> FRACBITS),
				                         (uy1 - 1) >> FRACBITS, slab[0]);
			}
			else if (has_bottom)
			{
				int64_t uy = centeryfrac -
				             FixedMulWide(top_z - (static_cast<int>(len) << FRACBITS), wscale);
				uy = std::clamp<int64_t>(uy, clip_y1, clip_y2);

				VX_DrawSolidShadedColumn(ctx, spr, screenX, (uy2 + 1) >> FRACBITS,
				                         static_cast<int>(uy >> FRACBITS), slab[len - 1]);
			}

			if (has_side)
			{
				dcol.x = screenX;
				dcol.yl = uy1 >> FRACBITS;
				dcol.yh = uy2 >> FRACBITS;

				dcol.iscale = iscale;

				// the slab's texel at the first drawn row
				// uy0 can be far above the screen, so this is 64-bit
				// until it is known to be in range
				const int64_t rows = ((static_cast<int64_t>(dcol.yl) << FRACBITS) - uy0) >> FRACBITS;
				int64_t texturefrac = rows * iscale;
				const fixed_t maxfrac = static_cast<fixed_t>(len) << FRACBITS;
				if (texturefrac >= maxfrac)
				{
					slab += len;
					continue;
				}

				int local_yl = dcol.yl;
				int local_yh = dcol.yh;
				if (texturefrac < 0)
				{
					const int64_t cnt = ((((-texturefrac) << FRACBITS) / dcol.iscale) + FRACUNIT - 1) >>
					                    FRACBITS;
					local_yl = static_cast<int>(std::min<int64_t>(local_yl + cnt, local_yh + 1));
					texturefrac += cnt * dcol.iscale;
				}
				dcol.texturefrac = static_cast<fixed_t>(texturefrac);

				const fixed_t endfrac =
				    dcol.texturefrac + ((local_yh - local_yl) * dcol.iscale);
				if (endfrac >= maxfrac)
				{
					const int cnt =
					    (FixedDiv(endfrac - maxfrac - 1, dcol.iscale) + FRACUNIT - 1) >>
					    FRACBITS;
					local_yh -= cnt;
				}

				dcol.yl = local_yl;
				dcol.yh = local_yh;

				if (dcol.yl <= dcol.yh)
				{
					if (spr->translation)
					{
						dcol.translation = spr->translation;
						dcol.colormap = spr->colormap;
						// The legacy column drawer does not modify its source data.
						dcol.source = const_cast<byte*>(slab); // NOLINT
						R_DrawTranslatedColumn(ctx);
					}
					else
					{
						dcol.colormap = spr->colormap;
						// The legacy column drawer does not modify its source data.
						dcol.source = const_cast<byte*>(slab); // NOLINT
						R_DrawColumn(ctx);
					}
				}
			}

			slab += len;
		}
	}
}

// Draw the width x height block of columns starting at (x, y) back to front
// relative to the eye.
//
// The block is split in half along its longer axis -- the far half is drawn
// recursively and the loop continues with the near half.
void VX_RecursiveDraw(rendercontext_t& ctx, vissprite_t* spr, const VoxelEye& eye, int x, int y,
                      int w, int h)
{
	while (w > 1 or h > 1)
	{
		if (w >= h)
		{
			if (eye.x < (((x * 2) + w) << (FRACBITS - 1)))
			{
				VX_RecursiveDraw(ctx, spr, eye, x + (w / 2), y, (w + 1) / 2, h);
				w = w / 2;
			}
			else
			{
				VX_RecursiveDraw(ctx, spr, eye, x, y, w / 2, h);
				x += w / 2;
				w = (w + 1) / 2;
			}
		}
		else
		{
			if (eye.y < (((y * 2) + h) << (FRACBITS - 1)))
			{
				VX_RecursiveDraw(ctx, spr, eye, x, y + (h / 2), w, (h + 1) / 2);
				h = h / 2;
			}
			else
			{
				VX_RecursiveDraw(ctx, spr, eye, x, y, w, h / 2);
				y += h / 2;
				h = (h + 1) / 2;
			}
		}
	}

	VX_DrawColumn(ctx, spr, eye, x, y);
}

bool VX_CheckBBox(const fixed_t* bspcoord)
{
	if (bspcoord[BOXRIGHT] <= viewx - VX_NEAR_RADIUS)
		return false;
	if (bspcoord[BOXLEFT] >= viewx + VX_NEAR_RADIUS)
		return false;
	if (bspcoord[BOXTOP] <= viewy - VX_NEAR_RADIUS)
		return false;
	if (bspcoord[BOXBOTTOM] >= viewy + VX_NEAR_RADIUS)
		return false;
	return true;
}

void VX_SpritesInNode(rendercontext_t& ctx, unsigned int bspnum)
{
	while (not(bspnum & NF_SUBSECTOR))
	{
		const node_t* bsp = &nodes[bspnum];
		if (VX_CheckBBox(bsp->bbox[0]))
			VX_SpritesInNode(ctx, bsp->children[0]);

		if (not VX_CheckBBox(bsp->bbox[1]))
			return;

		bspnum = bsp->children[1];
	}

	// R_AddSprites lights and colours the sprites from the context's current
	// sector, which R_Subsector would have set.
	const sector_t* sector = subsectors[bspnum & ~NF_SUBSECTOR].sector;
	ctx.draw.basecolormap = sector->colormap->maps;
	ctx.bsp.foggy = R_SectorIsFoggy(sector);
	R_AddSprites(ctx, sector, sector->lightlevel, FAKED_Center);
}

bool g_voxelsInitialized = false;
} // namespace

CVAR_FUNC_IMPL(r_voxeldir)
{
	// Check for prior initialization since this callback runs when config is loaded.
	if (not g_voxelsInitialized)
		return;

	if (VX_ResolveVoxelDir() != g_voxelDir)
		VX_Init();
}

void VX_Init()
{
	g_voxels.clear();
	g_voxelOptions.clear();
	for (std::deque<voxelvis_t>& voxels : g_visibleVoxels)
		voxels.clear();
	g_voxelDir = VX_ResolveVoxelDir();
	VX_ScanVoxelDir();
	g_voxelsInitialized = true;

	VX_ParseVoxelDefs();

	for (const auto& [spritenum, spriteName] : sprnames)
	{
		bool contiguous = true;
		for (int frame = 0; frame < VX_MAX_FRAMES; frame++)
		{
			const auto* opts = VX_GetOptions(spritenum, frame);
			if (not contiguous and (not opts or not opts->fromVoxelDef))
				continue;
			if (not VX_Load(spritenum, spriteName, frame))
				contiguous = false;
		}
	}

	PrintFmt(PRINT_HIGH,
	         "VX_Init: loaded {} voxel sprite frames ({} VOXELDEF mappings).\n",
	         g_voxels.size(), g_voxelOptions.size());
}

void VX_ClearVoxels(const rendercontext_t& ctx)
{
	g_visibleVoxels[ctx.index].clear();
}

void VX_NearbySprites(rendercontext_t& ctx)
{
	if (r_voxels and numnodes > 0)
		VX_SpritesInNode(ctx, static_cast<unsigned int>(numnodes - 1));
}

bool VX_HasVoxel(const AActor* thing, const int frame)
{
	if (not r_voxels or not thing)
		return false;

	const VoxelModel* v = VX_GetModel(thing->sprite, frame);
	return v and (sv_allowvoxels or not v->fromLocalDirectory);
}

bool VX_ProjectVoxel(const rendercontext_t& ctx, const AActor* thing, const int frame, vissprite_t* vis)
{
	if (not r_voxels or not thing or not vis or not thing->subsector or
	    not thing->subsector->sector)
		return false;

	const VoxelModel* v = VX_GetModel(thing->sprite, frame);
	if (not v or (not sv_allowvoxels and v->fromLocalDirectory))
		return false;
	const VoxelRenderOptions* opts = VX_GetOptions(thing->sprite, frame);

	const fixed_t gx = vis->gx;
	const fixed_t gy = vis->gy;
	const fixed_t gz = vis->gzb;

	const fixed_t tran_x = gx - viewx;
	const fixed_t tran_y = gy - viewy;
	if (abs(tran_x) > VX_MAX_DIST or abs(tran_y) > VX_MAX_DIST)
		return false;

	fixed_t tx;
	fixed_t ty;
	R_RotatePoint(tran_x, tran_y, ANG90 - viewangle, tx, ty);
	if (ty < VX_MINZ)
		return false;

	angle_t angle = thing->angle;
	const VoxelRotation rotation = VX_RotationForThing(thing, opts);
	switch (rotation.mode)
	{
	case VoxelRotationMode::FaceView:
		angle = VX_ViewerFacingAngle(gx, gy);
		break;
	case VoxelRotationMode::Spin:
		angle = VX_ItemRotationAngle(rotation.spin);
		break;
	case VoxelRotationMode::ActorAngle:
		break;
	}
	if (opts)
		angle += opts->angleOffset;

	const angle_t ang2 = ANG180 - viewangle + angle;
	const fixed_t c = finecosine[ang2 >> ANGLETOFINESHIFT];
	const fixed_t s = finesine[ang2 >> ANGLETOFINESHIFT];
	const fixed_t xOffset = opts ? opts->xOffset : 0;
	const fixed_t yOffset = opts ? opts->yOffset : 0;
	const fixed_t zOffset = opts ? opts->zOffset : 0;
	fixed_t pitchSlope = 0;
	if (opts and opts->viewerPitchSlopeLimit > 0)
	{
		const fixed_t centerz = gz + v->z_pivot -
		                        (static_cast<fixed_t>(v->z_size) << (FRACBITS - 1)) +
		                        zOffset + VX_Z_OFFSET;
		pitchSlope = VX_ViewerPitchSlope(gx, gy, centerz, opts->viewerPitchSlopeLimit);
	}
	else if (opts and opts->useActorPitch)
		pitchSlope = VX_ActorPitchSlope(thing);

	const fixed_t TL_x =
	    tx - FixedMul(v->x_pivot - xOffset, c) - FixedMul(v->y_pivot - yOffset, s);
	const fixed_t TL_y =
	    ty - FixedMul(v->x_pivot - xOffset, s) + FixedMul(v->y_pivot - yOffset, c);

	const fixed_t xs = v->x_size;
	const fixed_t ys = v->y_size;
	const fixed_t BL_x = TL_x + (ys * s);
	const fixed_t BL_y = TL_y - (ys * c);
	const fixed_t TR_x = TL_x + (xs * c);
	const fixed_t TR_y = TL_y + (xs * s);
	const fixed_t BR_x = BL_x + (xs * c);
	const fixed_t BR_y = BL_y + (xs * s);

	int x1 = viewwidth - 1;
	int x2 = 0;
	const std::array<fixed_t, 4> corners_x = {BL_x, BR_x, TL_x, TR_x};
	const std::array<fixed_t, 4> corners_y = {BL_y, BR_y, TL_y, TR_y};
	for (int i = 0; i < 4; i++)
	{
		const fixed_t cx = corners_x[i];
		const fixed_t cy = corners_y[i];
		if (cy < VX_MINZ)
		{
			x1 = 0;
			x2 = viewwidth - 1;
			break;
		}

		const int sx = R_ProjectPointX(cx, cy);
		x1 = std::min(x1, sx);
		x2 = std::max(x2, sx);
	}

	x1 = std::clamp(x1, 0, viewwidth - 1);
	x2 = std::clamp(x2, 0, viewwidth - 1);
	if (x1 > x2)
		return false;

	std::deque<voxelvis_t>& voxels = g_visibleVoxels[ctx.index];
	voxels.push_back({
		.model = v,
		.angle = angle,
		.topLeftX = TL_x,
		.topLeftY = TL_y,
		.cosine = c,
		.sine = s,
		.pitchSlope = pitchSlope,
	});
	vis->voxel = &voxels.back();
	vis->x1 = x1;
	vis->x2 = x2;
	vis->gx = gx;
	vis->gy = gy;
	vis->gzb = gz + zOffset + VX_Z_OFFSET;
	vis->gzt = gz + v->z_pivot + zOffset + VX_Z_OFFSET;

	return true;
}

void VX_DrawVoxel(rendercontext_t& ctx, vissprite_t* spr)
{
	if (not spr or not spr->voxel)
		return;

	const auto* v = spr->voxel->model;
	if (not v)
		return;

	const int* const mfloorclip = ctx.sprite.mfloorclip;
	const int* const mceilingclip = ctx.sprite.mceilingclip;
	while (spr->x1 <= spr->x2 and mfloorclip[spr->x1] - mceilingclip[spr->x1] < 2)
		spr->x1++;
	while (spr->x2 >= spr->x1 and mfloorclip[spr->x2] - mceilingclip[spr->x2] < 2)
		spr->x2--;
	if (spr->x1 > spr->x2)
		return;

	const unsigned int ang = (spr->voxel->angle + ANG90) >> ANGLETOFINESHIFT;
	const fixed_t c = finecosine[ang];
	const fixed_t s = finesine[ang];

	const fixed_t delta_x = viewx - spr->gx;
	const fixed_t delta_y = viewy - spr->gy;

	const VoxelEye eye = {
		.x = v->x_pivot + FixedMul(delta_x, c) + FixedMul(delta_y, s),
		.y = v->y_pivot + FixedMul(delta_x, s) - FixedMul(delta_y, c),
	};

	// The slabs are runs of palette indices, drawn whole, and have no mask
	// or true-color plane.
	drawcolumn_t& dcol = ctx.draw.dcol;
	dcol.masked = true;
	dcol.texturedata = nullptr;
	dcol.argbtexturedata = nullptr;
	dcol.masktexturedata = nullptr;

	VX_RecursiveDraw(ctx, spr, eye, 0, 0, v->x_size, v->y_size);
}
