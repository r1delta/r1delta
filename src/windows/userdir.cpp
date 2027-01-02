//=============================================================================//
//
// Purpose: The per-user data directory (Saved Games) and the client's
//          redirect of the Documents folder to it.
//
// -----------------------------------------------------------------------------
// engine.dll and client.dll ask 'SHGetFolderPathA(NULL, CSIDL_PERSONAL, NULL,
// 0, buf)' for settings, video config, profile config and screenshots, then
// append '/TitanfallOnline' (engine.dll .rdata 0x53F340 / 0x57C918,
// client.dll .rdata 0x9C3168). On the client, CSIDL_PERSONAL is answered with
// Saved Games (or -r1delta_userdir) and those three literals are patched in
// place to '/Respawn/R1Delta' so every client file lands under
// <userdir>\Respawn\R1Delta; the dedicated server is not redirected.
//=============================================================================//
#include "core/stdafx.h"
#include "windows/userdir.h"

#include <shlobj.h>

static const wchar_t USERDIR_PARM_W[] = L"-r1delta_userdir";

typedef HRESULT(WINAPI* ISHGetFolderPathA)(
	_Reserved_ HWND hwnd,
	_In_ int csidl,
	_In_opt_ HANDLE hToken,
	_In_ DWORD dwFlags,
	_Out_writes_(MAX_PATH) LPSTR pszPath);

static ISHGetFolderPathA VSHGetFolderPathA = nullptr;

static std::filesystem::path s_UserDir;

// The user directory in the ANSI code page, the form SHGetFolderPathA hands
// out; empty when it cannot be represented there.
static char s_szUserDirA[MAX_PATH];

static bool s_bRedirectInstalled = false;

//-----------------------------------------------------------------------------
// Purpose: the directory given with '-r1delta_userdir', empty if absent
//-----------------------------------------------------------------------------
static std::filesystem::path UserDir_GetOverride()
{
	int nArgs = 0;
	LPWSTR* const ppwszArgs = CommandLineToArgvW(GetCommandLineW(), &nArgs);

	if (!ppwszArgs)
		return {};

	std::filesystem::path override;

	for (int i = 0; i < nArgs; i++)
	{
		if (_wcsicmp(ppwszArgs[i], USERDIR_PARM_W) != 0)
			continue;

		if (i + 1 >= nArgs || !ppwszArgs[i + 1][0] || ppwszArgs[i + 1][0] == L'-' || ppwszArgs[i + 1][0] == L'+')
		{
			LocalFree(ppwszArgs);
			Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "%ls needs a directory\n", USERDIR_PARM_W);
		}

		override = ppwszArgs[i + 1];
		break;
	}

	LocalFree(ppwszArgs);
	return override;
}

//-----------------------------------------------------------------------------
// Purpose: the user's Saved Games folder, empty if the shell cannot resolve it
//-----------------------------------------------------------------------------
static std::filesystem::path UserDir_GetSavedGames()
{
	PWSTR pwszSavedGames = nullptr;
	const HRESULT hr = SHGetKnownFolderPath(FOLDERID_SavedGames, KF_FLAG_DEFAULT, nullptr, &pwszSavedGames);

	std::filesystem::path savedGames;

	if (SUCCEEDED(hr))
		savedGames = pwszSavedGames;
	else
		Warning(eDLL_T::COMMON, "R1Delta: the Saved Games folder cannot be resolved (HRESULT %08lx)\n", static_cast<unsigned long>(hr));

	CoTaskMemFree(pwszSavedGames);
	return savedGames;
}

//-----------------------------------------------------------------------------
// Purpose: converts the user directory for SHGetFolderPathA callers
// Output : false when the path has characters the ANSI code page lacks or
//          does not fit MAX_PATH
//-----------------------------------------------------------------------------
static bool UserDir_ToAnsi(const std::filesystem::path& path, char (&szOut)[MAX_PATH])
{
	BOOL bUsedDefault = FALSE;
	const int nLen = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, path.c_str(), -1, szOut, MAX_PATH, nullptr, &bUsedDefault);

	if (nLen <= 0 || bUsedDefault)
	{
		szOut[0] = '\0';
		return false;
	}

	return true;
}


void UserDir_Init(const bool bDedicated)
{
	const std::filesystem::path override = UserDir_GetOverride();

	if (!override.empty())
	{
		std::error_code error;
		s_UserDir = std::filesystem::absolute(override, error);

		if (error || (std::filesystem::create_directories(s_UserDir, error), error))
		{
			Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "%ls \"%ls\": the directory cannot be created (%s)\n",
				USERDIR_PARM_W, override.c_str(), error.message().c_str());
		}

		Msg(eDLL_T::COMMON, "User directory (%ls): %ls\n", USERDIR_PARM_W, s_UserDir.c_str());
	}
	else
	{
		s_UserDir = UserDir_GetSavedGames();
	}

	// The dedicated server keeps the engine's own directories unless isolated
	// via -r1delta_userdir.
	if ((bDedicated && override.empty()) || s_UserDir.empty())
		return;

	if (!UserDir_ToAnsi(s_UserDir, s_szUserDirA))
	{
		Warning(eDLL_T::COMMON, "R1Delta: the user directory \"%ls\" has characters the ANSI code page cannot hold or is too long; "
			"the engine keeps its settings and screenshots under Documents\n", s_UserDir.c_str());
		return;
	}

	std::error_code dirError;
	const std::filesystem::path profileRoot = s_UserDir / "Respawn" / "R1Delta";
	std::filesystem::create_directories(profileRoot, dirError);

	if (dirError)
	{
		Warning(eDLL_T::COMMON, "R1Delta: could not create \"%ls\" (%s)\n",
			profileRoot.c_str(), dirError.message().c_str());
	}

	s_bRedirectInstalled = true;
	HookSys::ProcessModule("shell32.dll");
}

// Unify TFO engine and client user-data paths under <userdir>/Respawn/R1Delta
// (exact same byte lengths as the stock /TitanfallOnline string literals).
ON_DLL_LOAD("engine.dll", UserDirEnginePaths, [](CModule& module)
{
	if (!s_bRedirectInstalled)
		return;

	static constexpr char kScreenshotsPath[] = "%s/Respawn/R1Delta/Screenshots";
	static constexpr char kProfileSubdir[] = "/Respawn/R1Delta";
	static_assert(sizeof(kScreenshotsPath) == 31);
	static_assert(sizeof(kProfileSubdir) == 17);

	Module_CheckedRVA(module, 0x53F340,
		"25 73 2F 54 69 74 61 6E 66 61 6C 6C 4F 6E 6C 69 6E 65 2F 53 63 72 65 65 6E 73 68 6F 74 73 00")
		.PatchString(kScreenshotsPath);

	Module_CheckedRVA(module, 0x57C918,
		"2F 54 69 74 61 6E 66 61 6C 6C 4F 6E 6C 69 6E 65 00")
		.PatchString(kProfileSubdir);
});

ON_DLL_LOAD_CLIENT("client.dll", UserDirClientPaths, [](CModule& module)
{
	if (!s_bRedirectInstalled)
		return;

	static constexpr char kProfileSubdir[] = "/Respawn/R1Delta";
	static_assert(sizeof(kProfileSubdir) == 17);

	Module_CheckedRVA(module, 0x9C3168,
		"2F 54 69 74 61 6E 66 61 6C 6C 4F 6E 6C 69 6E 65 00")
		.PatchString(kProfileSubdir);
});

// Answer the Documents-folder request with the isolated user directory.
DECLARE_HOOK(UserDir_Documents, "shell32.dll ! SHGetFolderPathA", &VSHGetFolderPathA,
	[](HWND hwnd, int csidl, HANDLE hToken, DWORD dwFlags, LPSTR pszPath) -> HRESULT
{
	// The low byte is the folder; the high byte holds CSIDL_FLAG_* bits.
	if ((csidl & ~CSIDL_FLAG_MASK) != CSIDL_PERSONAL)
		return VSHGetFolderPathA(hwnd, csidl, hToken, dwFlags, pszPath);

	strcpy_s(pszPath, MAX_PATH, s_szUserDirA);
	return S_OK;
}, [] { return s_bRedirectInstalled; });

static bool UserDir_IsAppContainer()
{
	HANDLE hToken = nullptr;
	if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken))
		return false;

	DWORD dwIsAppContainer = 0;
	DWORD dwReturned = 0;
	const BOOL bOk = GetTokenInformation(hToken, TokenIsAppContainer,
		&dwIsAppContainer, sizeof(dwIsAppContainer), &dwReturned);
	CloseHandle(hToken);
	return bOk && dwIsAppContainer != 0;
}

// In an AppContainer, HKCU\Software\Valve\Source\<game>\Settings is denied,
// causing CRegistry::Init (engine.dll+0x1C56A0) to fail and abort client video
// mode initialization ("Failed to set video mode - resetting to defaults.").
// Every caller checks m_bValid (engine.dll+0x6BFE70) before touching hKey, so
// letting Init report success while m_bValid stays false allows the sandboxed
// client to boot without granting write access to HKCU\Software\Valve.
static char (*VEngine_CRegistry_Init)(void* pThis, const char* pszPlatformName) = nullptr;

DECLARE_HOOK(UserDir_AppContainerRegistryInit, "engine.dll + 0x1C56A0", &VEngine_CRegistry_Init,
	[](void* pThis, const char* pszPlatformName) -> char
{
	const char bOk = VEngine_CRegistry_Init(pThis, pszPlatformName);
	if (!bOk && UserDir_IsAppContainer())
		return 1;
	return bOk;
}, [] { return UserDir_IsAppContainer(); });

const std::filesystem::path& UserDir_GetRoot()
{
	return s_UserDir;
}

ON_DLL_UNLOAD("shell32.dll", UserDirCleanup, [](CModule&)
{
	s_bRedirectInstalled = false;
});
