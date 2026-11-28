//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: Shared trace filters with module-specific native collision policy.
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/shared/util_shared.h"

static bool (*CTraceFilterSimple__ShouldHitEntity)(CTraceFilterSimple* pFilter, IHandleEntity* pHandleEntity, int contentsMask);
static bool (*C_TraceFilterSimple__ShouldHitEntity)(C_TraceFilterSimple* pFilter, IHandleEntity* pHandleEntity, int contentsMask);

bool CTraceFilterSimple::ShouldHitEntity(IHandleEntity* pHandleEntity, int contentsMask)
{
	return CTraceFilterSimple__ShouldHitEntity(this, pHandleEntity, contentsMask);
}

bool C_TraceFilterSimple::ShouldHitEntity(IHandleEntity* pHandleEntity, int contentsMask)
{
	return C_TraceFilterSimple__ShouldHitEntity(this, pHandleEntity, contentsMask);
}

// These exact native entries only read the three filter fields and call their
// module's collision-policy helper. They neither use nor replace its vptr.
ON_DLL_LOAD("server_local.dll", VTraceFilterSimpleServerBindings, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x2631C0,
		"48 83 EC 38 8B 41 18 4C 8B D2 48 8B 51 08 45 8B C8 4C 8B 41 10 49 8B CA 89 44 24 20 E8 0F FD FF FF 48 83 C4 38 C3").GetPtr(CTraceFilterSimple__ShouldHitEntity);
	LogFunAdr("CTraceFilterSimple::ShouldHitEntity", CTraceFilterSimple__ShouldHitEntity);
});

ON_DLL_LOAD_CLIENT("client.dll", VTraceFilterSimpleClientBindings, [](CModule&)
{
	Module_CheckedRVA(g_ClientDll, 0x2ABF60,
		"48 83 EC 38 8B 41 18 4C 8B D2 48 8B 51 08 45 8B C8 4C 8B 41 10 49 8B CA 89 44 24 20 E8 DF FD FF FF 48 83 C4 38 C3").GetPtr(C_TraceFilterSimple__ShouldHitEntity);
	LogFunAdr("C_TraceFilterSimple::ShouldHitEntity", C_TraceFilterSimple__ShouldHitEntity);
});

ON_DLL_LOAD_CLIENT("client.dll", VClientPlayerByIndexBindings, [](CModule&)
{
	Module_CheckedRVA(g_ClientDll, 0x2AE2C0, "48 83 EC 28 83 F9 01 7C 3F 48 8B 05 ?? ?? ?? ?? 3B 48 20 7F 33").GetPtr(v_UTIL_PlayerByIndex);
	LogFunAdr("UTIL_PlayerByIndex", v_UTIL_PlayerByIndex);
});
