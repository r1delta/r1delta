//===========================================================================//
//
// Purpose: Crash report for a fatal engine error, written before the
//          engine's message box.
//
// The game's 'Error' ends in the engine's 'Sys_Error': it prints the text,
// shows the "Engine Error" message box (none with -nomessagebox or
// -makereslists) and ends with 'Plat_ExitProcess(100)', which in the game's
// tier0 raises EXCEPTION_TIER0_FATAL_ERROR (the exit code is dropped) for the
// game's own crash reporter. The top-level filter writes the report for that
// exception, but only once the player has dismissed the box, and without the
// error text. The engine's Sys_ErrorV hook writes the report on entry, then
// calls the native function unchanged, so the player still gets the retail
// box; the exit exception then reuses the report written here (the viewer
// opens after the box, as for any crash) instead of writing a second one.
//
//===========================================================================//
#include "tier0/crashhandler.h"
#include "tier0/crash_report_context.h"
#include "tier0/crashhandler_report.h"

static char s_szEngineErrorMessage[ENGINE_ERROR_MESSAGE_CHARS];

// Path of the report CrashHandler_ReportEngineError wrote; empty before.
static char s_szEngineErrorReportPath[MAX_PATH];
static std::atomic<bool> s_bEngineErrorReportWritten{ false };

//-----------------------------------------------------------------------------
// Purpose: the report written for an engine error, for the exit exception
// Output : false when no engine error was reported
//-----------------------------------------------------------------------------
bool CrashHandler_GetEngineErrorReportPath(char* const pszFilePath)
{
	if (!s_bEngineErrorReportWritten.load(std::memory_order_acquire))
		return false;

	strcpy_s(pszFilePath, MAX_PATH, s_szEngineErrorReportPath);
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: the text of the engine error being reported
//-----------------------------------------------------------------------------
const char* CrashReport_GetEngineErrorMessage(void)
{
	return s_szEngineErrorMessage;
}

//-----------------------------------------------------------------------------
// Purpose: writes the report for the exception CrashHandler_ReportEngineError
//          raised; the process goes on afterwards
//-----------------------------------------------------------------------------
static LONG CrashHandler_EngineErrorFilter(EXCEPTION_POINTERS* const pExceptionInfo)
{
	const DWORD nLastError = GetLastError();

	RunCrashReportPreCaptureCallbacks();

	if (CrashHandler_WriteReport(pExceptionInfo, nLastError, s_szEngineErrorReportPath))
	{
		s_bEngineErrorReportWritten.store(true, std::memory_order_release);
		Msg(eDLL_T::ENGINE, "Engine error: crash report written to %s\n", s_szEngineErrorReportPath);
	}
	else
	{
		Warning(eDLL_T::ENGINE, "Engine error: crash report could not be written\n");
	}

	return EXCEPTION_EXECUTE_HANDLER;
}

//-----------------------------------------------------------------------------
void CrashHandler_ReportEngineError(const char* const pszMessage)
{
	static std::atomic<bool> s_bReported{ false };

	// A debugger shows the error itself; a second error while the first is
	// being reported is a fault of the reporter.
	if (IsDebuggerPresent() || s_bReported.exchange(true, std::memory_order_acq_rel))
		return;

	strncpy_s(s_szEngineErrorMessage, pszMessage, _TRUNCATE);

	// The raised exception is only the way to get a context and a stack to
	// report; the handler below resumes right here.
	__try
	{
		RaiseException(EXCEPTION_ENGINE_FATAL_ERROR, 0, 0, nullptr);
	}
	__except (CrashHandler_EngineErrorFilter(GetExceptionInformation()))
	{
	}
}

