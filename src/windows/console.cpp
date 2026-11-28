//=============================================================================//
//
// Purpose: Windows terminal utilities
//
//=============================================================================//

#include "core/stdafx.h"
#include "core/init.h"
#include "tier0/icommandline.h"
#include "windows/console.h"
#include <system_error>

constexpr DWORD CONSOLE_SHUTDOWN_POLL_MS = 50;
static HANDLE s_hConsoleOutput = INVALID_HANDLE_VALUE;
static bool s_bConsoleAllocated = false;
static bool s_bConsoleAnsiColor = false;
static std::atomic<ConsoleCloseFn_t> s_pfnConsoleOnClose{ nullptr };

static bool Console_IsUsableHandle(const HANDLE hHandle)
{
	return hHandle != NULL && hHandle != INVALID_HANDLE_VALUE && GetFileType(hHandle) != FILE_TYPE_UNKNOWN;
}

//-----------------------------------------------------------------------------
// Purpose: sets the windows terminal background color
// Input  : color - 
//-----------------------------------------------------------------------------
void SetConsoleBackgroundColor(COLORREF color)
{
	CONSOLE_SCREEN_BUFFER_INFOEX sbInfoEx{0};
	sbInfoEx.cbSize = sizeof(CONSOLE_SCREEN_BUFFER_INFOEX);

	HANDLE consoleOut = GetStdHandle(STD_OUTPUT_HANDLE);
	GetConsoleScreenBufferInfoEx(consoleOut, &sbInfoEx);

	// The +='' 1 is required, else the window will shrink
	// by '1' column and row each time this function is
	// getting called on the same console window. The
	// lower right bounds are detected inclusively on the
	// 'GetConsoleScreenBufferEx' call and exclusively
	// on the 'SetConsoleScreenBufferEx' call.
	sbInfoEx.srWindow.Right += 1;
	sbInfoEx.srWindow.Bottom += 1;

	sbInfoEx.ColorTable[0] = color;
	SetConsoleScreenBufferInfoEx(consoleOut, &sbInfoEx);
}

//-----------------------------------------------------------------------------
// Purpose: flashes the windows terminal background color
// Input  : nFlashCount - 
//			nFlashInterval -
//			color -
//-----------------------------------------------------------------------------
void FlashConsoleBackground(int nFlashCount, int nFlashInterval, COLORREF color)
{
	CONSOLE_SCREEN_BUFFER_INFOEX sbInfoEx{0};
	sbInfoEx.cbSize = sizeof(CONSOLE_SCREEN_BUFFER_INFOEX);

	HANDLE consoleOut = GetStdHandle(STD_OUTPUT_HANDLE);
	GetConsoleScreenBufferInfoEx(consoleOut, &sbInfoEx);

	COLORREF storedBG = sbInfoEx.ColorTable[0];

	for (int i = 0; i < nFlashCount; ++i)
	{
		//-- set BG color
		Sleep(nFlashInterval);
		sbInfoEx.ColorTable[0] = color;
		SetConsoleScreenBufferInfoEx(consoleOut, &sbInfoEx);

		//-- restore previous color
		Sleep(nFlashInterval);
		sbInfoEx.ColorTable[0] = storedBG;
		SetConsoleScreenBufferInfoEx(consoleOut, &sbInfoEx);
	}
}

//-----------------------------------------------------------------------------
// Purpose: terminal window setup
// Input  : bAnsiColor - 
// Output : true on success, false otherwise
//-----------------------------------------------------------------------------
bool Console_Init(const bool bAnsiColor)
{
	s_hConsoleOutput = GetStdHandle(STD_OUTPUT_HANDLE);
	if (!Console_IsUsableHandle(s_hConsoleOutput))
	{
		char msgBuf[2048];

		///////////////////////////////////////////////////////////////////////////
		// Create the console window
		if (AllocConsole() == FALSE)
		{
			snprintf(msgBuf, sizeof(msgBuf), "Failed to create console window! [%s]\n",
				std::system_category().message(static_cast<int>(::GetLastError())).c_str());

			OutputDebugStringA(msgBuf);
			s_hConsoleOutput = INVALID_HANDLE_VALUE;
			return false;
		}
		s_bConsoleAllocated = true;

		//-- Open input/output streams
		FILE* fDummy;
		freopen_s(&fDummy, "CONIN$", "r", stdin);
		freopen_s(&fDummy, "CONOUT$", "w", stdout);
		freopen_s(&fDummy, "CONOUT$", "w", stderr);
		s_hConsoleOutput = GetStdHandle(STD_OUTPUT_HANDLE);
	}

	if (GetConsoleWindow())
	{
		//-- Set the window title
		SetConsoleTitleW(CONSOLE_WINDOW_TITLE);
		SetConsoleOutputCP(CP_UTF8);
		SetConsoleCP(CP_UTF8);
	}

	if (bAnsiColor)
		Console_ColorInit();

	SetConsoleCtrlHandler(ConsoleHandlerRoutine, true);
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: terminal color setup
// Output : true on success, false otherwise
//-----------------------------------------------------------------------------
bool Console_ColorInit()
{
	HANDLE hOutput = GetStdHandle(STD_OUTPUT_HANDLE);
	DWORD dwMode = NULL;

	if (!GetConsoleMode(hOutput, &dwMode))
		return false; // Not a console.
	// Some editions of Windows have 'VirtualTerminalLevel' disabled by default.
	dwMode |= ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING;

	if (!SetConsoleMode(hOutput, dwMode))
		return false; // Failure.

	s_bConsoleAnsiColor = true;

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: terminal window shutdown
// Output : true on success, false otherwise
//-----------------------------------------------------------------------------
bool Console_Shutdown()
{
	SetConsoleCtrlHandler(ConsoleHandlerRoutine, FALSE);
	s_hConsoleOutput = INVALID_HANDLE_VALUE;
	s_bConsoleAnsiColor = false;
	if (!s_bConsoleAllocated)
		return true; // The console belongs to whoever started the process.
	s_bConsoleAllocated = false;

	///////////////////////////////////////////////////////////////////////////
	// Destroy the console window
	if (FreeConsole() == FALSE)
	{
		char szBuf[2048];
		snprintf(szBuf, sizeof(szBuf), "Failed to destroy console window! [%s]\n", 
			std::system_category().message(static_cast<int>(::GetLastError())).c_str());

		OutputDebugStringA(szBuf);
		return false;
	}

	return true;
}

void Console_SetCloseCallback(const ConsoleCloseFn_t pfnOnClose)
{
	s_pfnConsoleOnClose.store(pfnOnClose, std::memory_order_release);
}

bool Console_HasAnsiColor()
{
	return s_bConsoleAnsiColor;
}

void Console_Write(const char* const pszText, const size_t nLen)
{
	if (s_hConsoleOutput == INVALID_HANDLE_VALUE)
		return;
	DWORD nWritten;
	WriteFile(s_hConsoleOutput, pszText, static_cast<DWORD>(nLen), &nWritten, NULL);
}

//#############################################################################
// CONSOLE CONTROL HANDLER
//#############################################################################

BOOL
WINAPI
ConsoleHandlerRoutine(
	DWORD eventCode)
{
	switch (eventCode)
	{
	case CTRL_C_EVENT:
	case CTRL_BREAK_EVENT:
	case CTRL_CLOSE_EVENT:
	case CTRL_LOGOFF_EVENT:
	case CTRL_SHUTDOWN_EVENT:
	{
		const ConsoleCloseFn_t pfnOnClose = s_pfnConsoleOnClose.load(std::memory_order_acquire);

		if (!pfnOnClose)
			return FALSE; // Nobody can shut the game down cleanly; the default handler exits.

		// This tells the engine to gracefully shutdown on the next frame.
		pfnOnClose();

		// Give it time to shutdown properly, the system terminates the
		// process when this handler does not return in time (5 seconds for a
		// closed console window, SPI_GETWAITTOKILLSERVICETIMEOUT otherwise).
		while (g_bSdkInitialized)
			Sleep(CONSOLE_SHUTDOWN_POLL_MS);

		return TRUE;
	}
	}

	return FALSE;
}

// Characters (console) or bytes (pipe) taken per read.
constexpr DWORD DEDICATED_CONSOLE_READ_SIZE = 512;

static std::mutex s_LinesMutex;
static vector<string> s_vPendingLines;
static std::once_flag s_InitOnce;

//-----------------------------------------------------------------------------
// Purpose: queues one line without its line break characters
//-----------------------------------------------------------------------------
static void DedicatedConsole_PushLine(string svLine)
{
	while (!svLine.empty() && (svLine.back() == '\r' || svLine.back() == '\n'))
		svLine.pop_back();

	if (svLine.empty())
		return;

	svLine += '\n';

	std::lock_guard<std::mutex> lock(s_LinesMutex);
	s_vPendingLines.push_back(std::move(svLine));
}

//-----------------------------------------------------------------------------
// Purpose: converts typed text to the engine's UTF-8
//-----------------------------------------------------------------------------
static string DedicatedConsole_ToUtf8(const wstring& svWide)
{
	if (svWide.empty())
		return string();

	const int nWideLen = static_cast<int>(svWide.length());
	const int nLen = WideCharToMultiByte(CP_UTF8, 0, svWide.c_str(), nWideLen, NULL, 0, NULL, NULL);
	string svUtf8(static_cast<size_t>(nLen), '\0');

	WideCharToMultiByte(CP_UTF8, 0, svWide.c_str(), nWideLen, svUtf8.data(), nLen, NULL, NULL);
	return svUtf8;
}

//-----------------------------------------------------------------------------
// Purpose: reads lines from a console input buffer until it goes away
//-----------------------------------------------------------------------------
static void DedicatedConsole_ReadConsole(const HANDLE hInput)
{
	wchar_t wszBuffer[DEDICATED_CONSOLE_READ_SIZE];
	wstring svLine;

	for (;;)
	{
		DWORD nRead = 0;

		if (!ReadConsoleW(hInput, wszBuffer, DEDICATED_CONSOLE_READ_SIZE, &nRead, NULL))
		{
			// Ctrl+C and Ctrl+Break end a pending read; the control handler
			// takes care of the event itself.
			if (GetLastError() == ERROR_OPERATION_ABORTED)
				continue;

			Warning(eDLL_T::ENGINE, "Console input stopped: error code = %lu\n", GetLastError());
			return;
		}

		for (DWORD i = 0; i < nRead; i++)
		{
			if (wszBuffer[i] == L'\n')
			{
				DedicatedConsole_PushLine(DedicatedConsole_ToUtf8(svLine));
				svLine.clear();
			}
			else
			{
				svLine += wszBuffer[i];
			}
		}
	}
}

//-----------------------------------------------------------------------------
// Purpose: reads UTF-8 lines from a pipe or file until its end
//-----------------------------------------------------------------------------
static void DedicatedConsole_ReadStream(const HANDLE hInput)
{
	char szBuffer[DEDICATED_CONSOLE_READ_SIZE];
	string svLine;

	for (;;)
	{
		DWORD nRead = 0;

		if (!ReadFile(hInput, szBuffer, DEDICATED_CONSOLE_READ_SIZE, &nRead, NULL) || nRead == 0)
		{
			// The writer closed its end; a last line without a line break
			// still counts.
			DedicatedConsole_PushLine(std::move(svLine));
			return;
		}

		for (DWORD i = 0; i < nRead; i++)
		{
			if (szBuffer[i] == '\n')
			{
				DedicatedConsole_PushLine(std::move(svLine));
				svLine.clear();
			}
			else
			{
				svLine += szBuffer[i];
			}
		}
	}
}

//-----------------------------------------------------------------------------
// Purpose: input thread; never joined, the process ends with it blocked in
//          its read
//-----------------------------------------------------------------------------
static void DedicatedConsole_InputThread(const HANDLE hInput)
{
	DWORD nMode;

	if (GetConsoleMode(hInput, &nMode))
		DedicatedConsole_ReadConsole(hInput);
	else
		DedicatedConsole_ReadStream(hInput);
}

//-----------------------------------------------------------------------------
// Purpose: true when the dedicated server runs in VGUI AdminServer mode
//          (neither -console nor background mode requested)
//-----------------------------------------------------------------------------
bool Dedicated_IsGuiMode()
{
	if (!IsDedicated())
		return false;

	const char* const pszCmdLine = GetCommandLineA();
	if (CommandLine_HasRawParm(pszCmdLine, "-console") ||
		CommandLine_HasRawParm(pszCmdLine, "-r1delta_background"))
	{
		return false;
	}

	char szBg[16] = {};
	const DWORD nLen = GetEnvironmentVariableA("R1DELTA_BACKGROUND", szBg, static_cast<DWORD>(sizeof(szBg)));
	if (nLen > 0 && strcmp(szBg, "0") != 0)
		return false;

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: starts the input thread
//-----------------------------------------------------------------------------
void DedicatedConsole_Init()
{
	std::call_once(s_InitOnce, []()
	{
		const HANDLE hInput = GetStdHandle(STD_INPUT_HANDLE);

		if (hInput == NULL || hInput == INVALID_HANDLE_VALUE || GetFileType(hInput) == FILE_TYPE_UNKNOWN)
		{
			Warning(eDLL_T::ENGINE, "The dedicated server has no standard input; console commands are not read\n");
			return;
		}

		DWORD nMode;

		if (GetConsoleMode(hInput, &nMode))
		{
			// A mouse selection in QuickEdit mode suspends every write to the
			// console, and the server's logging thread with it.
			SetConsoleMode(hInput, (nMode | ENABLE_EXTENDED_FLAGS) & ~ENABLE_QUICK_EDIT_MODE);
		}

		std::thread(&DedicatedConsole_InputThread, hInput).detach();
	});
}

//-----------------------------------------------------------------------------
// Purpose: hands the queued lines to the server loop
//-----------------------------------------------------------------------------
void DedicatedConsole_TakeLines(vector<string>& vLines)
{
	std::lock_guard<std::mutex> lock(s_LinesMutex);

	vLines.swap(s_vPendingLines);
	s_vPendingLines.clear();
}
