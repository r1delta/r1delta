#ifndef LAUNCHER_DEDICATED_H
#define LAUNCHER_DEDICATED_H

#include "idedicatedexports.h"

// SDK-owned dedicated frontend registered with the engine's app-system group.
IDedicatedExports* DedicatedExports_Get();

class IEngineAPI;


// Function the stock Create hands to filesystem slot 128 ('ret 0').
inline CMemory g_pLauncherFileSystemNullCallback;

// The launcher's engine API pointer (CEngineAPI), read by its PreInit (slot
// 8), Main (slot 9) and the script fatal-error path (slots 15 and 16).
inline IEngineAPI** g_ppLauncherEngineAPI = nullptr;


#endif // LAUNCHER_DEDICATED_H
