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
//	D_NETINFO
//
//-----------------------------------------------------------------------------


#include "odamex.h"


#include "cmdlib.h"
#include "d_netinf.h"
#include "v_video.h"
#include "r_draw.h"
#include "r_state.h"
#include "cl_main.h"

EXTERN_CVAR (cl_autoaim)
EXTERN_CVAR (cl_name)
EXTERN_CVAR (cl_colorpreset)
EXTERN_CVAR (cl_color)
EXTERN_CVAR (cl_gender)
EXTERN_CVAR (cl_team)
EXTERN_CVAR (cl_switchweapon)
EXTERN_CVAR (cl_weaponpref_fst)
EXTERN_CVAR (cl_weaponpref_csw)
EXTERN_CVAR (cl_weaponpref_pis)
EXTERN_CVAR (cl_weaponpref_sg)
EXTERN_CVAR (cl_weaponpref_ssg)
EXTERN_CVAR (cl_weaponpref_cg)
EXTERN_CVAR (cl_weaponpref_rl)
EXTERN_CVAR (cl_weaponpref_pls)
EXTERN_CVAR (cl_weaponpref_bfg)
EXTERN_CVAR (cl_predictweapons)

enum
{
	INFO_Name,
	INFO_Autoaim,
	INFO_Color,
	INFO_Team,
	INFO_Gender,
    INFO_Unlag
};


CVAR_FUNC_IMPL(cl_name)
{
	std::string newname(var.str());
	StripColorCodes(newname);

	if (var.str().compare(newname) != 0)
		var.Set(newname.c_str());
}

gender_t D_GenderByName(std::string_view gender)
{
	if (iequals(gender, "female"))
		return GENDER_FEMALE;
	if (iequals(gender, "male"))
		return GENDER_MALE;
	if (iequals(gender, "cyborg"))
		return GENDER_CYBORG;

	return GENDER_OTHER;
}

//
//	[Toke - Teams] D_TeamToInt
//	Convert team string to team integer
//
team_t D_TeamByName(std::string_view team)
{
	for (int i = 0; i < NUMTEAMS; i++)
	{
		TeamInfo* teamInfo = GetTeamInfo(static_cast<team_t>(i));
		if (iequals(team, teamInfo->ColorString))
			return static_cast<team_t>(i);
	}

	if (team == "0"sv)
		return TEAM_BLUE;
	if (team == "1"sv)
		return TEAM_RED;
	if (team == "2"sv)
		return TEAM_GREEN;

	return TEAM_NONE;
}

colorpreset_t D_ColorPreset(std::string_view colorpreset)
{
	using OUtil::CONST_HASH_NO_CASE;
	switch (CONST_HASH_NO_CASE(colorpreset))
	{
		case CONST_HASH_NO_CASE("green"):
			return COLOR_GREEN;
		case CONST_HASH_NO_CASE("indigo"):
			return COLOR_INDIGO;
		case CONST_HASH_NO_CASE("brown"):
			return COLOR_BROWN;
		case CONST_HASH_NO_CASE("red"):
			return COLOR_RED;
		case CONST_HASH_NO_CASE("blue"):
			return COLOR_BLUE;
		case CONST_HASH_NO_CASE("orange"):
			return COLOR_ORANGE;
		case CONST_HASH_NO_CASE("gold"):
			return COLOR_GOLD;
		case CONST_HASH_NO_CASE("jungle green"):
			return COLOR_JUNGLEGREEN;
		case CONST_HASH_NO_CASE("purple"):
			return COLOR_PURPLE;
		case CONST_HASH_NO_CASE("white"):
			return COLOR_WHITE;
		case CONST_HASH_NO_CASE("black"):
			return COLOR_BLACK;
		default:
			return COLOR_CUSTOM;
	}
}


static cvar_t *weaponpref_cvar_map[NUMWEAPONS] = {
	&cl_weaponpref_fst,
	&cl_weaponpref_pis,
	&cl_weaponpref_sg,
	&cl_weaponpref_cg,
	&cl_weaponpref_rl,
	&cl_weaponpref_pls,
	&cl_weaponpref_bfg,
	&cl_weaponpref_csw,
	&cl_weaponpref_ssg,
	nullptr,            // wp_none
};

//
// D_PrepareWeaponPreferenceUserInfo
//
// Copies the weapon order preferences from the cl_weaponpref_* cvars
// to the userinfo struct for the consoleplayer.
//
void D_PrepareWeaponPreferenceUserInfo()
{
	auto& prefs = consoleplayer().userinfo.weapon_prefs;

	for (size_t i = 0; i < NUMWEAPONS; i++)
	{
		// sanitize the weapon preferences
		if (weaponpref_cvar_map[i])
		{
			if (weaponpref_cvar_map[i]->asInt() < 0)
				weaponpref_cvar_map[i]->ForceSet(0.0f);
			if (weaponpref_cvar_map[i]->asInt() >= NUMWEAPONS)
				weaponpref_cvar_map[i]->ForceSet(static_cast<float>(NUMWEAPONS - 1));

			prefs[i] = weaponpref_cvar_map[i]->asInt();
		}
		else
		{
			// Bottom priority - Lower than the lowest value that can be set via the UI.
			prefs[i] = -1;
		}
	}
}

void D_SetupUserInfo(void)
{
	UserInfo* coninfo = &consoleplayer().userinfo;

	std::string netname(cl_name.str());
	StripColorCodes(netname);

	if (netname.length() > MAXPLAYERNAME)
		netname.erase(MAXPLAYERNAME);

	team_t newteam = D_TeamByName(cl_team.str());
	if (newteam == TEAM_NONE){
		cl_team.RestoreDefault();
		newteam = TEAM_BLUE;
	}


	coninfo->netname			= netname;
	coninfo->team				= newteam; // [Toke - Teams]
	coninfo->gender				= D_GenderByName (cl_gender.str());
	const double aimdist_scale = 16384.0; // cl_autoaim to the slope units of aimdist
	coninfo->aimdist			= static_cast<fixed_t>(cl_autoaim * aimdist_scale);
	coninfo->predict_weapons	= (cl_predictweapons != 0);

	// sanitize the weapon switching choice
	if (cl_switchweapon >= WPSW_NUMTYPES || cl_switchweapon < 0)
		cl_switchweapon.ForceSet(WPSW_ALWAYS);
	coninfo->switchweapon = cl_switchweapon.asEnum<weaponswitch_t>();

	// Copies the updated cl_weaponpref* cvars to coninfo->weapon_prefs[]
	D_PrepareWeaponPreferenceUserInfo();

	coninfo->colorpreset = D_ColorPreset (cl_colorpreset.str());

	// set the color in a pixel-format neutral way
	coninfo->color = V_GetColorFromString(cl_color);

	// update color translation
	if (!demoplayback && !connected)
		R_BuildPlayerTranslation(cmdstate.GetConsolePlayerId(), coninfo->color, coninfo->colorpreset);
}

void D_UserInfoChanged (cvar_t *cvar)
{
	if (gamestate != GS_STARTUP && !connected)
		D_SetupUserInfo();

	if (connected)
		CL_SendUserInfo(messenger.Reliable().Obtain());
}

FArchive &operator<< (FArchive &arc, UserInfo &info)
{
	arc << info.netname;
	arc << info.team;
	arc << info.aimdist;
	arc << info.predict_weapons;
	arc << info.colorpreset;
	arc << info.color;
	arc << info.gender;
	arc << info.switchweapon;
	arc << info.weapon_prefs;

	return arc;
}

FArchive &operator>> (FArchive &arc, UserInfo &info)
{
	arc >> info.netname;
	arc >> info.team;
	arc >> info.aimdist;
	arc >> info.predict_weapons;
	arc >> info.colorpreset;
	arc >> info.color;
	arc >> info.gender;
	arc >> info.switchweapon;
	arc >> info.weapon_prefs;

	return arc;
}
