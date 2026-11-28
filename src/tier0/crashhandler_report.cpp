//===========================================================================//
//
// Purpose: Builds the text of the crash report: exception, registers, stack,
//          call stack and the state of the SDK.
//
// -----------------------------------------------------------------------------
// The section order and line formats are those of the original R1Delta report
// and are parsed by external triage tools. The stream's fill character and
// number base are sticky, and later sections rely on what earlier ones left
// set (zero padded frame and module indices), so sections must keep their
// order.
//===========================================================================//
#include "tier0/crashhandler.h"
#include "tier0/crash_report_context.h"
#include "tier0/crash_report_minidump.h"
#include "tier0/crashhandler_report.h"

#include <DbgHelp.h>
#include <iomanip>

#pragma comment(lib, "dbghelp.lib")

using namespace r1delta::logging;

// EXCEPTION_RECORD::ExceptionInformation[0] of an access violation.
constexpr ULONG_PTR ACCESS_VIOLATION_READ = 0;
constexpr ULONG_PTR ACCESS_VIOLATION_WRITE = 1;
constexpr ULONG_PTR ACCESS_VIOLATION_EXECUTE = 8;

// Bytes per line of the stack memory dump.
constexpr size_t CRASH_STACK_DUMP_LINE_BYTES = 16;

//-----------------------------------------------------------------------------
// Purpose: describes an exception record in words
//-----------------------------------------------------------------------------
static string CrashReport_GetExceptionDescription(const EXCEPTION_RECORD* const pRecord)
{
	switch (pRecord->ExceptionCode)
	{
	case EXCEPTION_ACCESS_VIOLATION:
	{
		std::stringstream ss;
		ss << "Access Violation - ";

		switch (pRecord->ExceptionInformation[0])
		{
		case ACCESS_VIOLATION_READ:
			ss << "Attempted to read from: 0x" << std::hex << pRecord->ExceptionInformation[1];
			break;
		case ACCESS_VIOLATION_WRITE:
			ss << "Attempted to write to: 0x" << std::hex << pRecord->ExceptionInformation[1];
			break;
		case ACCESS_VIOLATION_EXECUTE:
			ss << "DEP violation at: 0x" << std::hex << pRecord->ExceptionInformation[1];
			break;
		default:
			ss << "Unknown access violation at: 0x" << std::hex << pRecord->ExceptionInformation[1];
			break;
		}

		return ss.str();
	}
	case EXCEPTION_DATATYPE_MISALIGNMENT:    return "Datatype Misalignment";
	case EXCEPTION_BREAKPOINT:               return "Breakpoint";
	case EXCEPTION_SINGLE_STEP:              return "Single Step";
	case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:    return "Array Bounds Exceeded";
	case EXCEPTION_FLT_DENORMAL_OPERAND:     return "Float Denormal Operand";
	case EXCEPTION_FLT_DIVIDE_BY_ZERO:       return "Float Divide By Zero";
	case EXCEPTION_FLT_INEXACT_RESULT:       return "Float Inexact Result";
	case EXCEPTION_FLT_INVALID_OPERATION:    return "Float Invalid Operation";
	case EXCEPTION_FLT_OVERFLOW:             return "Float Overflow";
	case EXCEPTION_FLT_STACK_CHECK:          return "Float Stack Check";
	case EXCEPTION_FLT_UNDERFLOW:            return "Float Underflow";
	case EXCEPTION_INT_DIVIDE_BY_ZERO:       return "Integer Divide By Zero";
	case EXCEPTION_INT_OVERFLOW:             return "Integer Overflow";
	case EXCEPTION_PRIV_INSTRUCTION:         return "Privileged Instruction";
	case EXCEPTION_IN_PAGE_ERROR:            return "In Page Error";
	case EXCEPTION_ILLEGAL_INSTRUCTION:      return "Illegal Instruction";
	case EXCEPTION_NONCONTINUABLE_EXCEPTION: return "Noncontinuable Exception";
	case EXCEPTION_STACK_OVERFLOW:           return "Stack Overflow";
	case EXCEPTION_INVALID_DISPOSITION:      return "Invalid Disposition";
	case EXCEPTION_GUARD_PAGE:               return "Guard Page Violation";
	case EXCEPTION_INVALID_HANDLE:           return "Invalid Handle";
	case EXCEPTION_TIER0_FATAL_ERROR:        return "Engine Fatal Error (the message is the last error in the recent console lines)";
	case EXCEPTION_ENGINE_FATAL_ERROR:       return string("Engine Error (the message of the engine's \"Engine Error\" box): ") + CrashReport_GetEngineErrorMessage();
	case EXCEPTION_HEAP_CORRUPTION:          return "Heap Corruption (fail fast)";
	case EXCEPTION_STACK_BUFFER_OVERRUN:     return "Stack Buffer Overrun or fail fast (invalid parameter, pure call, abort)";
	case EXCEPTION_ASSERTION_FAILURE:        return "Assertion Failure";
	case EXCEPTION_CPP_UNHANDLED:            return "Unhandled C++ Exception";
	default:
		if ((pRecord->ExceptionCode & EXCEPTION_R1DELTA_FATAL_MASK) == EXCEPTION_R1DELTA_FATAL_RANGE)
			return "R1Delta Fatal Invariant";

		return "Unknown Exception";
	}
}

//-----------------------------------------------------------------------------
// Purpose: formats an address as "module+0xRVA" from the symbol handler's
//          module table; empty when no module contains it
//-----------------------------------------------------------------------------
static string CrashReport_GetModuleNameForAddress(const HANDLE hProcess, const DWORD64 nAddress)
{
	const DWORD64 nModuleBase = SymGetModuleBase64(hProcess, nAddress);

	if (nModuleBase)
	{
		IMAGEHLP_MODULE64 moduleInfo = { sizeof(IMAGEHLP_MODULE64) };

		if (SymGetModuleInfo64(hProcess, nModuleBase, &moduleInfo))
		{
			std::stringstream ss;
			ss << moduleInfo.ModuleName << "+0x" << std::hex << (nAddress - nModuleBase);
			return ss.str();
		}
	}

	return "";
}

//-----------------------------------------------------------------------------
// Purpose: writes the general registers, each with the module it points into
//          and a preview of the memory it points at
//-----------------------------------------------------------------------------
static void CrashReport_WriteRegisters(const CONTEXT* const pContext, std::stringstream& ss)
{
	const HANDLE hProcess = GetCurrentProcess();
	SymInitialize(hProcess, NULL, TRUE);

	const pair<const char*, DWORD64> registers[] =
	{
		{ "RAX", pContext->Rax },
		{ "RBX", pContext->Rbx },
		{ "RCX", pContext->Rcx },
		{ "RDX", pContext->Rdx },
		{ "RSI", pContext->Rsi },
		{ "RDI", pContext->Rdi },
		{ "RBP", pContext->Rbp },
		{ "RSP", pContext->Rsp },
		{ "R8 ", pContext->R8 },
		{ "R9 ", pContext->R9 },
		{ "R10", pContext->R10 },
		{ "R11", pContext->R11 },
		{ "R12", pContext->R12 },
		{ "R13", pContext->R13 },
		{ "R14", pContext->R14 },
		{ "R15", pContext->R15 },
		{ "RIP", pContext->Rip }
	};

	for (const auto& reg : registers)
	{
		ss << reg.first << ": 0x" << std::hex << std::setw(16) << std::setfill('0') << reg.second;

		const string svModuleName = CrashReport_GetModuleNameForAddress(hProcess, reg.second);

		if (!svModuleName.empty())
			ss << " (" << svModuleName << ")";

		// A bounded, lossless preview when the value is a readable pointer.
		const string svContent = crash_report_minidump::ReadRegisterMemoryPreview(
			reinterpret_cast<const void*>(static_cast<uintp>(reg.second)));

		if (!svContent.empty())
			ss << " " << svContent;

		ss << std::endl;
	}

	ss << "EFLAGS: 0x" << std::hex << std::setw(8) << std::setfill('0') << pContext->EFlags << std::endl;
	ss << std::dec;

	SymCleanup(hProcess);
}

//-----------------------------------------------------------------------------
// Purpose: dumps the stack memory around the stack pointer as hex and ASCII
// Input  : nBytesEachSide - bytes dumped below and above the stack pointer
//-----------------------------------------------------------------------------
static void CrashReport_WriteStackMemory(const CONTEXT* const pContext, std::stringstream& ss, const size_t nBytesEachSide)
{
	const DWORD64 nFirstAddress = (pContext->Rsp - nBytesEachSide) & ~(CRASH_STACK_DUMP_LINE_BYTES - 1);
	const size_t nBytesToDump = (nBytesEachSide * 2 + CRASH_STACK_DUMP_LINE_BYTES - 1) & ~(CRASH_STACK_DUMP_LINE_BYTES - 1);

	char buffer[CRASH_STACK_DUMP_LINE_BYTES];
	SIZE_T nBytesRead;

	for (size_t nOffset = 0; nOffset < nBytesToDump; nOffset += CRASH_STACK_DUMP_LINE_BYTES)
	{
		const DWORD64 nCurrentAddress = nFirstAddress + nOffset;

		ss << "0x" << std::hex << std::setw(16) << std::setfill('0') << nCurrentAddress << " | ";

		if (ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(nCurrentAddress), buffer, sizeof(buffer), &nBytesRead))
		{
			for (size_t i = 0; i < sizeof(buffer); i++)
			{
				if (i < nBytesRead)
					ss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(static_cast<unsigned char>(buffer[i])) << " ";
				else
					ss << "   "; // Padding for an incomplete line.
			}

			ss << "| ";

			for (size_t i = 0; i < sizeof(buffer); i++)
			{
				if (i < nBytesRead)
				{
					const char c = buffer[i];
					ss << ((c >= 32 && c <= 126) ? c : '.');
				}
				else
				{
					ss << " ";
				}
			}
		}
		else
		{
			ss << "<memory not accessible>";
		}

		ss << std::endl;
	}

	ss << std::dec;
}

//-----------------------------------------------------------------------------
// Purpose: writes the call stack of the faulting thread as "module+0xRVA"
//          frames. The walk modifies its copy of the context.
//-----------------------------------------------------------------------------
static void CrashReport_WriteCallStack(const CONTEXT* const pContext, std::stringstream& ss)
{
	const HANDLE hProcess = GetCurrentProcess();
	SymInitialize(hProcess, NULL, TRUE);
	SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);

	CONTEXT context = *pContext;

	STACKFRAME64 stackFrame = {};
	stackFrame.AddrPC.Offset = context.Rip;
	stackFrame.AddrFrame.Offset = context.Rbp;
	stackFrame.AddrStack.Offset = context.Rsp;
	stackFrame.AddrPC.Mode = AddrModeFlat;
	stackFrame.AddrFrame.Mode = AddrModeFlat;
	stackFrame.AddrStack.Mode = AddrModeFlat;

	for (int nFrame = 0; nFrame < CRASH_MAX_STACK_FRAMES; nFrame++)
	{
		if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, hProcess, GetCurrentThread(), &stackFrame, &context,
			NULL, SymFunctionTableAccess64, SymGetModuleBase64, NULL))
		{
			break;
		}

		if (stackFrame.AddrPC.Offset == 0)
			continue;

		const DWORD64 nModuleBase = SymGetModuleBase64(hProcess, stackFrame.AddrPC.Offset);
		char szModuleName[MAX_PATH] = "Unknown";

		if (nModuleBase)
		{
			IMAGEHLP_MODULE64 moduleInfo = { sizeof(IMAGEHLP_MODULE64) };

			if (SymGetModuleInfo64(hProcess, nModuleBase, &moduleInfo))
				strcpy_s(szModuleName, moduleInfo.ModuleName);
		}

		ss << "Frame " << std::setw(2) << nFrame << ": "
			<< szModuleName << "+0x" << std::hex << (stackFrame.AddrPC.Offset - nModuleBase) << std::dec << std::endl;
	}

	SymCleanup(hProcess);
}

//-----------------------------------------------------------------------------
// Purpose: writes the SDK's own view of the run. The engine's crash comment
//          depends on engine state and comes out empty in exactly the crashes
//          where the engine is already gone.
//-----------------------------------------------------------------------------
static void CrashReport_WriteSdkState(const CrashReportInput_t& input, std::stringstream& crashLog)
{
	crashLog << "=== R1Delta State ===" << std::endl;
	crashLog << "Runtime Mode: " << CrashReport_GetRuntimeModeLabel(input.m_bDedicated) << std::endl;
	crashLog << "Current Map: " << CrashReport_GetCurrentMap() << std::endl;
	crashLog << "Graphics Driver: " << CrashReport_GetGraphicsDriver() << std::endl;

	const unsigned long nFaultingThread = GetCurrentThreadId();
	const char* const pszFaultingThreadName = GetR1DeltaThreadName(nFaultingThread);

	crashLog << "Faulting Thread: " << nFaultingThread << " ("
		<< (pszFaultingThreadName != nullptr ? pszFaultingThreadName : "unregistered: main or engine-owned")
		<< ") of " << CrashReport_GetProcessThreadCount() << " threads" << std::endl;

	crashLog << "Named R1Delta Threads:" << std::endl;
	crashLog << GetR1DeltaThreadCensusText();
	crashLog << GetCrashReportStateLinesText();
	crashLog << CrashReport_GetProcessCountersText();
	crashLog << "Watched Convars:" << std::endl << GetWatchedConvarsText() << std::endl;
}

//-----------------------------------------------------------------------------
// Purpose: builds every text section of the report into 'crashLog'
//-----------------------------------------------------------------------------
void CrashReport_Build(const CrashReportInput_t& input, std::stringstream& crashLog)
{
	const EXCEPTION_RECORD* const pRecord = input.m_pExceptionInfo->ExceptionRecord;
	const CONTEXT* const pContext = input.m_pExceptionInfo->ContextRecord;

	string svTime = ctime(&input.m_nCurrentTime);
	svTime.pop_back(); // Remove the trailing newline.

	crashLog << "=== Crash Report ===" << std::endl;
	crashLog << "Timestamp: " << input.m_nCurrentTime << " (" << svTime << ")" << std::endl;
	crashLog << "Process ID: " << input.m_nProcessId << std::endl;
	crashLog << "Build Date: " << __DATE__ << " " << __TIME__ << std::endl;
	crashLog << CrashReport_BuildSummaryLine(input) << std::endl << std::endl;

	crashLog << "=== Last Error Info ===" << std::endl;
	crashLog << "Error Code: " << input.m_nLastError << " (0x" << std::hex << input.m_nLastError << ")" << std::dec << std::endl;
	crashLog << "Error Description: " << CrashReport_GetLastErrorString(input.m_nLastError) << std::endl << std::endl;

	crashLog << "=== Exception Information ===" << std::endl;
	crashLog << "Exception Code: 0x" << std::hex << pRecord->ExceptionCode << std::dec << std::endl;
	crashLog << "Exception Address: 0x" << std::hex << reinterpret_cast<ULONG_PTR>(pRecord->ExceptionAddress) << std::dec << std::endl;
	crashLog << "Exception Description: " << CrashReport_GetExceptionDescription(pRecord) << std::endl;

	// The symbol handler is not initialized yet at this point, so this line
	// only appears when another component initialized it for the process.
	const string svModuleName = CrashReport_GetModuleNameForAddress(GetCurrentProcess(),
		reinterpret_cast<DWORD64>(pRecord->ExceptionAddress));

	if (!svModuleName.empty())
		crashLog << "Module: " << svModuleName << std::endl;

	crashLog << std::endl;

	crashLog << "=== Register Values ===" << std::endl;
	CrashReport_WriteRegisters(pContext, crashLog);
	crashLog << std::endl;

	crashLog << "=== Stack Memory Dump ===" << std::endl;
	CrashReport_WriteStackMemory(pContext, crashLog, CRASH_STACK_DUMP_BYTES);
	crashLog << std::endl;

	crashLog << "=== Call Stack ===" << std::endl;
	CrashReport_WriteCallStack(pContext, crashLog);
	crashLog << std::endl;

	crashLog << "=== Loaded Modules ===" << std::endl;
	CrashReport_WriteLoadedModules(crashLog);
	crashLog << std::endl;

	crashLog << "=== System Information ===" << std::endl;
	CrashReport_WriteSystemInfo(crashLog);
	crashLog << std::endl;

	if (g_pszEngineCrashComment)
	{
		crashLog << "=== Steam Crash Comment ===" << std::endl;
		char szComment[512];

		if (TryReadEngineString(reinterpret_cast<uintp>(g_pszEngineCrashComment), szComment, sizeof(szComment)))
			crashLog << szComment << std::endl;
		else
			crashLog << "(unreadable)" << std::endl;
	}

	crashLog << std::endl;

	CrashReport_WriteSdkState(input, crashLog);

	crashLog << "=== Hooks ===" << std::endl;
	CrashReport_WriteHooks(crashLog);
	crashLog << std::endl;

	string svSections;
	AppendCrashReportSections(svSections);
	crashLog << svSections;

	crashLog << "=== Recent Content Files (last " << kRecentFileSlots << ") ===" << std::endl;
	crashLog << GetRecentFilesText() << std::endl;

	crashLog << "=== Recent Console (last " << kConsoleTailSlots << " lines) ===" << std::endl;
	crashLog << GetConsoleTailText() << std::endl;
}
