// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// Copyright (C) 1993-1996 by id Software, Inc.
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
//	Draw statistics about mouse input.
//
//-----------------------------------------------------------------------------

#pragma once

#include "v_basegraph.h"

//
// MouseGraph
//
// The most recent mouse movements, as shown by hud_mousegraph.
//
class MouseGraph final : public BaseGraph
{
public:
	static constexpr int TYPE_OFF = 0;
	static constexpr int TYPE_LINE = 1; // X and Y over time.
	static constexpr int TYPE_PLOT = 2; // X against Y.

	MouseGraph() noexcept;
	void append(int x, int y);
	void draw(int type);

protected:
	void drawSamples(const rectInt_t& box) const override;
	void drawLabels(const rectInt_t& box) const override;

private:
	// Offset of a value from the center of the graph in pixels.
	[[nodiscard]] int getOffset(double value) const;

	samples_t mSamplesX{};
	samples_t mSamplesY{};
	int       mType = TYPE_OFF;
};

extern MouseGraph mousegraph;
