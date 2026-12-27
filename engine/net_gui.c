//
// Copyright(C) 2005-2014 Simon Howard
// Copyright(C) 2026 SensusDoom contributors
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// DESCRIPTION:
//     Headless replacement for the stock net_gui.c.  The stock file draws
//     a textscreen "waiting for players" dialog, which this build does not
//     have.  Here the controller (the -server player) simply auto-launches
//     the game once the expected number of players have joined; everyone
//     else waits for the launch message.  The start menu (src/lobby.c) shows
//     that we are waiting, and can call it off.  Players expected = -nodes <n>,
//     default 2 (car versus car).
//

#include <stdlib.h>

#include "doomtype.h"
#include "i_system.h"
#include "i_timer.h"
#include "m_argv.h"
#include "net_client.h"
#include "net_server.h"
#include "net_gui.h"
#include "plat.h"

boolean NET_WaitForLaunch(void)
{
    int expected_nodes = 2;
    int p;

    p = M_CheckParmWithArgs("-nodes", 1);
    if (p > 0)
    {
        expected_nodes = atoi(myargv[p + 1]);
        if (expected_nodes < 1)
            expected_nodes = 1;
    }

    while (net_waiting_for_launch)
    {
        NET_CL_Run();
        NET_SV_Run();

        if (!net_client_connected)
        {
            lobby_note("The connection was lost.");
            return false;
        }

        if (lobby_wait_cancelled())
            return false;

        if (net_client_received_wait_data
         && net_client_wait_data.is_controller)
        {
            int nodes = net_client_wait_data.num_players
                      + net_client_wait_data.num_drones;

            if (nodes >= expected_nodes)
                NET_CL_LaunchGame();
        }

        I_Sleep(70);
    }

    return true;
}
