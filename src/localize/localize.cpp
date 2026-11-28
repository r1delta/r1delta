//=============================================================================//
//
// Purpose: Localization: token lookup through the game's localize.dll, and
//          the R1Delta ('resource/delta_%language%.txt') and addon
//          ('addonlocalization' in addoninfo.txt) localization files.
//
// The engine adds its own files from CEngineVGui::Init (engine.dll
// 0x232DE0), before the game UI and its script VM are created. The SDK's
// files are added right after the engine's last unconditional file, so
// menus and UI scripts see R1Delta's tokens from the start. localize.dll
// remembers every added file and loads all of them again on a localization
// reload (language change).
//
//=============================================================================//
#include "core/stdafx.h"
#include "vpc/interfaces.h"
#include "filesystem/addons.h"
#include "localize/localize.h"

// The last file CEngineVGui::Init adds unconditionally; the SDK's files
// follow it.
static const char ENGINE_LAST_LOCALIZATION_FILE[] = "resource/r1_server_error_%language%.txt";

// R1Delta's own tokens.
static const char DELTA_LOCALIZATION_FILE[] = "resource/delta_%language%.txt";

// Search path the SDK's files are read from; it covers the mod directory
// and every enabled addon.
static const char LOCALIZATION_PATH_ID[] = "GAME";

static ILocalize* s_pLocalize = nullptr;

// Addon localization files, in the order they were added. Main thread only.
static std::vector<std::string> s_vecModFiles;

// Set once the engine's own files are in and the SDK's files followed.
static bool s_bEngineFilesAdded = false;

//-----------------------------------------------------------------------------
// Purpose: returns the localization system of localize.dll
//-----------------------------------------------------------------------------
ILocalize* Localize_GetInterface()
{
	if (s_pLocalize || !g_LocalizeDll.IsLoaded())
		return s_pLocalize;

	const CreateInterfaceFn pfnCreateInterface = g_LocalizeDll.GetExportedSymbol("CreateInterface").RCast<CreateInterfaceFn>();

	if (pfnCreateInterface)
		s_pLocalize = reinterpret_cast<ILocalize*>(pfnCreateInterface(LOCALIZE_INTERFACE_VERSION, nullptr));

	return s_pLocalize;
}

//-----------------------------------------------------------------------------
// Purpose: localized text of a token, or null
//-----------------------------------------------------------------------------
const wchar_t* Localize_Find(const char* const pszToken)
{
	ILocalize* const pLocalize = Localize_GetInterface();

	if (!pLocalize || !pszToken)
		return nullptr;

	return pLocalize->Find(pszToken);
}

//-----------------------------------------------------------------------------
// Purpose: localized text of a token in UTF-8
//-----------------------------------------------------------------------------
bool Localize_FindUTF8(const char* const pszToken, std::string& svOut)
{
	svOut.clear();

	const wchar_t* const pwszText = Localize_Find(pszToken);

	if (!pwszText)
		return false;

	const int nBytes = WideCharToMultiByte(CP_UTF8, 0, pwszText, -1, nullptr, 0, nullptr, nullptr);

	if (nBytes <= 1)
		return true; // Known token with an empty text.

	svOut.resize(static_cast<size_t>(nBytes));
	WideCharToMultiByte(CP_UTF8, 0, pwszText, -1, svOut.data(), nBytes, nullptr, nullptr);
	svOut.resize(static_cast<size_t>(nBytes) - 1); // Drop the terminator.

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: records a localization file; true when it was not known yet
//-----------------------------------------------------------------------------
static bool Localize_RecordModFile(const std::string& svFile)
{
	for (const std::string& svKnown : s_vecModFiles)
	{
		if (_stricmp(svKnown.c_str(), svFile.c_str()) == 0)
			return false;
	}

	s_vecModFiles.push_back(svFile);
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: records the localization files of the enabled addons
// Input  : *pLocalize - when not null, newly seen files are added to it
//-----------------------------------------------------------------------------
static void Localize_CollectAddonFiles(ILocalize* const pLocalize)
{
	std::vector<AddonInfo_t> vecAddons;

	if (!Addons_GetList(vecAddons))
		return;

	for (const AddonInfo_t& addon : vecAddons)
	{
		if (!addon.m_bEnabled || addon.m_Localization.empty())
			continue;

		if (Localize_RecordModFile(addon.m_Localization) && pLocalize)
			CLocalize::AddFile(pLocalize, addon.m_Localization.c_str(), LOCALIZATION_PATH_ID, false);
	}
}

//-----------------------------------------------------------------------------
// Purpose: adds a localization file to the set the SDK loads
//-----------------------------------------------------------------------------
void Localize_AddModFile(const char* const pszFile)
{
	if (!pszFile || !*pszFile)
		return;

	if (!Localize_RecordModFile(pszFile))
		return;

	if (s_bEngineFilesAdded)
		CLocalize::AddFile(s_pLocalize, pszFile, LOCALIZATION_PATH_ID, false);
}

//-----------------------------------------------------------------------------
// Purpose: after the engine added its last unconditional localization file,
//          adds the addon files and R1Delta's file
//-----------------------------------------------------------------------------
bool CLocalize::AddFile(ILocalize* thisptr, const char* pszFileName, const char* pszPathID, bool bIncludeFallbackSearchPaths)
{
	const bool bResult = CLocalize__AddFile(thisptr, pszFileName, pszPathID, bIncludeFallbackSearchPaths);

	if (!s_bEngineFilesAdded && pszFileName && _stricmp(pszFileName, ENGINE_LAST_LOCALIZATION_FILE) == 0)
	{
		s_bEngineFilesAdded = true;
		s_pLocalize = thisptr;

		// Files recorded before the engine's files were in.
		for (const std::string& svFile : s_vecModFiles)
			CLocalize__AddFile(thisptr, svFile.c_str(), LOCALIZATION_PATH_ID, false);

		Localize_CollectAddonFiles(thisptr);

		if (!CLocalize__AddFile(thisptr, DELTA_LOCALIZATION_FILE, LOCALIZATION_PATH_ID, false))
			Warning(eDLL_T::COMMON, "Failed to load localization file '%s'\n", DELTA_LOCALIZATION_FILE);
	}

	return bResult;
}

DECLARE_HOOK(Localize_AddFile, "localize.dll + 0x2320 : 44 88 4C 24 20 4C 89 44 24 18 48 89 54 24 10 48 89 4C 24 08", &CLocalize__AddFile,
	static_cast<decltype(CLocalize__AddFile)>(&CLocalize::AddFile));

//-----------------------------------------------------------------------------
// Purpose: a reload loads every file added so far again; addons enabled
//          since the last time are added first
//-----------------------------------------------------------------------------
DECLARE_HOOK(Localize_ReloadLocalizationFiles, "localize.dll + 0x2DF0 : 40 55 41 54 41 55 48 83 EC 50 45 33 ED 48 8B E9 45 8B E5",
	[](auto& hook, ILocalize* thisptr) -> void
{
	if (s_bEngineFilesAdded)
		Localize_CollectAddonFiles(thisptr);

	hook.Original(thisptr);
});


