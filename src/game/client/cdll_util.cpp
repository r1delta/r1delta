//=============================================================================//
// Purpose: Native client screen projection utilities.
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/cdll_util.h"

static bool(*v_GetVectorInScreenSpace)(const float* pvecPos, int& x, int& y);

bool GetVectorInScreenSpace(const float* pvecPos, int& x, int& y)
{
	return v_GetVectorInScreenSpace(pvecPos, x, y);
}

ON_DLL_LOAD_CLIENT("client.dll", VDamageNumbersBindings, [](CModule&)
{
	Module_CheckedRVA(g_ClientDll, 0x18B2B0, "48 89 5C 24 10 48 89 74 24 18 55 57 41 56 48 8B EC 48 83 EC 60").GetPtr(v_GetVectorInScreenSpace);
	LogFunAdr("GetVectorInScreenSpace", v_GetVectorInScreenSpace);
});
