//=============================================================================//
//
// Purpose: Shared declarations of the r2_ao files (r2port_sso,
//          r2port_lm_bicubic, r2port_ao_*): the per-call settings the HBAO+
//          hooks pass down, the AO composite, the XeGTAO backend, the GPU
//          timer and the pixel shader twins.
//
//=============================================================================//
#ifndef MATERIALSYSTEM_R2LOOK_AO_INTERNAL_H
#define MATERIALSYSTEM_R2LOOK_AO_INTERNAL_H

#include "tier0/platform.h"

#include <d3d11.h>
#include <algorithm>

// Pixel shader slot of the occlusion texture the r2port_sso patched shaders
// read with 'ld' at SV_Position (unbound = 0 = no occlusion).
constexpr UINT R2LOOKAO_OCCLUSION_SLOT = 31;

// GFSDK_SSAO_InputData_D3D11 as TFO's wrapper (materialsystem 0x6CD50) fills it.
constexpr size_t R2LOOKAO_INPUT_PROJECTION_OFFSET = 8;   // const float* projection
constexpr size_t R2LOOKAO_INPUT_LAYOUT_OFFSET = 16;      // int matrix layout
constexpr size_t R2LOOKAO_INPUT_METERS_OFFSET = 20;      // float metersToViewSpaceUnits (39.0)
constexpr size_t R2LOOKAO_INPUT_DEPTH_OFFSET = 24;       // ID3D11ShaderResourceView* depth

// GFSDK_SSAO_Parameters: 96 bytes; float [0] radius, [2] detail AO,
// [3] power intensity, [4] power exponent; int [9] blur radius enum.
constexpr size_t R2LOOKAO_PARAM_BYTES = 96;
constexpr int R2LOOKAO_PARAM_RADIUS = 0;
constexpr int R2LOOKAO_PARAM_DETAIL = 2;
constexpr int R2LOOKAO_PARAM_INTENSITY = 3;
constexpr int R2LOOKAO_PARAM_EXPONENT = 4;
constexpr int R2LOOKAO_PARAM_BLUR = 9;

struct R2LookAoComposite_t
{
	float flLuma;          // r2port_ao_luma (0 = stock multiply)
	float flLumaLo;
	float flLumaHi;
	float flSsoStrength;   // 0 = no occlusion texture
	bool bSsoDebug;
};

//-----------------------------------------------------------------------------
// Render-boundary retirement on pack/map change, including a return to menu.
void R2LookAo_ReconcilePack();
void R2LookAo_ResetComposite();
void R2LookAo_ResetBackend();

// r2look_ao_composite.cpp
//-----------------------------------------------------------------------------
// Builds or resizes the AO, scene copy and occlusion textures for this target.
// False = composite disabled for good (stock path).
bool R2LookAo_EnsureComposite(ID3D11DeviceContext* pContext, ID3D11RenderTargetView* pTarget);
bool R2LookAo_IsCompositeBroken(void);
void R2LookAo_BreakComposite(const char* pszReason);
ID3D11RenderTargetView* R2LookAo_GetAoTarget(void);
ID3D11UnorderedAccessView* R2LookAo_GetAoUav(void);
// Multiplies the AO into the scene (or the luma composite) and, with SSO,
// writes the occlusion texture; returns that texture's view (null without SSO).
ID3D11ShaderResourceView* R2LookAo_DrawComposite(ID3D11DeviceContext* pContext, ID3D11RenderTargetView* pTarget,
	const D3D11_VIEWPORT& viewport, const R2LookAoComposite_t& settings);
void R2LookAo_RequestProbe(void);

//-----------------------------------------------------------------------------
// r2look_ao_backend.cpp
//-----------------------------------------------------------------------------
// XeGTAO instead of GFSDK RenderAO into the composite's AO texture. False =
// HBAO+ must run (the backend disables itself after a failure).
bool R2LookAo_RunXeGtao(ID3D11DeviceContext* pContext, const void* pInput, const float* pParams,
	const D3D11_VIEWPORT& viewport, const int nTech, const bool bLogTiming);
bool R2LookAo_XeGtaoFailed(void);
const char* R2LookAo_XeGtaoState(void);
// r2port_ao_dump: writes the HBAO+ depth input of this call.
void R2LookAo_DumpDepth(ID3D11DeviceContext* pContext, const void* pInput, const char* pszPath);

//-----------------------------------------------------------------------------
// r2look_ao_timing.cpp
//-----------------------------------------------------------------------------
struct R2LookAoTimingSlot_t;
R2LookAoTimingSlot_t* R2LookAo_BeginTiming(ID3D11DeviceContext* pContext);
void R2LookAo_MarkAoDone(ID3D11DeviceContext* pContext, R2LookAoTimingSlot_t* pSlot);
void R2LookAo_EndTiming(ID3D11DeviceContext* pContext, R2LookAoTimingSlot_t* pSlot, const bool bComposite);
void R2LookAo_AddCpuDll(const long long nTicks);
void R2LookAo_AddCpuWrapper(const long long nTicks);
void R2LookAo_PrintLastTiming(void);

//-----------------------------------------------------------------------------
// r2look_ao_shaders.cpp
//-----------------------------------------------------------------------------
// Live state: which patched twins draws use.
void R2LookAo_SetLiveShaderPatches(const bool bSso, const bool bLightmapBicubic);
void R2LookAo_PrintShaderStatus(void);
// Called on the native render-thread snapshot-reset boundary, before the
// shader manager purges unused stock objects. No borrowed stock keys survive.
void R2LookAo_ClearShaderTwins();

#endif // MATERIALSYSTEM_R2LOOK_AO_INTERNAL_H
