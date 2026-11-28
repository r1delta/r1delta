//=============================================================================//
// Purpose: Native client usermessage handler registration.
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "game/shared/usermessages.h"

// Both pinned Register entries ignore their incoming RCX. Lookup/insert use
// module-global dictionaries; even stock callers do not restore RCX between
// registrations (client +0x3C7020, server +0x557B10).
static void(*CUserMessages__RegisterClient)(void* unused, const char*, int);
static void(*CUserMessages__RegisterServer)(void* unused, const char*, int);

static void(*CUserMessages__HookMessage)(void* thisptr, const char* pszName, pfnUserMsgHook pfnHook);
void CUserMessages::HookMessage(CUserMessages* pMessages, const char* pszName, pfnUserMsgHook pfnHook)
{
	CUserMessages__HookMessage(pMessages, pszName, pfnHook);
}
ON_DLL_LOAD_CLIENT("client.dll", VUserMessagesClientBindings, [](CModule&)
{
	Module_CheckedRVA(g_ClientDll, 0x2AA890, "48 85 D2 0F 84 B6 00 00 00 48 89 4C 24 08 57 48 83 EC 20").GetPtr(CUserMessages__HookMessage);
	Module_CheckedRVA(g_ClientDll, 0x2AA7B0, "48 89 4C 24 08 57 48 83 EC 50 48 C7 44 24 30 FE FF FF FF 48 89 5C 24 68").GetPtr(CUserMessages__RegisterClient);
	LogFunAdr("CUserMessages::HookMessage", CUserMessages__HookMessage);
});

ON_DLL_LOAD("server_local.dll", VUserMessagesServerBindings, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x629740, "48 89 4C 24 08 57 48 83 EC 50 48 C7 44 24 30 FE FF FF FF 48 89 5C 24 68").GetPtr(CUserMessages__RegisterServer);
});

DECLARE_HOOK(RegisterClientUserMessages, "client.dll + 0x3C7020 : 48 83 EC 28 41 B8 01 00 00 00 48 8D 15 4B 95 51 00 E8 7A 37 EE FF",
	[](auto& hook) -> void
	{
		hook.Original();
		CUserMessages__RegisterClient(nullptr, "MilesEvent", -1);
	}, [] { return !IsDedicated(); });

DECLARE_HOOK(RegisterServerUserMessages, "server_local.dll + 0x557B10 : 48 83 EC 28 41 B8 01 00 00 00 48 8D 15 B3 50 3E 00 E8 1A 1C 0D 00",
	[](auto& hook) -> void
	{
		hook.Original();
		CUserMessages__RegisterServer(nullptr, "MilesEvent", -1);
	});
