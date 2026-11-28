//===========================================================================//
//
// Purpose: The current thread's call stack as text, one "module+0xRVA" line
//          per frame. Uses the unwind tables only (no symbol handler), so it
//          is cheap enough to call on every disconnect or level load.
//
//===========================================================================//
#include "tier0/callstack_text.h"

// Deep enough to reach from an engine transition back to the frame loop.
static constexpr DWORD CALLSTACK_MAX_FRAMES = 24;

static constexpr DWORD CALLSTACK_MODULE_FLAGS =
	GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;

//-----------------------------------------------------------------------------
// Purpose: "module+0xRVA" for a code address, "0x<address>" outside modules
//-----------------------------------------------------------------------------
static string CallStack_FormatAddress(const void* const pAddress)
{
	HMODULE hModule = nullptr;
	char szPath[MAX_PATH];
	char szLine[MAX_PATH + 32];

	if (!GetModuleHandleExA(CALLSTACK_MODULE_FLAGS, static_cast<LPCSTR>(pAddress), &hModule)
		|| GetModuleFileNameA(hModule, szPath, sizeof(szPath)) == 0)
	{
		snprintf(szLine, sizeof(szLine), "0x%p", pAddress);
		return szLine;
	}

	const char* const pszSlash = strrchr(szPath, '\\');
	const char* const pszModule = pszSlash ? pszSlash + 1 : szPath;
	const uintptr_t nOffset = reinterpret_cast<uintptr_t>(pAddress) - reinterpret_cast<uintptr_t>(hModule);

	snprintf(szLine, sizeof(szLine), "%s+0x%llX", pszModule, static_cast<unsigned long long>(nOffset));
	return szLine;
}

string CallStack_Text(const unsigned int nSkipFrames)
{
	void* frames[CALLSTACK_MAX_FRAMES];
	// One more skipped frame leaves out this function.
	const USHORT nFrames = RtlCaptureStackBackTrace(nSkipFrames + 1, CALLSTACK_MAX_FRAMES, frames, nullptr);

	string svText;
	for (USHORT i = 0; i < nFrames; i++)
	{
		char szIndex[16];
		snprintf(szIndex, sizeof(szIndex), "  #%-2u ", static_cast<unsigned int>(i));
		svText += szIndex;
		svText += CallStack_FormatAddress(frames[i]);
		svText += '\n';
	}

	return svText;
}
