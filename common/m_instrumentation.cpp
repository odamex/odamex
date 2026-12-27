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

namespace
{
size_t EnableStopwatches(StopwatchManager& managerRef, const std::string& i_regex)
{
	auto watches = managerRef.Find(i_regex);
	for (auto& watch : watches)
	{
		watch.second->Enable();
	}

	return watches.size();
}

size_t DisableStopwatches(StopwatchManager& managerRef, const std::string& i_regex)
{
	auto watches = managerRef.Find(i_regex);
	for (auto& watch : watches)
	{
		watch.second->Disable();
	}

	return watches.size();
}
}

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
            if (!M_IsPathSep(path.back()))
            {
                path += PATHSEP;
            }

            const std::string filepath = path + argv[1];

            if (manager.StartRecording(path + argv[1]))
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
        }
    }
	PrintFmt(PRINT_HIGH, "Usage: inststop (sim | disp)\n");
}
END_COMMAND(inststop)

/*
std::shared_ptr<Stopwatch> TimingInstr::CreateStopwatch(const std::string& i_name)
{
	return m_manager.CreateStopwatch(i_name);
}

bool TimingInstr::StartRecording(const std::string& i_filename)
{
	return m_manager.StartRecording(i_filename);
}

void TimingInstr::ManageRecording(int i_tic)
{
	m_manager.ObtainSamples(i_tic);
}

bool TimingInstr::StopRecording()
{
	return m_manager.StopRecording();
}

const std::string& TimingInstr::GetFilename()
{
	return m_manager.GetFilename();
}
*/
