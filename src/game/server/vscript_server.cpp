//=============================================================================//
//
// Purpose: Expose native server code to the VScript API
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/convar.h"
#include "tier1/cvar.h"
#include "filesystem/addons.h"
#include "vscript/vscript.h"
#include "game/server/chat.h"
#include "game/server/usermessages.h"
#include "game/server/recipientfilter.h"
#include "game/server/vscript_server_util.h"
#include "game/shared/ffa_targeting.h"
#include "engine/server/sv_client.h"
#include "inetchannelinfo.h"

//-----------------------------------------------------------------------------
// Purpose: sends a chat line to players
// Input  : recipients (entity, array of entities, or true for all),
//          fromPlayerIndex, text, isTeam = false, isDead = false
//-----------------------------------------------------------------------------
static SQInteger ServerScript_SendChatMsg(HSQUIRRELVM v)
{
	SQInteger nFromIndex = 0;
	const SQChar* pszText = nullptr;
	SQBool bTeam = SQFalse;
	SQBool bDead = SQFalse;

	if (SQ_FAILED(sq_getinteger(v, 3, &nFromIndex)))
		return sq_throwerror(v, "fromPlayerIndex must be an integer");
	if (SQ_FAILED(sq_getstring(v, 4, &pszText)))
		return sq_throwerror(v, "text must be a string");

	const SQInteger nTop = sq_gettop(v);

	if (nTop >= 5)
		sq_getbool(v, 5, &bTeam);
	if (nTop >= 6)
		sq_getbool(v, 6, &bDead);

	CRecipientFilter filter;

	if (!Script_AddRecipients(v, 2, filter))
		return SQ_ERROR;

	Chat_SendMessage(filter, nFromIndex, pszText, bTeam != SQFalse, bDead != SQFalse);
	return 0;
}

//-----------------------------------------------------------------------------
// Purpose: registers the chat natives in the server VM
//-----------------------------------------------------------------------------
static void Chat_RegisterServerFunctions(CSquirrelVM* const s)
{
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, SendChatMsg, "Sends a chat line to an entity, an array of entities or every player (true)",
		"void", "var recipients, int fromPlayerIndex, string text, bool isTeam = false, bool isDead = false", "..isbb", -4);
}
ON_DLL_LOAD("server_local.dll", VServerChatCallbacks, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::SERVER, &Chat_RegisterServerFunctions);
});
//-----------------------------------------------------------------------------
// Purpose: turns the server's FFA rules on or off
// Input  : enabled
//-----------------------------------------------------------------------------
static SQInteger ServerScript_R1Delta_SetFFABased(HSQUIRRELVM v)
{
	SQBool bEnabled = SQFalse;

	if (SQ_FAILED(sq_getbool(v, 2, &bEnabled)))
		return sq_throwerror(v, "FFA state must be a boolean");

	FFA_SetServerFfaBased(bEnabled != SQFalse);
	return 0;
}

//-----------------------------------------------------------------------------
// Purpose: a new server VM is a new level: FFA starts off until its scripts
//          turn it on
//-----------------------------------------------------------------------------
static void FfaTargeting_RegisterServerFunctions(CSquirrelVM* const s)
{
	FFA_SetServerFfaBased(false);

	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, R1Delta_SetFFABased, "Turns the FFA targeting rules of the server on or off", "void", "bool enabled", ".b", 2);
}

ON_DLL_LOAD_RELIESON("server_local.dll", VFfaTargetingServerCallbacks, VFfaTargetingServerPatches, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::SERVER, &FfaTargeting_RegisterServerFunctions);
});
//-----------------------------------------------------------------------------
// Purpose: returns the remote address of a player's net channel ("ip:port")
// Input  : player
//-----------------------------------------------------------------------------
static SQInteger ServerScript_GetPlayerIP(HSQUIRRELVM v)
{
	CBaseEntity* const pPlayer = Script_GetServerEntity(v, 2);

	if (!pPlayer)
		return sq_throwerror(v, "player is null");

	const int nSlot = UTIL_GetPlayerSlot(pPlayer);

	if (nSlot < 0)
		return sq_throwerror(v, "invalid player index");

	IVEngineServer* const pEngine = UTIL_GetServerEngine();
	INetChannelInfo* const pNetChannel = pEngine ? pEngine->GetPlayerNetInfo(nSlot + 1) : nullptr;

	if (!pNetChannel)
		return sq_throwerror(v, "invalid net chan");

	const char* const pszAddress = pNetChannel->GetAddress();

	if (!pszAddress || !*pszAddress)
		return sq_throwerror(v, "invalid ip");

	sq_pushstring(v, pszAddress, -1);
	return 1;
}

//-----------------------------------------------------------------------------
// Purpose: returns the engine user id of a player
// Input  : player
//-----------------------------------------------------------------------------
static SQInteger ServerScript_GetPlayerUserId(HSQUIRRELVM v)
{
	CBaseEntity* const pPlayer = Script_GetServerEntity(v, 2);

	if (!pPlayer)
		return sq_throwerror(v, "player is null");

	edict_t* const pEdict = UTIL_EdictOfIndex(UTIL_GetPlayerSlot(pPlayer) + 1);
	IVEngineServer* const pEngine = UTIL_GetServerEngine();

	if (!pEdict || !pEngine)
		return sq_throwerror(v, "edict is null");

	sq_pushinteger(v, pEngine->GetPlayerUserId(pEdict));
	return 1;
}

//-----------------------------------------------------------------------------
// Purpose: returns whether a player is the host of this listen server
//-----------------------------------------------------------------------------
static SQInteger ServerScript_IsListenServerHost(HSQUIRRELVM v)
{
	CBaseEntity* const pPlayer = Script_GetServerEntity(v, 2);

	if (!pPlayer)
		return sq_throwerror(v, "player is null");

	if (IsDedicated())
	{
		sq_pushbool(v, false);
		return 1;
	}

	IClient* const pHostClient = SV_GetHostClient();
	const int nSlot = UTIL_GetPlayerSlot(pPlayer);
	sq_pushbool(v, pHostClient && nSlot >= 0 && pHostClient->GetPlayerSlot() == nSlot);
	return 1;
}

//-----------------------------------------------------------------------------
// Purpose: returns whether this is a dedicated server
//-----------------------------------------------------------------------------
static SQInteger ServerScript_IsDedicated(HSQUIRRELVM v)
{
	sq_pushbool(v, IsDedicated());
	return 1;
}

//-----------------------------------------------------------------------------
// Purpose: returns how many addons are enabled in the server's addon list
// Output : 0 when none is enabled, or when the list cannot be read
//-----------------------------------------------------------------------------
static SQInteger ServerScript_GetEnabledAddonCount(HSQUIRRELVM v)
{
	std::vector<AddonInfo_t> vecAddons;
	SQInteger nEnabled = 0;

	if (Addons_GetList(vecAddons))
	{
		for (const AddonInfo_t& addon : vecAddons)
		{
			if (addon.m_bEnabled)
				nEnabled++;
		}
	}

	sq_pushinteger(v, nEnabled);
	return 1;
}

//-----------------------------------------------------------------------------
// Purpose: registers the connection natives in the server VM
//-----------------------------------------------------------------------------
static void PlayerNetInfo_RegisterServerFunctions(CSquirrelVM* const s)
{
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, GetPlayerIP, "Returns the address of a player's connection", "string", "entity player", ".I", 2);
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, GetPlayerUserId, "Returns the engine user id of a player", "int", "entity player", ".I", 2);
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, IsListenServerHost, "Returns whether a player is the host of this listen server", "bool", "entity player", ".I", 2);
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, IsDedicated, "Returns whether this is a dedicated server", "bool", "", "..ss", 0);
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, GetEnabledAddonCount, "Returns the number of enabled addons of the server", "int", "", ".", 1);
}

ON_DLL_LOAD("server_local.dll", VPlayerNetInfo, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::SERVER, &PlayerNetInfo_RegisterServerFunctions);
});

static const char* const CHAT_CALLBACK_NAME = "CodeCallback_OnClientChatMsg";

//-----------------------------------------------------------------------------
// Purpose: lets the server script filter or replace a chat line
// Input  : &svText - the line; replaced when the callback returns a string
//-----------------------------------------------------------------------------
void Chat_RunScriptCallback(const int nClientIndex, string& svText, const bool bTeamChat)
{
	CSquirrelVM* const s = Script_GetScriptHandle(SQCONTEXT::SERVER);

	if (!s || !Script_IsOnVMThread(SQCONTEXT::SERVER))
		return;

	HSQUIRRELVM v = s->GetVM();
	const SQInteger nTop = sq_gettop(v);

	sq_pushroottable(v);
	sq_pushstring(v, CHAT_CALLBACK_NAME, -1);

	if (SQ_SUCCEEDED(sq_get_noerr(v, -2)) && sq_gettype(v, -1) == OT_CLOSURE)
	{
		sq_pushroottable(v);
		sq_pushinteger(v, nClientIndex);
		sq_pushstring(v, svText.c_str(), static_cast<SQInteger>(svText.size()));
		sq_pushbool(v, bTeamChat);

		if (SQ_SUCCEEDED(sq_call(v, 4, SQTrue, SQTrue)) && sq_gettype(v, -1) == OT_STRING)
		{
			const SQChar* pszResult = nullptr;

			if (SQ_SUCCEEDED(sq_getstring(v, -1, &pszResult)) && pszResult)
				svText = pszResult;
		}
	}

	sq_settop(v, nTop);
}

// Prefix of every convar AutoCVar creates.
constexpr char AUTOCVAR_PREFIX[] = "autocvar_";
constexpr char CVAR_UNAVAILABLE_ERROR[] = "The native convar registry is unavailable";

//-----------------------------------------------------------------------------
// Purpose: script-created convar and the strings retained by its registry.
//          The allocation lives for the process, as do registered convars.
//-----------------------------------------------------------------------------
struct AutoCVar_t
{
	AutoCVar_t(const char* const pszKey, const char* const pszDefault, const char* const pszHelp)
		: m_svName(std::string(AUTOCVAR_PREFIX) + pszKey)
		, m_svDefault(pszDefault)
		, m_svHelp(pszHelp)
		, m_ConVar(m_svName.c_str(), m_svDefault.c_str(), FCVAR_GAMEDLL, m_svHelp.c_str())
	{
	}

	// Declared before the ConVar, which points into them.
	const std::string m_svName;
	const std::string m_svDefault;
	const std::string m_svHelp;
	ConVar m_ConVar;
};

//-----------------------------------------------------------------------------
// Purpose: creates 'autocvar_<name>' unless a convar or command already exists
//-----------------------------------------------------------------------------
static SQInteger ServerScript_AutoCVar(HSQUIRRELVM v)
{
	const SQChar* pszKey = nullptr;
	const SQChar* pszDefault = "";
	const SQChar* pszHelp = "";

	if (SQ_FAILED(sq_getstring(v, 2, &pszKey)))
		return sq_throwerror(v, "AutoCVar requires a string name");

	if (sq_gettop(v) >= 3)
		sq_getstring(v, 3, &pszDefault);

	if (sq_gettop(v) >= 4)
		sq_getstring(v, 4, &pszHelp);

	if (!g_pCVar || !ConVar_IsRegistered())
		return sq_throwerror(v, CVAR_UNAVAILABLE_ERROR);

	const std::string svName = std::string(AUTOCVAR_PREFIX) + pszKey;

	if (g_pCVar->FindCommandBase(svName.c_str()))
		return 0;

	new AutoCVar_t(pszKey, pszDefault, pszHelp);
	return 0;
}

static void ScriptServer_RegisterFunctions(CSquirrelVM* const s)
{
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, AutoCVar, "Create a script-used ConVar if it doesn't already exist.", "void",
		"string name, string defaultValue = \"\", string description = \"\"", ".sss", -2);
}

ON_DLL_LOAD("launcher.dll", VScriptServer, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::SERVER, &ScriptServer_RegisterFunctions);
});
