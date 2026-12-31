// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// Copyright (C) 2026 by Jim Thoenen.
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
//  Singletons for coordinating the enablement and recording of multiple timing
//  instrumentation Stopwatches.
//
//-----------------------------------------------------------------------------

#include "m_instrumentation.h"

#include "doomfunc.h"

#include "c_dispatch.h"
#include "m_fileio.h"
#ifdef SERVER_APP
#include "p_instrumentation.h"
#endif

namespace
{
size_t EnableStopwatches(StopwatchManager& managerRef, const std::string& i_regex)
{
	const auto watches = managerRef.Find(i_regex);
	for (const auto& watch : watches)
	{
		watch.second->Enable();
	}

	return watches.size();
}

size_t DisableStopwatches(StopwatchManager& managerRef, const std::string& i_regex)
{
	const auto watches = managerRef.Find(i_regex);
	for (const auto& watch : watches)
	{
		watch.second->Disable();
	}

	return watches.size();
}

void ListStopwatches(StopwatchManager& managerRef, const char* i_managerName, const std::string& i_regex)
{
	const auto watches = managerRef.Find(i_regex);
	for (const auto& watch : watches)
	{
		PrintFmt(PRINT_HIGH, "{} {}{}\n", i_managerName, watch.first, watch.second->IsEnabled() ? " (enabled)" : "");
	}

	PrintFmt(PRINT_HIGH, "{} {} stopwatch{}\n", watches.size(), i_managerName, watches.size() == 1 ? "" : "es");
}
}

namespace
{
std::string_view WithoutPrefix(std::string_view i_name)
{
	return i_name.substr(i_name.find('_') + 1);
}
}

const StopwatchGroup* FindStopwatchGroup(const std::vector<StopwatchGroup>& groups, std::string_view i_name)
{
	for (const auto& group : groups)
	{
		if (iequals(i_name, std::string_view(group.name)) or iequals(i_name, WithoutPrefix(group.name)))
		{
			return &group;
		}
	}
	return nullptr;
}

void PrintStopwatchGroups(const std::vector<StopwatchGroup>& groups, std::string_view i_managerName)
{
	std::string names;
	for (const auto& group : groups)
	{
		names += ' ';
		names += WithoutPrefix(group.name);
	}
	PrintFmt(PRINT_HIGH, "Categories for {}:{}\n", i_managerName, names);
}

BEGIN_COMMAND(instlist)
{
	const bool isSim  = argc > 1 and iequals(argv[1], "sim");
	const bool isDisp = argc > 1 and iequals(argv[1], "disp");

	if (argc > 1 and not isSim and not isDisp)
	{
		PrintFmt(PRINT_HIGH, "Usage: instlist [(sim | disp) [regex]]\n");
		return;
	}

	const std::string regex = argc > 2 ? argv[2] : ".*";
	if (not isDisp)
	{
		ListStopwatches(SimInstr(), "sim", regex);
	}
	if (not isSim)
	{
		ListStopwatches(DisplayInstr(), "disp", regex);
	}
}
END_COMMAND(instlist)

BEGIN_COMMAND(instenable)
{
	if (argc > 2)
	{
		const bool isSim  = iequals(argv[1], "sim");
		const bool isDisp = iequals(argv[1], "disp");

		if (isSim or isDisp)
		{
			const size_t enabledCount = EnableStopwatches(isSim  ? SimInstr() : DisplayInstr(), argv[2]);

			PrintFmt(PRINT_HIGH, "Enabled {} {} stopwatch{}\n", enabledCount, argv[1], enabledCount == 1 ? "" : "es");
			return;
		}
	}
	PrintFmt(PRINT_HIGH, "Usage: instenable (sim | disp) <regex>\n");
}
END_COMMAND(instenable)

BEGIN_COMMAND(instdisable)
{
	if (argc > 2)
	{
		const bool isSim  = iequals(argv[1], "sim");
		const bool isDisp = iequals(argv[1], "disp");

		if (isSim or isDisp)
		{
			const size_t enabledCount = DisableStopwatches(isSim  ? SimInstr() : DisplayInstr(), argv[2]);

			PrintFmt(PRINT_HIGH, "Disabled {} {} stopwatch{}\n", enabledCount, argv[1], enabledCount == 1 ? "" : "es");
			return;
		}
	}
	PrintFmt(PRINT_HIGH, "Usage: instdisable (sim | disp) <regex>\n");
}
END_COMMAND(instdisable)

BEGIN_COMMAND(instrecord)
{
	if (argc > 2)
	{
		const bool isSim  = iequals(argv[1], "sim");
		const bool isDisp = iequals(argv[1], "disp");

		if (isSim or isDisp)
		{
			StopwatchManager& manager = isSim ? SimInstr() : DisplayInstr();

			std::string path = M_GetWriteDir();
			if (not M_IsPathSep(path.back()))
			{
				path += PATHSEPCHAR;
			}

			const std::string filepath = path + argv[2];

			if (manager.StartRecording(path + argv[2]))      // TODO: absolute frame number for Display
			{
				PrintFmt(PRINT_HIGH, "Recording stopwatches to {}\n", filepath);
			}
			else
			{
				PrintFmt(PRINT_WARNING, "Cannot open file for recording: {}\n", filepath);
			}
			return;
		}
	}
	PrintFmt(PRINT_HIGH, "Usage: instrecord (sim | disp) <filename>\n");
}
END_COMMAND(instrecord)

BEGIN_COMMAND(inststop)
{
	if (argc == 2)
	{
		const bool isSim  = iequals(argv[1], "sim");
		const bool isDisp = iequals(argv[1], "disp");

		if (isSim or isDisp)
		{
			StopwatchManager& manager = isSim ? SimInstr() : DisplayInstr();
			const std::string filepath = manager.GetFilename();
			if (manager.StopRecording())
			{
				PrintFmt(PRINT_HIGH, "Stopped recording to {}\n", filepath);
			}
			else
			{
				PrintFmt(PRINT_HIGH, "No recording to stop.\n");
			}
			return;
		}
	}
	PrintFmt(PRINT_HIGH, "Usage: inststop (sim | disp)\n");
}
END_COMMAND(inststop)

// Server's version of instpreset just enables the stopwatches
// since there's no graph to worry about, and obviously only
// supports sim and not disp.
#ifdef SERVER_APP
BEGIN_COMMAND(instpreset)
{
	if (argc == 2 and iequals(argv[1], "sim"))
	{
		const size_t enabledCount = EnableStopwatches(SimInstr(), SIM_PRESET_REGEX);
		PrintFmt(PRINT_HIGH, "Enabled {} sim stopwatch{}\n", enabledCount, enabledCount == 1 ? "" : "es");
		return;
	}

	const auto groups = P_GetSimStopwatchGroups();
	if (argc == 3 and iequals(argv[1], "sim"))
	{
		if (const StopwatchGroup* group = FindStopwatchGroup(groups, argv[2]))
		{
			for (const auto& watch : group->stopwatches)
			{
				watch->Enable();
			}
			PrintFmt(PRINT_HIGH, "Enabled {} {} stopwatch{}\n", group->stopwatches.size(), group->name,
			         group->stopwatches.size() == 1 ? "" : "es");
			return;
		}
	}
	PrintFmt(PRINT_HIGH, "Usage: instpreset sim [category]\n"
	                     "Enables the stopwatches that add up to the time of a whole tic,\n"
	                     "or those of the functions that belong to a category.\n");
	PrintStopwatchGroups(groups, "sim");
}
END_COMMAND(instpreset)
#endif
