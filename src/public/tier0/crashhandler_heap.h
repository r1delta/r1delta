//===========================================================================//
//
// Purpose: Heap-safe crash report writer for critical heap failures.
//
//===========================================================================//
#ifndef CRASHHANDLER_HEAP_H
#define CRASHHANDLER_HEAP_H

#include <Windows.h>
#include "tier0/platform.h"

// Writes the crash report and minidump of a critical heap failure without
// allocating from the CRT heap, which may be the corrupt heap itself. The
// minidump is written to 'pszDumpPath' and embedded in 'pszReportPath'; the
// textual report is streamed to 'pszReportPath' through Win32 file I/O.
bool CrashHandler_WriteHeapSafeReport(
	EXCEPTION_POINTERS* pExceptionInfo,
	const char* pszReportPath,
	const char* pszDumpPath,
	const char* pszDisplayVersion,
	bool bDedicated,
	DWORD nLastError);

#endif // CRASHHANDLER_HEAP_H
