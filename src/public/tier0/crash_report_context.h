//===========================================================================//
//
// Purpose: Facts a crash report needs from the running process: recent
//          console output, recent file opens, the process timebase, named
//          worker threads, a watched convar snapshot and state contributed
//          by other subsystems.
//
// -----------------------------------------------------------------------------
// Every writer here is allocation-free and lock-free, and every reader is
// non-blocking. The crash handler runs on the faulting thread while other
// threads are mid-work, so a half-written line may cost a line of the report;
// it must never hang or fault the reporter itself.
//===========================================================================//
#ifndef CRASH_REPORT_CONTEXT_H
#define CRASH_REPORT_CONTEXT_H

#include "tier0/platform.h"
#include <string>

//-----------------------------------------------------------------------------
// Crash handler gate
//-----------------------------------------------------------------------------

// Set by the crash handler before it does anything else. Everything that would
// allocate, log or otherwise feed back into the process during teardown checks
// this, so one crash does not turn into a storm of work in a dying process.
void SetCrashHandlerActive();
bool IsCrashHandlerActive();

//-----------------------------------------------------------------------------
// Recent console lines
//-----------------------------------------------------------------------------
constexpr size_t kConsoleTailSlots = 128;
constexpr size_t kConsoleTailLineChars = 384;

void RecordConsoleTailLine(const char* pszLine);
std::string GetConsoleTailText();

//-----------------------------------------------------------------------------
// Recent file opens
//-----------------------------------------------------------------------------
constexpr size_t kRecentFileSlots = 64;
constexpr size_t kRecentFileChars = 208;

void RecordRecentFileOpen(const char* pszPath);
std::string GetRecentFilesText();

//-----------------------------------------------------------------------------
// Process timebase
//-----------------------------------------------------------------------------

// Seconds since the SDK module was loaded, i.e. process uptime rather than the
// machine-wide value GetTickCount64 reports on its own.
unsigned long long GetProcessUptimeSeconds();

//-----------------------------------------------------------------------------
// Guarded engine memory reads
//-----------------------------------------------------------------------------

// Reads a null-terminated string out of engine memory without letting a bad
// pointer take the crash handler down with it.
bool TryReadEngineString(uintp nAddress, char* pszOut, size_t nOutChars);

//-----------------------------------------------------------------------------
// Named worker threads
//-----------------------------------------------------------------------------

// Recorded at the top of each SDK worker thread; 'pszName' must be a string
// literal. Engine-owned threads are not registered: a faulting thread that is
// neither the main thread nor one of these is an engine worker.
void RegisterR1DeltaThread(const char* pszName);

// nullptr when the thread id was never registered.
const char* GetR1DeltaThreadName(unsigned long nThreadId);

std::string GetR1DeltaThreadCensusText();

//-----------------------------------------------------------------------------
// Watched convars
//-----------------------------------------------------------------------------

// Where the engine keeps the current value of one convar. Both pointers stay
// valid for the lifetime of the process.
struct CrashWatchedConvarValue_t
{
	const float* m_pfValue;
	const int* m_pnValue;
};

// Looks one convar up by name; returns false when it does not exist (yet).
typedef bool (*CrashWatchedConvarResolver_t)(const char* pszName, CrashWatchedConvarValue_t* pValue);

// Resolves the allowlisted convars through 'pfnResolve' and caches where
// their values live. Call from the code that owns the convar interface once
// it exists. Returns false when nothing resolved, which lets callers retry.
bool InitWatchedConvarsSnapshot(CrashWatchedConvarResolver_t pfnResolve);

// Values read from the cached pointers. The convar table itself is never
// walked here, so the handler does not depend on the convar system being
// healthy.
std::string GetWatchedConvarsText();

//-----------------------------------------------------------------------------
// State contributed by other subsystems
//-----------------------------------------------------------------------------
constexpr size_t kCrashReportStateLineSlots = 16;
constexpr size_t kCrashReportSectionSlots = 16;
constexpr size_t kCrashReportStateLineChars = 256;

// Writes one line (no newline) of subsystem state into 'pszOut'. It runs in
// the crash handler on the faulting thread: it may only read state its module
// owns (cached atomics, string constants), take no lock and call no engine
// code.
typedef void (*CrashReportStateLineFn_t)(char* pszOut, size_t nOutChars);

// Adds a line to the 'R1Delta State' section of the report.
bool RegisterCrashReportStateLine(CrashReportStateLineFn_t pfnWrite);
std::string GetCrashReportStateLinesText();

// Appends the body of one titled report section to 'svOut', under the same
// rules as a state line. 'pszTitle' must be a string literal.
typedef void (*CrashReportSectionFn_t)(std::string& svOut);

// Adds a section '=== <title> ===' after the built-in ones.
bool RegisterCrashReportSection(const char* pszTitle, CrashReportSectionFn_t pfnWrite);
void AppendCrashReportSections(std::string& svOut);

// Runs on the faulting thread right after the crash handler is entered and
// before any memory is captured, e.g. to freeze recorder storage. Same rules
// as a state line. Register before a crash; at most 16 callbacks.
typedef void (*CrashReportPreCaptureFn_t)() noexcept;
void RegisterCrashReportPreCaptureCallback(void (*pfnCallback)() noexcept);

// Called by the crash handler only.
void RunCrashReportPreCaptureCallbacks();

#endif // CRASH_REPORT_CONTEXT_H
