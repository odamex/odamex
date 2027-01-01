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
//	Heads-up displays
//
//-----------------------------------------------------------------------------


#include "odamex.h"

#include <algorithm>
#include <iterator>
#include <sstream>

#include "z_zone.h"
#include "hu_stuff.h"
#include "s_sound.h"
#include "st_stuff.h"
#include "c_bind.h"
#include "c_console.h"
#include "c_dispatch.h"
#include "v_text.h"
#include "v_font.h"
#include "g_gametype.h"

#include "cl_main.h"
#include "p_ctf.h"
#include "i_video.h"
#include "cl_netgraph.h"
#include "hu_mousegraph.h"
#include "am_map.h"
#include "resources/res_texture.h"

#include "hu_drawers.h"
#include "hu_elements.h"

#include "v_video.h"

#define QUEUESIZE		128

#define CTFBOARDWIDTH	236
#define CTFBOARDHEIGHT	40

#define DMBOARDWIDTH	368
#define DMBOARDHEIGHT	16

#define TEAMPLAYBORDER	10
#define DMBORDER		20

DCanvas *odacanvas = NULL;
extern DCanvas *screen;
extern byte *Ranges;

EXTERN_CVAR(hud_scaletext)
EXTERN_CVAR(sv_fraglimit)
EXTERN_CVAR(sv_timelimit)
EXTERN_CVAR(sv_scorelimit)
EXTERN_CVAR(cl_netgraph)
EXTERN_CVAR(hud_mousegraph)
EXTERN_CVAR(hud_show_scoreboard_ondeath)
EXTERN_CVAR(hud_targetcount)
EXTERN_CVAR(sv_maxplayers)
EXTERN_CVAR(noisedebug)
EXTERN_CVAR(screenblocks)
EXTERN_CVAR(idmypos)
EXTERN_CVAR(sv_teamsinplay)
EXTERN_CVAR(g_lives)
EXTERN_CVAR(sv_allowcrosshair)


namespace {
ResourceId crosshair_res_id = ResourceId::INVALID_ID;
} // namespace

static void HU_InitCrosshair();
static byte crosshair_trans[256];

static int crosshair_color_custom = 0xb0;
CVAR_FUNC_IMPL (hud_crosshaircolor)
{
	argb_t color = V_GetColorFromString(hud_crosshaircolor);
	crosshair_color_custom = V_BestColor(V_GetDefaultPalette()->basecolors, color);
}


EXTERN_CVAR (hud_crosshairhealth)
EXTERN_CVAR (hud_crosshairdim)
EXTERN_CVAR (hud_crosshairscale)

CVAR_FUNC_IMPL(hud_crosshair)
{
	HU_InitCrosshair();
}

int V_TextScaleXAmount();
int V_TextScaleYAmount();

void HU_Init();
void HU_Drawer();
bool HU_Responder(const event_t& ev);

const Texture* sbline;

void HU_DrawScores (player_t *plyr);
void HU_ConsoleScores (player_t *plyr);

// [Toke - Scores]
void HU_DMScores1 (player_t *player);
void HU_DMScores2 (player_t *player);
void HU_TeamScores1 (player_t *player);
void HU_TeamScores2 (player_t *player);

size_t P_NumPlayersInGame();
static void ShoveChatStr(const std::string& str, byte who);

static std::string input_text;
static chatmode_t chatmode;

static constexpr int DefaultTeamHeight = 56;

chatmode_t HU_ChatMode()
{
	return chatmode;
}

void HU_SetChatMode()
{
	chatmode = CHAT_NORMAL;
}

void HU_SetTeamChatMode()
{
	chatmode = CHAT_TEAM;
}

void HU_UnsetChatMode()
{
	chatmode = CHAT_INACTIVE;
}


bool altdown;

void ST_voteDraw (int y);

NetGraph netgraph(10, 100);

EXTERN_CVAR (chatmacro0)
EXTERN_CVAR (chatmacro1)
EXTERN_CVAR (chatmacro2)
EXTERN_CVAR (chatmacro3)
EXTERN_CVAR (chatmacro4)
EXTERN_CVAR (chatmacro5)
EXTERN_CVAR (chatmacro6)
EXTERN_CVAR (chatmacro7)
EXTERN_CVAR (chatmacro8)
EXTERN_CVAR (chatmacro9)

cvar_t *chat_macros[10] =
{
	&chatmacro0,
	&chatmacro1,
	&chatmacro2,
	&chatmacro3,
	&chatmacro4,
	&chatmacro5,
	&chatmacro6,
	&chatmacro7,
	&chatmacro8,
	&chatmacro9
};

static constexpr int HiResolutionWidth = 480;

//
// HU_Init
//
void HU_Init()
{
	HU_UnsetChatMode();
	input_text.clear();

	V_TextInit();

	// Load the status bar line
	::sbline = Res_CacheTexture("SBLINE", GRAPHICS, PU_STATIC);

	HU_InitCrosshair();
}


//
// HU_Shutdown
//
// Frees any memory allocated specifically for the HUD.
//
void HU_Shutdown()
{
	const ResourceId res_id = Res_GetTextureResourceId("SBLINE", GRAPHICS);
	Res_ReleaseResource(res_id);
	sbline = nullptr;

	V_TextShutdown();
}


//
// HU_Ticker
//
// Perform maintence for the HUD system once per gametic.
//
void HU_Ticker()
{
	// verify the chat mode status is valid
	if (ConsoleState != c_up || menuactive || (gamestate != GS_LEVEL && gamestate != GS_INTERMISSION))
		HU_UnsetChatMode();

	hud::ToastTicker();
}

void HU_ReleaseKeyStates()
{
	altdown = false;
}

static int HU_GetMacroForNumpadKey(int key)
{
	switch (key)
	{
	case OKEYP_0:
		return 0;
	case OKEYP_1:
		return 1;
	case OKEYP_2:
		return 2;
	case OKEYP_3:
		return 3;
	case OKEYP_4:
		return 4;
	case OKEYP_5:
		return 5;
	case OKEYP_6:
		return 6;
	case OKEYP_7:
		return 7;
	case OKEYP_8:
		return 8;
	case OKEYP_9:
		return 9;
	default:
		return 0;
	}
}

//
// HU_Responder
//
// Chat mode text entry
//
bool HU_Responder(const event_t& ev)
{
	if ((ev.mod & OMOD_ALT || (ev.data1 == OKEY_HAT1 && ev.type == ev_keydown)) &&
	   !(ev.mod & OMOD_RALT && ev.mod & OMOD_LCTRL)) // Ignore AltGr
	{
		altdown = true;
	}
	else
	{
		altdown = false;
	}

	if ((gamestate != GS_LEVEL && gamestate != GS_INTERMISSION) || ev.type != ev_keydown)
	{
		if (HU_ChatMode() != CHAT_INACTIVE)
            return true;

		return false;
	}

	if (HU_ChatMode() == CHAT_INACTIVE)
		return false;

	if (altdown)
	{
		// send a macro
		if (ev.data1 >= OKEY_JOY1 && ev.data1 <= OKEY_JOY10)
		{
			ShoveChatStr(chat_macros[ev.data1 - OKEY_JOY1]->str(), HU_ChatMode()- 1);
			HU_UnsetChatMode();
			return true;
		}
		else if (ev.data1 >= '0' && ev.data1 <= '9')
		{
			ShoveChatStr(chat_macros[ev.data1 - '0']->str(), HU_ChatMode() - 1);
			HU_UnsetChatMode();
			return true;
		}
		else if (ev.data1 >= OKEYP_1 && ev.data1 <= OKEYP_0 && ev.mod & OMOD_NUM) // Use numpad keys for chat macros if numlock is on
		{
			ShoveChatStr(chat_macros[HU_GetMacroForNumpadKey(ev.data1)]->str(), HU_ChatMode() - 1);
			HU_UnsetChatMode();
			return true;
		}
	}
	if (ev.data1 == OKEY_ENTER || ev.data1 == OKEYP_ENTER)
	{
		ShoveChatStr(input_text, HU_ChatMode() - 1);
		HU_UnsetChatMode();
		return true;
	}
	else if (ev.data1 == OKEY_ESCAPE || ev.data1 == OKEY_JOY2)
	{
		HU_UnsetChatMode();
		return true;
	}
	else if (ev.data1 == OKEY_BACKSPACE)
	{
		if (!input_text.empty())
			input_text.erase(input_text.end() - 1);
		return true;
	}

	int textkey = ev.data3;	// [RH] Use localized keymap
	if (textkey < ' ' || textkey > '~')		// ASCII only please
		return false;

	if (input_text.length() < MAX_CHATSTR_LEN)
		input_text += static_cast<char>(textkey);

	return true;
}


static void HU_InitCrosshair()
{
	int xhairnum = hud_crosshair.asInt();
	if (xhairnum)
	{
		const OLumpName xhairname = fmt::format("XHAIR{}", xhairnum);

		crosshair_res_id = Res_GetTextureResourceId(xhairname, GRAPHICS, false);
		if (not Res_CheckResource(crosshair_res_id))
			crosshair_res_id = Res_GetTextureResourceId("XHAIR1", GRAPHICS);
	}

	// set up translation table for the crosshair's color
	// initialize to default colors
	for (size_t i = 0; i < 256; i++)
		crosshair_trans[i] = i;
}


//
// HU_DrawCrosshair
//
static void HU_DrawCrosshair()
{
	if (gamestate != GS_LEVEL)
		return;

	if (!camera)
		return;

	// Don't draw the crosshair in chasecam mode
	if (camera->player && (camera->player->cheats & CF_CHASECAM))
		return;

    // Don't draw the crosshair when automap is visible.
	if (AM_ClassicAutomapVisible() || AM_OverlayAutomapVisible(true))
        return;

	// Don't draw the crosshair in spectator mode
	if (camera->player && camera->player->spectator)
		return;

	// servers can disallow
	if (connected and not netdemo.isInPlayback() and not sv_allowcrosshair)
		return;

	if (hud_crosshair and Res_CheckResource(crosshair_res_id))
	{
		static constexpr byte crosshair_color = 0xB0;

		constexpr int threequarters = 75;
		constexpr int half = 50;
		constexpr int quarter = 25;
		if (hud_crosshairhealth)
		{
			const int health = camera->player ? camera->player->health : camera->health;

			if (health > threequarters)
			{
				crosshair_trans[crosshair_color] =
				    V_BestColor(V_GetDefaultPalette()->basecolors, 0x00, 0xFF, 0x00);
			}
			else if (health > half)
			{
				crosshair_trans[crosshair_color] =
				    V_BestColor(V_GetDefaultPalette()->basecolors, 0xFF, 0xFF, 0x00);
			}
			else if (health > quarter)
			{
				crosshair_trans[crosshair_color] =
				    V_BestColor(V_GetDefaultPalette()->basecolors, 0xFF, 0x7F, 0x00);
			}
			else
			{
				crosshair_trans[crosshair_color] =
				    V_BestColor(V_GetDefaultPalette()->basecolors, 0xFF, 0x00, 0x00);
			}
		}
		else
		{
			crosshair_trans[crosshair_color] = crosshair_color_custom;
		}

		V_ColorMap = translationref_t(crosshair_trans);



		const Texture* ch_patch = Res_CacheTexture(crosshair_res_id);

		int x = (I_GetSurfaceWidth() - (ch_patch->width() / 2)) / 2;
		int y = I_GetSurfaceHeight() / 2;

		if (R_StatusBarVisible())
			y = ST_StatusBarY(I_GetSurfaceWidth(), I_GetSurfaceHeight()) / 2;

		if (hud_crosshairdim && hud_crosshairscale)
			screen->DrawTranslatedLucentTextureCleanNoMove(ch_patch, x, y);
        else if (hud_crosshairscale)
			screen->DrawTranslatedTextureCleanNoMove(ch_patch, x, y);
        else if (hud_crosshairdim)
			screen->DrawTranslatedLucentTexture(ch_patch, x, y);
		else
			screen->DrawTranslatedTexture(ch_patch, x, y);
	}
}


//
// HU_FontLineBottom
//
// Returns how far below the top of a line of text the font's printable
// glyphs reach. A TrueType face's line height can be shorter than that,
// since descenders and the drop shadow can hang below the face's descent.
//
int HU_FontLineBottom(const OFont* font)
{
	int bottom = font->getHeight();
	for (int c = ' '; c <= '~'; c++)
	{
		const Texture* glyph = font->getGlyph(static_cast<char>(c));
		if (glyph)
			bottom = std::max(bottom, font->getAscent() - glyph->mOffsetY + glyph->mHeight);
	}
	return bottom;
}


static void HU_DrawChatPrompt()
{
	// Don't draw the chat prompt without a valid font.
	if (not V_FontsReady())
		return;

	int surface_width = I_GetSurfaceWidth(), surface_height = I_GetSurfaceHeight();

	// Set up text scaling. The prompt follows the HUD text scale; an OFont
	// bakes its scale into its glyphs, so ask for a face rasterized at it.
	int scaledxfac = V_TextScaleXAmount();
	int scaledyfac = V_TextScaleYAmount();

	const OFont* font = V_GetFaceFont(FACE_SMALL, std::max(scaledxfac, 1));

	// Determine what Y height to display the chat prompt at.
	// * I_GetSurfaceHeight() is the "actual" screen height.
	// * viewactive is false if you have a fullscreen automap or
	//   intermission on-screen.
	// * ST_Y is the current Y height of the status bar.

	// leave room for the whole line, descenders included
	const int line_height = std::max(10 * scaledyfac, HU_FontLineBottom(font));

	int y;
	if (!viewactive && gamestate != GS_INTERMISSION)
	{
		// Fullscreen automap is visible
		y = ST_StatusBarY(surface_width, surface_height) - (20 * scaledyfac);
	}
	else if (viewactive && R_StatusBarVisible())
	{
		// Status bar is visible
		y = ST_StatusBarY(surface_width, surface_height) - line_height;
	}
	else
	{
		// Must be fullscreen HUD or intermission
		y = surface_height - line_height;
	}

	static const char* prompt;
	if (HU_ChatMode() == CHAT_TEAM)
		prompt = "Say (TEAM): ";
	else if (HU_ChatMode() == CHAT_NORMAL)
		prompt = "Say: ";

	const int promptwidth = font->getTextWidth(prompt);
	int x = (font->getTextWidth('_') * 2) + promptwidth;

	// figure out if the text is wider than the screen.
	// if so, only draw the right-most portion of it.
	int i;
	for (i = static_cast<int>(input_text.length()) - 1; i >= 0 and x < surface_width; i--)
	{
		x += font->getTextWidth(input_text[i]);
	}

	if (i >= 0)
		i++;
	else
		i = 0;

	// draw the prompt, text, and cursor
	std::string show_text = input_text;
	show_text += '_';
	screen->DrawFontText(font, CR_RED, 0, y, prompt);
	screen->DrawFontText(font, CR_GREY, promptwidth, y, show_text.c_str() + i);
}


//
// HU_Drawer
//
void HU_Drawer()
{
	if (noisedebug)
		S_NoiseDebug();

	if (gamestate == GS_LEVEL)
	{
		const bool spechud = consoleplayer().spectator and cmdstate.IsSelf();

		hud::ResetMessageColumn();

		hud::DrawToasts();

		if ((viewactive && !R_StatusBarVisible()) || spechud)
		{
			if (screenblocks < 12)
			{
				if (spechud)
					hud::SpectatorHUD();
				else if (cmdstate.IsFreecam())
					hud::FreecamHUD();
				else
					hud::OdamexHUD();
			}
		}
		else
		{
			hud::DoomHUD();
		}

		hud::LevelStateHUD();

		hud::MultiKillHud();

		hud::SpreeHud();
	}

	// [csDoom] draw disconnected wire [Toke] Made this 1337er
	// denis - moved to hu_stuff and uncommented
	if (CL_NetworkErrorIsIndicated() and (gamestate == GS_INTERMISSION or gamestate == GS_LEVEL))
	{
		const Texture* texture = Res_CacheTexture("NET", GRAPHICS);
		const int iconX = 50 * CleanXfac;
		screen->DrawTextureCleanNoMove(texture, iconX, 1 * CleanYfac);
	}

	if (cl_netgraph)
		netgraph.draw();

	if (hud_mousegraph)
		mousegraph.draw(hud_mousegraph);

	if (idmypos && gamestate == GS_LEVEL)
	{
		const AActor* camera = CL_GetDisplayCamera();
		PrintFmt(PRINT_HIGH, "ang={};x,y,z=({},{},{})\n",
			     camera->angle/FRACUNIT,
			     camera->x/FRACUNIT,
			     camera->y/FRACUNIT,
			     camera->z/FRACUNIT);
	}

	// Draw Netdemo info
	hud::drawNetdemo();

	// [AM] Voting HUD!
	ST_voteDraw(11 * CleanYfac);

	if (gamestate == GS_LEVEL)
		HU_DrawCrosshair();

	if (consoleplayer().camera)
	{
		if ((gamestate != GS_INTERMISSION and Actions[ACTION_SHOWSCORES]) or
		    (::multiplayer and hud_show_scoreboard_ondeath and
		     displayplayer().health <= 0 and not displayplayer().spectator and not cmdstate.IsFreecam()))
		{
			HU_DrawScores(&displayplayer());
		}
	}

	if (HU_ChatMode() != CHAT_INACTIVE)
		HU_DrawChatPrompt();
}

static void ShoveChatStr (const std::string& str, byte visibility)
{
	// Do not send this chat message if the chat string is empty
	if (str.length() == 0)
		return;

    const std::string_view visiblePortion {str.begin(), str.begin() + std::min(str.length(), static_cast<size_t>(MAX_CHATSTR_LEN))};

	messenger.Reliable().Write(CLC_Say(visiblePortion, visibility));
}

static void ShovePrivMsg(byte pid, const std::string& str)
{
	// Do not send this chat message if the chat string is empty
	if (str.length() == 0)
		return;

	const std::string_view visiblePortion {str.begin(), str.begin() + std::min(str.length(), static_cast<size_t>(MAX_CHATSTR_LEN))};

	messenger.Reliable().Write(CLC_PrivMsg(pid, visiblePortion));
}

BEGIN_COMMAND (messagemode)
{
	if (!connected || ::netdemo.isInPlayback())
		return;

	HU_SetChatMode();
	C_HideConsole ();
	input_text.clear();
	C_ReleaseKeys();
}
END_COMMAND (messagemode)

BEGIN_COMMAND (say)
{
	if (argc > 1)
	{
		std::string chat = C_ArgCombine(argc - 1, const_cast<const char **>(argv + 1));
		ShoveChatStr(chat, 0);
	}
}
END_COMMAND (say)

BEGIN_COMMAND (messagemode2)
{
	if (!connected || ::netdemo.isInPlayback() ||
	   (sv_gametype != GM_TEAMDM && sv_gametype != GM_CTF && !consoleplayer().spectator))
		return;

	HU_SetTeamChatMode();
	C_HideConsole ();
	input_text.clear();
	C_ReleaseKeys();
}
END_COMMAND (messagemode2)

BEGIN_COMMAND (say_team)
{
	if (argc > 1)
	{
		std::string chat = C_ArgCombine(argc - 1, const_cast<const char **>(argv + 1));
		ShoveChatStr(chat, 1);
	}
}
END_COMMAND (say_team)

BEGIN_COMMAND (say_to)
{
	if (argc > 2)
	{
		const player_t &player = nameplayer(argv[1]);
		if (!validplayer(player))
		{
			PrintFmt(PRINT_HIGH, "{} isn't the name of anybody on the server.\n", argv[1]);
			return;
		}

		std::string chat = C_ArgCombine(argc - 2, const_cast<const char **>(argv + 2));
		ShovePrivMsg(player.id, chat);
	}
}
END_COMMAND (say_to)

EXTERN_CVAR(hud_scalescoreboard)
EXTERN_CVAR(hud_timer)

EXTERN_CVAR(sv_gametype)
EXTERN_CVAR(sv_maxplayers)
EXTERN_CVAR(sv_hostname)
EXTERN_CVAR(g_winlimit)
EXTERN_CVAR(g_roundlimit)
EXTERN_CVAR(g_rounds)

namespace hud {

// Scoreboard layout. X positions are measured from the center of the screen.
constexpr int SCOREBOARD_EDGE = 236;     // left and right edges
constexpr int LOW_SCOREBOARD_EDGE = 146; // left and right edges, low resolution
constexpr int SCOREBOARD_TIME_X = 188;   // right edge of the time column
constexpr int LOW_SCOREBOARD_TIME_X = 118;
constexpr int PLAYER_COLOR_SIZE = 7;     // width and height of a player's color box
constexpr int NAME_INDENT = PLAYER_COLOR_SIZE + 2; // names start just past the box

// Team board: right edges of the stat columns, from the left of each team's
// panel, and the rows below the column headers.
constexpr int TEAM_POINTS_X = 168; // PTS in CTF
constexpr int TEAM_FRAGS_X = 164;  // FRG in the other team games
constexpr int TEAM_STAT_X = 200;   // LIV, FRG or K/D
constexpr int TEAM_PING_X = 232;   // PNG, and the width of the panel
constexpr int TEAM_INFO_ROW = 11;
constexpr int TEAM_PLAYERS_ROW = 22;

// Low-resolution team board: right edges of the stat columns, and the row
// the players start on below each team's line.
constexpr int LOW_TEAM_CTF_PLAYERS_X = 34; // PPL in CTF
constexpr int LOW_TEAM_PLAYERS_X = 22;     // PPL in the other team games
constexpr int LOW_TEAM_POINTS_X = 62;      // PTS in CTF
constexpr int LOW_TEAM_FRAGS_X = 50;       // FRG in the other team games
constexpr int LOW_TEAM_STAT_X = 90;        // LIV, FRG or K/D
constexpr int LOW_TEAM_PLAYERS_ROW = 14;

static int GetLongestTeamWidth()
{
	int color;
	int longest = 0;
	std::string longestTeamName;
	for (int i = 0; i < sv_teamsinplay; i++)
	{
		std::string name = TeamName(color, i);
		int length = static_cast<int>(name.length());
		if (length > longest)
		{
			longest = length;
			longestTeamName = name;
		}
	}

	if (g_rounds)
		longestTeamName.append(" WINS: ");
	else if (sv_gametype == GM_TEAMDM)
		longestTeamName.append(" FRAGS: ");
	else
		longestTeamName.append(" POINTS: ");
	return hud::GetTextWidth(longestTeamName.c_str(), hud_scalescoreboard);
}

// [AM] Draw scoreboard header
void drawHeader(player_t *player, int y)
{
	int color;
	std::string str = G_GametypeName();

	hud::DrawText(0, y, hud_scalescoreboard,
	              hud::X_CENTER, hud::Y_MIDDLE,
	              hud::X_CENTER, hud::Y_TOP,
	              str.c_str(), CR_GOLD, true);

	const int hostnameWidth = 192;
	brokenlines_t* hostname = NULL;
	if (demoplayback)
	{
		hostname = hud::BreakLines("LMP Playback", hostnameWidth, hud_scalescoreboard);
	}
	else if (::multiplayer)
	{
		hostname = hud::BreakLines(sv_hostname.cstring(), hostnameWidth, hud_scalescoreboard);
	}
	else
	{
		hostname = hud::BreakLines("Odamex " DOTVERSIONSTR " - Offline", hostnameWidth,
		                           hud_scalescoreboard);
	}

	for (size_t i = 0; i < 2 && hostname[i].width > 0; i++)
	{
		hud::DrawText(0, y + 8 * (static_cast<int>(i) + 1), hud_scalescoreboard,
					  hud::X_CENTER, hud::Y_MIDDLE,
					  hud::X_CENTER, hud::Y_TOP,
					  hostname[i].string, CR_GREY, true);
	}
	V_FreeBrokenLines(hostname);

	// Left
	hud::DrawText(-SCOREBOARD_EDGE, y, hud_scalescoreboard,
	              hud::X_CENTER, hud::Y_MIDDLE,
	              hud::X_LEFT, hud::Y_TOP,
	              "CLIENTS: ", CR_GREY, true);
	hud::DrawText(-SCOREBOARD_EDGE + hud::GetTextWidth("CLIENTS: ", hud_scalescoreboard), y, hud_scalescoreboard,
	              hud::X_CENTER, hud::Y_MIDDLE,
	              hud::X_LEFT, hud::Y_TOP,
	              hud::ClientsSplit().c_str(), CR_GREEN, true);

	int yOffset = 0;
	if (G_IsTeamGame())
	{
		int xOffset = GetLongestTeamWidth();

		for (int i = 0; i < sv_teamsinplay; i++)
		{
			// Display wins for round-based gamemodes, otherwise points.
			std::string displayName = TeamName(color, i);
			if (g_rounds)
				displayName.append(" WINS: ");
			else if (sv_gametype == GM_TEAMDM)
				displayName.append(" FRAGS: ");
			else
				displayName.append(" POINTS: ");

			yOffset += 8;
			hud::DrawText(-SCOREBOARD_EDGE, y + yOffset, hud_scalescoreboard, hud::X_CENTER,
			              hud::Y_MIDDLE, hud::X_LEFT, hud::Y_TOP, displayName.c_str(),
			              CR_GREY, true);

			std::string points;
			if (g_rounds)
			{
				points = fmt::sprintf("%d", GetTeamInfo(static_cast<team_t>(i))->RoundWins);
			}
			else
			{
				points = fmt::sprintf("%d", GetTeamInfo(static_cast<team_t>(i))->Points);
			}

			hud::DrawText(-SCOREBOARD_EDGE + xOffset, y + yOffset, hud_scalescoreboard, hud::X_CENTER,
			              hud::Y_MIDDLE, hud::X_LEFT, hud::Y_TOP, points.c_str(),
			              CR_GREEN, true);
		}
	}
	else
	{
		hud::DrawText(-SCOREBOARD_EDGE, y + 8, hud_scalescoreboard,
		              hud::X_CENTER, hud::Y_MIDDLE,
		              hud::X_LEFT, hud::Y_TOP,
		              "PLAYERS: ", CR_GREY, true);
		hud::DrawText(-SCOREBOARD_EDGE + hud::GetTextWidth("PLAYERS: ", hud_scalescoreboard), y + 8, hud_scalescoreboard,
		              hud::X_CENTER, hud::Y_MIDDLE,
		              hud::X_LEFT, hud::Y_TOP,
		              hud::PlayersSplit().c_str(), CR_GREEN, true);
		yOffset += 16;
	}

	// Right
	std::string timer, fraglimit, scorelimit;
	StringTokens names, values;

	if (::gamestate == GS_INTERMISSION)
	{
		names.push_back("NEXT MAP IN: ");
		timer = hud::IntermissionTimer();
		values.push_back(timer);
	}
	else if (sv_timelimit > 0.0)
	{
		// Timelimit.
		if (hud_timer == 2)
			names.push_back("TIME: ");
		else
			names.push_back("TIME LEFT: ");

		timer = hud::Timer();
		values.push_back(timer);
	}

	// Winlimit.
	if (g_winlimit > 0.0 && G_UsesWinlimit())
	{
		str = fmt::sprintf("%d", g_winlimit.asInt());
		names.push_back("WIN LIMIT: ");
		values.push_back(str);
	}

	// Roundlimit.
	if (g_roundlimit > 0.0 && G_UsesRoundlimit())
	{
		str = fmt::sprintf("%d", g_roundlimit.asInt());
		names.push_back("ROUND LIMIT: ");
		values.push_back(str);
	}

	// Scorelimit.
	if (sv_scorelimit > 0.0 && G_UsesScorelimit())
	{
		str = fmt::sprintf("%d", sv_scorelimit.asInt());
		names.push_back("SCORE LIMIT: ");
		values.push_back(str);
	}

	// Fraglimit
	if (sv_fraglimit > 0.0 && G_UsesFraglimit())
	{
		str = fmt::sprintf("%d", sv_fraglimit.asInt());
		names.push_back("FRAG LIMIT: ");
		values.push_back(str);
	}

	int rw = hud::GetTextWidth("00:00", hud_scalescoreboard);
	if (sv_timelimit.asInt() == 0 && gamestate != GS_INTERMISSION)
		rw = hud::GetTextWidth("N/A", hud_scalescoreboard);
	else if (timer.size() > 5)
		rw = hud::GetTextWidth("00:00:00", hud_scalescoreboard);

	for (const auto& val : values)
		rw = std::max(hud::GetTextWidth(val.c_str(), hud_scalescoreboard), rw);

	for (size_t i = 0; i < values.size() && i < 3; i++)
	{
		int yoff = static_cast<int>(i) * 8;
		hud::DrawText(SCOREBOARD_EDGE - rw, y + yoff, hud_scalescoreboard, hud::X_CENTER,
		              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, names.at(i).c_str(),
		              CR_GREY, true);
		hud::DrawText(SCOREBOARD_EDGE - rw, y + yoff, hud_scalescoreboard, hud::X_CENTER,
		              hud::Y_MIDDLE, hud::X_LEFT, hud::Y_TOP, values.at(i).c_str(),
		              CR_GREEN, true);
	}

	// Line
	const int lineY = y + 24;
	for (int xi = -SCOREBOARD_EDGE + 1; xi < SCOREBOARD_EDGE; xi += 2) {
		hud::DrawTranslatedTexture(xi, lineY, hud_scalescoreboard,
		                         hud::X_CENTER, hud::Y_MIDDLE,
		                         hud::X_CENTER, hud::Y_TOP,
		                         sbline, Ranges + (static_cast<ptrdiff_t>(CR_GREY) * 256), true);
	}
}

// Valid column types.
enum scoreCol_e
{
	SCOL_NONE,
	SCOL_DAMAGE,
	SCOL_LIVES,
	SCOL_DEATHS,
	SCOL_WINS,
	SCOL_FRAGS,
	SCOL_KD,
};

static void scoreCols(scoreCol_e* columns)
{
	// Column selection logic.
	if (G_IsCoopGame())
	{
		if (G_IsLivesGame())
		{
			columns[1] = SCOL_DAMAGE;
			columns[2] = SCOL_LIVES;
		}
		else
		{
			columns[1] = SCOL_DAMAGE;
			columns[2] = SCOL_DEATHS;
		}
	}
	else
	{
		if (G_IsLivesGame())
		{
			if (G_IsRoundsGame())
			{
				columns[0] = SCOL_WINS;
				columns[1] = SCOL_LIVES;
				columns[2] = SCOL_FRAGS;
			}
			else
			{
				columns[1] = SCOL_LIVES;
				columns[2] = SCOL_FRAGS;
			}
		}
		else if (G_IsRoundsGame())
		{
			columns[0] = SCOL_FRAGS;
			columns[1] = SCOL_DEATHS;
			columns[2] = SCOL_WINS;
		}
		else
		{
			columns[0] = SCOL_FRAGS;
			columns[1] = SCOL_DEATHS;
			columns[2] = SCOL_KD;
		}
	}
}

// [AM] Draw scores for teamless gametypes.
void drawScores(player_t* player, int y, byte extra_rows)
{
	std::string str;
	scoreCol_e columns[3] = {SCOL_NONE, SCOL_NONE, SCOL_NONE};
	int columnX[3] = {44, 92, 140};

	// Run column selection logic.
	scoreCols(columns);

	const int lineY = y + 11;
	const int dataY = y + 14;

	// Draw columns first.
	byte limit = extra_rows + 4;
	for (size_t i = 0; i < ARRAY_LENGTH(columns); i++)
	{
		const int x = columnX[i];
		switch (columns[i])
		{
		case SCOL_NONE:
			break;
		case SCOL_DAMAGE:
			hud::DrawText(x, y, hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
			              hud::X_RIGHT, hud::Y_TOP, "DAMAGE", CR_GREY, true);
			hud::EAPlayerDamage(x, dataY, hud_scalescoreboard, hud::X_CENTER,
			                    hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, 1, limit, true);
			break;
		case SCOL_LIVES:
			hud::DrawText(x, y, hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
			              hud::X_RIGHT, hud::Y_TOP, "LIVES", CR_GREY, true);
			hud::EAPlayerLives(x, dataY, hud_scalescoreboard, hud::X_CENTER,
			                   hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, 1, limit, true);
			break;
		case SCOL_DEATHS:
			hud::DrawText(x, y, hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
			              hud::X_RIGHT, hud::Y_TOP, "DETHS", CR_GREY, true);
			hud::EAPlayerDeaths(x, dataY, hud_scalescoreboard, hud::X_CENTER,
			                    hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, 1, limit, true);
			break;
		case SCOL_WINS:
			hud::DrawText(x, y, hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
			              hud::X_RIGHT, hud::Y_TOP, "WINS", CR_GREY, true);
			hud::EAPlayerRoundWins(x, dataY, hud_scalescoreboard, hud::X_CENTER,
			                       hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, 1, limit,
			                       true);
			break;
		case SCOL_FRAGS:
			hud::DrawText(x, y, hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
			              hud::X_RIGHT, hud::Y_TOP, "FRAGS", CR_GREY, true);
			hud::EAPlayerFrags(x, dataY, hud_scalescoreboard, hud::X_CENTER,
			                   hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, 1, limit, true);
			break;
		case SCOL_KD:
			hud::DrawText(x, y, hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
			              hud::X_RIGHT, hud::Y_TOP, "K/D", CR_GREY, true);
			hud::EAPlayerKD(x, dataY, hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
			                hud::X_RIGHT, hud::Y_TOP, 1, limit, true);
			break;
		}
	}

	// Other column headers
	hud::DrawText(-SCOREBOARD_EDGE + NAME_INDENT, y, hud_scalescoreboard, hud::X_CENTER,
	              hud::Y_MIDDLE, hud::X_LEFT, hud::Y_TOP, "Name", CR_GREY, true);
	hud::DrawText(SCOREBOARD_TIME_X, y, hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
	              hud::X_RIGHT, hud::Y_TOP, "MINS", CR_GREY, true);
	hud::DrawText(SCOREBOARD_EDGE, y, hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
	              hud::X_RIGHT, hud::Y_TOP, "PING", CR_GREY, true);

	// Line
	for (int xi = -SCOREBOARD_EDGE + 1; xi < SCOREBOARD_EDGE; xi += 2)
	{
		hud::DrawTranslatedTexture(xi, lineY, hud_scalescoreboard,
		                         hud::X_CENTER, hud::Y_MIDDLE,
		                         hud::X_CENTER, hud::Y_TOP,
		                         ::sbline, Ranges + (static_cast<ptrdiff_t>(CR_GREY) * 256), true);
	}

	// Ingame Players
	hud::EAPlayerColors(-SCOREBOARD_EDGE, dataY, PLAYER_COLOR_SIZE, PLAYER_COLOR_SIZE,
	                    hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE, hud::X_LEFT,
	                    hud::Y_TOP, 1, limit);
	hud::EAPlayerNames(-SCOREBOARD_EDGE + NAME_INDENT, dataY, hud_scalescoreboard,
	                   hud::X_CENTER, hud::Y_MIDDLE, hud::X_LEFT, hud::Y_TOP, 1, limit, true);

	// Other column data
	hud::EAPlayerTimes(SCOREBOARD_TIME_X, dataY, hud_scalescoreboard, hud::X_CENTER,
	                   hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, 1, limit, true);
	hud::EAPlayerPings(SCOREBOARD_EDGE, dataY, hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
	                   hud::X_RIGHT, hud::Y_TOP, 1, limit, true);
}

// [AM] Draw scores for team gametypes.
void drawTeamScores(player_t *player, int& y, byte extra_rows) {
	int color;
	std::ostringstream buffer;
	std::string str;
	static constexpr std::array<int, 2> tx = {-SCOREBOARD_EDGE, 4};

	int teams = sv_teamsinplay.asInt();

	for (int i = 0; i < teams + 1; i++)
	{
		int xOffset = tx[i % 2];
		int row = i / 2; // Set of two teams per row
		int yOffset = (row * DefaultTeamHeight) + (row * extra_rows * 8);

		// Add spacing between team rows
		if (row > 0)
			yOffset += 8 * row;

		// Adjust y with next row yOffset so spectators draw correctly
		if (i == teams)
		{
			if (i % 2 != 0)
				row++;
			y += (row * DefaultTeamHeight) + (row * extra_rows * 8);
			// Account for extra spacing between rows after the first
			if (row > 1)
				y += row * 8;
			break;
		}

		const int headerY = yOffset + y;
		const int infoY = headerY + TEAM_INFO_ROW;
		const int playersY = headerY + TEAM_PLAYERS_ROW;

		// Column headers
		hud::DrawText(xOffset + NAME_INDENT, headerY, hud_scalescoreboard,
			hud::X_CENTER, hud::Y_MIDDLE,
			hud::X_LEFT, hud::Y_TOP,
			"Name", CR_GREY, true);
		if (sv_gametype == GM_CTF)
		{
			if (g_lives)
			{
				hud::DrawText(xOffset + TEAM_POINTS_X, headerY, hud_scalescoreboard,
				              hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP,
				              "PTS", CR_GREY, true);
				hud::DrawText(xOffset + TEAM_STAT_X, headerY, hud_scalescoreboard,
				              hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP,
				              "LIV", CR_GREY, true);
			}
			else
			{
				hud::DrawText(xOffset + TEAM_POINTS_X, headerY, hud_scalescoreboard,
				              hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP,
				              "PTS", CR_GREY, true);
				hud::DrawText(xOffset + TEAM_STAT_X, headerY, hud_scalescoreboard,
				              hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP,
				              "FRG", CR_GREY, true);
			}
		}
		else
		{
			if (g_lives)
			{
				hud::DrawText(xOffset + TEAM_FRAGS_X, headerY, hud_scalescoreboard,
				              hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP,
				              "FRG", CR_GREY, true);
				hud::DrawText(xOffset + TEAM_STAT_X, headerY, hud_scalescoreboard, hud::X_CENTER,
				              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, "LIV", CR_GREY,
				              true);
			}
			else
			{
				hud::DrawText(xOffset + TEAM_FRAGS_X, headerY, hud_scalescoreboard,
				              hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP,
				              "FRG", CR_GREY, true);
				hud::DrawText(xOffset + TEAM_STAT_X, headerY, hud_scalescoreboard, hud::X_CENTER,
				              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, "K/D", CR_GREY,
				              true);
			}
		}
		hud::DrawText(xOffset + TEAM_PING_X, headerY, hud_scalescoreboard,
			hud::X_CENTER, hud::Y_MIDDLE,
			hud::X_RIGHT, hud::Y_TOP,
			"PNG", CR_GREY, true);

		color = V_GetTextColor(GetTeamInfo(static_cast<team_t>(i))->TextColor);

		const int bottomLineY = y + 19;
		for (int xi = xOffset; xi < xOffset + TEAM_PING_X; xi += 2)
		{
			hud::DrawTranslatedTexture(xi, y + 8, hud_scalescoreboard,
				hud::X_CENTER, hud::Y_MIDDLE,
				hud::X_LEFT, hud::Y_TOP,
				sbline, Ranges + (static_cast<ptrdiff_t>(color) * 256), true);
			hud::DrawTranslatedTexture(xi, bottomLineY, hud_scalescoreboard,
				hud::X_CENTER, hud::Y_MIDDLE,
				hud::X_LEFT, hud::Y_TOP,
				sbline, Ranges + (static_cast<ptrdiff_t>(color) * 256), true);
		}

		// Team Info
		str = hud::TeamName(color, i);
		hud::DrawText(xOffset + NAME_INDENT, infoY, hud_scalescoreboard,
			hud::X_CENTER, hud::Y_MIDDLE,
			hud::X_LEFT, hud::Y_TOP,
			str.c_str(), color, true);
		if (sv_gametype == GM_CTF)
		{
			if (g_lives)
			{
				str = hud::TeamPoints(color, i);
				hud::DrawText(xOffset + TEAM_POINTS_X, infoY, hud_scalescoreboard,
				              hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP,
				              str.c_str(), color, true);
				hud::TeamLives(str, color, i);
				hud::DrawText(xOffset + TEAM_STAT_X, infoY, hud_scalescoreboard,
				              hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP,
				              str.c_str(), color, true);
			}
			else
			{
				str = hud::TeamPoints(color, i);
				hud::DrawText(xOffset + TEAM_POINTS_X, infoY, hud_scalescoreboard,
				              hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP,
				              str.c_str(), color, true);
				str = hud::TeamFrags(color, i);
				hud::DrawText(xOffset + TEAM_STAT_X, infoY, hud_scalescoreboard,
				              hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP,
				              str.c_str(), color, true);
			}
		}
		else
		{
			if (g_lives)
			{
				str = hud::TeamPoints(color, i);
				hud::DrawText(xOffset + TEAM_FRAGS_X, infoY, hud_scalescoreboard,
				              hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP,
				              str.c_str(), color, true);
				hud::TeamLives(str, color, i);
				hud::DrawText(xOffset + TEAM_STAT_X, infoY, hud_scalescoreboard,
				              hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP,
				              str.c_str(), color, true);
			}
			else
			{
				str = hud::TeamPoints(color, i);
				hud::DrawText(xOffset + TEAM_FRAGS_X, infoY, hud_scalescoreboard,
				              hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP,
				              str.c_str(), color, true);
				str = hud::TeamKD(color, i);
				hud::DrawText(xOffset + TEAM_STAT_X, infoY, hud_scalescoreboard,
				              hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP,
				              str.c_str(), color, true);
			}
		}
		str = hud::TeamPing(color, i);
		hud::DrawText(xOffset + TEAM_PING_X, infoY, hud_scalescoreboard,
			hud::X_CENTER, hud::Y_MIDDLE,
			hud::X_RIGHT, hud::Y_TOP,
			str.c_str(), color, true);

		// Ingame Players
		byte limit = extra_rows + 4;
		hud::EATeamPlayerColors(xOffset, playersY, PLAYER_COLOR_SIZE, PLAYER_COLOR_SIZE,
			hud_scalescoreboard,
			hud::X_CENTER, hud::Y_MIDDLE,
			hud::X_LEFT, hud::Y_TOP,
			1, limit, i);
		hud::EATeamPlayerNames(xOffset + NAME_INDENT, playersY, hud_scalescoreboard,
			hud::X_CENTER, hud::Y_MIDDLE,
			hud::X_LEFT, hud::Y_TOP,
			1, limit, i, true);
		if (sv_gametype == GM_CTF)
		{
			if (g_lives)
			{
				hud::EATeamPlayerPoints(xOffset + TEAM_POINTS_X, playersY,
				                        hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
				                        hud::X_RIGHT, hud::Y_TOP, 1, limit, i, true);
				hud::EATeamPlayerLives(xOffset + TEAM_STAT_X, playersY,
				                       hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
				                       hud::X_RIGHT, hud::Y_TOP, 1, limit, i, true);
			}
			else
			{
				hud::EATeamPlayerPoints(xOffset + TEAM_POINTS_X, playersY,
				                        hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
				                        hud::X_RIGHT, hud::Y_TOP, 1, limit, i, true);
				hud::EATeamPlayerFrags(xOffset + TEAM_STAT_X, playersY,
				                       hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
				                       hud::X_RIGHT, hud::Y_TOP, 1, limit, i, true);
			}
		}
		else
		{
			if (g_lives)
			{
				hud::EATeamPlayerFrags(xOffset + TEAM_FRAGS_X, playersY,
				                       hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
				                       hud::X_RIGHT, hud::Y_TOP, 1, limit, i, true);
				hud::EATeamPlayerLives(xOffset + TEAM_STAT_X, playersY,
				                       hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
				                       hud::X_RIGHT, hud::Y_TOP, 1, limit, i, true);
			}
			else
			{
				hud::EATeamPlayerFrags(xOffset + TEAM_FRAGS_X, playersY,
				                       hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
				                       hud::X_RIGHT, hud::Y_TOP, 1, limit, i, true);
				hud::EATeamPlayerKD(xOffset + TEAM_STAT_X, playersY, hud_scalescoreboard,
				                    hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT,
				                    hud::Y_TOP, 1, limit, i, true);
			}
		}
		hud::EATeamPlayerPings(xOffset + TEAM_PING_X, playersY, hud_scalescoreboard,
			hud::X_CENTER, hud::Y_MIDDLE,
			hud::X_RIGHT, hud::Y_TOP,
			1, limit, i, true);
	}
}

// [AM] Draw spectators.
void drawSpectators(player_t *player, int y, byte extra_rows) {
	static constexpr std::array<int, 3> tx = {-SCOREBOARD_EDGE, -79, 78};

	for (int xi = -SCOREBOARD_EDGE + 1; xi < SCOREBOARD_EDGE; xi += 2) {
		hud::DrawTranslatedTexture(xi, y, hud_scalescoreboard,
		                         hud::X_CENTER, hud::Y_MIDDLE,
		                         hud::X_CENTER, hud::Y_TOP,
		                         sbline, Ranges + (static_cast<ptrdiff_t>(CR_GREY) * 256), true);
	}

	byte specs = hud::CountSpectators();
	byte skip = 0;
	byte limit;
	for (byte i = 0;i < 3;i++) {
		limit = (specs + 2 - i) / 3;
		if (extra_rows + 1 < limit) {
			limit = extra_rows + 1;
		}
		hud::EASpectatorNames(tx[i], y + 3, hud_scalescoreboard,
		                      hud::X_CENTER, hud::Y_MIDDLE,
		                      hud::X_LEFT, hud::Y_TOP,
		                      1, skip, limit, true);
		hud::EASpectatorPings(tx[i] + 124, y + 3, hud_scalescoreboard,
		                      hud::X_CENTER, hud::Y_MIDDLE,
		                      hud::X_LEFT, hud::Y_TOP,
		                      1, skip, limit, true);
		skip += limit;
	}
}

static int GetExtraPlayerTeamRowsQuad()
{
	int max = 0;
	for (int i = 0; i < sv_teamsinplay; i++)
	{
		int count = hud::CountTeamPlayers(i);
		if (count > max)
			max = count;
	}

	if (max > 4)
		return max - 4;

	return 0;
}

static int GetExtraPlayerTeamRowsList()
{
	int extra = 0;
	for (int i = 0; i < sv_teamsinplay; i++)
	{
		int count = hud::CountTeamPlayers(i);
		if (count > 4)
			extra += count - 4;
	}

	return extra;
}

static void ClampToScreenTopLeft(int& y, int& height)
{
	int maxHeight = hud::YSize(hud_scalescoreboard);
	if (height > maxHeight)
	{
		y = -(maxHeight / 2);
		height = maxHeight;
		if (maxHeight % 2 != 0)
			height--;
	}
	if (abs(y) > maxHeight / 2)
	{
		if (y < 0)
			y = -maxHeight / 2;
		else
			y = maxHeight / 2;
	}
}

// [AM] Draw the scoreboard
void Scoreboard(player_t *player)
{
	// Calculate height
	int height, y;
	int extra_spec_rows = 0;
	int extra_player_rows = 0;

	// Reset playerID to self if ever happening to spy.
	if (gamestate == GS_INTERMISSION and not (netdemo.isInPlayback() and cmdstate.IsFreecam()))
		cmdstate.ResetDisplayPlayer();

	int extraQuadRows = 0;

	if (G_IsTeamGame())
	{
		height = 100;

		// Team scoreboard was designed for 4 players on a team. If there are more, increase the height.
		extra_player_rows += GetExtraPlayerTeamRowsQuad();

		if (sv_teamsinplay > 2)
		{
			int teams = sv_teamsinplay.asInt();
			if (teams % 2 != 0)
				teams++;
			extraQuadRows = teams - 2;
			height += extraQuadRows / 2 * DefaultTeamHeight;
			height += extraQuadRows * 16;
		}
	}
	else
	{
		height = 92;

		// Normal scoreboard was designed for 4 players. If there are more, increase the height.
		int inGamePlayers = static_cast<int>(P_NumPlayersInGame());
		if (inGamePlayers > 4)
			extra_player_rows += inGamePlayers - 4;
	}

	// If there are more than 3 spectators, increase the height.
	int specs = hud::CountSpectators();
	if (specs > 3)
		extra_spec_rows += ((specs + 2) / 3) - 1;

	height += extra_player_rows * 8;
	height += extra_spec_rows * 8;

	// Starting Y position, measured from the center up.
	y = -(height / 2);
	if (y > -96)
	{
		// Scoreboard starts slightly off-center, then grows to be centered.
		// -96 makes it even with where the default lowres TDM begins.
		// For the record, the lowres DM scoreboard begins at -54.
		y = -96;
	}

	ClampToScreenTopLeft(y, height);
	hud::Dim(0, y, HiResolutionWidth, height, hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE, hud::X_CENTER, hud::Y_TOP);

	hud::drawHeader(player, y + 4);
	if (G_IsTeamGame())
	{
		// Teams after 2 require extra player count in header
		int teams = sv_teamsinplay - 2;
		if (teams % 2 != 0)
			teams++;
		y += 31 + (teams * 8);
		hud::drawTeamScores(player, y, extra_player_rows);
	}
	else
	{
		y += 31;
		hud::drawScores(player, y, extra_player_rows);
		y += extra_player_rows * 8 + 48;
	}

	hud::drawSpectators(player, y, extra_spec_rows);
}

// [AM] Draw the low-resolution scoreboard header.
void drawLowHeader(player_t *player, int y) {
	std::string str = G_GametypeName();

	hud::DrawText(0, y, hud_scalescoreboard,
	              hud::X_CENTER, hud::Y_MIDDLE,
	              hud::X_CENTER, hud::Y_TOP,
	              str.c_str(), CR_GOLD, true);

	const int lineY = y + 11;
	for (int xi = -LOW_SCOREBOARD_EDGE + 1; xi < LOW_SCOREBOARD_EDGE; xi += 2) {
		hud::DrawTranslatedTexture(xi, lineY, hud_scalescoreboard,
		                         hud::X_CENTER, hud::Y_MIDDLE,
		                         hud::X_CENTER, hud::Y_TOP,
		                         sbline, Ranges + (static_cast<ptrdiff_t>(CR_GREY) * 256), true);
	}
}

// [AM] Draw low-resolution teamless gametype scores.
void drawLowScores(player_t* player, int y, byte extra_rows)
{
	std::string str;

	// Valid column types.
	scoreCol_e columns[3] = {SCOL_NONE, SCOL_NONE, SCOL_NONE};
	const int columnX[3] = {22, 50, 90};

	// Run column selection logic.
	scoreCols(columns);

	const int lineY = y + 11;
	const int dataY = y + 14;

	// Draw columns first.
	byte limit = extra_rows + 4;
	for (size_t i = 0; i < ARRAY_LENGTH(columns); i++)
	{
		const int x = columnX[i];
		switch (columns[i])
		{
		case SCOL_NONE:
			break;
		case SCOL_DAMAGE:
			hud::DrawText(x, y, hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
			              hud::X_RIGHT, hud::Y_TOP, "DMG", CR_GREY, true);
			hud::EAPlayerDamage(x, dataY, hud_scalescoreboard, hud::X_CENTER,
			                    hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, 1, limit, true);
			break;
		case SCOL_LIVES:
			hud::DrawText(x, y, hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
			              hud::X_RIGHT, hud::Y_TOP, "LIV", CR_GREY, true);
			hud::EAPlayerLives(x, dataY, hud_scalescoreboard, hud::X_CENTER,
			                   hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, 1, limit, true);
			break;
		case SCOL_DEATHS:
			hud::DrawText(x, y, hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
			              hud::X_RIGHT, hud::Y_TOP, "DTH", CR_GREY, true);
			hud::EAPlayerDeaths(x, dataY, hud_scalescoreboard, hud::X_CENTER,
			                    hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, 1, limit, true);
			break;
		case SCOL_WINS:
			hud::DrawText(x, y, hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
			              hud::X_RIGHT, hud::Y_TOP, "WIN", CR_GREY, true);
			hud::EAPlayerRoundWins(x, dataY, hud_scalescoreboard, hud::X_CENTER,
			                       hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, 1, limit,
			                       true);
			break;
		case SCOL_FRAGS:
			hud::DrawText(x, y, hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
			              hud::X_RIGHT, hud::Y_TOP, "FRG", CR_GREY, true);
			hud::EAPlayerFrags(x, dataY, hud_scalescoreboard, hud::X_CENTER,
			                   hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, 1, limit, true);
			break;
		case SCOL_KD:
			hud::DrawText(x, y, hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
			              hud::X_RIGHT, hud::Y_TOP, "K/D", CR_GREY, true);
			hud::EAPlayerKD(x, dataY, hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
			                hud::X_RIGHT, hud::Y_TOP, 1, limit, true);
			break;
		}
	}

	// Other column headers
	hud::DrawText(-LOW_SCOREBOARD_EDGE + NAME_INDENT, y, hud_scalescoreboard, hud::X_CENTER,
	              hud::Y_MIDDLE, hud::X_LEFT, hud::Y_TOP, "Name", CR_GREY, true);
	hud::DrawText(LOW_SCOREBOARD_TIME_X, y, hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
	              hud::X_RIGHT, hud::Y_TOP, "MIN", CR_GREY, true);
	hud::DrawText(LOW_SCOREBOARD_EDGE, y, hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE,
	              hud::X_RIGHT, hud::Y_TOP, "PNG", CR_GREY, true);

	for (int xi = -LOW_SCOREBOARD_EDGE + 1; xi < LOW_SCOREBOARD_EDGE; xi += 2)
	{
		hud::DrawTranslatedTexture(xi, lineY, hud_scalescoreboard,
		                         hud::X_CENTER, hud::Y_MIDDLE,
		                         hud::X_CENTER, hud::Y_TOP,
		                         ::sbline, Ranges + (static_cast<ptrdiff_t>(CR_GREY) * 256), true);
	}

	// Ingame Players
	hud::EAPlayerColors(-LOW_SCOREBOARD_EDGE, dataY, PLAYER_COLOR_SIZE, PLAYER_COLOR_SIZE,
	                    hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE, hud::X_LEFT,
	                    hud::Y_TOP, 1, limit);
	hud::EAPlayerNames(-LOW_SCOREBOARD_EDGE + NAME_INDENT, dataY, hud_scalescoreboard,
	                   hud::X_CENTER, hud::Y_MIDDLE, hud::X_LEFT, hud::Y_TOP, 1, limit, true);

	// Other column data
	hud::EAPlayerTimes(LOW_SCOREBOARD_TIME_X, dataY, hud_scalescoreboard, hud::X_CENTER,
	                   hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, 1, limit, true);
	hud::EAPlayerPings(LOW_SCOREBOARD_EDGE, dataY, hud_scalescoreboard, hud::X_CENTER,
	                   hud::Y_MIDDLE,
	                   hud::X_RIGHT, hud::Y_TOP, 1, limit, true);
}

// [AM] Draw low-resolution team gametype scores.
void drawLowTeamScores(player_t *player, int y, byte extra_rows) {
	int color;
	std::string str;

	// Column headers
	hud::DrawText(-LOW_SCOREBOARD_EDGE + NAME_INDENT, y, hud_scalescoreboard,
	              hud::X_CENTER, hud::Y_MIDDLE,
	              hud::X_LEFT, hud::Y_TOP,
	              "Name", CR_GREY, true);

	if (sv_gametype == GM_CTF)
	{
		hud::DrawText(LOW_TEAM_CTF_PLAYERS_X, y, hud_scalescoreboard, hud::X_CENTER,
		              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, "PPL", CR_GREY, true);
		if (g_lives)
		{
			hud::DrawText(LOW_TEAM_POINTS_X, y, hud_scalescoreboard, hud::X_CENTER,
			              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, "PTS", CR_GREY, true);
			hud::DrawText(LOW_TEAM_STAT_X, y, hud_scalescoreboard, hud::X_CENTER,
			              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, "LIV", CR_GREY, true);
		}
		else
		{
			hud::DrawText(LOW_TEAM_POINTS_X, y, hud_scalescoreboard, hud::X_CENTER,
			              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, "PTS", CR_GREY, true);
			hud::DrawText(LOW_TEAM_STAT_X, y, hud_scalescoreboard, hud::X_CENTER,
			              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, "FRG", CR_GREY, true);
		}
	}
	else
	{
		hud::DrawText(LOW_TEAM_PLAYERS_X, y, hud_scalescoreboard, hud::X_CENTER,
		              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, "PPL", CR_GREY, true);
		if (g_lives)
		{
			hud::DrawText(LOW_TEAM_FRAGS_X, y, hud_scalescoreboard, hud::X_CENTER,
			              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, "FRG", CR_GREY, true);
			hud::DrawText(LOW_TEAM_STAT_X, y, hud_scalescoreboard, hud::X_CENTER,
			              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, "LIV", CR_GREY, true);
		}
		else
		{
			hud::DrawText(LOW_TEAM_FRAGS_X, y, hud_scalescoreboard, hud::X_CENTER,
			              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, "FRG", CR_GREY, true);
			hud::DrawText(LOW_TEAM_STAT_X, y, hud_scalescoreboard, hud::X_CENTER,
			              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, "K/D", CR_GREY, true);
		}
	}
	hud::DrawText(LOW_SCOREBOARD_TIME_X, y, hud_scalescoreboard,
	              hud::X_CENTER, hud::Y_MIDDLE,
	              hud::X_RIGHT, hud::Y_TOP,
	              "MIN", CR_GREY, true);
	hud::DrawText(LOW_SCOREBOARD_EDGE, y, hud_scalescoreboard,
	              hud::X_CENTER, hud::Y_MIDDLE,
	              hud::X_RIGHT, hud::Y_TOP,
	              "PNG", CR_GREY, true);

	int yOffset = 8;

	for (int i = 0; i < sv_teamsinplay; i++)
	{
		color = V_GetTextColor(GetTeamInfo(static_cast<team_t>(i))->TextColor);
		const int infoY = y + yOffset + 3;
		const int playersY = y + yOffset + LOW_TEAM_PLAYERS_ROW;

		const int bottomLineY = y + yOffset + 11;
		for (int xi = -LOW_SCOREBOARD_EDGE + 1; xi < LOW_SCOREBOARD_EDGE; xi += 2) {
			hud::DrawTranslatedTexture(xi, y + yOffset, hud_scalescoreboard,
			                         hud::X_CENTER, hud::Y_MIDDLE,
			                         hud::X_CENTER, hud::Y_TOP,
			                         sbline, Ranges + (static_cast<ptrdiff_t>(color) * 256), true);
			hud::DrawTranslatedTexture(xi, bottomLineY, hud_scalescoreboard,
			                         hud::X_CENTER, hud::Y_MIDDLE,
			                         hud::X_CENTER, hud::Y_TOP,
			                         sbline, Ranges + (static_cast<ptrdiff_t>(color) * 256), true);
		}

		// Team Info
		str = hud::TeamName(color, i);
		hud::DrawText(-LOW_SCOREBOARD_EDGE + NAME_INDENT, infoY, hud_scalescoreboard,
		              hud::X_CENTER, hud::Y_MIDDLE,
		              hud::X_LEFT, hud::Y_TOP,
		              str.c_str(), color, true);

		if (sv_gametype == GM_CTF)
		{
			str = hud::TeamPlayers(color, i);
			hud::DrawText(LOW_TEAM_CTF_PLAYERS_X, infoY, hud_scalescoreboard, hud::X_CENTER,
			              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, str.c_str(), color,
			              true);

			if (g_lives)
			{
				str = hud::TeamPoints(color, i);
				hud::DrawText(LOW_TEAM_POINTS_X, infoY, hud_scalescoreboard, hud::X_CENTER,
				              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, str.c_str(), color,
				              true);
				hud::TeamLives(str, color, i);
				hud::DrawText(LOW_TEAM_STAT_X, infoY, hud_scalescoreboard, hud::X_CENTER,
				              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, str.c_str(), color,
				              true);
			}
			else
			{
				str = hud::TeamPoints(color, i);
				hud::DrawText(LOW_TEAM_POINTS_X, infoY, hud_scalescoreboard, hud::X_CENTER,
				              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, str.c_str(), color,
				              true);
				str = hud::TeamFrags(color, i);
				hud::DrawText(LOW_TEAM_STAT_X, infoY, hud_scalescoreboard, hud::X_CENTER,
				              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, str.c_str(), color,
				              true);
			}
		}
		else
		{
			str = hud::TeamPlayers(color, i);
			hud::DrawText(LOW_TEAM_PLAYERS_X, infoY, hud_scalescoreboard, hud::X_CENTER,
			              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, str.c_str(), color,
			              true);

			if (g_lives)
			{
				str = hud::TeamPoints(color, i);
				hud::DrawText(LOW_TEAM_FRAGS_X, infoY, hud_scalescoreboard, hud::X_CENTER,
				              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, str.c_str(), color,
				              true);
				hud::TeamLives(str, color, i);
				hud::DrawText(LOW_TEAM_STAT_X, infoY, hud_scalescoreboard, hud::X_CENTER,
				              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, str.c_str(), color,
				              true);
			}
			else
			{
				str = hud::TeamPoints(color, i);
				hud::DrawText(LOW_TEAM_FRAGS_X, infoY, hud_scalescoreboard, hud::X_CENTER,
				              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, str.c_str(), color,
				              true);
				str = hud::TeamKD(color, i);
				hud::DrawText(LOW_TEAM_STAT_X, infoY, hud_scalescoreboard, hud::X_CENTER,
				              hud::Y_MIDDLE, hud::X_RIGHT, hud::Y_TOP, str.c_str(), color,
				              true);
			}
		}

		str = hud::TeamPing(color, i);
		hud::DrawText(LOW_SCOREBOARD_EDGE, infoY, hud_scalescoreboard,
		              hud::X_CENTER, hud::Y_MIDDLE,
		              hud::X_RIGHT, hud::Y_TOP,
		              str.c_str(), color, true);

		// Ingame Players
		byte limit = extra_rows + 4;
		hud::EATeamPlayerColors(-LOW_SCOREBOARD_EDGE, playersY, PLAYER_COLOR_SIZE,
		                        PLAYER_COLOR_SIZE, hud_scalescoreboard,
		                        hud::X_CENTER, hud::Y_MIDDLE,
		                        hud::X_LEFT, hud::Y_TOP,
		                        1, limit, i);
		hud::EATeamPlayerNames(-LOW_SCOREBOARD_EDGE + NAME_INDENT, playersY, hud_scalescoreboard,
		                       hud::X_CENTER, hud::Y_MIDDLE,
		                       hud::X_LEFT, hud::Y_TOP,
		                       1, limit, i, true);

		if (sv_gametype == GM_CTF)
		{
			if (g_lives)
			{
				hud::EATeamPlayerPoints(LOW_TEAM_POINTS_X, playersY, hud_scalescoreboard,
				                        hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT,
				                        hud::Y_TOP, 1, limit, i, true);
				hud::EATeamPlayerLives(LOW_TEAM_STAT_X, playersY, hud_scalescoreboard,
				                       hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT,
				                       hud::Y_TOP, 1, limit, i, true);
			}
			else
			{
				hud::EATeamPlayerPoints(LOW_TEAM_POINTS_X, playersY, hud_scalescoreboard,
				                        hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT,
				                        hud::Y_TOP, 1, limit, i, true);
				hud::EATeamPlayerFrags(LOW_TEAM_STAT_X, playersY, hud_scalescoreboard,
				                       hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT,
				                       hud::Y_TOP, 1, limit, i, true);
			}
		}
		else
		{
			if (g_lives)
			{
				hud::EATeamPlayerFrags(LOW_TEAM_FRAGS_X, playersY, hud_scalescoreboard,
				                       hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT,
				                       hud::Y_TOP, 1, limit, i, true);
				hud::EATeamPlayerLives(LOW_TEAM_STAT_X, playersY, hud_scalescoreboard,
				                       hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT,
				                       hud::Y_TOP, 1, limit, i, true);
			}
			else
			{
				hud::EATeamPlayerFrags(LOW_TEAM_FRAGS_X, playersY, hud_scalescoreboard,
				                       hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT,
				                       hud::Y_TOP, 1, limit, i, true);
				hud::EATeamPlayerKD(LOW_TEAM_STAT_X, playersY, hud_scalescoreboard,
				                    hud::X_CENTER, hud::Y_MIDDLE, hud::X_RIGHT,
				                    hud::Y_TOP, 1, limit, i, true);
			}
		}

		hud::EATeamPlayerTimes(LOW_SCOREBOARD_TIME_X, playersY, hud_scalescoreboard,
		                       hud::X_CENTER, hud::Y_MIDDLE,
		                       hud::X_RIGHT, hud::Y_TOP,
		                       1, limit, i, true);
		hud::EATeamPlayerPings(LOW_SCOREBOARD_EDGE, playersY, hud_scalescoreboard,
		                       hud::X_CENTER, hud::Y_MIDDLE,
		                       hud::X_RIGHT, hud::Y_TOP,
		                       1, limit, i, true);

		int count = std::max(hud::CountTeamPlayers(i), 4);
		yOffset += LOW_TEAM_PLAYERS_ROW + (count * 8);
	}

	y += yOffset;
}

// [AM] Draw low-resolution spectators.
void drawLowSpectators(player_t *player, int y, byte extra_rows) {
	static constexpr std::array<int, 2> tx = {-LOW_SCOREBOARD_EDGE, 1};

	for (int xi = -LOW_SCOREBOARD_EDGE + 1; xi < LOW_SCOREBOARD_EDGE; xi += 2) {
		hud::DrawTranslatedTexture(xi, y, hud_scalescoreboard,
		                         hud::X_CENTER, hud::Y_MIDDLE,
		                         hud::X_CENTER, hud::Y_TOP,
		                         sbline, Ranges + (static_cast<ptrdiff_t>(CR_GREY) * 256), true);
	}

	byte specs = hud::CountSpectators();
	byte limit;
	byte skip = 0;
	for (byte i = 0;i < 2;i++) {
		limit = (specs + 1 - i) / 2;
		if (extra_rows + 1 < limit) {
			limit = extra_rows + 1;
		}
		hud::EASpectatorNames(tx[i], y + 3, hud_scalescoreboard,
		                      hud::X_CENTER, hud::Y_MIDDLE,
		                      hud::X_LEFT, hud::Y_TOP,
		                      1, skip, limit, true);
		hud::EASpectatorPings(tx[i] + 121, y + 3, hud_scalescoreboard,
		                      hud::X_CENTER, hud::Y_MIDDLE,
		                      hud::X_LEFT, hud::Y_TOP,
		                      1, skip, limit, true);
		skip += limit;
	}
}

// [AM] Draw the low-resolution scoreboard.
void LowScoreboard(player_t *player)
{
	// Heights of the team and normal low-resolution scoreboards before any
	// extra rows are added.
	constexpr int TEAM_HEIGHT = 137;
	constexpr int NORMAL_HEIGHT = 80;

	int height, y;
	byte extra_spec_rows = 0;
	byte extra_player_rows = 0;

	if (G_IsTeamGame())
	{
		height = TEAM_HEIGHT;
		// Team scoreboard was designed for 4 players on a team.  If
		// there are more (per team), increase the height.
		extra_player_rows = GetExtraPlayerTeamRowsList();
	}
	else
	{
		height = NORMAL_HEIGHT;

		// Normal scoreboard was designed for 4 players.  If there are more, increase the height.
		int players = static_cast<int>(P_NumPlayersInGame());
		if (players > 4)
			extra_player_rows += players - 4;
	}

	// If there are more than 2 spectators, increase the height.
	int specs = hud::CountSpectators();
	if (specs > 2)
		extra_spec_rows += ((specs + 1) / 2) - 1;

	height += (extra_player_rows + extra_spec_rows) * 8;
	if (sv_teamsinplay > 2)
		height += (sv_teamsinplay.asInt() / 2) * 46;

	// Starting Y position, measured from the center up.
	y = -(height / 2);
	// Scoreboard starts slightly off-center, then grows to be centered.
	// -96 makes it even with where the default lowres TDM begins.
	// For the record, the lowres DM scoreboard begins at -54.
	if (y > -64)
		y = -64;

	ClampToScreenTopLeft(y, height);

	// Dim the background.
	hud::Dim(0, y, 300, height, hud_scalescoreboard, hud::X_CENTER, hud::Y_MIDDLE, hud::X_CENTER, hud::Y_TOP);

	hud::drawLowHeader(player, y + 4);

	const int scoresY = y + 18;
	if (G_IsTeamGame())
		hud::drawLowTeamScores(player, scoresY, extra_player_rows);
	else
		hud::drawLowScores(player, scoresY, extra_player_rows);

	hud::drawLowSpectators(player, y + (height - 14 - (extra_spec_rows * 8)),
	                       extra_spec_rows);
}

}

void HU_DrawScores(player_t *player)
{
	// the scoreboard draws in a face of its own, sized for its rows
	const V_FaceSubstitution scoreboard_face(FACE_SMALL, FACE_SCOREBOARD);

	if (hud::XSize(hud_scalescoreboard) >= HiResolutionWidth)
		hud::Scoreboard(player);
	else
		hud::LowScoreboard(player);
}

//
// [Toke] OdamexEffect
// Draws the 50% reduction in brightness effect
//
void OdamexEffect (int xa, int ya, int xb, int yb)
{
	if (xa < 0 || ya < 0 || xb > I_GetSurfaceWidth() || yb > I_GetSurfaceHeight())
		return;

	screen->Dim(xa, ya, xb - xa, yb - ya);
}


//
// Comparison functors for sorting vectors of players
//
struct compare_player_frags
{
	bool operator()(const player_t* arg1, const player_t* arg2) const
	{
		if (!G_IsDuelGame() && G_IsRoundsGame())
		{
			return arg2->totalpoints < arg1->totalpoints;
		}

		return arg2->fragcount < arg1->fragcount;
	}
};

struct compare_player_kills
{
	bool operator()(const player_t* arg1, const player_t* arg2) const
	{
		return arg2->killcount < arg1->killcount;
	}
};

struct compare_player_points
{
	bool operator()(const player_t* arg1, const player_t* arg2) const
	{
		if (G_IsRoundsGame())
		{
			return arg2->totalpoints < arg1->totalpoints;
		}

		return arg2->points < arg1->points;
	}
};

struct compare_player_names
{
	bool operator()(const player_t* arg1, const player_t* arg2) const
	{
		return arg1->userinfo.netname < arg2->userinfo.netname;
	}
};


static float HU_CalculateKillDeathRatio(const player_t* player)
{
	if (player->killcount <= 0)	// Copied from HU_DMScores1.
		return 0.0f;
	else if (player->killcount >= 1 && player->deathcount == 0)
		return static_cast<float>(player->killcount);
	else
		return static_cast<float>(player->killcount) / static_cast<float>(player->deathcount);
}

static float HU_CalculateFragDeathRatio(const player_t* player)
{

	int frags = 0;
	int deaths = 0;

	if (G_IsRoundsGame() && !G_IsDuelGame())
	{
		frags = player->totalpoints;
		deaths = player->totaldeaths;
	}
	else
	{
		frags = player->fragcount;
		deaths = player->deathcount;
	}


	if (frags <= 0)	// Copied from HU_DMScores1.
		return 0.0f;
	else if (frags >= 1 && deaths == 0)
		return static_cast<float>(frags);
	else
		return static_cast<float>(frags) / static_cast<float>(deaths);
}

//
// HU_ConsoleScores
// Draws scoreboard to console.
//
// [AM] This should be cleaned up and commonized, because it's useful on the
//      client and server.
//
void HU_ConsoleScores(player_t *player)
{
	std::string str;

	typedef std::list<const player_t*> PlayerPtrList;
	PlayerPtrList sortedplayers;
	PlayerPtrList sortedspectators;

	for (const auto& player : players)
		if (player.ingame() && !player.spectator)
			sortedplayers.push_back(&player);
		else
			sortedspectators.push_back(&player);

	// One of these at each end prevents the following from
	// drawing on the screen itself.
	C_ToggleConsole();

	if (sv_gametype == GM_CTF)
	{
		compare_player_points comparison_functor;
		sortedplayers.sort(comparison_functor);

		PrintFmt_Bold("\n--------------------------------------\n");
		PrintFmt_Bold("           CAPTURE THE FLAG\n");

		if (sv_scorelimit)
			str = fmt::format("Scorelimit: {:<6d}", sv_scorelimit.asInt());
		else
			str = "Scorelimit: N/A   ";

		PrintFmt_Bold("{}  ", str);

		if (sv_timelimit)
			str = fmt::format("Timelimit: {:<7d}", sv_timelimit.asInt());
		else
			str = "Timelimit: N/A";

		PrintFmt_Bold("%18s\n", str);

		for (int team_num = 0; team_num < sv_teamsinplay; team_num++)
		{
			if (team_num == TEAM_BLUE)
				PrintFmt_Bold("\n-----------------------------BLUE TEAM\n");
			else if (team_num == TEAM_RED)
				PrintFmt_Bold("\n------------------------------RED TEAM\n");
			else if (team_num == TEAM_GREEN)
				PrintFmt_Bold("\n----------------------------GREEN TEAM\n");
			else		// shouldn't happen
				PrintFmt_Bold("\n--------------------------UNKNOWN TEAM\n");

			PrintFmt_Bold("Name            Points Caps Frags Time\n");
			PrintFmt_Bold("--------------------------------------\n");

			for (const auto& itplayer : sortedplayers)
			{
				if (itplayer->userinfo.team == team_num)
				{
					str = fmt::format("{:<15s} {:<6d} N/A  {:<5d} {:4d}\n",
							itplayer->userinfo.netname,
							itplayer->points,
							//itplayer->captures,
							itplayer->fragcount,
							itplayer->GameTime / 60);

					if (itplayer == player)
						PrintFmt_Bold("{}", str);
					else
						PrintFmt("{}", str);
				}
			}
		}
	}

	else if (sv_gametype == GM_TEAMDM)
	{
		compare_player_frags comparison_functor;
		sortedplayers.sort(comparison_functor);

		PrintFmt_Bold("\n--------------------------------------\n");
		PrintFmt_Bold("           TEAM DEATHMATCH\n");

		if (sv_fraglimit)
			str = fmt::format("Fraglimit: {:<7d}", sv_fraglimit.asInt());
		else
			str = "Fraglimit: N/A    ";

		PrintFmt_Bold("{}  ", str);

		if (sv_timelimit)
			str = fmt::format("Timelimit: {:<7d}", sv_timelimit.asInt());
		else
			str = "Timelimit: N/A";

		PrintFmt_Bold("{:18s}\n", str);

		for (int team_num = 0; team_num < sv_teamsinplay; team_num++)
		{
			if (team_num == TEAM_BLUE)
				PrintFmt_Bold("\n-----------------------------BLUE TEAM\n");
			else if (team_num == TEAM_RED)
				PrintFmt_Bold("\n------------------------------RED TEAM\n");
			else if (team_num == TEAM_GREEN)
				PrintFmt_Bold("\n----------------------------GREEN TEAM\n");
			else		// shouldn't happen
				PrintFmt_Bold("\n--------------------------UNKNOWN TEAM\n");

			PrintFmt_Bold("Name            Frags Deaths  K/D Time\n");
			PrintFmt_Bold("--------------------------------------\n");

			for (const auto& itplayer : sortedplayers)
			{
				if (itplayer->userinfo.team == team_num)
				{
					str = fmt::format("{:<15s} {:<5d} {:<6d} {:2.1f} {:4d}\n",
							itplayer->userinfo.netname,
							itplayer->fragcount,
							itplayer->deathcount,
							HU_CalculateFragDeathRatio(itplayer),
							itplayer->GameTime / 60);

					if (itplayer == player)
						PrintFmt_Bold("{}", str);
					else
						PrintFmt("{}", str);
				}
			}
		}
	}

	else if (sv_gametype == GM_DM)
	{
		compare_player_frags comparison_functor;
		sortedplayers.sort(comparison_functor);

		PrintFmt_Bold("\n--------------------------------------\n");
		PrintFmt_Bold("              DEATHMATCH\n");

		if (sv_fraglimit)
			str = fmt::format("Fraglimit: {:<7d}", sv_fraglimit.asInt());
		else
			str = "Fraglimit: N/A    ";

		PrintFmt_Bold("{}  ", str);

		if (sv_timelimit)
			str = fmt::format("Timelimit: {:<7d}", sv_timelimit.asInt());
		else
			str = "Timelimit: N/A";

		PrintFmt_Bold("{:18s}\n", str);

		PrintFmt_Bold("Name            Frags Deaths  K/D Time\n");
		PrintFmt_Bold("--------------------------------------\n");

		for (const auto& itplayer : sortedplayers)
		{
			str = fmt::format("{:<15s} {:<5d} {:<6d} {:2.1} {:4d}\n",
					itplayer->userinfo.netname,
					itplayer->fragcount,
					itplayer->deathcount,
					HU_CalculateFragDeathRatio(itplayer),
					itplayer->GameTime / 60);

			if (itplayer == player)
				PrintFmt_Bold("{}", str);
			else
				PrintFmt("{}", str);
		}

	}

	else if (G_IsLivesGame())
	{
		compare_player_kills comparison_functor;
		sortedplayers.sort(comparison_functor);

		PrintFmt_Bold("\n--------------------------------------\n");
		if (sv_gametype == GM_COOP)
			PrintFmt_Bold("             COOPERATIVE\n");
		else
			PrintFmt_Bold("                HORDE\n");
		PrintFmt_Bold("Name            Kills Deaths  K/D Time\n");
		PrintFmt_Bold("--------------------------------------\n");

		for (const auto& itplayer : sortedplayers)
		{
			str = fmt::format("{:<15s} {:<5d} {:<6d} {:2.1} {:4d}\n",
					itplayer->userinfo.netname,
					itplayer->killcount,
					itplayer->deathcount,
					HU_CalculateKillDeathRatio(itplayer),
					itplayer->GameTime / 60);

			if (itplayer == player)
				PrintFmt_Bold("{}", str);
			else
				PrintFmt("{}", str);
		}
	}

	if (!sortedspectators.empty())
	{
		compare_player_names comparison_functor;
		sortedspectators.sort(comparison_functor);

		PrintFmt_Bold("\n----------------------------SPECTATORS\n");

		for (const auto& itplayer : sortedspectators)
		{
			str = fmt::format("{:<15s}\n", itplayer->userinfo.netname);
			if (itplayer == player)
				PrintFmt_Bold("{}", str);
			else
				PrintFmt("{}", str);
		}
	}

	PrintFmt(PRINT_HIGH, "\n");

	C_ToggleConsole();
}

BEGIN_COMMAND (displayscores)
{
	if (multiplayer)
	    HU_ConsoleScores(&consoleplayer());
	else
		PrintFmt(PRINT_HIGH, "This command is only used for multiplayer games.");
}
END_COMMAND (displayscores)
