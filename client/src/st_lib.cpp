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
//		The status bar widget code.
//		[RH] Widget coordinates are now relative to status bar
//			 instead of the game screen.
//
//-----------------------------------------------------------------------------

#include "odamex.h"

#include <algorithm>

#include "st_stuff.h"
#include "i_video.h"	// IWindowSurface
#include "st_lib.h"
#include "r_local.h"	// R_GetRenderingSurface()

// [RH] Routines to stretch status bar graphics depending on st_scale cvar.
EXTERN_CVAR(st_scale)

//
// StatusBarWidget_Base::clearRect
//
// Copies a rectangular portion of the status bar background surface onto
// the drawing surface. This is used prior to drawing a widget (number or patch)
// onto the surface.
//
void StatusBarWidget_Base::clearRect(int x, int y, int w, int h)
{
	// keep to the background, since the copy is made at the same spot
	if (x < 0)
	{
		w += x;
		x = 0;
	}
	if (y < 0)
	{
		h += y;
		y = 0;
	}
	w = std::min(w, stbar_surface->getWidth() - x);
	h = std::min(h, stbar_surface->getHeight() - y);

	if (w <= 0 or h <= 0)
		return;

	if (st_scale)
	{
		// draw onto stnum_surface, which will be stretched and blitted
		// onto the rendering surface at the end of the frame.
		stnum_surface->blit(stbar_surface, x, y, w, h, x, y, w, h);
	}
	else
	{
		// draw directly onto the rendering surface since stretching isn't being used.
		R_GetRenderingSurface()->blit(stbar_surface, x, y, w, h, x + ST_X, y + ST_Y, w,
		                              h);
	}
}

//
// StatusBarWidget_Base::drawPatch
//
// Draws a patch onto the drawing surface. STlib_ClearRect should be used to
// draw a fresh copy of the background prior to drawing the patch.
//
void StatusBarWidget_Base::drawPatch(int x, int y, const patch_t* p)
{
	if (st_scale)
	{
		// draw onto stnum_surface, which will be stretched and blitted
		// onto the rendering surface at the end of the frame.
		const DCanvas* canvas = stnum_surface->getDefaultCanvas();
		canvas->DrawPatch(p, x, y);
	}
	else
	{
		// draw directly onto the rendering surface since stretching isn't being used.
		const DCanvas* canvas = R_GetRenderingSurface()->getDefaultCanvas();
		canvas->DrawPatch(p, x + ST_X, y + ST_Y);
	}
}

//
// StatusBarWidgetNumber::drawPatch
//
// Draws a patch where DrawPatch puts it, taking its offsets into account, and
// remembers the area so the next number can clear it.
//
void StatusBarWidgetNumber::drawPatch(int x, int y, const patch_t* p)
{
	StatusBarWidget_Base::drawPatch(x, y, p);

	const int x1 = x - p->leftoffset();
	const int y1 = y - p->topoffset();
	m_drawn.add(x1, y1, x1 + p->width(), y1 + p->height());
}

void StatusBarWidgetNumber::drawnarea_t::add(int ax1, int ay1, int ax2, int ay2)
{
	if (empty)
	{
		*this = {.x1 = ax1, .y1 = ay1, .x2 = ax2, .y2 = ay2, .empty = false};
		return;
	}

	x1 = std::min(x1, ax1);
	y1 = std::min(y1, ay1);
	x2 = std::max(x2, ax2);
	y2 = std::max(y2, ay2);
}

void StatusBarWidgetNumber::init(int x_, int y_, lumpHandle_t* pl, int* num_,
                                 int maxdigits_)
{
	m_x = x_;
	m_y = y_;
	m_drawn = {};
	oldnum = 0;
	maxdigits = maxdigits_;
	num = num_;
	p = pl;
}

//
// st_number_s::update
//
// A fairly efficient way to draw a number based on differences from the
// old number. Worth the trouble?
//
void StatusBarWidgetNumber::update(bool force_refresh, bool cleararea)
{
	// [jsd]: prevent null references as hard as possible
	if (num == NULL || p == NULL)
		return;

	// only draw if the number is different or refresh is forced
	if (!(force_refresh || oldnum != *num))
		return;

	int number = *num;
	oldnum = *num;

	const bool negative = number < 0;

	if (negative)
	{
		if (maxdigits == 2 && number < -9)
			number = -9;
		else if (maxdigits == 3 && number < -99)
			number = -99;

		number = -number;
	}

	const patch_t* p0 = W_ResolvePatchHandle(p[0]);
	const int w = p0->width();
	const int h = p0->height();

	// clear the area
	if (cleararea)
	{
		// Digits that are wider than the 0, or offset, or shadowed, reach past
		// the space a number is laid out in, so wipe whatever the last number
		// drew over along with it.
		drawnarea_t area = m_drawn;
		area.add(m_x - (w * maxdigits), m_y, m_x, m_y + h);
		clearRect(area.x1, area.y1, area.x2 - area.x1, area.y2 - area.y1);
	}
	m_drawn = {};

	// if non-number, do not draw it
	if (number == ST_DONT_DRAW_NUM)
		return;

	int drawx = m_x;

	// in the special case of 0, you draw 0
	if (number == 0)
		drawPatch(drawx - w, m_y, p0);

	// draw the new number
	for (int numdigits = maxdigits; number && numdigits; numdigits--)
	{
		const patch_t* pnum = W_ResolvePatchHandle(p[number % 10]);
		drawx -= w;
		drawPatch(drawx, m_y, pnum);
		number /= 10;
	}

	// draw a minus sign if necessary
	if (negative)
		drawPatch(drawx - 8, m_y, W_ResolvePatchHandle(negminus));
}

void StatusBarWidgetPercent::init(int x, int y, lumpHandle_t* pl, int* num,
                                  lumpHandle_t percent_patch)
{
	StatusBarWidgetNumber::init(x, y, pl, num, 3);
	m_percentLump = percent_patch;
}

void StatusBarWidgetPercent::update(bool force_refresh)
{
	const bool changed = num != nullptr and oldnum != *num;

	StatusBarWidgetNumber::update(force_refresh);

	// Clearing the number can take a bite out of the sign when the digits
	// reach over it, so it goes back on top whenever the number is redrawn.
	if (force_refresh or changed)
		drawPatch(getX(), getY(), W_ResolvePatchHandle(m_percentLump));
}

void StatusBarWidgetMultiIcon::init(int x_, int y_, lumpHandle_t* il, int* inum_)
{
	m_x = x_;
	m_y = y_;
	oldinum = -1;
	inum = inum_;
	p = il;
}

void StatusBarWidgetMultiIcon::update(bool force_refresh)
{
	if ((force_refresh || oldinum != *inum) && (*inum != -1))
	{
		// clear the background area
		if (oldinum != -1)
		{
			const patch_t* oldnum = W_ResolvePatchHandle(p[oldinum]);
			const int drawx = m_x - oldnum->leftoffset();
			const int drawy = m_y - oldnum->topoffset();
			const int w = oldnum->width();
			const int h = oldnum->height();

			clearRect(drawx, drawy, w, h);
		}

		drawPatch(m_x, m_y, W_ResolvePatchHandle(p[*inum]));
		oldinum = *inum;
	}
}
