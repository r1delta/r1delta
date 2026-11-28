//=============================================================================//
//
// Purpose: Script natives shared by multiple VM contexts.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/convar.h"
#include "tier1/cvar.h"
#include "localize/localize.h"
#include "vscript/vscript.h"
#include "game/shared/vscript_shared.h"
#include "game/shared/persistentdata.h"
#include "game/shared/script_sync_parity.h"


constexpr char CVAR_UNAVAILABLE_ERROR[] = "The native convar registry is unavailable";


//-----------------------------------------------------------------------------
// Purpose: tells whether a convar exists, without creating it
// Input  : string name
// Output : bool
//-----------------------------------------------------------------------------
static SQInteger Script_ConVarExists(HSQUIRRELVM v)
{
	const SQChar* pszName = nullptr;

	if (SQ_FAILED(sq_getstring(v, 2, &pszName)))
		return sq_throwerror(v, "ConVarExists requires a string name");

	if (!g_pCVar || !ConVar_IsRegistered())
		return sq_throwerror(v, CVAR_UNAVAILABLE_ERROR);

	sq_pushbool(v, g_pCVar->FindVar(pszName) != nullptr ? SQTrue : SQFalse);
	return 1;
}

//-----------------------------------------------------------------------------
// Purpose: localized text of a token in UTF-8, or an empty string when the
//          token is unknown or there is no localization system
//-----------------------------------------------------------------------------
static SQInteger Script_Localize(HSQUIRRELVM v)
{
	const SQChar* pszToken = nullptr;

	if (SQ_FAILED(sq_getstring(v, 2, &pszToken)))
		return sq_throwerror(v, "locKey must be a string");

	std::string svText;
	Localize_FindUTF8(pszToken, svText);

	sq_pushstring(v, svText.c_str(), static_cast<SQInteger>(svText.size()));
	return 1;
}

//-----------------------------------------------------------------------------
// Purpose: GetPersistentString( key, defaultValue ) in CLIENT and UI
//-----------------------------------------------------------------------------
static SQInteger Script_GetPersistentString(HSQUIRRELVM v)
{
	const SQChar* pszKey = nullptr;
	const SQChar* pszDefault = nullptr;

	if (SQ_FAILED(sq_getstring(v, 2, &pszKey)))
		return sq_throwerror(v, "Parameter 1 must be a string");

	if (SQ_FAILED(sq_getstring(v, 3, &pszDefault)))
		return sq_throwerror(v, "Parameter 2 must be a string");

	if (!PData_IsValidUserInfo(pszKey) || !PData_IsValidUserInfo(pszDefault))
		return sq_throwerror(v, "Invalid user info key or default value.");

	string svName;
	const ConVar* const pVar = PDef_ValidateKeyIndices(pszKey) && PData_MakeConVarName(pszKey, svName)
		? g_pCVar->FindVar(svName.c_str())
		: nullptr;

	sq_pushstring(v, pVar ? pVar->GetString() : pszDefault, -1);
	return 1;
}

//-----------------------------------------------------------------------------
// Purpose: the 2015 client has these natives and this client.dll dropped
//          them; R1Delta has no datacenters, so there is none and no ping
//-----------------------------------------------------------------------------
static SQInteger Script_GetDatacenterName(HSQUIRRELVM v)
{
	sq_pushstring_lit(v, "");
	return 1;
}

static SQInteger Script_GetDatacenterPing(HSQUIRRELVM v)
{
	sq_pushinteger(v, 0);
	return 1;
}

static ScriptSyncText_t ScriptSync_ReadText(HSQUIRRELVM v)
{
	ScriptSyncText_t text = {};

	for (int nCategory = 0; nCategory < SCRIPTSYNC_CATEGORY_COUNT; ++nCategory)
		sq_getstring(v, 2 + nCategory, &text[nCategory]);

	return text;
}

//-----------------------------------------------------------------------------
// Purpose: publish the ordered script registration lists of each game VM
//-----------------------------------------------------------------------------
static SQInteger ServerScript_ScriptSyncPublish(HSQUIRRELVM v)
{
	ScriptSyncParity_PublishServer(ScriptSync_ReadText(v));
	return 0;
}

static SQInteger ClientScript_ScriptSyncPublish(HSQUIRRELVM v)
{
	ScriptSyncParity_PublishClient(ScriptSync_ReadText(v));
	return 0;
}

void PData_RegisterClientNatives(CSquirrelVM* const s)
{
	DEFINE_SCRIPTFUNC_NAMED(s, GetPersistentString, "Get a persistent data value", "string", "string key, string defaultValue", ".ss", 3);
}

void ScriptSyncParity_RegisterServerNatives(CSquirrelVM* const s)
{
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, ScriptSyncPublish,
		"R1Delta: publish this VM's newline-separated registration-order lists for the client parity check",
		"void", "string remoteFunctions, string serverVars, string entityVars, string registeredStrings", ".ssss", 5);
}

void ScriptSyncParity_RegisterClientNatives(CSquirrelVM* const s)
{
	DEFINE_CLIENT_SCRIPTFUNC_NAMED(s, ScriptSyncPublish,
		"R1Delta: publish this VM's newline-separated registration-order lists for the server parity check",
		"void", "string remoteFunctions, string serverVars, string entityVars, string registeredStrings", ".ssss", 5);
}


//-----------------------------------------------------------------------------
// Purpose: retain the native reader while addons wrap the public function.
//          Copy its closure, not a script forwarder that an override can recurse
//          into; the native parameter checks and return types stay unchanged.
//-----------------------------------------------------------------------------
static void ScriptShared_RegisterPlayerSettings(CSquirrelVM* const s)
{
	HSQUIRRELVM const v = s->GetVM();
	const SQInteger nTop = sq_gettop(v);
	sq_pushroottable(v);
	sq_pushstring_lit(v, "OldPlayerSettingsFieldForClassName");
	sq_pushstring_lit(v, "GetPlayerSettingsFieldForClassName");
	const bool bNative = SQ_SUCCEEDED(sq_get_noerr(v, -3))
		&& sq_gettype(v, -1) == OT_NATIVECLOSURE;
	const bool bRegistered = bNative && SQ_SUCCEEDED(sq_newslot(v, -3, SQFalse));
	sq_settop(v, nTop);
	if (!bRegistered)
		Error(s->GetNativeContext(), SDK_FATAL_EXIT_CODE, "The native player-settings script reader is unavailable\n");
}

static void ScriptShared_RegisterFunctions(CSquirrelVM* const s)
{
	DEFINE_SCRIPTFUNC_NAMED(s, ConVarExists, "Returns whether a native convar exists without creating it.", "bool", "string name", ".s", 2);
	DEFINE_SCRIPTFUNC_NAMED(s, Localize, "Localize string", "string", "string locKey", ".s", 2);

	if (s->GetContext() != SQCONTEXT::UI)
		ScriptShared_RegisterPlayerSettings(s);
}

static void ScriptShared_RegisterClientFunctions(CSquirrelVM* const s)
{
	DEFINE_SCRIPTFUNC_NAMED(s, GetDatacenterName, "Returns the name of the current datacenter", "string", "", ".", 1);
	DEFINE_SCRIPTFUNC_NAMED(s, GetDatacenterPing, "Returns the ping of the current datacenter", "int", "", ".", 1);
}

ON_DLL_LOAD("launcher.dll", VScriptShared, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::SERVER, &ScriptShared_RegisterFunctions);
	Script_AddRegisterCallback(SQCONTEXT::CLIENT, &ScriptShared_RegisterFunctions);
	Script_AddRegisterCallback(SQCONTEXT::UI, &ScriptShared_RegisterFunctions);
});

ON_DLL_LOAD_CLIENT("client.dll", VScriptSharedClient, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::CLIENT, &ScriptShared_RegisterClientFunctions);
	Script_AddRegisterCallback(SQCONTEXT::UI, &ScriptShared_RegisterClientFunctions);
});
