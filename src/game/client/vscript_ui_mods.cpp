//=============================================================================//
//
// Purpose: UI script natives of the mods (addons) menu: GetMods,
//          UpdateAddons and GetAddonsPath.
//
//=============================================================================//
#include "core/stdafx.h"
#include "filesystem/addonimage.h"
#include "filesystem/addons.h"
#include "vscript/vscript.h"

#include <filesystem>
#include <system_error>

// The menu compares an addon's 'image' with this material and shows a blank
// frame for it: the value for an addon without a usable 'addonimage.jpg'.
constexpr char MODS_NO_IMAGE[] = "common/l4d_spinner";

//-----------------------------------------------------------------------------
// Purpose: sets a string slot of the table on top of the stack
//-----------------------------------------------------------------------------
static void Mods_SetString(HSQUIRRELVM v, const char* const pszKey, const std::string& svValue)
{
	sq_pushstring(v, pszKey, -1);
	sq_pushstring(v, svValue.c_str(), static_cast<SQInteger>(svValue.size()));
	sq_newslot(v, -3, SQFalse);
}

//-----------------------------------------------------------------------------
// Purpose: lists the installed addons in 'addonlist.txt' order
// Output : array of tables {name, author, version, description, enabled,
//          image, localization}; the index is what UpdateAddons takes. 'image'
//          is the material of the addon's picture (filesystem/addonimage.h)
//-----------------------------------------------------------------------------
static SQInteger UIScript_GetMods(HSQUIRRELVM v)
{
	std::vector<AddonInfo_t> vecAddons;

	if (!Addons_GetList(vecAddons))
		return sq_throwerror(v, "The addons are unavailable until the engine has loaded its search paths");

	sq_newarray(v, 0);
	AddonImage_BeginList();

	for (const AddonInfo_t& addon : vecAddons)
	{
		sq_newtable(v);

		Mods_SetString(v, "name", addon.m_Name);
		Mods_SetString(v, "author", addon.m_Author);
		Mods_SetString(v, "version", addon.m_Version);
		Mods_SetString(v, "description", addon.m_Description);

		sq_pushstring(v, "enabled", -1);
		sq_pushbool(v, addon.m_bEnabled ? SQTrue : SQFalse);
		sq_newslot(v, -3, SQFalse);

		const std::string svImage = AddonImage_Prepare(addon);
		Mods_SetString(v, "image", svImage.empty() ? std::string(MODS_NO_IMAGE) : svImage);
		Mods_SetString(v, "localization", addon.m_Localization);

		sq_arrayappend(v, -2);
	}

	AddonImage_EndList();
	return 1;
}

//-----------------------------------------------------------------------------
// Purpose: sets the enabled flag of an addon and saves 'addonlist.txt'; the
//          running game keeps its selection until the script runs the
//          'update_addon_paths' command, as the mods menu does
// Input  : int index (position in the GetMods array), bool enabled
// Output : 1 when the list was changed or already had that state, else 0
//-----------------------------------------------------------------------------
static SQInteger UIScript_UpdateAddons(HSQUIRRELVM v)
{
	SQInteger nIndex = 0;
	SQBool bEnabled = SQFalse;

	if (SQ_FAILED(sq_getinteger(v, 2, &nIndex)))
		return sq_throwerror(v, "index must be an integer");

	if (SQ_FAILED(sq_getbool(v, 3, &bEnabled)))
		return sq_throwerror(v, "enabled must be a bool");

	if (nIndex < 0)
		return sq_throwerror(v, "index must not be negative");

	sq_pushinteger(v, Addons_SetEnabledByIndex(static_cast<size_t>(nIndex), bEnabled != SQFalse) ? 1 : 0);
	return 1;
}

//-----------------------------------------------------------------------------
// Purpose: returns the addons directory and opens it in Explorer
// Output : string
//-----------------------------------------------------------------------------
static SQInteger UIScript_GetAddonsPath(HSQUIRRELVM v)
{
	const std::string svAddonsDir = Addons_GetDirectory();

	if (svAddonsDir.empty())
		return sq_throwerror(v, "The addons directory is unknown until the engine has loaded its search paths");

	// Explorer shows an error dialog for a folder that does not exist.
	std::error_code error;
	const std::filesystem::path addonsPath(svAddonsDir);
	std::filesystem::create_directories(addonsPath, error);

	wchar_t wszCommandLine[MAX_PATH + 32];
	swprintf_s(wszCommandLine, L"explorer.exe \"%s\"", addonsPath.c_str());

	STARTUPINFOW startupInfo = {};
	startupInfo.cb = sizeof(startupInfo);
	PROCESS_INFORMATION processInfo = {};

	if (CreateProcessW(nullptr, wszCommandLine, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startupInfo, &processInfo))
	{
		CloseHandle(processInfo.hProcess);
		CloseHandle(processInfo.hThread);
	}
	else
	{
		Warning(eDLL_T::UI, "Failed to open '%s' in Explorer (error %lu).\n", svAddonsDir.c_str(), GetLastError());
	}

	sq_pushstring(v, svAddonsDir.c_str(), static_cast<SQInteger>(svAddonsDir.size()));
	return 1;
}

static void ScriptUIMods_RegisterUIFunctions(CSquirrelVM* const s)
{
	DEFINE_UI_SCRIPTFUNC_NAMED(s, GetMods, "Get installed mods", "array", "", ".", 1);
	DEFINE_UI_SCRIPTFUNC_NAMED(s, GetAddonsPath, "Get path to addons and open it in explorer", "string", "", "..", 2);
	DEFINE_UI_SCRIPTFUNC_NAMED(s, UpdateAddons, "Updates the selected addons", "int", "int index, bool enabled", ".ib", 3);
}

ON_DLL_LOAD_CLIENT("client.dll", VScriptUIModsPatches, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::UI, &ScriptUIMods_RegisterUIFunctions);
});
