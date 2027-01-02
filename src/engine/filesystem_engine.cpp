//===========================================================================//
//
// Purpose: Keeps the SDK's addon state in step with the engine's addon
//          search path update.
//
//===========================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/cmd.h"
#include "engine/filesystem_engine.h"
#include "filesystem/basefilesystem.h"
#include "filesystem/addonmanager.h"
#include "filesystem/filecache.h"
#include "filesystem/vpkmount.h"
#include "filesystem/negative_path_cache.h"

// Buffer size the engine uses for the 'MOD' path in the update.
constexpr int FILESYSTEM_MOD_PATH_SIZE = 260;

//-----------------------------------------------------------------------------
// Purpose: gets the first 'MOD' search path, without its trailing separator
//-----------------------------------------------------------------------------
static bool FileSystem_GetModPath(CBaseFileSystem* const pFileSystem, std::filesystem::path& modDir)
{
	char szPath[FILESYSTEM_MOD_PATH_SIZE];
	szPath[0] = '\0';
	pFileSystem->GetSearchPath("MOD", false, szPath, sizeof(szPath));

	string svPath(szPath);
	const size_t nSeparator = svPath.find(';');
	if (nSeparator != string::npos)
		svPath.resize(nSeparator);

	while (!svPath.empty() && (svPath.back() == '\\' || svPath.back() == '/'))
		svPath.pop_back();

	if (svPath.empty())
		return false;

	modDir = std::filesystem::path(svPath);
	return true;
}

// Called after every addon search path update, on the main thread.
static vector<void (*)(void)> s_vecAddonsChangedCallbacks;

//-----------------------------------------------------------------------------
// Purpose: registers a function to run after each addon search path update
//-----------------------------------------------------------------------------
void FileSystem_AddAddonsChangedCallback(void (*const pfnCallback)(void))
{
	s_vecAddonsChangedCallbacks.push_back(pfnCallback);
}

//-----------------------------------------------------------------------------
// Purpose: brackets the engine's update while reconciliation publishes the
//          selected loose files before the native asset reloads
//-----------------------------------------------------------------------------
static bool FileSystem_UpdateAddonSearchPaths(CBaseFileSystem* pFileSystem)
{
	// Directories may have appeared since they were probed; the engine's
	// update itself opens files below the new addon search paths.
	FileSystem_InvalidateNegativePathCache();

	std::filesystem::path modDir;
	if (!FileSystem_GetModPath(pFileSystem, modDir))
	{
		Warning(eDLL_T::FS, "The filesystem has no 'MOD' search path; addons are not loaded.\n");
		v_FileSystem_UpdateAddonSearchPaths(pFileSystem);
		return false;
	}

	AddonManager_SetModDirectory(modDir);

	CModFileCache& cache = ModFileCache();
	cache.BeginAddonSearchPathUpdate();

	// The engine removes only what its own list of archives holds, which is
	// empty in this build; the SDK's mounts are dropped here and the engine
	// announces the enabled ones again through AddVPKFile.
	VPKMount_RemoveAllAddons();
	AddonManager_ClearMountFailures();

	v_FileSystem_UpdateAddonSearchPaths(pFileSystem);

	const bool bAllMounted = !AddonManager_HasMountFailures();

	cache.EndAddonSearchPathUpdate();
	FileSystem_InvalidateNegativePathCache();

	for (void (*const pfnCallback)(void) : s_vecAddonsChangedCallbacks)
	{
		pfnCallback();
	}

	return bAllMounted;
}

static void FileSystem_UpdateAddonSearchPathsHook(CBaseFileSystem* pFileSystem)
{
	(void)FileSystem_UpdateAddonSearchPaths(pFileSystem);
}

//-----------------------------------------------------------------------------
// Purpose: the SDK's reconciliation replaces the engine's, so the list
//          'Addons_GetList' reports is the one the engine loads: directories
//          need an 'addoninfo.txt', archives must be VPK directory files
//-----------------------------------------------------------------------------
DECLARE_HOOK(ReconcileAddonListFile, "engine.dll + 0x177F30 : 48 89 54 24 10 48 89 4C 24 08 55 53 56 57 41 54 41 55 41 56 41 57",
	[](auto&, CBaseFileSystem* /*pFileSystem*/, const char* pszModPath) -> void
{
	vector<AddonListEntry_t> vecEntries;
	AddonManager_Reconcile(vecEntries);
	ModFileCache().PublishAddonRoot(std::filesystem::path(pszModPath) / ADDONS_DIR_NAME);
});

//-----------------------------------------------------------------------------
// Purpose: Addons_Apply runs the update on the game's filesystem
//-----------------------------------------------------------------------------
static bool FileSystem_ApplyAddons()
{
	if (!g_pFullFileSystem)
	{
		Warning(eDLL_T::FS, "Addons cannot be applied before the filesystem is initialized.\n");
		return false;
	}

	// Init publishes this native CFileSystem_Stdio through its IFileSystem base.
	return FileSystem_UpdateAddonSearchPaths(static_cast<CBaseFileSystem*>(g_pFullFileSystem));
}

//-----------------------------------------------------------------------------
// Purpose: queues client UI, localization, playlist and HUD scheme reloads
//          after runtime addon changes
//-----------------------------------------------------------------------------
static void FileSystem_ReloadAddonScripts()
{
	if (IsDedicated())
		return;

	Cbuf_AddDeferredText(ECommandTarget_t::CBUF_FIRST_PLAYER, "uiscript_reset\n");
	Cbuf_AddDeferredText(ECommandTarget_t::CBUF_FIRST_PLAYER, "reload_localization\n");
	Cbuf_AddDeferredText(ECommandTarget_t::CBUF_FIRST_PLAYER, "loadPlaylists\n");
	Cbuf_AddDeferredText(ECommandTarget_t::CBUF_FIRST_PLAYER, "hud_reloadscheme\n");
}

ON_DLL_LOAD("engine.dll", FileSystemAddonsSetup, [](CModule&)
{
	AddonManager_SetApplyCallback(&FileSystem_ApplyAddons);
	if (!IsDedicated())
		AddonManager_SetScriptReloadCallback(&FileSystem_ReloadAddonScripts);
});

DECLARE_HOOK(FileSystem_UpdateAddons, "engine.dll + 0x178AD0 : 48 89 4C 24 08 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 00 F2 FF FF", &v_FileSystem_UpdateAddonSearchPaths, FileSystem_UpdateAddonSearchPathsHook);
