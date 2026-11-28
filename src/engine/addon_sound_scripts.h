// Loads the sound alias scripts that addons and loose mod files ship as scripts/addon_sounds/*.txt, after the manifest's own files.
#ifndef ENGINE_ADDON_SOUND_SCRIPTS_H
#define ENGINE_ADDON_SOUND_SCRIPTS_H

// Directory of the addon alias scripts on the GAME search paths. The manifest
// (scripts/game_sounds_manifest.txt) comes from the first search path that has
// it, so an addon cannot add a "precache_file" line; every file here is loaded
// instead, in case-insensitive name order.
constexpr char ADDON_SOUND_SCRIPT_DIR[] = "scripts/addon_sounds/";
constexpr char ADDON_SOUND_SCRIPT_WILDCARD[] = "scripts/addon_sounds/*.txt";

// Loads every addon alias script through pfnLoadSoundScript (the engine's
// S_LoadSoundScript). Called while the manifest loads, after its last file and
// before the name table is sorted, by the sound table hooks of
// engine/r2look_sound.cpp (so not with R2PORT_SOUND=0, which leaves the stock
// tables unhooked). The aliases count toward the sound script CRC, so client
// and server need the same addons.
void AddonSoundScripts_Load(void(*pfnLoadSoundScript)(const char* pszFile), const int* pnAliasCount);

#endif // ENGINE_ADDON_SOUND_SCRIPTS_H
