//=============================================================================//
// Purpose: Native client HUD element lookup.
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/hud.h"

static void*(*CHud__FindElement)(void* thisptr, const char* pszName);

void* CHud::FindElement(const char* pszName)
{
	return CHud__FindElement(this, pszName);
}

ON_DLL_LOAD_CLIENT("client.dll", VHudBindings, [](CModule&)
{
	Module_CheckedRVA(g_ClientDll, 0x1DE2D0, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 33 DB 48 8B EA").GetPtr(CHud__FindElement);
	LogFunAdr("CHud::FindElement", CHud__FindElement);
});
