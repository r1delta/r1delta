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
void AddonManager_ScanInstalled(const std::filesystem::path& addonDir, std::vector<std::string>& vecInstalled);

// Brings 'addonlist.txt' in line with the installed addons and returns the
// list. False when no mod directory is set.
bool AddonManager_Reconcile(std::vector<AddonListEntry_t>& vecEntries);

// Sets the function Addons_Apply runs.
void AddonManager_SetApplyCallback(void (*pfnApply)());

#endif // ADDONMANAGER_H
