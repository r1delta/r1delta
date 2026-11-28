//=============================================================================//
//
// Purpose: Native client delta-ring accounting.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/limitstats.h"


static const int32* g_pDeltaRingWrite;
static const int32* g_pDeltaRingRead;
static const int32* g_pDeltaRingWrapGap;
static const int32* g_pDeltaRingBytes;

DECLARE_HOOK(CL_AdvanceDeltaRing, "engine.dll + 0xABEB0 : 48 83 EC 28 8B D1 48 8B 0D ?? ?? ?? ?? 83 79 64 00",
	[](auto& hook, const int nBytes) -> bool
{
	const bool bResult = hook.Original(nBytes);
	const int32 nRingBytes = *g_pDeltaRingBytes;
	int32 nUsed = *g_pDeltaRingWrite - *g_pDeltaRingRead;
	if (nUsed < 0)
		nUsed = *g_pDeltaRingWrite - *g_pDeltaRingWrapGap - *g_pDeltaRingRead + nRingBytes;
	LimitStats_Record(LimitStat_t::CLIENT_DELTA_RING, nUsed, nRingBytes, 0);
	return bResult;
}, [] { return LimitStats_Enabled(); });

ON_DLL_LOAD("engine.dll", VLimitStatsDeltaRingBindings, [](CModule&)
{
	g_pDeltaRingBytes = Module_CheckedRVA(g_EngineDll, 0x1E9D77, "C7 45 C0 00 00 40 00").Offset(3).RCast<const int32*>();
	const CMemory fill = Module_CheckedRVA(g_EngineDll, 0x6B7D0, "8B 0D 12 0E 28 02 8B C1 8B 15 06 0E 28 02 2B C2 79 0F 8B C1 2B 05 F6 0D 28 02");
	g_pDeltaRingWrite = fill.ResolveRelativeAddress(2, 6).RCast<const int32*>();
	g_pDeltaRingRead = fill.Offset(8).ResolveRelativeAddress(2, 6).RCast<const int32*>();
	g_pDeltaRingWrapGap = fill.Offset(20).ResolveRelativeAddress(2, 6).RCast<const int32*>();
	LogVarAdr("g_pDeltaRingWrite", g_pDeltaRingWrite);
	LogVarAdr("g_pDeltaRingRead", g_pDeltaRingRead);
	LogVarAdr("g_pDeltaRingWrapGap", g_pDeltaRingWrapGap);
	LogVarAdr("g_pDeltaRingBytes", g_pDeltaRingBytes);
});
