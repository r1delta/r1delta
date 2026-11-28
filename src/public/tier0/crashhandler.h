//===========================================================================//
//
// Purpose: Crash handler. Owns the process' top-level exception filter and
//          writes the crash report.
//
//===========================================================================//
#ifndef CRASHHANDLER_H
#define CRASHHANDLER_H
#include "tier0/platform.h"

// Raised by the game's tier0 'Plat_ExitProcess' (how the engine ends after a
// fatal error, once its message box was dismissed) and when a fatal 'Error' is
// not answered by a logging listener that ends the process itself (the default
// response policy answers LR_ABORT). The game's own reporter (BugTrap) used to
// catch it.
constexpr DWORD EXCEPTION_TIER0_FATAL_ERROR = 0xE000000C;

// Raised by CrashHandler_ReportEngineError to carry a fatal engine error to
// the report writer; the message is kept by the crash handler.
constexpr DWORD EXCEPTION_ENGINE_FATAL_ERROR = 0xE000000D;

// R1Delta's own fatal-invariant exceptions: the code is 0xE042xxxx.
constexpr DWORD EXCEPTION_R1DELTA_FATAL_MASK = 0xFFFF0000;
constexpr DWORD EXCEPTION_R1DELTA_FATAL_RANGE = 0xE0420000;

// Fail-fast and runtime-check codes the process raises when it detects its own
// corruption or an unrecoverable misuse.
constexpr DWORD EXCEPTION_HEAP_CORRUPTION = 0xC0000374;
constexpr DWORD EXCEPTION_STACK_BUFFER_OVERRUN = 0xC0000409;
constexpr DWORD EXCEPTION_ASSERTION_FAILURE = 0xC0000420;

// What the C++ runtime throws for 'throw'; reaches the top-level filter only
// when nothing caught it.
constexpr DWORD EXCEPTION_CPP_UNHANDLED = 0xE06D7363;

// Exit code of a process the crash handler terminated.
constexpr UINT CRASH_HANDLER_EXIT_CODE = 1;

// The engine's fatal error text is formatted into a 1024-byte buffer.
constexpr size_t ENGINE_ERROR_MESSAGE_CHARS = 1024;

// Writes the crash report of a fatal engine error ('Sys_Error' of engine.dll,
// which is where the game's 'Error' ends) and returns; the caller then lets
// the engine show its message box and end the process. Does nothing under a
// debugger and after the first call. 'pszMessage' is the error text.
void CrashHandler_ReportEngineError(const char* pszMessage);

// Installs the top-level exception filter. Call before any game module is
// mapped. Dedicated servers neither play the crash sounds nor open the report.
void CrashHandler_Init(const bool bDedicated);

// The top-level filter itself. For a fatal exception it writes
// '<exe dir>\crashes\r1delta_crash_<unix time>_<pid>.log' and terminates the
// process with CRASH_HANDLER_EXIT_CODE; with a debugger attached, or for an
// exception that is not a crash (a C++ exception, for example), it returns
// EXCEPTION_CONTINUE_SEARCH.
LONG WINAPI CrashHandler_ExceptionFilter(EXCEPTION_POINTERS* pExceptionInfo);

/* ==== CRASHHANDLER ==================================================================================================================================================== */
// Function that formats the engine's crash comment into
// g_pszEngineCrashComment. It is never called; its prologue ties the buffer
// address below to the supported build.
inline CMemory g_pBuildMinidumpComment;

// The engine's crash comment: "Map: %s\nGame: %s\nBuild: %i\n..." of
// ENGINE_CRASH_COMMENT_SIZE bytes, empty until the engine wrote it.
inline const char* g_pszEngineCrashComment;
constexpr size_t ENGINE_CRASH_COMMENT_SIZE = 0x1000;


#endif // CRASHHANDLER_H
