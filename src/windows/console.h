#pragma once

#include "tier0/platform.h"
#include <Windows.h>
#include <string>
#include <vector>

#define CONSOLE_WINDOW_TITLE L"R1Delta"
typedef void (*ConsoleCloseFn_t)();

void SetConsoleBackgroundColor(COLORREF color);
void FlashConsoleBackground(int nFlashCount, int nFlashInterval, COLORREF color);

bool Console_Init(const bool bAnsiColor);
bool Console_ColorInit();
bool Console_Shutdown();

void Console_SetCloseCallback(const ConsoleCloseFn_t pfnOnClose);
bool Console_HasAnsiColor();
void Console_Write(const char* const pszText, const size_t nLen);
bool Dedicated_IsGuiMode();
void DedicatedConsole_Init();
void DedicatedConsole_TakeLines(std::vector<std::string>& vLines);
BOOL WINAPI ConsoleHandlerRoutine(DWORD eventCode);
