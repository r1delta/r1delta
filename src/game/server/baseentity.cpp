//=============================================================================//
//
// Purpose: Console command overrides for the host console (dedicated server
//          console, cfg files, RCON).
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/cmd.h"
#include "tier1/cvar.h"
#include "game/server/baseentity.h"
#include "game/server/server_commands.h"
#include "game/server/cbase.h"
#include "game/server/util_server.h"
#include "game/server/maxplayers_server.h"

static void(*CBaseEntity__CalcAbsolutePosition)(void* thisptr);
static const Vector&(*CBaseEntity__GetAbsOrigin)(const CBaseEntity*);

static int(*CBaseEntity__PrecacheModel)(const char* pszName);
static void(*CBaseEntity__SetMoveType)(CBaseEntity* thisptr, int nMoveType, int nMoveCollide);
static CMemory g_EntCreateDispatchSpawnReturn;
static void(*CBaseEntity__ScriptEmitSound)(CBaseEntity*, const char*);
static void(*CBaseEntity__StopSound)(CBaseEntity*, const char*);

void CBaseEntity::ScriptEmitSound(const char* name)
{
	CBaseEntity__ScriptEmitSound(this, name);
}

void CBaseEntity::StopSound(const char* name)
{
	CBaseEntity__StopSound(this, name);
}

MoveType_t CBaseEntity::GetMoveType() const
{
	return static_cast<MoveType_t>(*reinterpret_cast<const byte*>(reinterpret_cast<const byte*>(this) + 0x1BC));
}

int CBaseEntity::GetFlags() const
{
	return *reinterpret_cast<const int*>(reinterpret_cast<const byte*>(this) + 0x168);
}

HSCRIPT CBaseEntity::GetScriptInstance()
{
	return *reinterpret_cast<const HSCRIPT*>(reinterpret_cast<const byte*>(this) + 0x550);
}

int CBaseEntity::entindex() const
{
	return SvMaxPlayers_IndexOfEdict(
		*reinterpret_cast<edict_t* const*>(reinterpret_cast<const byte*>(this) + 0x40));
}

static constexpr int SERVER_FIELD_STRING = 2;
static constexpr int SERVER_INVALID_EHANDLE = -1;

static constexpr int ENT_FIRE_ARG_TARGET = 1;
static constexpr int ENT_FIRE_ARG_ACTION = 2;
static constexpr int ENT_FIRE_ARG_VALUE = 3;
static constexpr int ENT_FIRE_ARG_DELAY = 4;


//-----------------------------------------------------------------------------
// Purpose: ent_fire <target> [action] [value] [delay] without a player:
//          queues the input with no activator or caller, default action Use
//-----------------------------------------------------------------------------
static void Host_EntFireFromConsole(const CCommand& args)
{
	const ConVar* const pCheats = g_pCVar->FindVar("sv_cheats");

	if (!pCheats || pCheats->GetInt() == 0)
	{
		Msg(eDLL_T::SERVER, "Can't use cheat command ent_fire unless the server has sv_cheats set to 1.\n");
		return;
	}

	if (args.ArgC() <= ENT_FIRE_ARG_TARGET)
	{
		Msg(eDLL_T::SERVER, "Usage:\n   ent_fire <target> [action] [value] [delay]\n");
		return;
	}

	const char* const pszTarget = v_AllocPooledString(g_pServerStringPool, args.Arg(ENT_FIRE_ARG_TARGET));
	const char* const pszAction = args.ArgC() > ENT_FIRE_ARG_ACTION
		? v_AllocPooledString(g_pServerStringPool, args.Arg(ENT_FIRE_ARG_ACTION))
		: "Use";

	ServerVariant_t value{};
	value.m_hEntity = SERVER_INVALID_EHANDLE;

	if (args.ArgC() > ENT_FIRE_ARG_VALUE)
	{
		const char* const pszValue = v_AllocPooledString(g_pServerStringPool, args.Arg(ENT_FIRE_ARG_VALUE));
		static_assert(sizeof(pszValue) <= sizeof(value.m_Value));
		memcpy(value.m_Value, &pszValue, sizeof(pszValue));
		value.m_nFieldType = SERVER_FIELD_STRING;
	}

	ServerVariant_t secondaryValue{};
	secondaryValue.m_hEntity = SERVER_INVALID_EHANDLE;

	const float flDelay = args.ArgC() > ENT_FIRE_ARG_DELAY
		? static_cast<float>(atof(args.Arg(ENT_FIRE_ARG_DELAY)))
		: 0.0f;

	CEventQueue::AddEvent(g_pServerEventQueue, pszTarget, pszAction, &value, &secondaryValue, flDelay, nullptr, nullptr, 0);
}

//-----------------------------------------------------------------------------
// Purpose: ent_fire: the game's handler needs a player; console input (no
//          command client) is handled by the SDK
//-----------------------------------------------------------------------------
void CEntFireAutoCompletionFunctor::CommandCallback(CEntFireAutoCompletionFunctor* thisptr, const CCommand& args)
{
	if (UTIL_GetCommandClient())
	{
		v_CEntFireAutoCompletionFunctor__CommandCallback(thisptr, args);
		return;
	}

	Host_EntFireFromConsole(args);
}

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("server_local.dll", VHostCmdBindings, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x663CA0, "48 89 54 24 10 57 41 56 48 83 EC 28 48 8D 54 24 48 48 8B F9").GetPtr(v_AllocPooledString);

	g_pServerStringPool = g_ServerDll.Offset(0xC48C38).RCast<void*>();

	LogFunAdr("AllocPooledString", v_AllocPooledString);
	LogVarAdr("g_pServerStringPool", g_pServerStringPool);
});

DECLARE_HOOK(VHostCmd_v_CEntFireAutoCompletionFunctor__CommandCallback,
	"server_local.dll + 0x3B7A80 : 40 53 48 81 EC D0 00 00 00 8B 05 ?? ?? ?? ?? 48 8B DA FF C0 85 C0 0F 8E",
	&v_CEntFireAutoCompletionFunctor__CommandCallback,
	static_cast<void (*)(CEntFireAutoCompletionFunctor*, const CCommand&)>(&CEntFireAutoCompletionFunctor::CommandCallback));
int CBaseEntity::PrecacheModel(const char* pszName)
{
	return CBaseEntity__PrecacheModel(pszName);
}
void CBaseEntity::SetMoveType(MoveType_t nMoveType, MoveCollide_t nMoveCollide)
{
	CBaseEntity__SetMoveType(this, nMoveType, nMoveCollide);
}
//-----------------------------------------------------------------------------
// ent_create <class> [<key> <value> ...]: the pairs are applied to the new
// entity before it spawns
//-----------------------------------------------------------------------------
static vector<std::pair<string, string>> s_EntCreateKeyValues;
static bool s_bInEntCreate = false;

DECLARE_HOOK(CC_Ent_Create, "server_local.dll + 0x3BE1A0 : 48 89 5C 24 18 55 48 81 EC E0 00 00 00 83 39 01",
	[](auto& hook, const CCommand& args) -> void
{
	s_EntCreateKeyValues.clear();

	for (int i = 2; i + 1 < args.ArgC(); i += 2)
		s_EntCreateKeyValues.emplace_back(args.Arg(i), args.Arg(i + 1));

	s_bInEntCreate = true;
	hook.Original(args);
	s_bInEntCreate = false;

	s_EntCreateKeyValues.clear();
});

ON_DLL_LOAD("server_local.dll", VBaseEntityNativeBindings, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x3B6A40, "40 53 48 83 EC 20 48 8B D9 48 85 C9 0F 84 F1 00 00 00").GetPtr(CBaseEntity__PrecacheModel);
	Module_CheckedRVA(g_ServerDll, 0x3B3200, "48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 20 0F B6 81 BC 01").GetPtr(CBaseEntity__SetMoveType);
	Module_CheckedRVA(g_ServerDll, 0x5A18D0, "48 8B C4 55 41 56 41 57 48 8D 68 A1 48 81 EC 90 00 00 00 48 C7 45 F7 FE").GetPtr(CBaseEntity__ScriptEmitSound);
	Module_CheckedRVA(g_ServerDll, 0x5A23D0, "40 57 48 83 EC 60 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 70 48 89 74 24").GetPtr(CBaseEntity__StopSound);
	LogFunAdr("CBaseEntity::PrecacheModel", CBaseEntity__PrecacheModel);
	LogFunAdr("CBaseEntity::SetMoveType", CBaseEntity__SetMoveType);
	g_EntCreateDispatchSpawnReturn = Module_CheckedRVA(g_ServerDll, 0x3BE267, "E8 ?? ?? ?? ?? 45 33 C9 48 8D 54 24 40");
});

void EntCreate_ApplyKeyValues(CBaseEntity* pEntity, const void* pReturnAddress)
{
	if (s_bInEntCreate && pEntity &&
		reinterpret_cast<uintp>(pReturnAddress) == g_EntCreateDispatchSpawnReturn.GetPtr())
	{
		for (const std::pair<string, string>& keyValue : s_EntCreateKeyValues)
			pEntity->KeyValue(keyValue.first.c_str(), keyValue.second.c_str());
	}
}

static void*(*CBaseEntity__GetOwnerEntity)(void* thisptr);
static bool(*CBaseEntity__IsAlive)(void* thisptr);
CBaseEntity* CBaseEntity::GetOwnerEntity() const
{
	return static_cast<CBaseEntity*>(CBaseEntity__GetOwnerEntity(const_cast<CBaseEntity*>(this)));
}

bool CBaseEntity::IsAliveForTargeting() const
{
	// This predicate also rejects EFlags bit 0; it is not the life-state virtual.
	return CBaseEntity__IsAlive(const_cast<CBaseEntity*>(this));
}

ON_DLL_LOAD("server_local.dll", VFfaBaseEntityBindings, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x07C450, "8B 91 48 02 00 00 83 FA FF 74 26 0F B7 C2 3D 00 40 00 00").GetPtr(CBaseEntity__GetOwnerEntity);
	Module_CheckedRVA(g_ServerDll, 0x3CC370, "F6 81 60 01 00 00 01 74 03 32 C0 C3 80 B9 61 03 00 00 00 0F 94 C0 C3").GetPtr(CBaseEntity__IsAlive);
	LogFunAdr("CBaseEntity::GetOwnerEntity", CBaseEntity__GetOwnerEntity);
	LogFunAdr("CBaseEntity::IsAlive", CBaseEntity__IsAlive);
});
void CBaseEntity::CalcAbsolutePosition()
{
	CBaseEntity__CalcAbsolutePosition(this);
}

const Vector& CBaseEntity::GetAbsOrigin() const
{
	return CBaseEntity__GetAbsOrigin(this);
}

ON_DLL_LOAD("server_local.dll", VBaseEntityTransformBindings, [](CModule&)
{
		Module_CheckedRVA(g_ServerDll, 0x3B9630, "40 57 48 81 EC E0 00 00 00 8B 81 60 01 00 00 48 8B F9 48 C1 E8 0B").GetPtr(CBaseEntity__CalcAbsolutePosition);
		Module_CheckedRVA(g_ServerDll, 0x7DFA0, "48 89 5C 24 08 57 48 83 EC 20 8B 81 60 01 00 00").GetPtr(CBaseEntity__GetAbsOrigin);
		LogFunAdr("CBaseEntity::CalcAbsolutePosition", CBaseEntity__CalcAbsolutePosition);
		LogFunAdr("CBaseEntity::GetAbsOrigin", CBaseEntity__GetAbsOrigin);
});
