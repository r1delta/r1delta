//===========================================================================//
//
// Purpose: Addon state shared between the public addon API and the hooks
//          that feed it. Independent of the game.
//
//===========================================================================//
#ifndef ADDONMANAGER_H
#define ADDONMANAGER_H

#include "filesystem/addons.h"
#include "filesystem/addonlist_state.h"

#include <filesystem>

constexpr char ADDONS_DIR_NAME[] = "addons";
constexpr char ADDONS_LIST_FILE_NAME[] = "addonlist.txt";
constexpr char ADDONS_INFO_FILE_NAME[] = "addoninfo.txt";
constexpr char ADDONS_ARCHIVE_EXTENSION[] = ".vpk";

// Sets the directory of the 'MOD' search path, which holds 'addons' and
// 'addonlist.txt'.
void AddonManager_SetModDirectory(const std::filesystem::path& modDir);

// Names of the installed addons: directories with an 'addoninfo.txt' and no
// archive of the same name, then archives, each group sorted by name.
// When 'pvecUnreadable' is non-null, receives '.vpk' files that exist on disk
// but could not be opened/read (e.g. transiently locked).
void AddonManager_ScanInstalled(const std::filesystem::path& addonDir, std::vector<std::string>& vecInstalled,
	std::vector<std::string>* pvecUnreadable = nullptr);

// Brings 'addonlist.txt' in line with the installed addons and returns the
// list. False when no mod directory is set.
bool AddonManager_Reconcile(std::vector<AddonListEntry_t>& vecEntries);

// Sets the function Addons_Apply runs.
void AddonManager_SetApplyCallback(bool (*pfnApply)());

// Sets the function Addons_RequestScriptReload runs.
void AddonManager_SetScriptReloadCallback(void (*pfnReload)());

// Per-apply addon archive mount failure tracking (set by AddVPKFile when
// VPKMount_AddAddon fails, cleared/read by FileSystem_UpdateAddonSearchPaths).
void AddonManager_ClearMountFailures();
void AddonManager_NoteMountFailure();
bool AddonManager_HasMountFailures();
// Increments whenever the enabled addon set or its mounts may have changed.
// Filesystem overlays key their caches on it.
uint64 Addons_GetRevision();

// Collects the per-key override patches ('overrides/<target>') of the enabled
// addons for one normalized relative target path. Patches come in ascending
// priority (the last addon listed first, the first addon listed last) so a
// later Apply merge lets the higher priority addon win. False when no enabled
// addon patches the target or before the addon list is known.
bool Addons_GetOverrides(const char* pszTarget, std::vector<std::string>& vecPatches);

// Resolves full-file replacements and per-key 'overrides/' patches across the
// enabled addons in exact priority order (lowest -> highest). A higher-priority
// full replacement supersedes lower-priority patches and becomes the base in
// 'svAddonFullBase' (with bHasAddonFullBase = true). Returns true only when at
// least one override patch must be merged on top of the winning base.
bool Addons_CollectKvLayers(const char* pszTarget, std::string& svAddonFullBase,
	bool& bHasAddonFullBase, std::vector<std::string>& vecPatches);

#endif // ADDONMANAGER_H
