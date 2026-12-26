// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// Copyright (C) 1998-2006 by Randy Heit (ZDoom 1.22).
// Copyright (C) 2000-2006 by Sergey Makovkin (CSDoom .62).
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
//	Additional status bar stuff
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include <stdlib.h>
#include <math.h>

#include <algorithm>
#include <sstream>

#include "cmdlib.h"
#include "cl_demo.h"
#include "cl_main.h"
#include "d_items.h"
#include "i_video.h"
#include "v_video.h"
#include "v_text.h"
#include "v_font.h"
#include "z_zone.h"
#include "i_system.h"
#include "i_time.h"
#include "st_stuff.h"
#include "hu_drawers.h"
#include "hu_elements.h"
#include "p_ctf.h"
#include "cl_parse.h"
#include "cl_vote.h"
#include "g_levelstate.h"
#include "g_gametype.h"
#include "c_bind.h"
#include "p_horde.h"
#include "c_dispatch.h"
#include "hu_speedometer.h"
#include "am_map.h"
#include "g_multikill.h"
#include "g_spree.h"

static const char* medipatches[] = {"MEDIA0", "PSTRA0"};
static const char* armorpatches[] = {"ARM1A0", "ARM2A0"};
static const char* ammopatches[] = {"CLIPA0", "SHELA0", "CELLA0", "ROCKA0"};
static const char* bigammopatches[] = {"AMMOA0", "SBOXA0", "CELPA0", "BROKA0"};
static const char* flaghomepatches[NUMTEAMS] = {"FLAGIC2B", "FLAGIC2R", "FLAGIC2G"};
static const char* flagtakenpatches[NUMTEAMS] = {"FLAGIC3B", "FLAGIC3R", "FLAGIC3G"};
static const char* flagreturnpatches[NUMTEAMS] = {"FLAGIC4B", "FLAGIC4R", "FLAGIC4G"};
static const char* flagdroppatches[NUMTEAMS] = {"FLAGIC5B", "FLAGIC5R", "FLAGIC5G"};
static const char* livespatches[NUMTEAMS] = {"ODALIVEB", "ODALIVER", "ODALIVEG"};

static int widest_num, num_height;
static lumpHandle_t medi[ARRAY_LENGTH(::medipatches)];
static lumpHandle_t armors[ARRAY_LENGTH(::armorpatches)];
static lumpHandle_t ammos[ARRAY_LENGTH(::ammopatches)];
static lumpHandle_t bigammos[ARRAY_LENGTH(::bigammopatches)];
static lumpHandle_t flagiconteam;
static lumpHandle_t flagiconteamoffense;
static lumpHandle_t flagiconteamdefense;
lumpHandle_t line_leftempty;
lumpHandle_t line_leftfull;
lumpHandle_t line_centerempty;
lumpHandle_t line_centerleft;
lumpHandle_t line_centerright;
lumpHandle_t line_centerfull;
lumpHandle_t line_rightempty;
lumpHandle_t line_rightfull;
static lumpHandle_t FlagIconHome[NUMTEAMS];
static lumpHandle_t FlagIconReturn[NUMTEAMS];
static lumpHandle_t FlagIconTaken[NUMTEAMS];
static lumpHandle_t FlagIconDropped[NUMTEAMS];
static lumpHandle_t LivesIcon[NUMTEAMS];
static lumpHandle_t ToastIcon[NUMMODS];
static lumpHandle_t ToastSpreeR;
static lumpHandle_t ToastSpreeM;
static lumpHandle_t ToastSpreeL;
static lumpHandle_t ToastSpreeArrow;

extern int		st_faceindex;
extern byte		*Ranges;

extern NetDemo netdemo;

using PathFreeList = std::vector<const Texture**>;

/**
 * @brief Stores pointers to status bar objects that should be freed on shutdown.
 */
PathFreeList freelist;

int V_TextScaleXAmount();
int V_TextScaleYAmount();

EXTERN_CVAR(hud_demoprotos)
EXTERN_CVAR(hud_scale)
EXTERN_CVAR(hud_bigfont)
EXTERN_CVAR(hud_timer)
EXTERN_CVAR(hud_speedometer)
EXTERN_CVAR(hud_targetcount)
EXTERN_CVAR(hud_transparency)
EXTERN_CVAR(hud_anchoring)
EXTERN_CVAR(hud_demobar)
EXTERN_CVAR(hud_extendedinfo)
EXTERN_CVAR(sv_fraglimit)
EXTERN_CVAR(sv_teamsinplay)
EXTERN_CVAR(g_lives)
EXTERN_CVAR(sv_scorelimit);
EXTERN_CVAR(sv_warmup)
EXTERN_CVAR(hud_feedtime)
EXTERN_CVAR(hud_feedobits)
EXTERN_CVAR(g_horde_waves)
EXTERN_CVAR(g_roundlimit)
EXTERN_CVAR(hud_hordeinfo_debug)
EXTERN_CVAR(g_preroundreset)
EXTERN_CVAR(cl_showsprees)
EXTERN_CVAR(cl_showofflinesprees)
EXTERN_CVAR(sv_showsprees)
EXTERN_CVAR(cl_showmultikills)
EXTERN_CVAR(cl_showofflinemultikills)
EXTERN_CVAR(sv_showmultikills)

void ST_unloadNew()
{
	// Do nothing - let our handles stale on their own.
}

void ST_initNew()
{
	int widest = 0;

	// denis - todo - security - these patches have unchecked dimensions
	// ie, if a patch has a 0 width/height, it may cause a divide by zero
	// somewhere else in the code. we download wads, so this is an issue!

	for (size_t i = 0; i < ARRAY_LENGTH(::tallnum); i++)
	{
		const Texture* talli = W_ResolvePatchHandle(::tallnum[i]);
		if (talli->width() > widest)
			widest = talli->width();
	}

	for (size_t i = 0; i < ARRAY_LENGTH(::medipatches); i++)
		::medi[i] = W_CachePatchHandle(medipatches[i], PU_STATIC, SPRITE);

	for (size_t i = 0; i < ARRAY_LENGTH(::armorpatches); i++)
		::armors[i] = W_CachePatchHandle(armorpatches[i], PU_STATIC, SPRITE);

	for (size_t i = 0; i < ARRAY_LENGTH(::ammopatches); i++)
	{
		::ammos[i] = W_CachePatchHandle(ammopatches[i], PU_STATIC, SPRITE);
		::bigammos[i] = W_CachePatchHandle(bigammopatches[i], PU_STATIC, SPRITE);
	}

	for (size_t i = 0; i < NUMTEAMS; i++)
	{
		::FlagIconHome[i] = W_CachePatchHandle(::flaghomepatches[i], PU_STATIC, GRAPHICS);
		::FlagIconTaken[i] = W_CachePatchHandle(::flagtakenpatches[i], PU_STATIC, GRAPHICS);
		::FlagIconReturn[i] = W_CachePatchHandle(::flagreturnpatches[i], PU_STATIC, GRAPHICS);
		::FlagIconDropped[i] = W_CachePatchHandle(::flagdroppatches[i], PU_STATIC, GRAPHICS);
		::LivesIcon[i] = W_CachePatchHandle(::livespatches[i], PU_STATIC, GRAPHICS);
	}

	::widest_num = widest;
	::num_height = W_ResolvePatchHandle(::tallnum[0])->mHeight;

	::flagiconteam = W_CachePatchHandle("FLAGIT", PU_STATIC);
	::flagiconteamoffense = W_CachePatchHandle("FLAGITO", PU_STATIC);
	::flagiconteamdefense = W_CachePatchHandle("FLAGITD", PU_STATIC);

	::line_leftempty = W_CachePatchHandle("ODABARLE", PU_STATIC, GRAPHICS);
	::line_leftfull = W_CachePatchHandle("ODABARLF", PU_STATIC, GRAPHICS);
	::line_centerempty = W_CachePatchHandle("ODABARCE", PU_STATIC, GRAPHICS);
	::line_centerleft = W_CachePatchHandle("ODABARCL", PU_STATIC, GRAPHICS);
	::line_centerright = W_CachePatchHandle("ODABARCR", PU_STATIC, GRAPHICS);
	::line_centerfull = W_CachePatchHandle("ODABARCF", PU_STATIC, GRAPHICS);
	::line_rightempty = W_CachePatchHandle("ODABARRE", PU_STATIC, GRAPHICS);
	::line_rightfull = W_CachePatchHandle("ODABARRF", PU_STATIC, GRAPHICS);

	for (size_t i = 0; i < NUMMODS; i++)
	{
		::ToastIcon[i] = W_CachePatchHandle(fmt::sprintf("ODAMOD%lu", i), PU_STATIC);
	}

	::ToastSpreeR = W_CachePatchHandle("DIGSPRER", PU_STATIC);
	::ToastSpreeM = W_CachePatchHandle("DIGSPREM", PU_STATIC);
	::ToastSpreeL = W_CachePatchHandle("DIGSPREL", PU_STATIC);

	::ToastSpreeArrow = W_CachePatchHandle("DIG62", PU_STATIC);
}

void ST_DrawNum (int x, int y, DCanvas *scrn, int num)
{
	char digits[11], *d;
	const Texture* minus = W_ResolvePatchHandle(negminus);

	if (num < 0)
	{
		if (hud_scale)
		{
			scrn->DrawLucentTextureCleanNoMove(minus, x, y);
			x += CleanXfac * minus->mWidth;
		}
		else
		{
			scrn->DrawLucentTexture(minus, x, y);
			x += minus->mWidth;
		}
		num = -num;
	}

	snprintf (digits, 11, "%d", num);

	d = digits;
	while (*d)
	{
		if (*d >= '0' && *d <= '9')
		{
			const Texture* numpatch = W_ResolvePatchHandle(tallnum[*d - '0']);
			if (hud_scale)
			{
				scrn->DrawLucentTextureCleanNoMove(numpatch, x, y);
				x += CleanXfac * numpatch->mWidth;
			}
			else
			{
				scrn->DrawLucentTexture(numpatch, x, y);
				x += numpatch->mWidth;
			}
		}
		d++;
	}
}

void ST_DrawNumRight (int x, int y, DCanvas *scrn, int num)
{
	int d = abs(num);
	const int xscale = hud_scale ? CleanXfac : 1;

	do {
		x -= W_ResolvePatchHandle(tallnum[d % DECIMAL_BASE])->mWidth * xscale;
	} while (d /= DECIMAL_BASE);

	if (num < 0)
		x -= W_ResolvePatchHandle(negminus)->mWidth * xscale;

	ST_DrawNum (x, y, scrn, num);
}

/**
 * Draw a bar on the screen.
 *
 * @param normalcolor Bar color.  Uses text colors (i.e. CR_RED).
 * @param value Value of the bar.
 * @param total Maximum value of the bar.
 * @param x Unscaled leftmost X position to draw from.
 * @param y Unscaled topmost Y position to draw from.
 * @param width Width of the bar in unscaled pixels.
 * @param reverse If true, the bar is drawn with the 'baseline' on the right.
 * @param cutleft True if you want the left end of the bar to not have a cap.
 * @param cutright True if you want the right end of the bar to not have a cap.
 */
void ST_DrawBar (int normalcolor, unsigned int value, unsigned int total,
				 int x, int y, int width, bool reverse = false,
				 bool cutleft = false, bool cutright = false) {
	const int xscale = hud_scale ? CleanXfac : 1;

	if (normalcolor > NUM_TEXT_COLORS || normalcolor == CR_GREY) {
		normalcolor = CR_RED;
	}

	if (width < (4 * xscale)) {
		width = 4 * xscale;
	}
	width -= (width % (2 * xscale));

	const int bar_width = width / (2 * xscale);

	int bar_filled;
	if (value == 0) {
		// Bar is forced empty.
		bar_filled = 0;
	} else if (value >= total) {
		// Bar is forced full.
		bar_filled = bar_width;
	} else {
		bar_filled = (value * bar_width) / total;
		if (bar_filled == 0) {
			// Bar is prevented from being empty.
			bar_filled = 1;
		} else if (bar_filled >= bar_width) {
			// Bar is prevented from being full.
			bar_filled = bar_width - 1;
		}
	}

	V_ColorMap = translationref_t(Ranges + normalcolor * 256);
	for (int i = 0;i < bar_width;i++) {
		const Texture* texture = nullptr;
		if (!reverse) {
			if (i == 0 && !cutleft) {
				if (bar_filled == 0) {
					texture = W_ResolvePatchHandle(line_leftempty);
				} else {
					texture = W_ResolvePatchHandle(line_leftfull);
				}
			} else if (i == bar_width - 1 && !cutright) {
				if (bar_filled == bar_width) {
					texture = W_ResolvePatchHandle(line_rightfull);
				} else {
					texture = W_ResolvePatchHandle(line_rightempty);
				}
			} else {
				if (i == bar_filled - 1) {
					texture = W_ResolvePatchHandle(line_centerleft);
				} else if (i < bar_filled) {
					texture = W_ResolvePatchHandle(line_centerfull);
				} else {
					texture = W_ResolvePatchHandle(line_centerempty);
				}
			}
		} else {
			if (i == 0 && !cutleft) {
				if (bar_filled == bar_width) {
					texture = W_ResolvePatchHandle(line_leftfull);
				} else {
					texture = W_ResolvePatchHandle(line_leftempty);
				}
			} else if (i == bar_width - 1 && !cutright) {
				if (bar_filled == 0) {
					texture = W_ResolvePatchHandle(line_rightempty);
				} else {
					texture = W_ResolvePatchHandle(line_rightfull);
				}
			} else {
				if (i == (bar_width - bar_filled)) {
					texture = W_ResolvePatchHandle(line_centerright);
				} else if (i >= (bar_width - bar_filled)) {
					texture = W_ResolvePatchHandle(line_centerfull);
				} else {
					texture = W_ResolvePatchHandle(line_centerempty);
				}
			}
		}

		const int xi = x + (i * xscale * 2);
		if (hud_scale) {
			screen->DrawTranslatedTextureCleanNoMove(texture, xi, y);
		} else {
			screen->DrawTranslatedTexture(texture, xi, y);
		}
	}
}

// [AM] Draw the state of voting
void ST_voteDraw (int y) {
	vote_state_t vote_state;
	if (!VoteState::instance().get(vote_state)) {
		return;
	}

	if (not V_FontsReady())
		return;

	int xscale = hud_scale ? CleanXfac : 1;
	int yscale = hud_scale ? CleanYfac : 1;
	const OFont* font = V_GetHudFontSized(8 * yscale);

	// Vote Result/Countdown
	std::ostringstream buffer;
	std::string result_string;
	EColorRange result_color;

	switch (vote_state.result) {
	case VOTE_YES:
		result_string = "VOTE PASSED";
		result_color = CR_GREEN;
		break;
	case VOTE_NO:
		result_string = "VOTE FAILED";
		result_color = CR_RED;
		break;
	case VOTE_INTERRUPT:
		result_string = "VOTE INTERRUPTED";
		result_color = CR_TAN;
		break;
	case VOTE_ABANDON:
		result_string = "VOTE ABANDONED";
		result_color = CR_TAN;
		break;
	case VOTE_UNDEC:
		buffer << "VOTE NOW: " << vote_state.countdown;
		result_string = buffer.str();
		if (vote_state.countdown <= 5 && (I_MSTime() % 1000) < 500) {
			result_color = CR_BRICK;
		} else {
			result_color = CR_GOLD;
		}
		break;
	default:
		return;
	}

	int x1, x2;
	x1 = (I_GetSurfaceWidth() - font->getTextWidth(result_string.c_str())) >> 1;
	screen->DrawFontText(font, result_color, x1, y, result_string.c_str());

	// Votestring - Break lines
	brokenlines_t *votestring = V_BreakLinesFontPixels(
	    font, VIRTUAL_WIDTH * xscale, vote_state.votestring.c_str());
	for (byte i = 0;i < 4;i++) {
		if (votestring[i].width == -1) {
			break;
		}

		x2 = (I_GetSurfaceWidth() - font->getTextWidth(votestring[i].string)) >> 1;
		y += yscale * 8;

		screen->DrawFontText(font, CR_GREY, x2, y, votestring[i].string);
	}
	V_FreeBrokenLines(votestring);

	if (vote_state.result == VOTE_ABANDON) {
		return;
	}

	// Voting Bar
	y += yscale * 8;

	ST_DrawBar(CR_RED, vote_state.no, vote_state.no_needed,
			   (I_GetSurfaceWidth() >> 1) - xscale * 40, y, xscale * 40,
			   true, false, true);
	ST_DrawBar(CR_GREEN, vote_state.yes, vote_state.yes_needed,
			   (I_GetSurfaceWidth() >> 1), y, xscale * 40, false, true);

	// [RV] Show bound keys for YES/NO while vote is undecided
	if (vote_state.result == VOTE_UNDEC)
	{
		// Use the same binding helper as the warmup code
		const std::string yesKey = ::Bindings.GetKeynameFromCommand("vote_yes");
		const std::string noKey = ::Bindings.GetKeynameFromCommand("vote_no");

		// Fallbacks if nothing bound
		const char* yesStr = yesKey.empty() ? "Y" : yesKey.c_str();
		const char* noStr = noKey.empty() ? "N" : noKey.c_str();

		// Match the warmup style (fmt::sprintf + TEXTCOLOR_* tags)
		const std::string hint = fmt::sprintf(
		    "Press %s%s%s for %sYES%s, %s%s%s for %sNO%s", TEXTCOLOR_GOLD, yesStr,
		    TEXTCOLOR_NORMAL, TEXTCOLOR_GREEN, TEXTCOLOR_NORMAL, TEXTCOLOR_GOLD, noStr,
		    TEXTCOLOR_NORMAL, TEXTCOLOR_RED, TEXTCOLOR_NORMAL);

		const int hint_w = font->getTextWidth(hint.c_str());
		int hx = (I_GetSurfaceWidth() - hint_w) >> 1;

		y += yscale * 8; // place one line below the votestring lines
		screen->DrawFontText(font, CR_GRAY, hx, y, hint.c_str());
	}
}

namespace hud {

//
// The centered message column.
//
// The levelstate banner, the spree lines, the multikill line and the stack of
// centered text above the bottom of the screen all share the middle of the
// screen.
// Each drawer claims the rows it uses so the ones that run after it stack
// clear instead of drawing on top.
// Claims last for a single frame and are made in draw order.
//

namespace
{

// First free row from the top, and one past the last free row from the bottom.
int msgColumnTop;
int msgColumnBottom;

} // namespace

// Rows of breathing room to leave between two blocks in the column.
int MessageColumnPad()
{
	return 2 * ::CleanYfac;
}

int MessageColumnTop()
{
	return msgColumnTop;
}

int MessageColumnBottom()
{
	return msgColumnBottom;
}

void ClaimMessageColumnTop(const int bottom)
{
	msgColumnTop = std::max(msgColumnTop, bottom);
}

void ClaimMessageColumnBottom(const int top)
{
	msgColumnBottom = std::min(msgColumnBottom, top);
}

/**
 * @brief Claim the centered stack that grows up from the bottom of the screen.
 *
 * @param iy Height the stack reached, in the unscaled units the HUD uses.
 */
void ClaimBottomStack(const int iy)
{
	const int yscale = std::max(1, int(::hud_scale * ::CleanYfac));
	ClaimMessageColumnBottom(I_GetSurfaceHeight() - (iy * yscale));
}

void ResetMessageColumn()
{
	msgColumnTop = 0;
	msgColumnBottom = I_GetSurfaceHeight();
}

/**
 * @brief This is the number of pixels of viewable space, taking into account
 *        the status bar.  We need to convert this into scaled pixels as
 *        best we can.
 */
static int statusBarY()
{
	const int surfaceWidth = I_GetSurfaceWidth();
	const int surfaceHeight = I_GetSurfaceHeight();

	int stY = surfaceHeight - ST_StatusBarY(surfaceWidth, surfaceHeight);
	if (::hud_scale)
		stY /= ::CleanYfac;

	return stY;
}

/**
 * @brief Sometimes we want the HUD to show round wins and not current round points.
 */
static bool TeamHUDShowsRoundWins()
{
	// If it's not a rounds game, obviously don't show it.
	if (!G_IsRoundsGame())
		return false;

	// If score is a wincon and it's 1, we don't want to display the in-round
	// score since it's always 0-0 except past the end.
	if (G_UsesScorelimit() && ::sv_scorelimit.asInt() == 1)
		return true;

	// In TLMS if there's no fraglimit there's no reason to display frags
	// since team frags are usually an alterantive win condition for when
	// time runs out.
	if (G_IsLivesGame() && G_UsesFraglimit() && ::sv_fraglimit.asInt() == 0)
		return true;

	return false;
}

/**
 * @brief Draw gametype-specific scoreboard, such as flags and lives.
 */
static void drawTeamGametype()
{
	static constexpr int SCREEN_BORDER = 4;
	static constexpr int FLAG_ICON_HEIGHT = 18;
	static constexpr int LIVES_HEIGHT = 12;

	const player_t* plyr = &consoleplayer();
	const int xscale = hud_scale ? CleanXfac : 1;
	const int yscale = hud_scale ? CleanYfac : 1;

	int patchPosY = ::hud_bigfont ? 53 : 43;

	const bool shouldShowScores = G_IsTeamGame();
	const bool shouldShowLives = G_IsLivesGame();

	if (shouldShowScores)
	{
		patchPosY += sv_teamsinplay.asInt() * FLAG_ICON_HEIGHT;
	}
	if (shouldShowLives)
	{
		patchPosY += sv_teamsinplay.asInt() * LIVES_HEIGHT;
	}

	for (int i = 0; i < sv_teamsinplay; i++)
	{
		TeamInfo* teamInfo = GetTeamInfo(static_cast<team_t>(i));
		if (shouldShowScores)
		{
			patchPosY -= FLAG_ICON_HEIGHT;

			const Texture* drawPatch = W_ResolvePatchHandle(::FlagIconTaken[i]);

			if (sv_gametype == GM_CTF && G_IsDefendingTeam(teamInfo->Team))
			{
				switch (teamInfo->FlagData.state)
				{
				case flag_home:
					drawPatch = W_ResolvePatchHandle(::FlagIconHome[i]);
					break;
				case flag_carried:
					if (idplayer(teamInfo->FlagData.flagger).userinfo.team == i)
						drawPatch = W_ResolvePatchHandle(::FlagIconReturn[i]);
					else
						drawPatch = W_ResolvePatchHandle(::FlagIconTaken[i]);
					break;
				case flag_dropped:
					drawPatch = W_ResolvePatchHandle(::FlagIconDropped[i]);
					break;
				default:
					break;
				}
			}

			if (drawPatch != NULL)
			{
				hud::DrawTexture(SCREEN_BORDER, patchPosY, hud_scale, hud::X_RIGHT,
				                 hud::Y_BOTTOM, hud::X_RIGHT, hud::Y_BOTTOM, drawPatch);
			}

			if (plyr->userinfo.team == i)
			{
				const Texture* itpatch = W_ResolvePatchHandle(::flagiconteam);
				if (G_IsSidesGame())
				{
					// Sides games show offense/defense.
					if (G_IsDefendingTeam(consoleplayer().userinfo.team))
						itpatch = W_ResolvePatchHandle(::flagiconteamdefense);
					else
						itpatch = W_ResolvePatchHandle(::flagiconteamoffense);
				}
				hud::DrawTexture(SCREEN_BORDER, patchPosY, hud_scale, hud::X_RIGHT,
				                 hud::Y_BOTTOM, hud::X_RIGHT, hud::Y_BOTTOM, itpatch);
			}

			if (TeamHUDShowsRoundWins())
			{
				ST_DrawNumRight(I_GetSurfaceWidth() - 24 * xscale,
				                I_GetSurfaceHeight() - (patchPosY + 17) * yscale,
				                ::screen, teamInfo->RoundWins);
			}
			else
			{
				ST_DrawNumRight(I_GetSurfaceWidth() - 24 * xscale,
				                I_GetSurfaceHeight() - (patchPosY + 17) * yscale,
				                ::screen, teamInfo->Points);
			}
		}

		if (shouldShowLives)
		{
			patchPosY -= LIVES_HEIGHT;
			hud::DrawTexture(SCREEN_BORDER, patchPosY, hud_scale, hud::X_RIGHT,
			               hud::Y_BOTTOM, hud::X_RIGHT, hud::Y_BOTTOM,
			               W_ResolvePatchHandle(::LivesIcon[i]));

			std::string buffer = fmt::sprintf("%d", teamInfo->LivesPool());
			const int color = (i % 2) ? CR_GOLD : CR_GREY;
			hud::DrawText(SCREEN_BORDER + 12, patchPosY + 3, hud_scale, hud::X_RIGHT,
			              hud::Y_BOTTOM, hud::X_RIGHT, hud::Y_BOTTOM, buffer.c_str(),
			              color);
		}
	}
}

static void drawHordeGametype()
{
	static constexpr int SCREEN_BORDER = 4;
	static constexpr int ABOVE_AMMO = 24;
	const int LINE_SPACING = hud::GetLineHeight(::hud_scale) + 1;
	static constexpr int BAR_BORDER = 5;

	const hordeInfo_t& info = P_HordeInfo();
	const hordeDefine_t& define = G_HordeDefine(info.defineID);

	std::string waverow, killrow;
	if (::g_horde_waves.asInt() != 0)
	{
		waverow = fmt::sprintf("WAVE:%d/%d", info.wave, ::g_horde_waves.asInt());
	}
	else
	{
		waverow = fmt::sprintf("WAVE:%d", info.wave);
	}

	float killPct = 0.0f;
	EColorRange killColor = CR_BRICK;
	if (info.bossHealth)
	{
		killPct = static_cast<float>(info.bossHealth - info.bossDamage) / info.bossHealth;
		killrow = "BOSS";
		killColor = CR_GOLD;
	}
	else
	{
		killPct = static_cast<float>(info.killed()) / define.goalHealth();
		killrow = "HORDE";
		killColor = CR_GREEN;
	}

	const int y = R_StatusBarVisible() ? statusBarY() + SCREEN_BORDER : ABOVE_AMMO;
	hud::DrawText(SCREEN_BORDER, y, ::hud_scale, hud::X_RIGHT, hud::Y_BOTTOM,
	              hud::X_RIGHT, hud::Y_BOTTOM, waverow.c_str(), CR_GREY);
	hud::EleBar(SCREEN_BORDER, y + LINE_SPACING, hud::GetTextWidth("WAVE:0/0", ::hud_scale), ::hud_scale,
	            hud::X_RIGHT, hud::Y_BOTTOM, hud::X_RIGHT, hud::Y_BOTTOM, killPct,
	            killColor);
	hud::DrawText(SCREEN_BORDER, y + LINE_SPACING + BAR_BORDER, ::hud_scale, hud::X_RIGHT,
	              hud::Y_BOTTOM, hud::X_RIGHT, hud::Y_BOTTOM, killrow.c_str(), CR_GREY);

	if (hud_hordeinfo_debug)
	{

		int min, max;
		P_NextSpawnTime(min, max);

		std::string buf, buf2;
		if (info.alive() > define.maxTotalHealth())
		{
			buf2 = "PAUSED";
		}
		else
		{
			buf2 = fmt::sprintf("%d-%d sec", min, max);
		}
		buf = fmt::sprintf("Min HP: %d\nAlive HP: %d\nMax HP: %d\nSpawn: %s",
		                   define.minTotalHealth(), info.alive(), define.maxTotalHealth(),
		                   buf2);
		hud::DrawText(SCREEN_BORDER, 64, ::hud_scale, hud::X_LEFT, hud::Y_BOTTOM,
		              hud::X_LEFT, hud::Y_BOTTOM, buf.c_str(), CR_GREY, false, FACE_DIGITS);

	}
}

static void drawGametype()
{
	if (G_IsTeamGame())
	{
		drawTeamGametype();
		return;
	}
	else if (G_IsHordeMode())
	{
		drawHordeGametype();
		return;
	}
}

size_t proto_selected;

static int ProtoRowColor(int cmd)
{
	// Give each protocol header its own unique color.
	int rowColor = cmd % (NUM_TEXT_COLORS - 2);
	if (rowColor >= CR_WHITE)
	{
		rowColor++;
	}
	if (rowColor >= CR_UNTRANSLATED)
	{
		rowColor++;
	}
	return rowColor;
}

namespace {

int ProtoRowHeight(const char* str, float scale)
{
	int lines = 1;
	for (const char* p = str; *p != '\0'; ++p)
	{
		if (*p == TEXTCOLOR_ESCAPE and *(p + 1) != '\0')
		{
			++p;
			continue;
		}
		if (*p == '\n')
			++lines;
	}
	return lines * hud::GetLineHeight(scale, FACE_DIGITS);
}

} // namespace

/**
 * @brief Draw protocol buffer packets
 */
void drawProtos()
{
	const Protos& protos = CL_GetTicProtos();
	if (protos.size() == 0)
		return;

	proto_selected = std::clamp<size_t>(proto_selected, 0, protos.size() - 1);

	// Starting y is five rows from the top.
	const int top = 7 * 5;
	const float scale = 0.75f;
	const int inputx = 130; // right edge of the recorded PlayerInput
	int y = top;

	const int indent = hud::GetTextWidth(" >", scale, FACE_DIGITS);

	for (Protos::const_iterator it = protos.begin(); it != protos.end(); ++it)
	{
		const bool selected = proto_selected == (it - protos.begin());

		if (selected)
		{
			// Draw arrow
			hud::DrawText(0, y, scale, hud::X_LEFT, hud::Y_TOP, hud::X_LEFT, hud::Y_TOP,
			              " >", CR_GOLD, true, FACE_DIGITS);
		}

		const int rowColor = ProtoRowColor(it->header);

		// Draw name
		hud::DrawText(indent, y, scale, hud::X_LEFT, hud::Y_TOP, hud::X_LEFT, hud::Y_TOP,
		              it->name.c_str(), rowColor, true, FACE_DIGITS);
		y += ProtoRowHeight(it->name.c_str(), scale);

		if (selected)
		{
			// Draw data
			hud::DrawText(indent, y, scale, hud::X_LEFT, hud::Y_TOP, hud::X_LEFT,
			              hud::Y_TOP, it->data.c_str(), CR_WHITE, true, FACE_DIGITS);
			y += ProtoRowHeight(it->data.c_str(), scale);
		}
	}

	// Now draw the recorded PlayerInput.
	y = top;
	hud::DrawText(
	        inputx, y,
	        scale,
	        hud::X_RIGHT,
	        hud::Y_TOP,
	        hud::X_LEFT,
	        hud::Y_TOP,
	        ::msg_info[clc_playerinput].getName(),
	        ProtoRowColor(clc_playerinput),
	        true, FACE_DIGITS);

	y += ProtoRowHeight(::msg_info[clc_playerinput].getName(), scale);
	hud::DrawText(
	        inputx, y,
	        scale,
	        hud::X_RIGHT,
	        hud::Y_TOP,
	        hud::X_LEFT,
	        hud::Y_TOP,
	        ::localcmds[(::gametic - 1) % MAXSAVETICS].DebugString().c_str(),
	        ProtoRowColor(clc_playerinput),
	        true, FACE_DIGITS);
}

// [AM] Draw netdemo state
// TODO: This is ripe for commonizing, but I _need_ to get this done soon.
void drawNetdemo() {
	if (not netdemo.isInPlayback()) {
		return;
	}

	if (!hud_demobar || R_DemoBarInvisible())
		return;

	const int xscale = hud_scale ? CleanXfac : 1;
	const int yscale = hud_scale ? CleanYfac : 1;


	int color = CR_GOLD;
	if (netdemo.isPlaying())
	{
		color = CR_GREEN;
	}

	// Dim the background.
	hud::Dim(1, 41, 74, 13, ::hud_scale,
		hud::X_LEFT, hud::Y_BOTTOM,
		hud::X_LEFT, hud::Y_BOTTOM);

	// Draw demo elapsed time
	hud::DrawText(2, 47, hud_scale,
	              hud::X_LEFT, hud::Y_BOTTOM,
	              hud::X_LEFT, hud::Y_BOTTOM,
	              hud::NetdemoElapsed().c_str(), color, false, FACE_DIGITS);

	// Draw map number/total
	hud::DrawText(74, 47, hud_scale,
	              hud::X_LEFT, hud::Y_BOTTOM,
	              hud::X_RIGHT, hud::Y_BOTTOM,
	              hud::NetdemoMaps().c_str(), CR_BRICK, false, FACE_DIGITS);


	// Draw the bar.
	// TODO: Once status bar notches have been implemented, put map
	//       change times in as notches.
	ST_DrawBar(color, netdemo.calculateTimeElapsed(), netdemo.calculateTotalTime(),
	           2 * xscale, I_GetSurfaceHeight() - 46 * yscale, 72 * xscale);

	if (netdemo.isPaused() && ::hud_demoprotos)
	{
		drawProtos();
	}
}

namespace
{

// How far the HUD moves in from the screen edges: not at all at hud_anchoring
// 1, out to the edges of a centered 4:3 area at hud_anchoring 0.
int HudAnchorOffset()
{
	const float width43 = static_cast<float>(I_GetSurfaceHeight()) * 4.0f / 3.0f;
	const float offset = (static_cast<float>(I_GetSurfaceWidth()) - width43) * 0.5f *
	                     (1.0f - hud_anchoring.value());
	return std::max(0, static_cast<int>(offset));
}

} // namespace

static void drawLevelStats()
{
	if (!G_IsCoopGame())
		return;

	if (AM_ClassicAutomapVisible() || AM_OverlayAutomapVisible())
		return;

	if (R_StatusBarVisible() && HU_ChatMode() != CHAT_INACTIVE)
		return;

	unsigned int xscale = hud_scale ? CleanXfac : 1;
	int num_ax = 0, text_ax = 0;
	if (hud_anchoring.value() < 1.0f)
	{
		num_ax = HudAnchorOffset();
		text_ax = num_ax / xscale;
	}

	std::string line;
	const int LINE_SPACING = hud::GetLineHeight(::hud_scale) + 1;
	int font_offset = 0;
	unsigned int x = R_StatusBarVisible() ? (text_ax + 2) : (text_ax + 10), y = R_StatusBarVisible() ? statusBarY() + 1 : 44;

	if (hud_extendedinfo == 1 || hud_extendedinfo == 3)
	{
		font_offset = 1;
	}

	if (G_IsHordeMode())
	{
		line = fmt::sprintf(TEXTCOLOR_RED "K" TEXTCOLOR_NORMAL " %d",
	                        level.killed_monsters);

		hud::DrawText(x, y, ::hud_scale, hud::X_LEFT,
	                  hud::Y_BOTTOM, hud::X_LEFT, hud::Y_BOTTOM, line.c_str(), CR_GREY, false, FACE_DIGITS);
	}
	else if (hud_extendedinfo >= 3 || !R_StatusBarVisible())
	{
		std::string killrow;
		std::string itemrow;
		std::string secretrow;

		hud::DrawText(x, y, ::hud_scale, hud::X_LEFT,
		              hud::Y_BOTTOM, hud::X_LEFT, hud::Y_BOTTOM, TEXTCOLOR_RED "S", CR_GREY, false, FACE_DIGITS);
		hud::DrawText(x + font_offset, y + LINE_SPACING, ::hud_scale, hud::X_LEFT,
	                  hud::Y_BOTTOM, hud::X_LEFT, hud::Y_BOTTOM, TEXTCOLOR_RED "I", CR_GREY, false, FACE_DIGITS);
		hud::DrawText(x, y + LINE_SPACING * 2, ::hud_scale, hud::X_LEFT,
	                  hud::Y_BOTTOM, hud::X_LEFT, hud::Y_BOTTOM, TEXTCOLOR_RED "K", CR_GREY, false, FACE_DIGITS);

		killrow = fmt::sprintf("%s %d/%d",
		                       (level.killed_monsters >= (level.total_monsters + level.respawned_monsters) ? TEXTCOLOR_YELLOW : TEXTCOLOR_NORMAL),
		   	                   level.killed_monsters,
		   	                   (level.total_monsters + level.respawned_monsters));
		itemrow = fmt::sprintf("%s %d/%d",
		                       (level.found_items >= level.total_items ? TEXTCOLOR_YELLOW : TEXTCOLOR_NORMAL),
		                       level.found_items, level.total_items);
		secretrow = fmt::sprintf("%s %d/%d",
		                         (level.found_secrets >= level.total_secrets ? TEXTCOLOR_YELLOW : TEXTCOLOR_NORMAL),
		                         level.found_secrets, level.total_secrets);

		x += 9 - font_offset * 4;

		hud::DrawText(x, y, ::hud_scale, hud::X_LEFT,
		              hud::Y_BOTTOM, hud::X_LEFT, hud::Y_BOTTOM, secretrow.c_str(), CR_GREY, false, FACE_DIGITS);
		hud::DrawText(x, y + LINE_SPACING, ::hud_scale, hud::X_LEFT,
	                  hud::Y_BOTTOM, hud::X_LEFT, hud::Y_BOTTOM, itemrow.c_str(), CR_GREY, false, FACE_DIGITS);
		hud::DrawText(x, y + LINE_SPACING * 2, ::hud_scale, hud::X_LEFT,
		              hud::Y_BOTTOM, hud::X_LEFT, hud::Y_BOTTOM, killrow.c_str(), CR_GREY, false, FACE_DIGITS);

	}
	else
	{
		line = fmt::sprintf(TEXTCOLOR_RED "K" "%s %d/%d "
					        TEXTCOLOR_RED "I" "%s %d/%d "
					        TEXTCOLOR_RED "S" "%s %d/%d",
		                    (level.killed_monsters >= (level.total_monsters + level.respawned_monsters) ? TEXTCOLOR_YELLOW : TEXTCOLOR_NORMAL),
		                    level.killed_monsters,
		                    (level.total_monsters + level.respawned_monsters),
		                    (level.found_items >= level.total_items ? TEXTCOLOR_YELLOW : TEXTCOLOR_NORMAL),
		                    level.found_items, level.total_items,
		                    (level.found_secrets >= level.total_secrets ? TEXTCOLOR_YELLOW : TEXTCOLOR_NORMAL),
		                    level.found_secrets, level.total_secrets);

		hud::DrawText(x, y, ::hud_scale, hud::X_LEFT,
		    hud::Y_BOTTOM, hud::X_LEFT, hud::Y_BOTTOM, line.c_str(), CR_GREY, false, FACE_DIGITS);
	}

}

// [ML] 9/29/2011: New fullscreen HUD, based on Ralphis's work
void OdamexHUD() {
	// Layout, in HUD units from the bottom corners of the screen.
	static constexpr int NUMBER_X = 48;   // right edge of the health and armor numbers
	static constexpr int ICON_SIZE = 20;  // box the armor icon and face are scaled into
	static constexpr int ICON_X = NUMBER_X + 2 + (ICON_SIZE / 2); // center of that box
	static constexpr int AMMO_ICON_CENTER = 12; // center of the 16x16 ammo icon box
	static constexpr int STATS_Y = 24;    // bottom of the armor number
	static constexpr int KEY_SPACING = 10;

	std::string buf;
	const player_t *plyr = &displayplayer();

	// TODO: I can probably get rid of these invocations once I put a
	//       copy of ST_DrawNumRight into the hud namespace. -AM
	unsigned int y, xscale, yscale;
	xscale = hud_scale ? CleanXfac : 1;
	yscale = hud_scale ? CleanYfac : 1;
	y = I_GetSurfaceHeight() - (num_height + 4) * yscale;

	// HUD element anchoring.
	int num_ax = 0, text_ax = 0, patch_ax = 0;
	if (hud_anchoring.value() < 1.0f)
	{
		num_ax = HudAnchorOffset();
		text_ax = num_ax / xscale;
		patch_ax = num_ax / xscale;
	}

	// Draw Armor if the player has any
	if (plyr->armortype && plyr->armorpoints) {
		const Texture* current_armor = W_ResolvePatchHandle(armors[1]);
		if (plyr->armortype == 1) {
			current_armor = W_ResolvePatchHandle(armors[0]);
		}

		if (current_armor) {
			// Draw Armor type.  Vertically centered against armor number.
			hud::DrawTextureScaled(patch_ax + ICON_X, 32, ICON_SIZE, ICON_SIZE, hud_scale,
			                     hud::X_LEFT, hud::Y_BOTTOM,
			                     hud::X_CENTER, hud::Y_MIDDLE,
			                     current_armor);
		}
		ST_DrawNumRight(num_ax + (NUMBER_X * xscale), y - (ICON_SIZE * yscale), screen,
		                plyr->armorpoints);
	}

	// Draw Doomguy.  Vertically scaled to an area two pixels above and
	// below the health number, and horizontally centered below the armor.
	hud::DrawTextureScaled(patch_ax + ICON_X, 2, ICON_SIZE, ICON_SIZE, hud_scale,
	                     hud::X_LEFT, hud::Y_BOTTOM,
	                     hud::X_CENTER, hud::Y_BOTTOM,
	                     faces[st_faceindex]);
	ST_DrawNumRight(num_ax + (NUMBER_X * xscale), y, screen, plyr->health);

	if (g_lives)
	{
		// Lives are next to doomguy.  Supposed to be vertically-centered with his head.
		int lives_color = CR_GREY;
		if (plyr->lives <= 0)
			lives_color = CR_DARKGREY;

		buf = fmt::sprintf("x%d", plyr->lives);
		hud::DrawText(text_ax + NUMBER_X + 2 + ICON_SIZE + 2, 2 + (ICON_SIZE / 2), hud_scale,
		              hud::X_LEFT, hud::Y_BOTTOM,
		              hud::X_LEFT, hud::Y_MIDDLE, buf.c_str(), lives_color, false);
	}

	// Draw Ammo
	const ammotype_t ammotype = weaponinfo[plyr->readyweapon].ammotype;
	if (ammotype < NUMAMMO) {
		const Texture* ammopatch;
		// Use big ammo if the player has a backpack.
		if (plyr->backpack) {
			ammopatch = W_ResolvePatchHandle(bigammos[ammotype]);
		} else {
			ammopatch = W_ResolvePatchHandle(ammos[ammotype]);
		}

		// Draw ammo.  We have a 16x16 box to the right of the ammo where the
		// ammo type is drawn.
		// TODO: This "scale only if bigger than bounding box" can
		//       probably be commonized, along with "scale only if
		//       smaller than bounding box".
		if (ammopatch->mWidth > 16 or ammopatch->mHeight > 16) {
			hud::DrawTextureScaled(patch_ax + AMMO_ICON_CENTER, AMMO_ICON_CENTER, 16, 16,
			                     hud_scale,
			                     hud::X_RIGHT, hud::Y_BOTTOM,
			                     hud::X_CENTER, hud::Y_MIDDLE,
			                     ammopatch);
		} else {
			hud::DrawTexture(patch_ax + AMMO_ICON_CENTER, AMMO_ICON_CENTER, hud_scale,
			               hud::X_RIGHT, hud::Y_BOTTOM,
			               hud::X_CENTER, hud::Y_MIDDLE,
			               ammopatch);
		}
		ST_DrawNumRight(I_GetSurfaceWidth() - num_ax - 24 * xscale, y, screen, plyr->ammo[ammotype]);
	}

	std::string str;
	int iy = 4;

	if (::hud_timer)
	{
		hud::DrawTimerText(iy, CR_GREY, ::hud_bigfont ? FACE_BIG : FACE_SMALL);
		iy += hud::GetLineHeight(::hud_scale, ::hud_bigfont ? FACE_BIG : FACE_SMALL) + 1;
	}

	iy = hud::DrawRespawnText(iy);

	if (::hud_speedometer and cmdstate.IsSelf())
	{

		buf = fmt::sprintf("%d" TEXTCOLOR_DARKGREY "ups",
		          static_cast<int>(HU_GetPlayerSpeed()));
		hud::DrawText(0, iy, hud_scale, hud::X_CENTER, hud::Y_BOTTOM, hud::X_CENTER,
		              hud::Y_BOTTOM, buf.c_str(), CR_GREY, false, ::hud_bigfont ? FACE_BIG : FACE_SMALL);
		iy += hud::GetLineHeight(::hud_scale, ::hud_bigfont ? FACE_BIG : FACE_SMALL) + 1;

	}

	// Draw other player name, if spying
	hud::DrawText(0, iy, hud_scale, hud::X_CENTER, hud::Y_BOTTOM, hud::X_CENTER,
	              hud::Y_BOTTOM, hud::SpyPlayerName().c_str(), CR_GREY);
	iy += hud::GetLineHeight(::hud_scale) + 1;

	// Draw targeted player names.
	hud::EATargets(0, iy, hud_scale, hud::X_CENTER, hud::Y_BOTTOM, hud::X_CENTER,
	               hud::Y_BOTTOM, 1, hud_targetcount);
	iy += hud::GetLineHeight(::hud_scale) + 1;

	ClaimBottomStack(iy);

	// Draw stat lines.  Vertically aligned with the bottom of the armor
	// number on the other side of the screen.

	// Special 3 line formatting for match duel
	int spreadheight, scoreheight, placeheight;

	if (G_IsMatchDuelGame())
	{
		spreadheight = STATS_Y + (hud::GetLineHeight(::hud_scale, ::hud_bigfont ? FACE_BIG : FACE_SMALL) * 2) + 2;
		scoreheight = STATS_Y + hud::GetLineHeight(::hud_scale, ::hud_bigfont ? FACE_BIG : FACE_SMALL) + 1;
		placeheight = STATS_Y;
	}
	else
	{
		spreadheight = STATS_Y + hud::GetLineHeight(::hud_scale, ::hud_bigfont ? FACE_BIG : FACE_SMALL) + 1;
		scoreheight = STATS_Y;
		placeheight = 0; // No place height drawn if not match duel
	}

	hud::DrawText(text_ax + 4, spreadheight, ::hud_scale, hud::X_RIGHT, hud::Y_BOTTOM, hud::X_RIGHT,
	              hud::Y_BOTTOM, hud::PersonalSpread().c_str(), CR_GREY, false, ::hud_bigfont ? FACE_BIG : FACE_SMALL);
	hud::DrawText(text_ax + 4, scoreheight, ::hud_scale, hud::X_RIGHT, hud::Y_BOTTOM, hud::X_RIGHT,
	              hud::Y_BOTTOM, hud::PersonalScore().c_str(), CR_GREY, false, ::hud_bigfont ? FACE_BIG : FACE_SMALL);

	if (G_IsMatchDuelGame())
	{
		hud::DrawText(text_ax + 4, placeheight, ::hud_scale, hud::X_RIGHT, hud::Y_BOTTOM,
		              hud::X_RIGHT, hud::Y_BOTTOM,
		              hud::PersonalMatchDuelPlacement().c_str(), CR_GREY, false, ::hud_bigfont ? FACE_BIG : FACE_SMALL);
	}


	// Draw keys in coop
	if (G_IsCoopGame()) {
		for (byte i = 0;i < NUMCARDS;i++) {
			if (plyr->cards[i]) {
				hud::DrawTexture(patch_ax + 4 + (i * KEY_SPACING), STATS_Y, hud_scale,
				               hud::X_RIGHT, hud::Y_BOTTOM,
				               hud::X_RIGHT, hud::Y_BOTTOM,
				               keys[i]);
			}
		}
	}

	// Draw gametype scoreboard
	hud::drawGametype();

	// Draw level stats
	if (hud_extendedinfo)
		hud::drawLevelStats();
}

struct drawToast_t
{
	int tic;
	int pid_highlight;
	std::string left;
	bool active_spree;
	int points;
	EColorRange spree_color;
	lumpHandle_t icon;
	std::string right;
};

typedef std::vector<drawToast_t> drawToasts_t;

drawToasts_t g_Toasts;

void DrawToasts()
{
	if (!hud_feedobits)
		return;

	const int fadeDoneTics = (hud_feedtime * static_cast<float>(TICRATE));
	const int fadeOutTics = fadeDoneTics - TICRATE;

	const int TOAST_HEIGHT = hud::GetLineHeight(::hud_scale, FACE_DIGITS) + 2;

	std::string buffer;
	int y = 0;

	const float oldtrans = ::hud_transparency;
	for (const auto& toast : g_Toasts)
	{
		// Fade the toast out.
		int tics = ::gametic - toast.tic;
		if (tics < fadeOutTics)
		{
			::hud_transparency.ForceSet(1.0);
		}
		else if (tics < fadeDoneTics)
		{
			const float trans = Remap(tics, fadeOutTics, fadeDoneTics, 1.0, 0.0);
			::hud_transparency.ForceSet(trans);
		}
		else
		{
			::hud_transparency.ForceSet(0.0);
		}

		int x = 1;

		// Right-hand side.
		hud::DrawText(x, y + 1, hud_scale, hud::X_RIGHT, hud::Y_TOP, hud::X_RIGHT,
		              hud::Y_TOP, toast.right.c_str(), CR_GREY, false, FACE_DIGITS);
		x += hud::GetTextWidth(toast.right.c_str(), ::hud_scale, FACE_DIGITS) + 1;

		// Icon
		const Texture* icon = W_ResolvePatchHandle(toast.icon);
		const double yoff =
		    (static_cast<double>(TOAST_HEIGHT) - static_cast<double>(icon->mHeight)) /
		    2.0;

		hud::DrawTexture(x, y + ceil(yoff), hud_scale, hud::X_RIGHT, hud::Y_TOP,
		               hud::X_RIGHT, hud::Y_TOP, icon, false, true);
		x += icon->mWidth + 1;

			// Draw spree point badge if any
		if (toast.active_spree && cl_showsprees && ((network_game && sv_showsprees) || (!network_game && cl_showofflinesprees)))
		{
			// Draw the arrow
			const Texture* arrow = W_ResolvePatchHandle(ToastSpreeArrow);
			const double ayoff = (static_cast<double>(TOAST_HEIGHT) -
			                      static_cast<double>(arrow->height())) /
			                     2.0;
			hud::DrawTranslatedPatch(x, y + ceil(ayoff), hud_scale, hud::X_RIGHT,
			                         hud::Y_TOP, hud::X_RIGHT, hud::Y_TOP, arrow,
			                         Ranges + toast.spree_color * 256, false, true);

			x += arrow->width();

			// Right
			const Texture* rpatch = W_ResolvePatchHandle(ToastSpreeR);
			const double syoff = (static_cast<double>(TOAST_HEIGHT) -
			                      static_cast<double>(rpatch->height())) /
			                     2.0;
			hud::DrawTranslatedPatch(x, y + ceil(syoff), hud_scale, hud::X_RIGHT,
			                         hud::Y_TOP, hud::X_RIGHT, hud::Y_TOP, rpatch,
			                         Ranges + toast.spree_color * 256, false, true);

			x += rpatch->width();
			int pointStartX = x - 1;

			// Draw as many middle segments as needed (based on the string width)
			// We subtract 2 pixels because we want the text to bleed into the left and
			// right gfx
			int points_width =
			    hud::GetTextWidth(fmt::sprintf("%d", toast.points).c_str(), ::hud_scale, FACE_DIGITS) - 1;
			const Texture* mpatch = W_ResolvePatchHandle(ToastSpreeM);
			for (int i = 0; i < points_width; i++)
			{
				hud::DrawTranslatedPatch(x, y + ceil(syoff), hud_scale, hud::X_RIGHT,
				                         hud::Y_TOP, hud::X_RIGHT, hud::Y_TOP, mpatch,
				                         Ranges + toast.spree_color * 256, false, true);
				x += mpatch->width();
			}

			// Left
			const Texture* lpatch = W_ResolvePatchHandle(ToastSpreeL);
			hud::DrawTranslatedPatch(x, y + ceil(syoff), hud_scale, hud::X_RIGHT,
			                         hud::Y_TOP, hud::X_RIGHT, hud::Y_TOP, lpatch,
			                         Ranges + toast.spree_color * 256, false, true);

			x += lpatch->width() + 1;

			// Now draw the number of points
			hud::DrawText(pointStartX, y + ceil(syoff), hud_scale, hud::X_RIGHT,
			              hud::Y_TOP, hud::X_RIGHT, hud::Y_TOP,
			              fmt::sprintf("%d", toast.points).c_str(), CR_GRAY, false, FACE_DIGITS);
		}

		// Left-hand side.
		hud::DrawText(x, y + 1, hud_scale, hud::X_RIGHT, hud::Y_TOP, hud::X_RIGHT,
		              hud::Y_TOP, toast.left.c_str(), CR_GREY, false, FACE_DIGITS);

		y += TOAST_HEIGHT;
	}
	::hud_transparency.ForceSet(oldtrans);

}

void ToastTicker()
{
	const int fadeDoneTics = (hud_feedtime * static_cast<float>(TICRATE));

	// Remove stale toasts in a loop.
	std::erase_if(g_Toasts, [fadeDoneTics](const drawToast_t& toast){
		// The gametic may move backwards in case of netdemo rewinding
		// If this happens, we need to remove the toast as it hasn't happened yet.
		const int tics = ::gametic - toast.tic;
		return tics >= fadeDoneTics || toast.tic > ::gametic;
	});
}

void PushToast(const toast_t& toast)
{
	std::string buffer;

	drawToast_t drawToast;
	drawToast.tic = ::gametic;
	drawToast.pid_highlight = -1;

	if (toast.flags & toast_t::LEFT_PID)
	{
		std::string netname = idplayer(toast.left_pid).userinfo.netname;
		if (consoleplayer().id == toast.left_pid)
		{
			buffer += TEXTCOLOR_GOLD + netname;
		}
		else if (G_IsTeamGame())
		{
			TeamInfo* info = GetTeamInfo(idplayer(toast.left_pid).userinfo.team);
			buffer += info->ToastColor + netname;
		}
		else
		{
			buffer += netname;
		}
	}
	else if (toast.flags & toast_t::LEFT)
	{
		buffer += toast.left;
	}

	if (!buffer.empty())
	{
		drawToast.left = buffer;
	}

	if (toast.flags & toast_t::ICON)
	{
		drawToast.icon = ::ToastIcon[toast.icon];
	}

	buffer.clear();
	if (toast.flags & toast_t::RIGHT_PID)
	{
		std::string netname = idplayer(toast.right_pid).userinfo.netname;
		if (consoleplayer().id == toast.right_pid)
		{
			buffer += TEXTCOLOR_GOLD + netname;
		}
		else if (G_IsTeamGame())
		{
			TeamInfo* info = GetTeamInfo(idplayer(toast.right_pid).userinfo.team);
			buffer += info->ToastColor + netname;
		}
		else
		{
			buffer += netname;
		}
	}
	else if (toast.flags & toast_t::RIGHT)
	{
		buffer += toast.right;
	}

	if (toast.flags & toast_t::SPREE)
	{
		drawToast.active_spree = true;
		drawToast.points = toast.points;
		drawToast.spree_color = static_cast<EColorRange>(toast.spree_color);
	}
	else
	{
		drawToast.active_spree = false;
		drawToast.points = 0;
		drawToast.spree_color = CR_GRAY;
	}

	if (!buffer.empty())
	{
		drawToast.right = buffer;
	}

	g_Toasts.push_back(drawToast);
}

static std::string WinToColorString(const WinInfo& win)
{
	std::string buf;
	if (win.type == WinInfo::WIN_PLAYER)
	{
		const player_t& pl = idplayer(win.id);
		if (pl.userinfo.netname.empty())
		{
			buf = fmt::sprintf(TEXTCOLOR_GREEN "???" TEXTCOLOR_NORMAL);
		}
		else
		{
			buf = fmt::sprintf(TEXTCOLOR_GREEN "%s" TEXTCOLOR_NORMAL,
			                   pl.userinfo.netname);
		}
		return buf;
	}
	else if (win.type == WinInfo::WIN_TEAM)
	{
		const TeamInfo& tm = *GetTeamInfo(static_cast<team_t>(win.id));
		if (tm.Team == TEAM_NONE)
		{
			buf = fmt::sprintf(TEXTCOLOR_GREEN "???" TEXTCOLOR_NORMAL);
		}
		else
		{
			buf = fmt::sprintf("%s%s" TEXTCOLOR_NORMAL, tm.TextColor,
			                   tm.ColorString);
		}
		return buf;
	}

	buf = fmt::sprintf(TEXTCOLOR_GREEN "???" TEXTCOLOR_NORMAL);
	return buf;
}

struct levelStateLines_t
{
	std::string title;
	std::array<std::string, 4> subtitle;
	float lucent = 1.0f;
};

struct multiKillLines_t
{
	std::string multiKillText;
	EColorRange color = CR_GRAY;
	float lucent = 1.0f;
};

static float lucentFade(int tics, const int start, const int end)
{
	// A negative tic count means the event hasn't happened yet - we rewound a netdemo
	// past it.
	if (tics < 0 || tics >= end)
	{
		return 0.0f;
	}

	if (tics < start)
	{
		return 1.0f;
	}

	tics %= TICRATE;
	return static_cast<float>(TICRATE - tics) / TICRATE;
}

static void LevelStateHorde(levelStateLines_t& lines)
{
	const hordeInfo_t& info = P_HordeInfo();
	const hordeDefine_t& define = G_HordeDefine(info.defineID);

	int tics = 0;
	if (info.hasBoss())
	{
		if (gametic % 18 < 9)
		{
			lines.title = TEXTCOLOR_RED "!! WARNING !!";
		}
		else
		{
			lines.title = TEXTCOLOR_RED "WARNING";
		}
		lines.subtitle[0] =
		    "Defeat the " TEXTCOLOR_YELLOW "boss " TEXTCOLOR_GREY "to win the wave";
		tics = info.bossTic();
	}
	else
	{
		if (::g_horde_waves.asInt() != 0)
		{
			lines.title = fmt::sprintf(
			          "Wave " TEXTCOLOR_YELLOW "%d " TEXTCOLOR_GREY "of " TEXTCOLOR_YELLOW
			          "%d",
			          info.wave, ::g_horde_waves.asInt());
		}
		else
		{
			lines.title = fmt::sprintf("Wave " TEXTCOLOR_YELLOW "%d", info.wave);
		}

		lines.subtitle[0] = fmt::sprintf("\"" TEXTCOLOR_YELLOW "%s" TEXTCOLOR_GREY "\"",
		                                 define.name);

		lines.subtitle[1] = fmt::sprintf("Difficulty: %s", define.difficulty(true));

		// Detect when there are new weapons to pick up.
		StringTokens weapList;
		if (!consoleplayer().spectator)
		{
			weapList = define.weaponStrings(&consoleplayer());
		}
		else
		{
			// Spectators can see all weapons in a wave.
			weapList = define.weaponStrings(NULL);
		}

		if (!weapList.empty())
		{
			lines.subtitle[3] = fmt::sprintf(TEXTCOLOR_GREY "Weapons: " TEXTCOLOR_GREEN "%s",
			          JoinStrings(weapList, " "));
		}

		tics = ::level.time - info.waveTime;
	}

	// Only render the wave message if it's less than 3 seconds in.
	lines.lucent = lucentFade(tics, TICRATE * 3, TICRATE * 4);
}

namespace
{

// The small line - another player's spree, or a spree breaker - stacked above
// the watched player's own big line.
// Either half can be absent.
struct spreeBlock_t
{
	StringTokens smallLines;
	float smallLucent = 0.0f;
	std::string bigText;
	EColorRange bigColor = CR_GRAY;
	float bigLucent = 0.0f;
};

// Font the small spree lines are measured and drawn in.
const OFont* SpreeSmallFont()
{
	return V_GetHudFontSized(8 * ::CleanYfac);
}

/**
 * @brief Break a spree line to fit the screen.
 *        Breakers name two players and a spree title, so they outgrow the
 *        screen readily.
 *
 * @param font Font the line will be drawn in.
 * @param text Line to break.
 */
StringTokens BreakSpreeLine(const OFont* font, const std::string& text)
{
	StringTokens lines;

	// The width budget is the surface, less a small margin.
	const int maxwidth = I_GetSurfaceWidth() - (8 * ::CleanYfac);

	brokenlines_t* broken =
	    V_BreakLinesFontPixels(font, maxwidth, text.c_str());
	if (broken == nullptr)
	{
		lines.push_back(text);
		return lines;
	}

	for (int i = 0; broken[i].width != -1; i++)
	{
		lines.emplace_back(broken[i].string);
	}

	V_FreeBrokenLines(broken);

	if (lines.empty())
	{
		lines.push_back(text);
	}

	return lines;
}

void DrawSpreeBlock(const spreeBlock_t& block)
{
	const bool hasSmall = not block.smallLines.empty() and block.smallLucent > 0.0f;
	const bool hasBig = not block.bigText.empty() and block.bigLucent > 0.0f;

	if (not hasSmall and not hasBig)
	{
		return;
	}

	const int surface_width = I_GetSurfaceWidth(), surface_height = I_GetSurfaceHeight();
	const OFont* small_font = SpreeSmallFont();
	const OFont* big_font = V_GetBannerFont("FONT_SPR", ::CleanYfac);
	const int smallHeight = small_font->getHeight();
	const int bigHeight = big_font->getHeight();

	const int smallBlock =
	    hasSmall ? (static_cast<int>(block.smallLines.size()) * smallHeight) +
	                   (2 * ::CleanYfac)
	             : 0;
	const int height = smallBlock + (hasBig ? bigHeight : 0);
	const int pad = MessageColumnPad();

	// The big line keeps its old spot a quarter of the way down the screen, with
	// the small lines stacked above it.
	int top = (surface_height / 4) - (bigHeight / 2) - smallBlock;

	// Stack below whatever claimed the column first, but don't push so far down
	// that we meet the stack coming up from the bottom.
	top = std::max(top, MessageColumnTop() + pad);
	if (top + height > MessageColumnBottom() - pad)
	{
		top = std::max(MessageColumnTop() + pad, MessageColumnBottom() - pad - height);
	}

	const float oldtrans = ::hud_transparency;

	if (hasSmall)
	{
		::hud_transparency = block.smallLucent;

		int y = top;
		for (const std::string& line : block.smallLines)
		{
			const int w = small_font->getTextWidth(line.c_str());
			::screen->DrawFontText(small_font, CR_GRAY, (surface_width / 2) - (w / 2), y,
			                       line.c_str(), false);
			y += smallHeight;
		}
	}

	if (hasBig)
	{
		::hud_transparency = block.bigLucent;

		const int w = big_font->getTextWidth(block.bigText.c_str());
		::screen->DrawFontText(big_font, block.bigColor, (surface_width / 2) - (w / 2),
		                       top + smallBlock, block.bigText.c_str(), false);
	}

	::hud_transparency.ForceSet(oldtrans);

	ClaimMessageColumnTop(top + height);
}

} // namespace

void SpreeHud()
{
	if (!validplayer(displayplayer()) ||
    !cl_showsprees ||
    (!cl_showofflinesprees && !network_game)||
    (!sv_showsprees && network_game))
	{
		return;
	}

	const SpreeHudLines_t lines = P_GetSpreeHudLines(displayplayer().id);

	spreeBlock_t block;

	if (lines.bigSpree)
	{
		block.bigText = lines.bigSpree->spree.spreeText;
		block.bigColor = lines.bigSpree->spree.color;
		block.bigLucent = lucentFade(::gametic - lines.bigSpree->spreeStartTic,
		                             SPREE_FADE_TICS, SPREE_DISPLAY_TICS);
	}

	if (lines.smallBreaker)
	{
		block.smallLines =
		    BreakSpreeLine(SpreeSmallFont(), lines.smallBreaker->spreeEndedBroadcastText);
		block.smallLucent = lucentFade(::gametic - lines.smallBreaker->spreeEndedTic,
		                               SPREE_FADE_TICS, SPREE_DISPLAY_TICS);
	}
	else if (lines.smallSpree)
	{
		block.smallLines =
		    BreakSpreeLine(SpreeSmallFont(), lines.smallSpree->spree.spreeBroadcastText);
		block.smallLucent = lucentFade(::gametic - lines.smallSpree->spreeStartTic,
		                               SPREE_FADE_TICS, SPREE_DISPLAY_TICS);
	}

	DrawSpreeBlock(block);
}

void MultiKillHud()
{
	if (not validplayer(displayplayer()) or
		not cl_showmultikills or
		(not cl_showofflinemultikills and not network_game) or
		(not sv_showmultikills and network_game))
	{
		return;
	}

	const player_t& p = displayplayer();
	const MultiKillTics_s& tics = MultiKillManager::getInstance().getMultiKills(p.id);

	// Display the current display player's multi kills
	if (tics.multiKills > 1 && ::gametic - tics.lastKillTime < SPREE_DISPLAY_TICS)
	{
		const MultiKillLevel_s& multi =
		    MultiKillManager::getInstance().getMultiKillLevel(tics.multiKills);
		multiKillLines_t line;

		line.multiKillText = multi.multikilltext;
		line.color = multi.color;


		const int surface_width = I_GetSurfaceWidth(),
			      surface_height = I_GetSurfaceHeight();
		const OFont* banner_font = V_GetBannerFont("FONT_MK", ::CleanYfac);
		const int w = banner_font->getTextWidth(line.multiKillText.c_str());
		const int h = banner_font->getHeight();

		line.lucent = lucentFade(::gametic - tics.lastKillTime, SPREE_FADE_TICS,
			                      SPREE_DISPLAY_TICS);

		const float oldtrans = ::hud_transparency;
		::hud_transparency = line.lucent;

		if (::hud_transparency > 0.0f)
		{
			int y = surface_height - (surface_height / 4) - h / 2;

			// Keep clear of the stack of centred text above the bottom of the
			// screen - the timer, respawn text and the rest.
			const int pad = MessageColumnPad();
			y = std::min(y, MessageColumnBottom() - pad - h);
			y = std::max(y, MessageColumnTop() + pad);

			::screen->DrawFontText(banner_font, line.color, (surface_width / 2) - (w / 2), y,
				line.multiKillText.c_str(), false);

			ClaimMessageColumnBottom(y);
		}

		::hud_transparency.ForceSet(oldtrans);

	}
}

void LevelStateHUD()
{
	// Don't bother with levelstate information in lobbies.
	if (::level.flags & ::LEVEL_LOBBYSPECIAL)
	{
		return;
	}

	levelStateLines_t lines;
	switch (::levelstate.getState())
	{
	case LevelState::WARMUP: {
		if (consoleplayer().spectator or cmdstate.IsFreecam())
		{
			break;
		}

		lines.title = "Warmup";

		if (::sv_warmup)
		{
			if (consoleplayer().ready)
			{
				lines.subtitle[0] = "Waiting for other players to ready up...";
			}
			else
			{
				lines.subtitle[0] = fmt::sprintf(
				          "Press " TEXTCOLOR_GOLD "%s" TEXTCOLOR_NORMAL
				          " when ready to play",
				          ::Bindings.GetKeynameFromCommand("ready"));
			}
		}
		else
		{
			lines.subtitle[0] = "Waiting for other players to join...";
		}

		break;
	}
	case LevelState::WARMUP_COUNTDOWN:
	case LevelState::WARMUP_FORCED_COUNTDOWN: {
		lines.title = fmt::sprintf("%s", G_GametypeName());
		lines.subtitle[0] = fmt::sprintf("Match begins in " TEXTCOLOR_GREEN "%s",
		                                 hud::Countdown());
		break;
	}
	case LevelState::PREROUND_COUNTDOWN: {
		lines.title = fmt::sprintf("Round " TEXTCOLOR_YELLOW " %d", ::levelstate.getRound());
		if (g_preroundreset || G_IsMatchDuelGame())
		{
			lines.subtitle[0] = fmt::sprintf("Round begins in " TEXTCOLOR_GREEN "%s",
			                                 hud::Countdown());
		}
		else
		{
			lines.subtitle[0] = fmt::sprintf("Weapons unlocked in " TEXTCOLOR_GREEN "%s",
			                                 hud::Countdown());
		}
		break;
	}
	case LevelState::INGAME: {
		if (G_IsHordeMode())
		{
			LevelStateHorde(lines);
		}
		else if (G_CanShowFightMessage())
		{
			if (G_IsSidesGame())
			{
				if (G_IsDefendingTeam(consoleplayer().userinfo.team))
				{
					lines.title = TEXTCOLOR_YELLOW "DEFEND!";
					lines.subtitle[0] = "Defend the flag!";
				}
				else
				{
					lines.title = TEXTCOLOR_GREEN "CAPTURE!";
					lines.subtitle[0] = "Capture the flag!";
				}

				// Only render the message if it's less than 2 seconds in.
				lines.lucent = lucentFade(::level.time - ::levelstate.getIngameStartTime(),
				                 TICRATE * 2, TICRATE * 3);
			}
			else if (G_IsCoopGame())
			{
				lines.title = "GO!\n";
				if (G_IsRoundsGame() && g_roundlimit)
				{
					lines.subtitle[0] = fmt::sprintf(
					          TEXTCOLOR_GREEN "%d" TEXTCOLOR_GREY " attempts left",
					          g_roundlimit.asInt() - ::levelstate.getRound() + 1);
				}
			}
			else
			{
				lines.title = "FIGHT!\n";
			}

			// Only render the "FIGHT" message if it's less than 2 seconds in.
			lines.lucent = lucentFade(::level.time - ::levelstate.getIngameStartTime(),
			                 TICRATE * 2, TICRATE * 3);
		}
		break;
	}
	case LevelState::ENDROUND_COUNTDOWN: {
		if (G_IsCoopGame() || G_IsHordeMode())
			lines.title = fmt::sprintf(
				"Attempt " TEXTCOLOR_YELLOW "%d " TEXTCOLOR_GREY "complete\n",
				::levelstate.getRound());
		else
			lines.title = fmt::sprintf(
				"Round " TEXTCOLOR_YELLOW "%d " TEXTCOLOR_GREY "complete\n",
				::levelstate.getRound());

		const WinInfo win = ::levelstate.getWinInfo();
		if (win.type == WinInfo::WIN_DRAW)
			lines.subtitle[0] = fmt::sprintf("Tied at the end of the round");
		else if (win.type == WinInfo::WIN_PLAYER)
			lines.subtitle[0] = fmt::sprintf("%s wins the round",
			                                 WinToColorString(win));
		else if (win.type == WinInfo::WIN_TEAM)
			lines.subtitle[0] = fmt::sprintf("%s team wins the round",
			                                 WinToColorString(win));
		else if (G_IsCoopGame() || G_IsHordeMode())
			lines.subtitle[0] = fmt::sprintf("Next attempt in " TEXTCOLOR_GREEN "%s",
			                                 hud::Countdown());
		else
			lines.subtitle[0] = fmt::sprintf("Next round in " TEXTCOLOR_GREEN "%s",
			                                 hud::Countdown());
		break;
	}
	case LevelState::ENDGAME_COUNTDOWN: {
		WinInfo win = ::levelstate.getWinInfo();
		//Upper Text
		if
			(win.type == WinInfo::WIN_EVERYBODY)
			lines.title = fmt::sprintf(TEXTCOLOR_YELLOW "Mission Success!");
		else if
			(win.type == WinInfo::WIN_NOBODY)
			lines.title = fmt::sprintf(TEXTCOLOR_RED "Mission Failed!");
		else
			lines.title = fmt::sprintf("Match complete");

		// Lower Text
		if (win.type == WinInfo::WIN_DRAW)
			lines.subtitle[0] = fmt::sprintf("The game ends in a tie");
		else if (win.type == WinInfo::WIN_PLAYER)
			lines.subtitle[0] = fmt::sprintf("%s wins!", WinToColorString(win));
		else if (win.type == WinInfo::WIN_TEAM)
			lines.subtitle[0] = fmt::sprintf("%s team wins!", WinToColorString(win));
		else
			lines.subtitle[0] = fmt::sprintf("Intermission in " TEXTCOLOR_GREEN "%s",
			                                 hud::Countdown());
		break;
	}
	default:
		break;
	}


	const int surface_width = I_GetSurfaceWidth(), surface_height = I_GetSurfaceHeight();
	const OFont* banner_font = V_GetBannerFont("FONT_SM", ::CleanYfac);
	int w = banner_font->getTextWidth(lines.title.c_str());
	const int h = banner_font->getHeight();

	// Subtitle slots are filled out of order, so the block ends at the last one
	// that actually holds text.
	int lastsub = -1;
	for (size_t i = 0; i < lines.subtitle.size(); i++)
	{
		if (not lines.subtitle[i].empty())
			lastsub = static_cast<int>(i);
	}

	const int top = std::max((surface_height / 4) - (h / 2),
	                         MessageColumnTop() + MessageColumnPad());

	const float oldtrans = ::hud_transparency;
	::hud_transparency = lines.lucent;

	if (::hud_transparency > 0.0f)
	{
		::screen->DrawFontText(banner_font, CR_GREY, (surface_width / 2) - (w / 2), top,
		                       lines.title.c_str(), false);
	}


	// the subtitles run at the small size beneath the large title
	const OFont* subtitle_font = V_GetHudFontSized(8 * ::CleanYfac);
	const int line_spacing = subtitle_font->getHeight() + ::CleanYfac;

	// Centered on the line under the title, as the subtitles always were.
	const int subtop = top + ((h - subtitle_font->getHeight()) / 2) + (12 * ::CleanYfac);

	for (size_t i = 0; i < lines.subtitle.size(); i++)
	{
		// The countdown ticks every frame, so give the line a fixed pitch.
		w = hud::StringWidthMono(subtitle_font, lines.subtitle[i].c_str());
		if (::hud_transparency > 0.0f)
		{
			hud::DrawTextMonoAt(subtitle_font, (surface_width / 2) - (w / 2),
			    subtop + (i * line_spacing), lines.subtitle[i].c_str(), CR_GREY);
		}
	}

	::hud_transparency.ForceSet(oldtrans);

	// Claim what we drew so the spree lines stack underneath it.
	if (lines.lucent > 0.0f and (not lines.title.empty() or lastsub >= 0))
	{
		const int bottom = (lastsub >= 0) ? subtop + ((lastsub + 1) * line_spacing)
		                                  : top + h;
		ClaimMessageColumnTop(bottom);
	}
}

// [AM] Spectator HUD.
void SpectatorHUD()
{
	int iy = 4;

	// Draw warmup state or timer
	if (::hud_timer)
	{

		hud::DrawTimerText(iy, CR_GREY, ::hud_bigfont ? FACE_BIG : FACE_SMALL);
		iy += hud::GetLineHeight(::hud_scale, ::hud_bigfont ? FACE_BIG : FACE_SMALL) + 1;

	}

	// Draw help text - spy player name is handled elsewhere.
	hud::DrawTextMono(0, iy, hud_scale, hud::X_CENTER, hud::Y_BOTTOM, hud::X_CENTER,
	                  hud::Y_BOTTOM, hud::HelpText().c_str(), CR_GREY);
	iy += hud::GetLineHeight(::hud_scale) + 1;

	// Draw targeted player names.
	hud::EATargets(0, iy, hud_scale, hud::X_CENTER, hud::Y_BOTTOM, hud::X_CENTER,
	               hud::Y_BOTTOM, 1, 0);
	iy += hud::GetLineHeight(::hud_scale) + 1;

	ClaimBottomStack(iy);

	// Draw gametype scoreboard
	hud::drawGametype();
}

// [AM] HUD drawn with the Doom Status Bar.
void DoomHUD()
{
	int st_y = statusBarY() + 4;

	// Draw warmup state or timer
	if (hud_timer)
	{
		hud::DrawTimerText(st_y, CR_UNTRANSLATED);
		st_y += hud::GetLineHeight(::hud_scale) + 1;
	}

	st_y = hud::DrawRespawnText(st_y);

	if (::hud_speedometer and cmdstate.IsSelf())
	{
		std::string buf;
		buf = fmt::sprintf("%d" TEXTCOLOR_DARKGREY "ups",
		                   static_cast<int>(HU_GetPlayerSpeed()));
		hud::DrawText(0, st_y, hud_scale, hud::X_CENTER, hud::Y_BOTTOM, hud::X_CENTER,
		              hud::Y_BOTTOM, buf.c_str(), CR_GREY);
		st_y += hud::GetLineHeight(::hud_scale) + 1;
	}

	// Draw other player name, if spying
	hud::DrawText(0, st_y, hud_scale, hud::X_CENTER, hud::Y_BOTTOM, hud::X_CENTER,
	              hud::Y_BOTTOM, hud::SpyPlayerName().c_str(), CR_UNTRANSLATED);

	// when using automap
	if (cmdstate.IsFreecam())
	{
		hud::DrawText(0, st_y, hud_scale, hud::X_CENTER, hud::Y_BOTTOM, hud::X_CENTER,
		              hud::Y_BOTTOM, "Freecam", CR_WHITE);
	}

	st_y += hud::GetLineHeight(::hud_scale) + 1;

	// Draw targeted player names.
	hud::EATargets(0, st_y, hud_scale, hud::X_CENTER, hud::Y_BOTTOM, hud::X_CENTER,
	               hud::Y_BOTTOM, 1, hud_targetcount);
	st_y += hud::GetLineHeight(::hud_scale) + 1;

	ClaimBottomStack(st_y);

	// Draw gametype scoreboard
	hud::drawGametype();

	// Draw level stats
	if (hud_extendedinfo)
		hud::drawLevelStats();
}

void FreecamHUD()
{
	int iy = 4;

	// Draw warmup state or timer
	if (::hud_timer)
	{
		hud::DrawTimerText(iy, CR_GREY, ::hud_bigfont ? FACE_BIG : FACE_SMALL);
		iy += hud::GetLineHeight(::hud_scale, ::hud_bigfont ? FACE_BIG : FACE_SMALL) + 1;
	}

	hud::DrawText(0, iy, hud_scale, hud::X_CENTER, hud::Y_BOTTOM, hud::X_CENTER,
	              hud::Y_BOTTOM, "Freecam", CR_WHITE);
	iy += hud::GetLineHeight(::hud_scale) + 1;

	// Draw targeted player names.
	hud::EATargets(0, iy, hud_scale, hud::X_CENTER, hud::Y_BOTTOM, hud::X_CENTER,
	               hud::Y_BOTTOM, 1, 0);
	iy += hud::GetLineHeight(::hud_scale) + 1;

	ClaimBottomStack(iy);

	// Draw gametype scoreboard
	hud::drawGametype();
}
}

BEGIN_COMMAND(netprotoup)
{
	if (hud::proto_selected > 0)
		hud::proto_selected -= 1;
}
END_COMMAND(netprotoup)

BEGIN_COMMAND(netprotodown)
{
	// Rely on clamp in drawer
	hud::proto_selected += 1;
}
END_COMMAND(netprotodown)
