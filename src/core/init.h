#pragma once

// 'bDedicated' selects the headless dedicated server; the bootstrap
// executable decides it (the dedicated server is its own executable).
DLL_EXPORT void SDK_Init(const bool bDedicated);
DLL_EXPORT void SDK_Shutdown();

void Systems_Init();
void Systems_Shutdown();

// True when the process runs the game as a headless dedicated server.
bool IsDedicated();

extern bool g_bSdkInitialized;
