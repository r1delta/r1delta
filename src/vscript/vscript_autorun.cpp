//=============================================================================//
//
// Purpose: Mod autorun scripts
//
// Every '.nut' file in 'scripts/vscripts/autorun/' whose name starts with
// 'sv_', 'cl_' or 'ui_' runs in the SERVER, CLIENT or UI VM after native
// initialization completes (including stock mapspawn helpers in level VMs),
// before entity initialization callbacks. Files come from the game filesystem,
// so base content, the mod directory and enabled addons all contribute.
//
//=============================================================================//
#include "core/stdafx.h"
#include "filesystem/basefilesystem.h"
#include "vscript/vscript.h"
#include "vscript/vscript_hooks.h"

static const SQChar* const s_AutorunPrefixes[static_cast<int>(SQCONTEXT::COUNT)] = { "sv_", "cl_", "ui_" };

//---------------------------------------------------------------------------------
// Purpose: lists the autorun scripts of a context, sorted and without
//          duplicates (case-insensitive)
//---------------------------------------------------------------------------------
static bool Script_FindAutorunScripts(const SQCONTEXT context, vector<string>& vecFiles)
{
	IFileSystem* const pFileSystem = g_pFullFileSystem;

	if (!pFileSystem)
	{
		Error(SQVM_GetNativeLogContext(context), 0, "Autorun scripts not run: the filesystem is not initialized\n");
		return false;
	}

	char szWildCard[MAX_PATH];
	snprintf(szWildCard, sizeof(szWildCard), GAME_SCRIPT_PATH GAME_SCRIPT_AUTORUN_DIR "/%s*.nut",
		s_AutorunPrefixes[static_cast<int>(context)]);

	FileSystem_FindFilesSorted(pFileSystem, szWildCard, "GAME", vecFiles);
	return true;
}

//---------------------------------------------------------------------------------
// Purpose: runs the autorun scripts of a VM's context in that VM
//---------------------------------------------------------------------------------
void Script_RunAutorunScripts(CSquirrelVM* const s)
{
	const SQCONTEXT context = s->GetContext();

	vector<string> vecFiles;
	if (!Script_FindAutorunScripts(context, vecFiles))
		return;

	// Native context initialization has already restored its error mode. Keep
	// addon failures nonfatal, with the normal error report and per-file warning.
	CScriptNonFatalErrorScope nonFatal;

	for (const string& svFile : vecFiles)
	{
		char szName[MAX_PATH];
		char szPath[MAX_PATH];

		snprintf(szName, sizeof(szName), GAME_SCRIPT_AUTORUN_DIR "/%s", svFile.c_str());
		snprintf(szPath, sizeof(szPath), GAME_SCRIPT_PATH "%s", szName);

		DevMsg(s->GetNativeContext(), "Running autorun script '%s'\n", szName);

		if (!s->RunFile(szPath, szName))
		{
			Warning(s->GetNativeContext(), "Autorun script '%s' failed\n", szName);
		}

		// A mod's autorun may hook a function defined by a later autorun file.
		// Resolve now so the next file already calls through the hook chain.
		ScriptHooks_OnFrame(s);
	}
}
