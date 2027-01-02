//===========================================================================//
//
// Purpose: Crash handler. Writes the crash report, shows it to the user and
//          terminates the process.
//
// -----------------------------------------------------------------------------
// The handler is the process' top-level exception filter. It is deliberately
// not a general first-chance vectored handler: those run before frame-based
// SEH, and this handler reports and terminates, so a vectored registration
// would kill the process before any __try/__except guard could recover a fault
// it expects.
//
// The one exception is STATUS_HEAP_CORRUPTION. ntdll raises it through
// RtlReportCriticalFailure -> RtlReportFatalFailure -> RtlRaiseException inside
// an SEH frame whose handler calls RtlReportException and NtTerminateProcess.
// That frame runs before the top-level filter, so the process dies without a
// report. A narrow vectored handler catches only that code, writes a heap-safe
// report (the CRT heap may be the corrupt heap) and then tries the regular
// report before terminating.
//===========================================================================//
#include "tier0/crashhandler.h"
#include "tier0/crashhandler_heap.h"
#include "tier0/crash_report_context.h"
#include "tier0/crash_report_minidump.h"
#include "tier0/crashhandler_report.h"
#include "core/logger.h"
#include "engine/crash_notify.h"

#include <mmsystem.h>
#include <fstream>

#pragma comment(lib, "winmm.lib")

using namespace r1delta::logging;

// Resource names of the crash sounds in the SDK module (crashhandler.rc).
static const char* const CRASH_SOUND_RESOURCE_TYPE = "WAVE";
static const char* const CRASH_SOUND_BEFORE_REPORT = "CRASH_SOUND";
static const char* const CRASH_SOUND_AFTER_REPORT = "CRASH_SOUND2";

// Pauses that let the report viewer and the second sound start before the
// process is gone.
constexpr DWORD CRASH_VIEWER_START_DELAY_MS = 100;
constexpr DWORD CRASH_SOUND_END_DELAY_MS = 50;

static const char* const s_CrashMessages[] =
{
	"// Northstar has cras- oh wait, wrong line.",
	"// Seeing this error message does not fill you with determination.",
	"// ****NEWS**FLASH**** 1",
	"// Time Wasted Debugging: %s",
	"// SMAAAASH!!!"
};

static bool s_bDedicated = false;

//-----------------------------------------------------------------------------
// Purpose: gets the directory of the running executable, with a trailing
//          separator
//-----------------------------------------------------------------------------
static void CrashHandler_GetExeDir(char* const pszOut, const DWORD nOutChars)
{
	const DWORD nLength = GetModuleFileNameA(NULL, pszOut, nOutChars);
	char* const pszSeparator = (nLength && nLength < nOutChars) ? strrchr(pszOut, '\\') : nullptr;

	if (pszSeparator)
		pszSeparator[1] = '\0';
	else
		pszOut[0] = '\0';
}

//-----------------------------------------------------------------------------
// Purpose: stage tracing for the crash handler itself. A debugger cannot
//          observe a handler that hangs, because the handler steps aside
//          whenever one is attached. These lines go to
//          '<exe dir>\crash\r1delta_crash_trace.txt' through Win32 only,
//          truncated per crash, so the last line names the stage that never
//          returned.
//-----------------------------------------------------------------------------
static void CrashHandler_TraceStage(const char* const pszStage)
{
	static HANDLE s_hTraceFile = INVALID_HANDLE_VALUE;

	if (s_hTraceFile == INVALID_HANDLE_VALUE)
	{
		char szExeDir[MAX_PATH];
		CrashHandler_GetExeDir(szExeDir, MAX_PATH);

		char szDirectory[MAX_PATH];
		sprintf_s(szDirectory, "%scrash", szExeDir);
		CreateDirectoryA(szDirectory, NULL);

		char szTracePath[MAX_PATH];
		sprintf_s(szTracePath, "%s\\r1delta_crash_trace.txt", szDirectory);

		s_hTraceFile = CreateFileA(szTracePath, GENERIC_WRITE, FILE_SHARE_READ, NULL,
			CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);

		if (s_hTraceFile == INVALID_HANDLE_VALUE)
			return; // The next stage tries again.
	}

	char szLine[192];
	const int nWritten = sprintf_s(szLine, "[%lu] %s\r\n", GetTickCount(), pszStage);

	if (nWritten > 0)
	{
		DWORD nIgnored = 0;
		WriteFile(s_hTraceFile, szLine, static_cast<DWORD>(nWritten), &nIgnored, NULL);
	}
}

//-----------------------------------------------------------------------------
// Purpose: plays a WAVE resource of the SDK module, from memory
//-----------------------------------------------------------------------------
static void CrashHandler_PlaySound(const char* const pszResourceName)
{
	HMODULE hModule;

	if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		reinterpret_cast<LPCSTR>(&CrashHandler_ExceptionFilter), &hModule))
	{
		return;
	}

	const HRSRC hResource = FindResourceA(hModule, pszResourceName, CRASH_SOUND_RESOURCE_TYPE);

	if (!hResource)
		return;

	const HGLOBAL hData = LoadResource(hModule, hResource);

	if (!hData)
		return;

	PlaySoundA(static_cast<LPCSTR>(LockResource(hData)), NULL, SND_MEMORY);
}

//-----------------------------------------------------------------------------
// Purpose: opens the report in the system text editor
// Output : true when the editor process was started
//-----------------------------------------------------------------------------
static bool CrashHandler_ShowReport(const char* const pszReportPath)
{
	char szCmdLine[1024];
	sprintf_s(szCmdLine, "notepad.exe \"%s\"", pszReportPath);

	STARTUPINFOA startupInfo = {};
	startupInfo.cb = sizeof(startupInfo);
	PROCESS_INFORMATION processInfo = {};

	if (!CreateProcessA(NULL, szCmdLine, NULL, NULL, FALSE, 0, NULL, NULL, &startupInfo, &processInfo))
		return false;

	CloseHandle(processInfo.hProcess);
	CloseHandle(processInfo.hThread);
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: tests whether an exception code is a crash this handler reports:
//          the CPU exceptions, the game's fatal error, R1Delta's own fatal
//          invariants (0xE042xxxx), the process' fail-fast codes and a C++
//          exception nothing caught. Everything else is left to the caller.
//-----------------------------------------------------------------------------
static bool CrashHandler_IsFatalException(const DWORD nExceptionCode)
{
	switch (nExceptionCode)
	{
	case EXCEPTION_ACCESS_VIOLATION:
	case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
	case EXCEPTION_BREAKPOINT:
	case EXCEPTION_DATATYPE_MISALIGNMENT:
	case EXCEPTION_FLT_DENORMAL_OPERAND:
	case EXCEPTION_FLT_DIVIDE_BY_ZERO:
	case EXCEPTION_FLT_INEXACT_RESULT:
	case EXCEPTION_FLT_INVALID_OPERATION:
	case EXCEPTION_FLT_OVERFLOW:
	case EXCEPTION_FLT_STACK_CHECK:
	case EXCEPTION_FLT_UNDERFLOW:
	case EXCEPTION_ILLEGAL_INSTRUCTION:
	case EXCEPTION_IN_PAGE_ERROR:
	case EXCEPTION_INT_DIVIDE_BY_ZERO:
	case EXCEPTION_INT_OVERFLOW:
	case EXCEPTION_INVALID_DISPOSITION:
	case EXCEPTION_NONCONTINUABLE_EXCEPTION:
	case EXCEPTION_PRIV_INSTRUCTION:
	case EXCEPTION_SINGLE_STEP:
	case EXCEPTION_STACK_OVERFLOW:
	case EXCEPTION_TIER0_FATAL_ERROR:
	case EXCEPTION_ENGINE_FATAL_ERROR:
	case EXCEPTION_INVALID_HANDLE:
	case EXCEPTION_HEAP_CORRUPTION:
	case EXCEPTION_STACK_BUFFER_OVERRUN:
	case EXCEPTION_ASSERTION_FAILURE:
	case EXCEPTION_CPP_UNHANDLED:
		return true;
	default:
		return (nExceptionCode & EXCEPTION_R1DELTA_FATAL_MASK) == EXCEPTION_R1DELTA_FATAL_RANGE;
	}
}

//-----------------------------------------------------------------------------
// Purpose: builds the report and minidump paths of this crash:
//          '<exe dir>\crashes\r1delta_crash_<unix time>_<pid>.log/.dmp'
//-----------------------------------------------------------------------------
static void CrashHandler_GetReportPaths(char* const pszLogPath, char* const pszDumpPath)
{
	char szExeDir[MAX_PATH];
	CrashHandler_GetExeDir(szExeDir, MAX_PATH);

	// When the directory cannot be created the report write below fails.
	char szCrashesDir[MAX_PATH];
	sprintf_s(szCrashesDir, "%scrashes", szExeDir);
	CreateDirectoryA(szCrashesDir, NULL);

	const long long nCurrentTime = static_cast<long long>(time(nullptr));
	const DWORD nProcessId = GetCurrentProcessId();

	if (pszLogPath)
		sprintf_s(pszLogPath, MAX_PATH, "%s\\r1delta_crash_%lld_%lu.log", szCrashesDir, nCurrentTime, nProcessId);
	if (pszDumpPath)
		sprintf_s(pszDumpPath, MAX_PATH, "%s\\r1delta_crash_%lld_%lu.dmp", szCrashesDir, nCurrentTime, nProcessId);
}

//-----------------------------------------------------------------------------
// Purpose: writes the regular report and minidump section to a path
// Input  : *pExceptionInfo - the exception to report
//          nLastError - GetLastError() of the faulting thread at handler entry
//          *pszFilePath - the report path
// Output : true when the report file was written
//-----------------------------------------------------------------------------
static bool CrashHandler_WriteReportToPath(EXCEPTION_POINTERS* const pExceptionInfo, const DWORD nLastError, const char* const pszFilePath)
{
	CrashReportInput_t input;
	input.m_pExceptionInfo = pExceptionInfo;
	input.m_nLastError = nLastError;
	input.m_bDedicated = s_bDedicated;
	input.m_nCurrentTime = time(nullptr);
	input.m_nProcessId = GetCurrentProcessId();

	std::string svMinidumpSection;
	CrashHandler_TraceStage("minidump build start");
	crash_report_minidump::BuildCrashReportMinidumpSection(pExceptionInfo, pszFilePath, svMinidumpSection);
	CrashHandler_TraceStage("minidump build done");

	// Safety net: the minidump section carries the dump, and every section
	// built below can still fail (a provider fault or an allocation failure)
	// before the real write happens. Writing it first means the dump survives
	// that, and the final write truncates this placeholder.
	{
		std::ofstream emergency(pszFilePath);

		if (emergency.is_open())
		{
			emergency << svMinidumpSection;
			emergency.flush();
		}
	}

	srand(static_cast<unsigned int>(time(NULL)));

	std::stringstream crashLog;
	crashLog << s_CrashMessages[rand() % std::size(s_CrashMessages)] << std::endl;
	crashLog << "Unfortunately, R1Delta " R1D_DISPLAY_VERSION " has crashed. Please send this crash report to a programmer in the Discord server.";
#ifdef _DEBUG
	crashLog << ".. or don't, because this is a debug build.";
#endif // _DEBUG
	crashLog << std::endl << std::endl;

	CrashReport_Build(input, crashLog);

	CrashHandler_TraceStage("report write start");
	std::ofstream logFile(pszFilePath);

	if (!logFile.is_open())
		return false;

	logFile << crashLog.str();
	logFile.flush();
	logFile << (svMinidumpSection.empty() ? crash_report_minidump::kUnavailableSection : svMinidumpSection);
	logFile.close();
	CrashHandler_TraceStage("report write done");

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: writes '<exe dir>\crashes\r1delta_crash_<unix time>_<pid>.log' for
//          an exception
// Input  : *pExceptionInfo - the exception to report
//          nLastError - GetLastError() of the faulting thread at handler entry
//          *pszFilePath - receives the path of the report, MAX_PATH chars
// Output : true when the report file was written
//-----------------------------------------------------------------------------
bool CrashHandler_WriteReport(EXCEPTION_POINTERS* const pExceptionInfo, const DWORD nLastError, char* const pszFilePath)
{
	CrashHandler_GetReportPaths(pszFilePath, nullptr);
	return CrashHandler_WriteReportToPath(pExceptionInfo, nLastError, pszFilePath);
}

//-----------------------------------------------------------------------------
// Purpose: best-effort peer notification from the exception filter. The
//          notifier only signals a pre-created thread and waits a bounded
//          time; any fault in it must not keep the report from being written.
//-----------------------------------------------------------------------------
static void CrashHandler_NotifyPeers(EXCEPTION_POINTERS* const pExceptionInfo)
{
	__try
	{
		CrashNotify_OnFatalException(pExceptionInfo->ExceptionRecord->ExceptionCode,
			reinterpret_cast<uint64_t>(pExceptionInfo->ExceptionRecord->ExceptionAddress));
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
	}
}

// Shared by the top-level filter and the heap-corruption vectored handler: a
// second entry (a fault inside the handler itself) must not recurse.
static std::atomic<bool> s_bHandling{ false };

//-----------------------------------------------------------------------------
// Purpose: narrow first-chance handler for STATUS_HEAP_CORRUPTION.
//
// ntdll's RtlReportFatalFailure catches its own exception in an SEH frame that
// calls RtlReportException and NtTerminateProcess before the top-level filter
// runs. Vectored handlers run earlier, in RtlDispatchException, so this is the
// only place the crash can be reported. Everything except heap corruption is
// passed through untouched, preserving __try/__except recovery for the codes
// the top-level filter deliberately does not intercept.
//-----------------------------------------------------------------------------
static LONG CALLBACK CrashHandler_HeapCorruptionHandler(EXCEPTION_POINTERS* pExceptionInfo)
{
	if (!pExceptionInfo || !pExceptionInfo->ExceptionRecord
		|| pExceptionInfo->ExceptionRecord->ExceptionCode != EXCEPTION_HEAP_CORRUPTION)
	{
		return EXCEPTION_CONTINUE_SEARCH;
	}

	const DWORD nLastError = GetLastError(); // Captured as early as possible.

	if (s_bHandling.exchange(true, std::memory_order_acq_rel))
		return EXCEPTION_CONTINUE_SEARCH;

	if (IsDebuggerPresent())
	{
		s_bHandling.store(false, std::memory_order_release);
		return EXCEPTION_CONTINUE_SEARCH;
	}

	SetCrashHandlerActive();
	RunCrashReportPreCaptureCallbacks();
	CrashHandler_TraceStage("heap corruption handler entry");

	CrashHandler_NotifyPeers(pExceptionInfo);

	if (!s_bDedicated)
		CrashHandler_PlaySound(CRASH_SOUND_BEFORE_REPORT);

	char szLogPath[MAX_PATH];
	char szDumpPath[MAX_PATH];
	CrashHandler_GetReportPaths(szLogPath, szDumpPath);

	// The CRT heap may be the corrupt heap, so the guaranteed report and
	// minidump use no heap allocation.
	CrashHandler_TraceStage("heap-safe report start");
	bool bReported = CrashHandler_WriteHeapSafeReport(pExceptionInfo, szLogPath, szDumpPath,
		R1D_DISPLAY_VERSION, s_bDedicated, nLastError);
	CrashHandler_TraceStage("heap-safe report done");

	// A corrupt heap in another module's CRT (the usual case) leaves this
	// process' heap usable. Try the regular report into a temporary path so a
	// fault cannot truncate the heap-safe report, and keep it only on success.
	char szFullPath[MAX_PATH];
	sprintf_s(szFullPath, "%s.full.tmp", szLogPath);
	if (CrashHandler_WriteReportToPath(pExceptionInfo, nLastError, szFullPath))
	{
		if (MoveFileExA(szFullPath, szLogPath, MOVEFILE_REPLACE_EXISTING))
		{
			DeleteFileA(szDumpPath);
			bReported = true;
			CrashHandler_TraceStage("regular report done");
		}
		else
		{
			DeleteFileA(szFullPath);
		}
	}
	else
	{
		DeleteFileA(szFullPath);
	}

	if (bReported && !s_bDedicated)
	{
		if (CrashHandler_ShowReport(szLogPath))
			Sleep(CRASH_VIEWER_START_DELAY_MS);

		CrashHandler_PlaySound(CRASH_SOUND_AFTER_REPORT);
		Sleep(CRASH_SOUND_END_DELAY_MS);
	}

	Logger_Flush();
	TerminateProcess(GetCurrentProcess(), CRASH_HANDLER_EXIT_CODE);
	CrashHandler_TraceStage("heap corruption handler exit");
	return EXCEPTION_CONTINUE_SEARCH;
}

//-----------------------------------------------------------------------------
// Purpose: top-level exception filter
//-----------------------------------------------------------------------------
LONG WINAPI CrashHandler_ExceptionFilter(EXCEPTION_POINTERS* pExceptionInfo)
{
	const DWORD nLastError = GetLastError(); // Captured as early as possible.

	if (!CrashHandler_IsFatalException(pExceptionInfo->ExceptionRecord->ExceptionCode))
		return EXCEPTION_CONTINUE_SEARCH;

	// Before anything else: everything that would log or allocate during
	// teardown has to stand down, or one crash turns into a storm of work that
	// hangs the handler. A second entry (a fault inside the handler itself)
	// returns immediately rather than recursing.
	if (s_bHandling.exchange(true, std::memory_order_acq_rel))
		return EXCEPTION_EXECUTE_HANDLER;

	SetCrashHandlerActive();
	RunCrashReportPreCaptureCallbacks();
	CrashHandler_TraceStage("handler entry");

	if (IsDebuggerPresent())
		return EXCEPTION_CONTINUE_SEARCH;

	// Let the server or connected clients know why the session ended before
	// the report work below can delay or fail. Bounded and failure-isolated.
	CrashHandler_NotifyPeers(pExceptionInfo);

	if (!s_bDedicated)
		CrashHandler_PlaySound(CRASH_SOUND_BEFORE_REPORT);

	char szFilePath[MAX_PATH];

	// 'Sys_Error' of the engine ends by raising EXCEPTION_TIER0_FATAL_ERROR;
	// the report written when the error started is the one to show then.
	const bool bReported = (pExceptionInfo->ExceptionRecord->ExceptionCode == EXCEPTION_TIER0_FATAL_ERROR
		&& CrashHandler_GetEngineErrorReportPath(szFilePath))
		|| CrashHandler_WriteReport(pExceptionInfo, nLastError, szFilePath);

	if (bReported && !s_bDedicated)
	{
		if (CrashHandler_ShowReport(szFilePath))
			Sleep(CRASH_VIEWER_START_DELAY_MS);

		CrashHandler_PlaySound(CRASH_SOUND_AFTER_REPORT);
		Sleep(CRASH_SOUND_END_DELAY_MS);
	}

	Logger_Flush();
	TerminateProcess(GetCurrentProcess(), CRASH_HANDLER_EXIT_CODE);

	CrashHandler_TraceStage("handler exit");
	return EXCEPTION_EXECUTE_HANDLER;
}

//-----------------------------------------------------------------------------
// Purpose: installs the top-level exception filter
// Input  : bDedicated - true for a dedicated server process
//-----------------------------------------------------------------------------
void CrashHandler_Init(const bool bDedicated)
{
	s_bDedicated = bDedicated;

	// The thread that loads the SDK is the process' primary thread; every
	// other named thread registers itself on entry.
	RegisterR1DeltaThread("MainThread");

	// First-chance, ahead of the regular handler, for the one code ntdll's
	// fatal-failure frame would otherwise swallow.
	static PVOID s_hHeapCorruptionHandler = nullptr;
	if (!s_hHeapCorruptionHandler)
		s_hHeapCorruptionHandler = AddVectoredExceptionHandler(1, &CrashHandler_HeapCorruptionHandler);

	SetUnhandledExceptionFilter(&CrashHandler_ExceptionFilter);
}

ON_DLL_LOAD("engine.dll", CrashHandlerBindings, [](CModule&)
{
	g_pBuildMinidumpComment = Module_CheckedRVA(g_EngineDll, 0x8C540, "40 55 53 56 57 41 54 41 55 41 56 41 57 48 8D AC");
	g_pszEngineCrashComment = g_EngineDll.Offset(0x1EE72C0).RCast<const char*>();
	LogVarAdr("BuildMinidumpComment", g_pBuildMinidumpComment);
	LogVarAdr("g_pszEngineCrashComment", g_pszEngineCrashComment);
});

