#pragma once

// File name of the crash reporter module the game imports. The SDK ships a
// stand-in with the same name next to its own module.
#define BUGTRAP_MODULE_NAME_W L"BugTrap-x64.dll"

void WinSys_Init();
