#ifndef DLL_LOAD_DIAGNOSTICS_H
#define DLL_LOAD_DIAGNOSTICS_H

//=============================================================================//
//
// Purpose: Explains why one of the DLLs the launcher maps could not be loaded.
//
// -----------------------------------------------------------------------------
// LoadLibrary reports ERROR_MOD_NOT_FOUND (126) both when the DLL itself is
// absent and when one of its imports is absent. 'launcher.dll' imports the
// other game modules ('tier0.dll', 'vstdlib.dll', ...) from the game's module
// directory, so an install that lost one of them fails with 126 although the
// launcher module is present. The walk over the static import tables names
// the file that is really missing, so the message does not send every user to
// reinstall the Visual C++ runtime. Ported from the original R1Delta
// (shared/dll_load_diagnostics.h, commits 1545fb7 and e7b4800); covered by
// tests/launcher/dll_load_diagnostics_tests.cpp.
//
// The standalone test shares the Source platform types without linking the
// hooking runtime.
//=============================================================================//
#include "tier0/platform.h"

#include <Windows.h>

#include <string>
#include <vector>

// ERROR_MOD_NOT_FOUND, ERROR_BAD_EXE_FORMAT, ERROR_ACCESS_DISABLED_BY_POLICY
// and ERROR_SYSTEM_INTEGRITY_POLICY_VIOLATION as plain numbers: the last two
// are missing from older SDK headers.
constexpr DWORD DLLLOAD_ERROR_MOD_NOT_FOUND = 126;
constexpr DWORD DLLLOAD_ERROR_BAD_EXE_FORMAT = 193;
constexpr DWORD DLLLOAD_ERROR_ACCESS_DISABLED_BY_POLICY = 1260;
constexpr DWORD DLLLOAD_ERROR_INTEGRITY_POLICY_VIOLATION = 4551;

enum class DllLoadImportKind_t
{
	GameFile,  // not part of Windows or a redistributable: a file R1Delta ships
	VcRuntime, // Visual C++ / Universal CRT, from the Microsoft redistributable
};

struct DllLoadDiagnosis_t
{
	DWORD m_nErrorCode = 0;
	std::wstring m_svLibName;       // "launcher.dll"
	std::wstring m_svLocation;      // full path LoadLibrary was given
	std::wstring m_svSystemMessage; // FormatMessage text of m_nErrorCode
	bool m_bLibraryExists = false;

	// The directory the file belongs in and whether it exists. The module
	// directory of the game's own files is named by 'R1DELTA_TFO_BIN' or
	// '<root>\r1delta\bin_tfo'.
	std::wstring m_svExpectedDir;
	bool m_bExpectedDirExists = false;
	bool m_bExpectedDirFromEnvironment = false;

	// The first static import of m_svLocation that cannot be found, and the
	// "a -> b" chain of importers that led to it. Empty when the walk found none.
	std::wstring m_svMissingImport;
	std::wstring m_svImportChain;

	// Context of the failure.
	std::wstring m_svExePath;
	std::wstring m_svWorkingDir;
	std::vector<std::wstring> m_SearchDirs; // directories the loader looks in after the module's own
};

// True for the codes Windows returns when Smart App Control, WDAC, AppLocker
// or a group policy refuses to load a file.
bool DllLoad_IsApplicationControlBlock(const DWORD nErrorCode);

// Sorts an imported DLL name into the advice that fits it.
DllLoadImportKind_t DllLoad_ClassifyImport(const std::wstring& svName);

// Reads the DLL names of the static import directory of a 64-bit PE image.
// False when the file cannot be read or is not a well-formed 64-bit image.
bool DllLoad_ReadImportNames(const std::wstring& svPath, std::vector<std::wstring>& names);

// The directories the loader searches for the imports of a DLL loaded with
// LOAD_WITH_ALTERED_SEARCH_PATH after the DLL's own: application, system and
// Windows directory, current directory, then PATH.
std::vector<std::wstring> DllLoad_GetSearchDirs();

// Builds the diagnosis of a failed LoadLibrary of 'svLocation' with the
// 'nErrorCode' that GetLastError returned. 'svExpectedDir' is where the file
// and its game-file imports are installed.
DllLoadDiagnosis_t DllLoad_Diagnose(const DWORD nErrorCode, const std::wstring& svLocation,
	const std::wstring& svExpectedDir, const bool bExpectedDirFromEnvironment);

// Turns a diagnosis into the text shown to the player.
std::wstring DllLoad_FormatMessage(const DllLoadDiagnosis_t& diagnosis);

// FormatMessage text of a Win32 error code, trimmed.
std::wstring DllLoad_FormatSystemMessage(const DWORD nErrorCode);

#endif // DLL_LOAD_DIAGNOSTICS_H
