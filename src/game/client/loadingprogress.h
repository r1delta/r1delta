#ifndef LOADINGPROGRESS_H
#define LOADINGPROGRESS_H
#include "tier0/platform.h"

// The engine's last loading status text ("#LoadingProgress_LoadMap", ...),
// empty before the first load. Main thread.
const char* LoadingProgress_GetStatusText();

// True once the engine reported loading progress for the first time.
bool LoadingProgress_HasUpdated();

// Records a native progress update; null/short text retains the previous status.
void LoadingProgress_RecordStatusText(const char* pszStatusText);



#endif // LOADINGPROGRESS_H
