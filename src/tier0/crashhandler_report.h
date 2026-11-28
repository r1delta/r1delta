//===========================================================================//
//
// Purpose: Text sections of the crash report. Private to the crash handler.
//
// -----------------------------------------------------------------------------
// Everything here runs inside the crash handler on the faulting thread: no
// locks another thread can hold, no calls into engine code that could be the
// faulting subsystem, and every pointer taken from engine state is read under
// a guard.
//===========================================================================//
#ifndef CRASHHANDLER_REPORT_H
#define CRASHHANDLER_REPORT_H

#include "r1dversion.h"
#include "tier0/platform.h"

#include <sstream>

// Bytes of stack dumped on each side of the stack pointer.
constexpr size_t CRASH_STACK_DUMP_BYTES = 1024;

// Upper bound of frames in the call stack section.
constexpr int CRASH_MAX_STACK_FRAMES = 100;

struct CrashReportInput_t
{
	EXCEPTION_POINTERS* m_pExceptionInfo;
	DWORD m_nLastError;    // GetLastError() of the faulting thread at handler entry.
	time_t m_nCurrentTime;
	DWORD m_nProcessId;
	bool m_bDedicated;
};

// crashhandler.cpp
// Writes the report file for an exception and returns its path in
// 'pszFilePath' (MAX_PATH chars); false when the file could not be written.
bool CrashHandler_WriteReport(EXCEPTION_POINTERS* const pExceptionInfo, const DWORD nLastError, char* const pszFilePath);

// crashhandler_engine_error.cpp
// The text of the engine error EXCEPTION_ENGINE_FATAL_ERROR stands for.
const char* CrashReport_GetEngineErrorMessage(void);

// The report CrashHandler_ReportEngineError wrote; false when there is none.
bool CrashHandler_GetEngineErrorReportPath(char* const pszFilePath);

// crashhandler_report.cpp
void CrashReport_Build(const CrashReportInput_t& input, std::stringstream& crashLog);

// crashhandler_sysinfo.cpp
string CrashReport_GetModuleFileVersion(const wchar_t* const pwszPath);
string CrashReport_GetModuleRelativeAddress(const DWORD64 nAddress);
string CrashReport_GetCurrentMap();
string CrashReport_GetGraphicsDriver();
string CrashReport_GetProcessCountersText();
string CrashReport_GetLastErrorString(const DWORD nErrorCode);
string CrashReport_BuildSummaryLine(const CrashReportInput_t& input);
const char* CrashReport_GetRuntimeModeLabel(const bool bDedicated);
DWORD CrashReport_GetProcessThreadCount();
void CrashReport_WriteLoadedModules(std::stringstream& ss);
void CrashReport_WriteSystemInfo(std::stringstream& ss);
void CrashReport_WriteHooks(std::stringstream& ss);

#endif // CRASHHANDLER_REPORT_H
