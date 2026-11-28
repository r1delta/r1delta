//=============================================================================//
//
// Purpose: Loads the sound alias scripts that addons and loose mod files
//          ship as scripts/addon_sounds/*.txt, after the manifest's own
//          files.
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/addon_sound_scripts.h"
#include "filesystem/basefilesystem.h"

void AddonSoundScripts_Load(void(*const pfnLoadSoundScript)(const char* pszFile), const int* const pnAliasCount)
{
	if (!g_pFullFileSystem)
	{
		Warning(eDLL_T::AUDIO, "Addon sounds: not loaded; the filesystem is not initialized\n");
		return;
	}

	vector<string> vecFiles;
	FileSystem_FindFilesSorted(g_pFullFileSystem, ADDON_SOUND_SCRIPT_WILDCARD, "GAME", vecFiles);

	for (const string& svFile : vecFiles)
	{
		char szPath[MAX_PATH];
		snprintf(szPath, sizeof(szPath), "%s%s", ADDON_SOUND_SCRIPT_DIR, svFile.c_str());

		const int nBefore = *pnAliasCount;
		pfnLoadSoundScript(szPath);
		Msg(eDLL_T::AUDIO, "Addon sounds: '%s' added %d aliases\n", szPath, *pnAliasCount - nBefore);
	}
}
