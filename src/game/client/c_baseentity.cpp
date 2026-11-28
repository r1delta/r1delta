//=============================================================================//
// Purpose: Checked native helpers which are not client entity virtual entries.
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/c_baseentity.h"

static C_BasePlayer* (*s_GetBossPlayer)(const C_BaseEntity* pEntity);
static bool (*s_IsAliveForTargeting)(const C_BaseEntity* pEntity);

C_BasePlayer* C_BaseEntity::GetBossPlayer() const
{
	return s_GetBossPlayer(this);
}

bool C_BaseEntity::IsAliveForTargeting() const
{
	// This native predicate additionally rejects EFlags bit 0. The plain
	// life-state virtual IsAlive() at primary slot166 is not equivalent.
	return s_IsAliveForTargeting(this);
}

ON_DLL_LOAD_CLIENT("client.dll", VClientBaseEntityBindings, [](CModule&)
{
	Module_CheckedRVA(g_ClientDll, 0x380230, "8B 81 D0 00 00 00 83 F8 FF 74 24 0F B7 C8 81 F9 00 40 00 00").GetPtr(s_GetBossPlayer);
	Module_CheckedRVA(g_ClientDll, 0x0B1340, "F6 81 50 01 00 00 01 74 03 32 C0 C3 80 B9 90 04 00 00 00 0F 94 C0 C3").GetPtr(s_IsAliveForTargeting);
	// Retain the former direct-player getter's supported-build byte check;
	// callers now dispatch its native virtual contract instead of a binding.
	Module_CheckedRVA(g_ClientDll, 0xFB630, "8B 81 C0 24 00 00 C3");
	LogFunAdr("C_BaseEntity::GetBossPlayer", s_GetBossPlayer);
	LogFunAdr("C_BaseEntity::IsAliveForTargeting", s_IsAliveForTargeting);
});
