//=============================================================================//
//
// Purpose: Field-of-view ceiling patches (REND-01, REND-05): raises the stock
//          cl_fovScale 1.3 limit in engine, materialsystem, client and server
//          so values up to 1.7 take effect.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"

#include <cmath>

// Bounds matching original R1Delta (shared/persistentdata.cpp:2431, REND-05).
constexpr float CL_FOVSCALE_MIN = 1.0f;
constexpr float CL_FOVSCALE_MAX = 1.7f;

// Offset of m_fMaxVal (+0x74) from m_bHasMin (+0x68) in static ConVar storage.
constexpr ptrdiff_t CONVAR_MAXVAL_OFFSET_FROM_HASMIN = 0xC;

// Offset of the 8-byte 'minss xmm0, [rip+...]' from its checked 3-byte
// 'movaps xmm0, xmm1' prefix in client and server GetFOVScale.
constexpr ptrdiff_t GETFOVSCALE_MINSS_OFFSET = 0x3;

// Checked 16-byte static ConVar bounds block: m_bHasMin=1, m_fMinVal=1.0f,
// m_bHasMax=1, m_fMaxVal=1.3f (not overwritten by any module's static ctor).
static constexpr const char* CONVAR_FOVSCALE_BOUNDS_BYTES =
	"01 00 00 00 00 00 80 3F 01 00 00 00 66 66 A6 3F";

static CMemory s_pEngineFovScaleBounds;
static CMemory s_pMaterialSystemFovScaleBounds;
static CMemory s_pClientFovScaleBounds;
static CMemory s_pClientGetFovScaleMinss;
static CMemory s_pServerGetFovScaleMinss;

//-----------------------------------------------------------------------------
// engine.dll: static ConVar cl_fovScale at 0x6E5A80 (+0x74 m_fMaxVal)
//-----------------------------------------------------------------------------
ON_DLL_LOAD_CLIENT("engine.dll", VFovScaleEngineBindings, [](CModule& module)
{
	s_pEngineFovScaleBounds = Module_CheckedRVA(module, 0x6E5AE8, CONVAR_FOVSCALE_BOUNDS_BYTES);
	LogVarAdr("engine cl_fovScale bounds", s_pEngineFovScaleBounds);
});

ON_DLL_LOAD_CLIENT_RELIESON("engine.dll", VFovScaleEnginePatches, VFovScaleEngineBindings, [](CModule&)
{
	// Raise static cl_fovScale m_fMaxVal from 1.3f (66 66 A6 3F) to 1.7f (9A 99 D9 3F).
	s_pEngineFovScaleBounds.Offset(CONVAR_MAXVAL_OFFSET_FROM_HASMIN).Patch({ 0x9A, 0x99, 0xD9, 0x3F });
});

//-----------------------------------------------------------------------------
// materialsystem_dx11.dll: static ConVar cl_fovScale at 0x1BA580 (+0x74)
//-----------------------------------------------------------------------------
ON_DLL_LOAD_CLIENT("materialsystem_dx11.dll", VFovScaleMaterialSystemBindings, [](CModule& module)
{
	s_pMaterialSystemFovScaleBounds = Module_CheckedRVA(module, 0x1BA5E8, CONVAR_FOVSCALE_BOUNDS_BYTES);
	LogVarAdr("materialsystem cl_fovScale bounds", s_pMaterialSystemFovScaleBounds);
});

ON_DLL_LOAD_CLIENT_RELIESON("materialsystem_dx11.dll", VFovScaleMaterialSystemPatches, VFovScaleMaterialSystemBindings, [](CModule&)
{
	// Raise static cl_fovScale m_fMaxVal from 1.3f (66 66 A6 3F) to 1.7f (9A 99 D9 3F).
	s_pMaterialSystemFovScaleBounds.Offset(CONVAR_MAXVAL_OFFSET_FROM_HASMIN).Patch({ 0x9A, 0x99, 0xD9, 0x3F });
});

//-----------------------------------------------------------------------------
// client.dll: static ConVar cl_fovScale at 0xBA9770 (+0x74) and GetFOVScale
//             clamp at 0xBD973
//-----------------------------------------------------------------------------
ON_DLL_LOAD_CLIENT("client.dll", VFovScaleClientBindings, [](CModule& module)
{
	s_pClientFovScaleBounds = Module_CheckedRVA(module, 0xBA97D8, CONVAR_FOVSCALE_BOUNDS_BYTES);
	// Inside GetFOVScale (client.dll+0xBD860):
	//   0xBD970: movaps xmm0, xmm1
	//   0xBD973: minss  xmm0, cs:dword_1809F0550 (1.3f)
	//   0xBD97B: add    rsp, 30h; pop rbx
	s_pClientGetFovScaleMinss = Module_CheckedRVA(module, 0xBD970,
		"0F 28 C1 F3 0F 5D 05 D5 2B 93 00 48 83 C4 30 5B");

	LogVarAdr("client cl_fovScale bounds", s_pClientFovScaleBounds);
	LogVarAdr("client GetFOVScale minss", s_pClientGetFovScaleMinss);
});

ON_DLL_LOAD_CLIENT_RELIESON("client.dll", VFovScaleClientPatches, VFovScaleClientBindings, [](CModule&)
{
	// Raise static cl_fovScale m_fMaxVal from 1.3f (66 66 A6 3F) to 1.7f (9A 99 D9 3F).
	s_pClientFovScaleBounds.Offset(CONVAR_MAXVAL_OFFSET_FROM_HASMIN).Patch({ 0x9A, 0x99, 0xD9, 0x3F });

	// NOP the 8-byte 'minss xmm0, [0x9F0550]' (1.3f) in GetFOVScale instead of
	// patching 0x9F0550, which is shared by an unrelated mulss at 0x393D1D.
	// The cl_fovScale ConVar itself enforces [1.0, 1.7] and maxss at 0xBD969
	// preserves the 1.0 lower bound.
	s_pClientGetFovScaleMinss.Offset(GETFOVSCALE_MINSS_OFFSET).Patch({ 0x0F, 0x1F, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00 });
});

//-----------------------------------------------------------------------------
// server_local.dll: GetFOVScale (0x4DB7A0) reads client userinfo "cl_fovScale"
//                   and clamps to 1.3f at 0x4DB80B
//-----------------------------------------------------------------------------
ON_DLL_LOAD("server_local.dll", VFovScaleServerBindings, [](CModule& module)
{
	// Inside GetFOVScale (server_local.dll+0x4DB7A0):
	//   0x4DB808: movaps xmm0, xmm1
	//   0x4DB80B: minss  xmm0, [rip+0x50E915] (0x9EA128 = 1.3f)
	//   0x4DB813: add    rsp, 28h; ret
	s_pServerGetFovScaleMinss = Module_CheckedRVA(module, 0x4DB808,
		"0F 28 C1 F3 0F 5D 05 15 E9 50 00 48 83 C4 28 C3");

	LogVarAdr("server GetFOVScale minss", s_pServerGetFovScaleMinss);
});

ON_DLL_LOAD_RELIESON("server_local.dll", VFovScaleServerPatches, VFovScaleServerBindings, [](CModule&)
{
	// NOP the 8-byte 'minss xmm0, [0x9EA128]' (1.3f) instead of patching
	// 0x9EA128, which is shared by unrelated code at 0x40765B and 0x4700FC.
	s_pServerGetFovScaleMinss.Offset(GETFOVSCALE_MINSS_OFFSET).Patch({ 0x0F, 0x1F, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00 });
});

//-----------------------------------------------------------------------------
// Purpose: clamps server-side GetFOVScale (from untrusted client userinfo
//          "cl_fovScale") to [1.0, 1.7] after removing the 1.3f minss
//-----------------------------------------------------------------------------
DECLARE_HOOK(ServerPlayer_GetFOVScale, "server_local.dll + 0x4DB7A0 : 48 83 EC 28 48 8B 51 40 48 85 D2 74 26 48 8B 05",
	[](auto& hook, void* pPlayer) -> float
{
	const float flScale = hook.Original(pPlayer);
	if (!std::isfinite(flScale) || flScale < CL_FOVSCALE_MIN)
		return CL_FOVSCALE_MIN;

	return flScale > CL_FOVSCALE_MAX ? CL_FOVSCALE_MAX : flScale;
});
