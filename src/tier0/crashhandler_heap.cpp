//===========================================================================//
//
// Purpose: Crash report and minidump writer for critical heap failures
//          (STATUS_HEAP_CORRUPTION) that bypass the top-level exception filter.
//
// -----------------------------------------------------------------------------
// The heap failure path of ntdll (RtlReportCriticalFailure ->
// RtlReportFatalFailure -> RtlRaiseException) raises the exception inside an
// SEH frame whose handler reports to WER and calls NtTerminateProcess. That
// frame runs before the process' unhandled exception filter, so the regular
// crash handler never sees the exception. The crash handler catches it in a
// narrow vectored handler instead (crashhandler.cpp).
//
// At that point the process heap may be the corrupt heap, so nothing here may
// allocate from the CRT heap: buffers are stack arrays or VirtualAlloc, and
// the report is streamed through Win32 file I/O. Zstandard is created with a
// VirtualAlloc-backed custom allocator and the minidump is read and encoded
// without std::string or std::vector.
//
// The regular report writer is still attempted after this report is complete
// and replaces it when it succeeds, so a healthy heap keeps the normal report.
//===========================================================================//
#include "tier0/crashhandler_heap.h"
#include "tier0/crash_report_minidump.h"

#include <Windows.h>
#include <DbgHelp.h>
#include "windows/tebpeb64.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>

#define ZSTD_STATIC_LINKING_ONLY
#include "zstd/zstd.h"

#pragma comment(lib, "dbghelp.lib")

namespace
{

using namespace r1delta::logging::crash_report_minidump;

constexpr DWORD kExceptionHeapCorruption = 0xC0000374;
constexpr DWORD kExceptionStackBufferOverrun = 0xC0000409;
constexpr DWORD kExceptionAccessViolation = 0xC0000005;
constexpr size_t kMaximumDumpSize = 256u * 1024u * 1024u;
constexpr DWORD kStackDumpBytesEachSide = 1024;
constexpr size_t kStackDumpLineBytes = 16;
constexpr int kMaxStackFrames = 100;
constexpr size_t kMaxModuleNameChars = 64;

constexpr MINIDUMP_TYPE kDumpType = static_cast<MINIDUMP_TYPE>(
	MiniDumpNormal
	| MiniDumpWithFullMemoryInfo
	| MiniDumpWithThreadInfo
	| MiniDumpWithProcessThreadData
	| MiniDumpWithUnloadedModules);

//-----------------------------------------------------------------------------
// Purpose: streams text and binary data to the report file without allocating
//-----------------------------------------------------------------------------
struct HeapSafeWriter
{
	HANDLE m_hFile = INVALID_HANDLE_VALUE;

	bool Open(const char* const pszPath)
	{
		m_hFile = CreateFileA(pszPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
			CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		return m_hFile != INVALID_HANDLE_VALUE;
	}

	void Close()
	{
		if (m_hFile != INVALID_HANDLE_VALUE)
		{
			CloseHandle(m_hFile);
			m_hFile = INVALID_HANDLE_VALUE;
		}
	}

	void Raw(const void* const pData, size_t nSize)
	{
		if (m_hFile == INVALID_HANDLE_VALUE || !pData)
			return;

		const char* pCursor = static_cast<const char*>(pData);
		while (nSize != 0)
		{
			const DWORD nChunk = static_cast<DWORD>(
				nSize > 0x40000000u ? 0x40000000u : nSize);
			DWORD nWritten = 0;
			if (!WriteFile(m_hFile, pCursor, nChunk, &nWritten, nullptr) || nWritten == 0)
				return;
			pCursor += nWritten;
			nSize -= nWritten;
		}
	}

	void Text(const char* const pszText)
	{
		if (pszText)
			Raw(pszText, strlen(pszText));
	}

	void Line(const char* const pszFormat, ...)
	{
		char szBuffer[512];
		va_list args;
		va_start(args, pszFormat);
		const int nLength = _vsnprintf_s(szBuffer, sizeof(szBuffer), _TRUNCATE, pszFormat, args);
		va_end(args);
		const size_t nWrite = nLength >= 0
			? static_cast<size_t>(nLength)
			: strnlen_s(szBuffer, sizeof(szBuffer));
		Raw(szBuffer, nWrite);
	}
};

//-----------------------------------------------------------------------------
// Purpose: resolves the module containing an address from the PEB loader list,
//          without the loader lock or any allocation; falls back to the loader
//          API when the list cannot be read
//-----------------------------------------------------------------------------
static bool HeapSafe_FindModule(const DWORD64 nAddress, DWORD64* const pBase, char* const pszName, const size_t nNameChars)
{
	if (!pBase || !pszName || nNameChars == 0)
		return false;

	__try
	{
		const PEB* const pPeb = reinterpret_cast<const PEB*>(__readgsqword(0x60));
		if (pPeb && pPeb->Ldr)
		{
			const LIST_ENTRY* const pHead = &pPeb->Ldr->InMemoryOrderModuleList;
			const LIST_ENTRY* pNode = pHead->Flink;
			for (int i = 0; i < 1024 && pNode && pNode != pHead; ++i)
			{
				const LDR_DATA_TABLE_ENTRY* const pEntry = CONTAINING_RECORD(
					pNode, LDR_DATA_TABLE_ENTRY, InMemoryOrderLinks);
				const DWORD64 nBase = reinterpret_cast<DWORD64>(pEntry->DllBase);
				const DWORD64 nSize = pEntry->SizeOfImage;
				if (nBase && nSize && nAddress >= nBase && nAddress < nBase + nSize)
				{
					*pBase = nBase;

					const wchar_t* const pszWide = reinterpret_cast<const wchar_t*>(pEntry->BaseDllName.Buffer);
					const size_t nWideChars = pEntry->BaseDllName.u.Length / sizeof(wchar_t);
					size_t nOut = 0;
					if (pszWide)
					{
						for (; nOut < nWideChars && nOut + 1 < nNameChars; ++nOut)
						{
							const wchar_t c = pszWide[nOut];
							pszName[nOut] = (c >= 0x20 && c < 0x7F) ? static_cast<char>(c) : '?';
						}
					}
					pszName[nOut] = '\0';
					return true;
				}
				pNode = pNode->Flink;
			}
		}
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
	}

	HMODULE hModule = nullptr;
	if (GetModuleHandleExA(
		GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		reinterpret_cast<LPCSTR>(static_cast<uintptr_t>(nAddress)),
		&hModule) && hModule)
	{
		char szPath[MAX_PATH];
		const DWORD nLength = GetModuleFileNameA(hModule, szPath, MAX_PATH);
		if (nLength != 0 && nLength < MAX_PATH)
		{
			const char* const pszBase = strrchr(szPath, '\\');
			strncpy_s(pszName, nNameChars, pszBase ? pszBase + 1 : szPath, _TRUNCATE);
			*pBase = reinterpret_cast<DWORD64>(hModule);
			return true;
		}
	}

	return false;
}

//-----------------------------------------------------------------------------
// Purpose: writes the register block
//-----------------------------------------------------------------------------
static void HeapSafe_WriteRegisters(HeapSafeWriter& writer, const CONTEXT* const pContext)
{
	const struct
	{
		const char* pszName;
		DWORD64 nValue;
	} registers[] =
	{
		{ "RAX", pContext->Rax }, { "RBX", pContext->Rbx },
		{ "RCX", pContext->Rcx }, { "RDX", pContext->Rdx },
		{ "RSI", pContext->Rsi }, { "RDI", pContext->Rdi },
		{ "RBP", pContext->Rbp }, { "RSP", pContext->Rsp },
		{ "R8 ", pContext->R8 }, { "R9 ", pContext->R9 },
		{ "R10", pContext->R10 }, { "R11", pContext->R11 },
		{ "R12", pContext->R12 }, { "R13", pContext->R13 },
		{ "R14", pContext->R14 }, { "R15", pContext->R15 },
		{ "RIP", pContext->Rip },
	};

	writer.Text("=== Register Values ===\n");
	for (const auto& reg : registers)
	{
		DWORD64 nBase = 0;
		char szModule[kMaxModuleNameChars] = {};
		if (HeapSafe_FindModule(reg.nValue, &nBase, szModule, sizeof(szModule)))
		{
			writer.Line("%s: 0x%016llX (%s+0x%llX)\n", reg.pszName,
				static_cast<unsigned long long>(reg.nValue), szModule,
				static_cast<unsigned long long>(reg.nValue - nBase));
		}
		else
		{
			writer.Line("%s: 0x%016llX\n", reg.pszName,
				static_cast<unsigned long long>(reg.nValue));
		}
	}
	writer.Line("EFLAGS: 0x%08lX\n\n", pContext->EFlags);
}

//-----------------------------------------------------------------------------
// Purpose: dumps stack memory around the stack pointer
//-----------------------------------------------------------------------------
static void HeapSafe_WriteStackMemory(HeapSafeWriter& writer, const CONTEXT* const pContext)
{
	writer.Text("=== Stack Memory Dump ===\n");

	const DWORD64 nFirstAddress = (pContext->Rsp - kStackDumpBytesEachSide) & ~(DWORD64)(kStackDumpLineBytes - 1);
	const size_t nBytesToDump = (kStackDumpBytesEachSide * 2 + kStackDumpLineBytes - 1) & ~(kStackDumpLineBytes - 1);
	unsigned char buffer[kStackDumpLineBytes];
	char szLine[256];

	for (size_t nOffset = 0; nOffset < nBytesToDump; nOffset += kStackDumpLineBytes)
	{
		const DWORD64 nCurrentAddress = nFirstAddress + nOffset;
		SIZE_T nBytesRead = 0;
		const BOOL bRead = ReadProcessMemory(GetCurrentProcess(),
			reinterpret_cast<LPCVOID>(static_cast<uintptr_t>(nCurrentAddress)),
			buffer, sizeof(buffer), &nBytesRead);

		int nPos = _snprintf_s(szLine, sizeof(szLine), _TRUNCATE, "0x%016llX | ",
			static_cast<unsigned long long>(nCurrentAddress));
		if (nPos < 0)
			nPos = static_cast<int>(strnlen_s(szLine, sizeof(szLine)));

		if (bRead && nBytesRead != 0)
		{
			for (size_t i = 0; i < sizeof(buffer); ++i)
			{
				const int nWritten = i < nBytesRead
					? _snprintf_s(szLine + nPos, sizeof(szLine) - nPos, _TRUNCATE, "%02X ", buffer[i])
					: _snprintf_s(szLine + nPos, sizeof(szLine) - nPos, _TRUNCATE, "   ");
				if (nWritten > 0)
					nPos += nWritten;
			}

			if (nPos + 2 < static_cast<int>(sizeof(szLine)))
			{
				szLine[nPos++] = '|';
				szLine[nPos++] = ' ';
			}

			for (size_t i = 0; i < sizeof(buffer) && nPos + 1 < static_cast<int>(sizeof(szLine)); ++i)
			{
				if (i < nBytesRead)
				{
					const unsigned char c = buffer[i];
					szLine[nPos++] = (c >= 32 && c <= 126) ? static_cast<char>(c) : '.';
				}
				else
				{
					szLine[nPos++] = ' ';
				}
			}
		}
		else
		{
			const int nWritten = _snprintf_s(szLine + nPos, sizeof(szLine) - nPos, _TRUNCATE,
				"<memory not accessible>");
			if (nWritten > 0)
				nPos += nWritten;
		}

		if (nPos + 1 < static_cast<int>(sizeof(szLine)))
			szLine[nPos++] = '\n';
		writer.Raw(szLine, static_cast<size_t>(nPos));
	}

	writer.Text("\n");
}

//-----------------------------------------------------------------------------
// Purpose: walks the call stack of the context with ntdll's unwind tables,
//          without DbgHelp or any allocation
//-----------------------------------------------------------------------------
static bool HeapSafe_ReadStackQword(const DWORD64 nAddress, DWORD64* const pValue)
{
	SIZE_T nRead = 0;
	return ReadProcessMemory(GetCurrentProcess(),
		reinterpret_cast<LPCVOID>(static_cast<uintptr_t>(nAddress)),
		pValue, sizeof(*pValue), &nRead) != FALSE && nRead == sizeof(*pValue);
}

static void HeapSafe_WriteCallStack(HeapSafeWriter& writer, const CONTEXT* const pContext)
{
	writer.Text("=== Call Stack ===\n");

	CONTEXT context = *pContext;
	for (int nFrame = 0; nFrame < kMaxStackFrames; ++nFrame)
	{
		if (context.Rip == 0)
			break;

		DWORD64 nBase = 0;
		char szModule[kMaxModuleNameChars] = {};
		if (HeapSafe_FindModule(context.Rip, &nBase, szModule, sizeof(szModule)))
		{
			writer.Line("Frame %02d: %s+0x%llX\n", nFrame, szModule,
				static_cast<unsigned long long>(context.Rip - nBase));
		}
		else
		{
			writer.Line("Frame %02d: 0x%016llX\n", nFrame,
				static_cast<unsigned long long>(context.Rip));
		}

		if (nFrame + 1 >= kMaxStackFrames)
			break;

		bool bUnwound = false;
		__try
		{
			DWORD64 nImageBase = 0;
			const PRUNTIME_FUNCTION pFunction = RtlLookupFunctionEntry(context.Rip, &nImageBase, nullptr);
			if (pFunction)
			{
				PVOID pHandlerData = nullptr;
				DWORD64 nEstablisherFrame = 0;
				RtlVirtualUnwind(UNW_FLAG_NHANDLER, nImageBase, context.Rip, pFunction,
					&context, &pHandlerData, &nEstablisherFrame, nullptr);
				bUnwound = true;
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			bUnwound = false;
		}

		if (!bUnwound)
		{
			// Leaf function: the return address is the top of the stack.
			DWORD64 nReturnAddress = 0;
			if (!HeapSafe_ReadStackQword(context.Rsp, &nReturnAddress))
				break;
			context.Rip = nReturnAddress;
			context.Rsp += sizeof(DWORD64);
		}
	}

	writer.Text("\n");
}

static const char* HeapSafe_RuntimeModeLabel(const bool bDedicated)
{
	return bDedicated ? "Dedicated Server" : "Client";
}

//-----------------------------------------------------------------------------
// Purpose: writes the exception description
//-----------------------------------------------------------------------------
static const char* HeapSafe_ExceptionDescription(const DWORD nCode)
{
	switch (nCode)
	{
	case kExceptionHeapCorruption:
		return "Heap Corruption (critical heap failure)";
	case kExceptionStackBufferOverrun:
		return "Stack Buffer Overrun or fail fast";
	case kExceptionAccessViolation:
		return "Access Violation";
	default:
		return "Unknown Exception";
	}
}

//-----------------------------------------------------------------------------
// Purpose: writes the textual report sections (no heap allocations)
//-----------------------------------------------------------------------------
static void HeapSafe_WriteTextReport(
	HeapSafeWriter& writer,
	EXCEPTION_POINTERS* const pExceptionInfo,
	const char* const pszDisplayVersion,
	const bool bDedicated,
	const DWORD nLastError)
{
	static const char* const s_Messages[] =
	{
		"// Northstar has cras- oh wait, wrong line.",
		"// Seeing this error message does not fill you with determination.",
		"// ****NEWS**FLASH**** 1",
		"// Time Wasted Debugging: %s",
		"// SMAAAASH!!!"
	};

	const EXCEPTION_RECORD* const pRecord = pExceptionInfo->ExceptionRecord;
	const CONTEXT* const pContext = pExceptionInfo->ContextRecord;

	const time_t now = time(nullptr);
	char szTime[64] = {};
	ctime_s(szTime, sizeof(szTime), &now);
	for (size_t i = 0; szTime[i] != '\0'; ++i)
	{
		if (szTime[i] == '\n' || szTime[i] == '\r')
		{
			szTime[i] = '\0';
			break;
		}
	}

	writer.Line("%s\n", s_Messages[GetTickCount() % (sizeof(s_Messages) / sizeof(s_Messages[0]))]);
	writer.Line("Unfortunately, R1Delta %s has crashed. Please send this crash report to a programmer in the Discord server.\n\n",
		pszDisplayVersion ? pszDisplayVersion : "");
	writer.Text("=== Crash Report ===\n");
	writer.Line("Timestamp: %lld (%s)\n", static_cast<long long>(now), szTime);
	writer.Line("Process ID: %lu\n", GetCurrentProcessId());
	writer.Line("Build Date: %s %s\n", __DATE__, __TIME__);
	writer.Line("Runtime Mode: %s\n", HeapSafe_RuntimeModeLabel(bDedicated));
	writer.Text("Report Path: heap-safe crash reporter (normal report unavailable)\n");
	writer.Text("This report was written without using the process CRT heap because it may be corrupt.\n\n");

	writer.Text("=== Last Error Info ===\n");
	writer.Line("Error Code: %lu (0x%lX)\n\n", nLastError, nLastError);

	writer.Text("=== Exception Information ===\n");
	writer.Line("Exception Code: 0x%08lX\n", pRecord->ExceptionCode);
	writer.Line("Exception Address: 0x%016llX\n",
		static_cast<unsigned long long>(reinterpret_cast<ULONG_PTR>(pRecord->ExceptionAddress)));
	writer.Line("Exception Description: %s\n", HeapSafe_ExceptionDescription(pRecord->ExceptionCode));
	writer.Line("Exception Flags: 0x%08lX\n", pRecord->ExceptionFlags);
	writer.Line("Exception Parameters: %lu\n", pRecord->NumberParameters);
	for (DWORD i = 0; i < pRecord->NumberParameters && i < EXCEPTION_MAXIMUM_PARAMETERS; ++i)
	{
		writer.Line("  Parameter[%lu]: 0x%016llX\n", i,
			static_cast<unsigned long long>(pRecord->ExceptionInformation[i]));
	}

	{
		DWORD64 nBase = 0;
		char szModule[kMaxModuleNameChars] = {};
		if (HeapSafe_FindModule(reinterpret_cast<DWORD64>(pRecord->ExceptionAddress),
			&nBase, szModule, sizeof(szModule)))
		{
			writer.Line("Module: %s+0x%llX\n", szModule,
				static_cast<unsigned long long>(
					reinterpret_cast<DWORD64>(pRecord->ExceptionAddress) - nBase));
		}
	}
	writer.Text("\n");

	HeapSafe_WriteRegisters(writer, pContext);
	HeapSafe_WriteStackMemory(writer, pContext);
	HeapSafe_WriteCallStack(writer, pContext);
}

//-----------------------------------------------------------------------------
// Purpose: VirtualAlloc-backed allocator for Zstandard's context
//-----------------------------------------------------------------------------
static void* ZstdVirtualAlloc(void*, const size_t nSize)
{
	return VirtualAlloc(nullptr, nSize ? nSize : 1, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
}

static void ZstdVirtualFree(void*, void* const pAddress)
{
	if (pAddress)
		VirtualFree(pAddress, 0, MEM_RELEASE);
}

//-----------------------------------------------------------------------------
// Purpose: writes the minidump section in the same format as the regular
//          report, streaming the ASCII85 payload instead of building it in
//          memory
//-----------------------------------------------------------------------------
static void HeapSafe_WriteUnavailableSection(
	HeapSafeWriter& writer,
	const char* const pszReason,
	const DWORD nWindowsError)
{
	writer.Line("%s\n", kSectionHeader);
	writer.Text("Status: unavailable\n");
	writer.Text("Format: Windows MiniDumpNormal\n");
	writer.Line("Additional-Flags: %s\n", kAdditionalFlagsDescription);
	writer.Text("Compression: Zstandard\n");
	writer.Line("Compression-Level: %d\n", kCompressionLevel);
	writer.Text("Content-Checksum: enabled\n");
	writer.Text("Encoding: ASCII85\n");
	writer.Line("Line-Width: %d\n", static_cast<int>(kAscii85LineWidth));
	writer.Text("Raw-Size: 0\nCompressed-Size: 0\nEncoded-Size: 0\n");
	writer.Line("Reason: %s", pszReason);
	if (nWindowsError != ERROR_SUCCESS)
		writer.Line(" (Windows error %lu)", nWindowsError);
	writer.Text("\n");
	writer.Line("%s\n", kBeginMarker);
	writer.Text(kEndMarker);
}

static void HeapSafe_WriteAscii85(HeapSafeWriter& writer, const unsigned char* const pData, const size_t nSize)
{
	char szLine[kAscii85LineWidth];
	size_t nLineLength = 0;

	auto Put = [&](const char c)
	{
		szLine[nLineLength++] = c;
		if (nLineLength == kAscii85LineWidth)
		{
			writer.Raw(szLine, nLineLength);
			writer.Raw("\n", 1);
			nLineLength = 0;
		}
	};

	for (size_t nOffset = 0; nOffset < nSize; nOffset += 4)
	{
		const size_t nRemaining = (nSize - nOffset) < 4 ? (nSize - nOffset) : 4;
		unsigned int nTuple = 0;
		for (size_t i = 0; i < 4; ++i)
		{
			nTuple <<= 8;
			if (i < nRemaining)
				nTuple |= pData[nOffset + i];
		}

		char szDigits[5];
		for (int i = 4; i >= 0; --i)
		{
			szDigits[i] = static_cast<char>(nTuple % 85 + '!');
			nTuple /= 85;
		}

		const size_t nDigits = nRemaining == 4 ? 5 : nRemaining + 1;
		for (size_t i = 0; i < nDigits; ++i)
			Put(szDigits[i]);
	}

	if (nLineLength != 0)
	{
		writer.Raw(szLine, nLineLength);
		writer.Raw("\n", 1);
	}
}

static bool HeapSafe_CreateMinidump(
	EXCEPTION_POINTERS* const pExceptionInfo,
	const char* const pszDumpPath,
	DWORD* const pWindowsError)
{
	HANDLE hFile = CreateFileA(pszDumpPath, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ,
		nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (hFile == INVALID_HANDLE_VALUE)
	{
		*pWindowsError = GetLastError();
		return false;
	}

	MINIDUMP_EXCEPTION_INFORMATION exceptionInformation = {};
	exceptionInformation.ThreadId = GetCurrentThreadId();
	exceptionInformation.ExceptionPointers = pExceptionInfo;
	exceptionInformation.ClientPointers = FALSE;

	BOOL bWritten = FALSE;
	DWORD nError = ERROR_SUCCESS;
	__try
	{
		bWritten = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), hFile,
			kDumpType, &exceptionInformation, nullptr, nullptr);
		if (!bWritten)
			nError = GetLastError();
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		bWritten = FALSE;
		nError = GetExceptionCode();
	}

	CloseHandle(hFile);
	*pWindowsError = nError;
	if (!bWritten)
		DeleteFileA(pszDumpPath);
	return bWritten != FALSE;
}

static void HeapSafe_WriteMinidumpSection(
	HeapSafeWriter& writer,
	EXCEPTION_POINTERS* const pExceptionInfo,
	const char* const pszDumpPath)
{
	DWORD nError = ERROR_SUCCESS;
	if (!HeapSafe_CreateMinidump(pExceptionInfo, pszDumpPath, &nError))
	{
		HeapSafe_WriteUnavailableSection(writer, "MiniDumpWriteDump failed", nError);
		return;
	}

	HANDLE hFile = CreateFileA(pszDumpPath, GENERIC_READ, FILE_SHARE_READ,
		nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (hFile == INVALID_HANDLE_VALUE)
	{
		HeapSafe_WriteUnavailableSection(writer, "temporary minidump read failed", GetLastError());
		return;
	}

	LARGE_INTEGER fileSize = {};
	if (!GetFileSizeEx(hFile, &fileSize) || fileSize.QuadPart <= 0)
	{
		const DWORD nSizeError = GetLastError();
		CloseHandle(hFile);
		HeapSafe_WriteUnavailableSection(writer, "temporary minidump read failed", nSizeError);
		return;
	}
	if (static_cast<uint64>(fileSize.QuadPart) > kMaximumDumpSize)
	{
		CloseHandle(hFile);
		HeapSafe_WriteUnavailableSection(writer, "minidump exceeded the embedding limit", ERROR_SUCCESS);
		return;
	}

	const size_t nRawSize = static_cast<size_t>(fileSize.QuadPart);
	unsigned char* const pRaw = static_cast<unsigned char*>(
		VirtualAlloc(nullptr, nRawSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
	if (!pRaw)
	{
		CloseHandle(hFile);
		HeapSafe_WriteUnavailableSection(writer, "memory allocation failed", GetLastError());
		return;
	}

	size_t nOffset = 0;
	while (nOffset < nRawSize)
	{
		const DWORD nRequested = static_cast<DWORD>(
			(nRawSize - nOffset) > 0x40000000u ? 0x40000000u : (nRawSize - nOffset));
		DWORD nBytesRead = 0;
		if (!ReadFile(hFile, pRaw + nOffset, nRequested, &nBytesRead, nullptr) || nBytesRead == 0)
		{
			const DWORD nReadError = GetLastError();
			CloseHandle(hFile);
			VirtualFree(pRaw, 0, MEM_RELEASE);
			HeapSafe_WriteUnavailableSection(writer, "temporary minidump read failed", nReadError);
			return;
		}
		nOffset += nBytesRead;
	}
	CloseHandle(hFile);

	const size_t nBound = ZSTD_compressBound(nRawSize);
	unsigned char* const pCompressed = static_cast<unsigned char*>(
		VirtualAlloc(nullptr, nBound ? nBound : 1, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
	if (!pCompressed)
	{
		VirtualFree(pRaw, 0, MEM_RELEASE);
		HeapSafe_WriteUnavailableSection(writer, "memory allocation failed", GetLastError());
		return;
	}

	const ZSTD_customMem customMem = { &ZstdVirtualAlloc, &ZstdVirtualFree, nullptr };
	ZSTD_CCtx* const pContext = ZSTD_createCCtx_advanced(customMem);
	if (!pContext)
	{
		VirtualFree(pCompressed, 0, MEM_RELEASE);
		VirtualFree(pRaw, 0, MEM_RELEASE);
		HeapSafe_WriteUnavailableSection(writer, "memory allocation failed", ERROR_NOT_ENOUGH_MEMORY);
		return;
	}

	size_t nCompressedSize = ZSTD_CCtx_setParameter(pContext, ZSTD_c_compressionLevel, kCompressionLevel);
	if (!ZSTD_isError(nCompressedSize))
		nCompressedSize = ZSTD_CCtx_setParameter(pContext, ZSTD_c_checksumFlag, 1);
	if (!ZSTD_isError(nCompressedSize))
	{
		nCompressedSize = ZSTD_compress2(pContext, pCompressed, nBound, pRaw, nRawSize);
	}
	ZSTD_freeCCtx(pContext);
	VirtualFree(pRaw, 0, MEM_RELEASE);
	if (ZSTD_isError(nCompressedSize))
	{
		VirtualFree(pCompressed, 0, MEM_RELEASE);
		HeapSafe_WriteUnavailableSection(writer, "Zstandard compression failed", ERROR_SUCCESS);
		return;
	}

	const size_t nFullGroups = nCompressedSize / 4;
	const size_t nRemainder = nCompressedSize % 4;
	const size_t nEncodedSize = nFullGroups * 5 + (nRemainder ? nRemainder + 1 : 0);

	writer.Line("%s\n", kSectionHeader);
	writer.Text("Status: available\n");
	writer.Text("Format: Windows MiniDumpNormal\n");
	writer.Line("Additional-Flags: %s\n", kAdditionalFlagsDescription);
	writer.Text("Compression: Zstandard\n");
	writer.Line("Compression-Level: %d\n", kCompressionLevel);
	writer.Text("Content-Checksum: enabled\n");
	writer.Text("Encoding: ASCII85\n");
	writer.Line("Line-Width: %d\n", static_cast<int>(kAscii85LineWidth));
	writer.Line("Raw-Size: %llu\n", static_cast<unsigned long long>(nRawSize));
	writer.Line("Compressed-Size: %llu\n", static_cast<unsigned long long>(nCompressedSize));
	writer.Line("Encoded-Size: %llu\n", static_cast<unsigned long long>(nEncodedSize));
	writer.Line("%s\n", kBeginMarker);
	HeapSafe_WriteAscii85(writer, pCompressed, nCompressedSize);
	writer.Text(kEndMarker);

	VirtualFree(pCompressed, 0, MEM_RELEASE);
}

} // namespace

//-----------------------------------------------------------------------------
// Purpose: writes a heap-safe crash report and minidump
//-----------------------------------------------------------------------------
bool CrashHandler_WriteHeapSafeReport(
	EXCEPTION_POINTERS* const pExceptionInfo,
	const char* const pszReportPath,
	const char* const pszDumpPath,
	const char* const pszDisplayVersion,
	const bool bDedicated,
	const DWORD nLastError)
{
	if (!pExceptionInfo || !pExceptionInfo->ExceptionRecord || !pExceptionInfo->ContextRecord
		|| !pszReportPath || pszReportPath[0] == '\0'
		|| !pszDumpPath || pszDumpPath[0] == '\0')
	{
		return false;
	}

	HeapSafeWriter writer;
	if (!writer.Open(pszReportPath))
		return false;

	HeapSafe_WriteTextReport(writer, pExceptionInfo, pszDisplayVersion, bDedicated, nLastError);
	HeapSafe_WriteMinidumpSection(writer, pExceptionInfo, pszDumpPath);
	writer.Close();
	return true;
}
