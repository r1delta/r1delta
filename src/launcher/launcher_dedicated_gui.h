//=============================================================================//
//
// Purpose: Dedicated server VGUI host (vgui2.dll + AdminServer.dll) and
//          pre-launch Start Dedicated Server dialog.
//
//=============================================================================//
#ifndef LAUNCHER_DEDICATED_GUI_H
#define LAUNCHER_DEDICATED_GUI_H

#include "tier1/interface.h"

class IDedicatedServerAPI;

// Initializes VGUI2, shows the Start Dedicated Server dialog if neither +map
// nor +launchplaylist was provided on the command line, loads AdminServer.dll,
// and opens the Manage Server window. Returns false if the user cancelled at
// the Start Server dialog (clean exit before ModInit).
bool DedicatedGui_Start(CreateInterfaceFn pfnLauncherFactory, IDedicatedServerAPI* pServerAPI);

// Runs one VGUI frame and drains buffered console output into AdminServer's
// Console tab. Call from the dedicated main loop on the main thread.
void DedicatedGui_RunFrame();

// Returns true once the user has stopped/closed the Manage Server GUI or
// VGUI stopped running.
bool DedicatedGui_IsStopping();

// Thread-safe sink for engine/SDK console lines shown in AdminServer's Console
// tab (Sys_Printf -> IManageServer::AddToConsole).
void DedicatedGui_AddConsoleText(const char* pszText);

// Shuts down AdminServer.dll and VGUI2 cleanly after ModShutdown.
void DedicatedGui_Stop();

#endif // LAUNCHER_DEDICATED_GUI_H
