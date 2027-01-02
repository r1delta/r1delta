//===========================================================================//
//
// Purpose: Installed addons: what is installed, which are enabled, and
//          applying a changed selection to the running game.
//
// Layout, as in Titanfall: '<MOD>\addons\<name>\' holds an addon's loose
// files and its 'addoninfo.txt'; '<MOD>\addons\<name>.vpk' is an addon
// archive. '<MOD>\addonlist.txt' lists every installed addon with 1 (enabled)
// or 0, in load order: for a file present in several addons the one listed
// first wins. Loose files win over archives, and both win over the game's
// own content.
//
// Per-key KeyValues overrides: a patch at 'overrides/<path>' (for example
// 'overrides/playlists.txt', 'overrides/scripts/weapons/mp_weapon_car.txt' or
// 'overrides/scripts/players/mp/pilot_grunt.set', also inside a '.vpk'
// addon) has the same root block as the target file and changes only the keys
// it names. Enabled addons' patches merge into the resolved target file; when
// two addons patch the same key the one listed first wins. Playlists
// ('playlists.txt', including the 'tfoplaylists.txt' alias), weapon definition
// KeyValues ('scripts/weapons/*.txt/.ctx') and player class files
// ('scripts/players/**/*.set') are merged; other files are replaced whole.
//
//===========================================================================//
#ifndef ADDONS_H
#define ADDONS_H

#include "tier0/platform.h"
#include <string>
#include <utility>
#include <vector>

struct AddonInfo_t
{
	// Name in 'addonlist.txt': the directory name, or the file name of the
	// archive including '.vpk'.
	std::string m_Name;
	bool m_bEnabled = false;
	bool m_bIsArchive = false;

	// 'addontitle', 'addonauthor', 'addonversion', 'addondescription' and
	// 'addonlocalization' of 'addoninfo.txt' (UTF-8); empty when absent.
	std::string m_Title;
	std::string m_Author;
	std::string m_Version;
	std::string m_Description;
	std::string m_Localization;

	// Every key and value of 'addoninfo.txt', in file order.
	std::vector<std::pair<std::string, std::string>> m_KeyValues;
};

// The directory that holds the addons, without a trailing separator. Empty
// until the engine has loaded its search paths.
std::string Addons_GetDirectory();

// Brings 'addonlist.txt' in line with what is installed (new addons are added
// enabled, removed ones are dropped) and lists the addons in list order.
// False before the engine has loaded its search paths.
bool Addons_GetList(std::vector<AddonInfo_t>& vecAddons);

// Reads one file of an installed addon (from its directory, or from its
// archive for a name ending in '.vpk') into memory; 'pszFile' is a name in
// the addon's root. False when the addon or the file does not exist, is
// empty, or is larger than 'nMaxSize' bytes.
bool Addons_ReadFile(const char* pszAddon, const char* pszFile, size_t nMaxSize, std::vector<uint8>& vecData);

// Tells whether an installed addon has a file, without reading it. 'nSize'
// receives its size and 'nStamp' a value that changes when the file (or the
// archive that holds it) is replaced.
bool Addons_StatFile(const char* pszAddon, const char* pszFile, uint64& nSize, int64& nStamp);

// Enables or disables an installed addon and saves 'addonlist.txt'. The
// index is the position in the list returned by Addons_GetList. The running
// game keeps its current selection until Addons_Apply. False when there is
// no such addon or the list cannot be written.
bool Addons_SetEnabled(const char* pszName, bool bEnabled);
bool Addons_SetEnabledByIndex(size_t nIndex, bool bEnabled);

// Applies 'addonlist.txt' to the running game: search paths, addon archives
// and loose file overrides, the same as the 'update_addon_paths' command.
// Main thread only. False before the engine has loaded its search paths.
bool Addons_Apply();

// Queues a client UI, localization, playlist and HUD scheme reload after
// runtime addon changes. No-op on dedicated servers or before engine init.
void Addons_RequestScriptReload();

// For crash reports: the enabled addon directories and mounted addon
// archives. Never waits; false while the first index is still being built.
bool Addons_TryGetEnabledPaths(std::vector<std::string>& vecPaths);

#endif // ADDONS_H
