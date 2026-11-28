//=============================================================================//
//
// Purpose: Dedicated server game-type configuration policy.
//
//=============================================================================//
#include "core/stdafx.h"

static CMemory s_pSVExecGameTypeCfg;
ON_DLL_LOAD("engine.dll", VSV_GameTypeCfgDedicatedBindings, [](CModule&)
{
	s_pSVExecGameTypeCfg = Module_CheckedRVA(g_EngineDll, 0x153260, "40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF");
	LogVarAdr("SV_ExecGameTypeCfg", s_pSVExecGameTypeCfg);
});
ON_DLL_LOAD_DEDI_RELIESON("engine.dll", VSV_GameTypeCfgDedicatedPatches, VSV_GameTypeCfgDedicatedBindings, [](CModule&)
{
	// SetHibernating(1) reaches this before game DLLInit: skip members/numSlots
	// and spmp.cfg here so the dedicated command-line maxplayers survives.
	s_pSVExecGameTypeCfg.Patch({ 0xC3 });
});
