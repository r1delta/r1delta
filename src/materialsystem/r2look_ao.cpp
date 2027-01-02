//=============================================================================//
//
// Purpose: Optional shader-pack AO backend, native HBAO+ parameter tuning
//          and pack-scoped specular occlusion. With no matching pack the
//          native RenderAO arguments and shader selection remain unchanged.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/convar.h"
#include "engine/modelloader.h"
#include "materialsystem/shaderapidx11/shaderdevicedx11.h"
#include "materialsystem/r2look_ao_internal.h"
#include "materialsystem/shaderpacks.h"
#include "game/client/r2look_dof.h"
#include "security/command_policy.h"
#include "security/guard.h"

constexpr unsigned GFSDK_RENDER_MASK_AO = 3;   // r_hbaoDebugModeOverride default: plain AO
constexpr int AO_BLUR_FORCE_2PX = 0;           // GFSDK_SSAO_BLUR_RADIUS_2 / _4 / _8
constexpr int AO_BLUR_FORCE_4PX = 1;
constexpr int AO_BLUR_FORCE_8PX = 2;
constexpr int AO_TECH_MAX = 3;
constexpr char AO_DUMP_DEFAULT_PATH[] = "r1delta\\r2look\\depth_dump.r2d";


static void R2LookAo_OnShaderCvarChanged(IConVar* pVar, const char* pszOldValue, float flOldValue, ChangeUserData_t pUserData);

static ConVar r2port_sso("r2port_sso", "1", FCVAR_RELEASE,
	"Allow the selected shader pack's specular occlusion. Does not enable a shader pack.",
	&R2LookAo_OnShaderCvarChanged);
static ConVar r2port_lm_bicubic("r2port_lm_bicubic", "1", FCVAR_RELEASE,
	"Allow the selected shader pack's bicubic lightmaps. Does not enable a shader pack.",
	&R2LookAo_OnShaderCvarChanged);
static ConVar r2port_sso_strength("r2port_sso_strength", "0.5", FCVAR_RELEASE | FCVAR_ARCHIVE_PLAYERPROFILE,
	"0..1 = how strongly full AO occlusion removes the env reflection (0.5 halves it).", true, 0.0f, true, 1.0f);
static ConVar r2port_sso_debug("r2port_sso_debug", "0", FCVAR_RELEASE,
	"Test aid: full occlusion everywhere (env reflection of every patched shader scaled by 1 - r2port_sso_strength).");
static ConVar r2port_ao_timing("r2port_ao_timing", "0", FCVAR_RELEASE,
	"1 = log the GPU time of the AO pass and the composite and the CPU time of the HBAO+ wrapper every 240 frames; 2 = CPU only.");
static ConVar r2port_ao_blur("r2port_ao_blur", "0", FCVAR_RELEASE | FCVAR_ARCHIVE_PLAYERPROFILE,
	"0 = r_hbaoBlurRadius decides, 2 / 4 / 8 = force the HBAO+ blur radius in pixels.");
static ConVar r2port_ao_detail("r2port_ao_detail", "0", FCVAR_RELEASE | FCVAR_ARCHIVE_PLAYERPROFILE,
	"0 = off (stock DetailAO 0). 0.2 to 1 adds HBAO+ detail AO (finer contact shadows).", true, 0.0f, false, 0.0f);
static ConVar r2port_ao_luma("r2port_ao_luma", "0.35", FCVAR_RELEASE | FCVAR_ARCHIVE_PLAYERPROFILE,
	"0 = stock multiply. 0..1 = fade the AO out on bright (sunlit) pixels to prevent dark halos.", true, 0.0f, true, 1.0f);
static ConVar r2port_ao_luma_lo("r2port_ao_luma_lo", "0.05", FCVAR_RELEASE | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Linear scene luma below which r2port_ao_luma leaves the AO untouched.", true, 0.0f, true, 4.0f);
static ConVar r2port_ao_luma_hi("r2port_ao_luma_hi", "0.55", FCVAR_RELEASE | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Linear scene luma above which r2port_ao_luma removes the AO completely.", true, 0.0f, true, 4.0f);
static ConVar r2port_ao_tech("r2port_ao_tech", "2", FCVAR_RELEASE | FCVAR_ARCHIVE_PLAYERPROFILE,
	"AO backend on converted maps: 0 = NVIDIA HBAO+ (stock), 1 = XeGTAO high quality full resolution, 2 = XeGTAO high half resolution (default), "
	"3 = XeGTAO medium half resolution. Needs r_hbaoEnabled 1 and a feature level 11_0 device; falls back cleanly to HBAO+ on any failure.",
	true, 0.0f, true, static_cast<float>(AO_TECH_MAX));
static ConVar r2port_ao_radius("r2port_ao_radius", "0", FCVAR_RELEASE | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Override the AO radius in metres (0 = r_hbaoRadius).", true, 0.0f, false, 0.0f);
static ConVar r2port_ao_intensity("r2port_ao_intensity", "0", FCVAR_RELEASE | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Override the AO intensity (0 = r_hbaoIntensity).", true, 0.0f, false, 0.0f);
static ConVar r2port_ao_exponent("r2port_ao_exponent", "0", FCVAR_RELEASE | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Override the AO power exponent (0 = r_hbaoExponent).", true, 0.0f, false, 0.0f);

typedef int(__fastcall* GfsdkRenderAo_t)(void* thisptr, ID3D11DeviceContext* pContext, const void* pInput, const void* pParams,
	ID3D11RenderTargetView* pTarget, unsigned nMask);

static GfsdkRenderAo_t s_pfnRenderAo = nullptr;
static std::atomic<bool> s_bDumpRequest = false;
static std::string s_svDumpPath;
static std::mutex s_DumpPathMutex;

// Render thread state.
static ID3D11ShaderResourceView* s_pPendingOcclusion = nullptr;
static ID3D11ShaderResourceView* s_pBoundOcclusion = nullptr;
static std::atomic<unsigned long long> s_nRenderAoCalls = 0;
static std::atomic<unsigned long long> s_nWrapperCalls = 0;
static std::atomic<unsigned> s_nOccKept = 0;       // still at t31 when the next wrapper call starts
static std::atomic<unsigned> s_nOccLost = 0;       // replaced or unbound by the engine in between
static std::atomic<unsigned> s_nForeignT31 = 0;    // something other than us at t31 before we bound it
static bool s_bLoggedFirst = false;

static void R2LookAo_OnShaderCvarChanged(IConVar*, const char*, float, ChangeUserData_t)
{
	R2LookAo_SetLiveShaderPatches(r2port_sso.GetBool(), r2port_lm_bicubic.GetBool());
}

static int R2LookAo_BlurOverride(void)
{
	switch (r2port_ao_blur.GetInt())
	{
	case 2: return AO_BLUR_FORCE_2PX;
	case 4: return AO_BLUR_FORCE_4PX;
	case 8: return AO_BLUR_FORCE_8PX;
	default: return -1;
	}
}

// Author declarations own style selection; cvars can only tune a selected pack.
static bool R2LookAo_SsoActive(void)
{
	const ShaderPackSettings_t* const pPack = ShaderPacks_GetActive();
	return pPack && pPack->bSso && ShaderPacks_HasRole("ao_composite")
		&& r2port_sso.GetBool() && r2port_sso_strength.GetFloat() > 0.0f;
}

static bool R2LookAo_AnyEnabled(void)
{
	return ShaderPacks_GetActive() && (R2LookAo_SsoActive() || r2port_ao_timing.GetInt() != 0 || R2LookAo_BlurOverride() >= 0 || r2port_ao_detail.GetFloat() > 0.0f
		|| r2port_ao_luma.GetFloat() > 0.0f || r2port_ao_tech.GetInt() != 0 || r2port_ao_radius.GetFloat() > 0.0f
		|| r2port_ao_intensity.GetFloat() > 0.0f || r2port_ao_exponent.GetFloat() > 0.0f || s_bDumpRequest.load(std::memory_order_relaxed));
}

//-----------------------------------------------------------------------------
// Purpose: GFSDK RenderAO's native body, shared by the context's jump thunk.
//-----------------------------------------------------------------------------
DECLARE_HOOK(R2LookAo_RenderAo, "GFSDK_SSAO.win64.dll + 0xFA40 : 40 53 57 48 81 EC 68 01 00 00",
	&s_pfnRenderAo, [](void* thisptr, ID3D11DeviceContext* pContext, const void* pInput, const void* pParams,
		ID3D11RenderTargetView* pTarget, unsigned nMask) -> int
{
	if (!pContext || !pInput || !pParams || !pTarget || nMask != GFSDK_RENDER_MASK_AO || !R2LookAo_AnyEnabled())
		return s_pfnRenderAo(thisptr, pContext, pInput, pParams, pTarget, nMask);

	s_nRenderAoCalls.fetch_add(1, std::memory_order_relaxed);

	if (s_bDumpRequest.exchange(false))
	{
		std::lock_guard<std::mutex> lock(s_DumpPathMutex);
		R2LookAo_DumpDepth(pContext, pInput, s_svDumpPath.c_str());
	}

	alignas(16) uint8 params[R2LOOKAO_PARAM_BYTES];
	memcpy(params, pParams, sizeof(params));
	float* const pFloats = reinterpret_cast<float*>(params);

	const int nTech = std::clamp(r2port_ao_tech.GetInt(), 0, AO_TECH_MAX);
	const bool bWillTryXeGtao = nTech > 0 && !R2LookAo_XeGtaoFailed();

	const int nBlur = R2LookAo_BlurOverride();
	if (nBlur >= 0)
		reinterpret_cast<int*>(params)[R2LOOKAO_PARAM_BLUR] = nBlur;
	if (r2port_ao_detail.GetFloat() > 0.0f)
		pFloats[R2LOOKAO_PARAM_DETAIL] = r2port_ao_detail.GetFloat();
	if (r2port_ao_radius.GetFloat() > 0.0f)
		pFloats[R2LOOKAO_PARAM_RADIUS] = r2port_ao_radius.GetFloat();
	else if (bWillTryXeGtao)
		pFloats[R2LOOKAO_PARAM_RADIUS] = std::clamp(pFloats[R2LOOKAO_PARAM_RADIUS], 0.65f, 1.35f);
	if (r2port_ao_intensity.GetFloat() > 0.0f)
		pFloats[R2LOOKAO_PARAM_INTENSITY] = r2port_ao_intensity.GetFloat();
	if (r2port_ao_exponent.GetFloat() > 0.0f)
		pFloats[R2LOOKAO_PARAM_EXPONENT] = r2port_ao_exponent.GetFloat();
	else if (bWillTryXeGtao && r2port_ao_intensity.GetFloat() <= 0.0f)
	{
		// Match Apex gtao_intensity (~1.65 -> effective power ~1.85) so interiors stay readable
		// and contact shadows ground props cleanly without crushing corners or foliage.
		constexpr float XE_GTAO_DEFAULT_EXPONENT = 1.85f;
		pFloats[R2LOOKAO_PARAM_EXPONENT] = std::min(pFloats[R2LOOKAO_PARAM_EXPONENT], XE_GTAO_DEFAULT_EXPONENT);
	}
	R2LookAoComposite_t composite;
	composite.flLuma = r2port_ao_luma.GetFloat();
	composite.flLumaLo = r2port_ao_luma_lo.GetFloat();
	composite.flLumaHi = r2port_ao_luma_hi.GetFloat();
	composite.flSsoStrength = R2LookAo_SsoActive() ? r2port_sso_strength.GetFloat() : 0.0f;
	composite.bSsoDebug = r2port_sso_debug.GetBool();

	const int nTiming = r2port_ao_timing.GetInt();
	R2LookAoTimingSlot_t* const pSlot = nTiming == 1 ? R2LookAo_BeginTiming(pContext) : nullptr;

	// Redirect the AO into our texture whenever something needs its value.
	bool bComposite = (composite.flLuma > 0.0f || composite.flSsoStrength > 0.0f || (nTech > 0 && !R2LookAo_XeGtaoFailed()))
		&& R2LookAo_EnsureComposite(pContext, pTarget);

	D3D11_VIEWPORT viewport = {};
	if (bComposite)
	{
		UINT nViewports = 1;
		pContext->RSGetViewports(&nViewports, &viewport);
		bComposite = nViewports != 0;
	}

	LARGE_INTEGER start = {}, end = {};
	int nResult = 0;

	if (bComposite)
	{
		const float white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
		pContext->ClearRenderTargetView(R2LookAo_GetAoTarget(), white);

		const bool bXeGtao = nTech > 0 && viewport.TopLeftX == 0.0f && viewport.TopLeftY == 0.0f
			&& R2LookAo_RunXeGtao(pContext, pInput, pFloats, viewport, nTech, nTiming != 0);

		if (!bXeGtao)
		{
			// Restore original HBAO+ params if XeGTAO fell back so HBAO+ runs with native/user-requested tuning.
			if (bWillTryXeGtao)
			{
				memcpy(params, pParams, sizeof(params));
				if (nBlur >= 0)
					reinterpret_cast<int*>(params)[R2LOOKAO_PARAM_BLUR] = nBlur;
				if (r2port_ao_detail.GetFloat() > 0.0f)
					pFloats[R2LOOKAO_PARAM_DETAIL] = r2port_ao_detail.GetFloat();
				if (r2port_ao_radius.GetFloat() > 0.0f)
					pFloats[R2LOOKAO_PARAM_RADIUS] = r2port_ao_radius.GetFloat();
				if (r2port_ao_intensity.GetFloat() > 0.0f)
					pFloats[R2LOOKAO_PARAM_INTENSITY] = r2port_ao_intensity.GetFloat();
				if (r2port_ao_exponent.GetFloat() > 0.0f)
					pFloats[R2LOOKAO_PARAM_EXPONENT] = r2port_ao_exponent.GetFloat();
			}
			QueryPerformanceCounter(&start);
			nResult = s_pfnRenderAo(thisptr, pContext, pInput, params, R2LookAo_GetAoTarget(), nMask);
			QueryPerformanceCounter(&end);
		}
		R2LookAo_MarkAoDone(pContext, pSlot);

		if (nResult == 0)
			s_pPendingOcclusion = R2LookAo_DrawComposite(pContext, pTarget, viewport, composite);
		else
			R2LookAo_BreakComposite("HBAO+ RenderAO returned an error with the redirected target");
	}
	else
	{
		QueryPerformanceCounter(&start);
		nResult = s_pfnRenderAo(thisptr, pContext, pInput, params, pTarget, nMask);
		QueryPerformanceCounter(&end);
		R2LookAo_MarkAoDone(pContext, pSlot);
	}

	if (nTiming != 0 && end.QuadPart)
		R2LookAo_AddCpuDll(end.QuadPart - start.QuadPart);

	R2LookAo_EndTiming(pContext, pSlot, bComposite);

	if (!s_bLoggedFirst)
	{
		s_bLoggedFirst = true;
		Msg(eDLL_T::MS, "r2port_ao: first RenderAO through the hook (sso=%d tech=%d luma=%.2f composite=%d)\n",
			composite.flSsoStrength > 0.0f ? 1 : 0, nTech, composite.flLuma, bComposite ? 1 : 0);
	}

	return nResult;
	}, [] { return !IsDedicated(); });


//-----------------------------------------------------------------------------
// Purpose: binds this frame's occlusion texture at PS t31 once the wrapper
//          restored the engine's state, or unbinds ours
//-----------------------------------------------------------------------------
static void R2LookAo_BindOcclusion(ID3D11DeviceContext* pContext)
{
	if (s_pPendingOcclusion)
	{
		ID3D11ShaderResourceView* pCurrent = nullptr;
		pContext->PSGetShaderResources(R2LOOKAO_OCCLUSION_SLOT, 1, &pCurrent);

		if (pCurrent)
		{
			if (pCurrent != s_pBoundOcclusion && s_nForeignT31.fetch_add(1, std::memory_order_relaxed) == 0)
				Warning(eDLL_T::MS, "r2port_sso: PS t%u held a view of the engine (%p) before the occlusion bind\n", R2LOOKAO_OCCLUSION_SLOT, static_cast<void*>(pCurrent));
			pCurrent->Release();
		}

		ID3D11ShaderResourceView* const pView = s_pPendingOcclusion;
		pContext->PSSetShaderResources(R2LOOKAO_OCCLUSION_SLOT, 1, &pView);
		s_pBoundOcclusion = pView;
	}
	else if (s_pBoundOcclusion)
	{
		ID3D11ShaderResourceView* const pNone = nullptr;
		pContext->PSSetShaderResources(R2LOOKAO_OCCLUSION_SLOT, 1, &pNone);
		s_pBoundOcclusion = nullptr;
	}
}

// Runs only at render boundaries, never in the main-thread level callback.
// Unbind before retiring the views; the context may otherwise retain them.
void R2LookAo_ReconcilePack()
{
	static const ShaderPackSettings_t* s_pFramePack = nullptr;
	const ShaderPackSettings_t* const pPack = ShaderPacks_GetActive();
	if (pPack == s_pFramePack)
		return;
	ID3D11DeviceContext* const pContext = g_ppD3DImmediateContext ? *g_ppD3DImmediateContext : nullptr;
	s_pPendingOcclusion = nullptr;
	if (pContext)
		R2LookAo_BindOcclusion(pContext);
	else
		s_pBoundOcclusion = nullptr;
	R2LookAo_ResetComposite();
	R2LookAo_ResetBackend();
	s_bLoggedFirst = false;
	s_pFramePack = pPack;
}

//-----------------------------------------------------------------------------
// Purpose: HBAO_Render detour
//-----------------------------------------------------------------------------
DECLARE_HOOK(HBAO_Render, "materialsystem_dx11.dll + 0x6CD50 : 48 8B C4 55 48 8D A8 A8 F7 FF FF 48 81 EC 50 09 00 00",
	[](auto& hook) -> void
{
	R2LookAo_ReconcilePack();
	s_nWrapperCalls.fetch_add(1, std::memory_order_relaxed);
	ID3D11DeviceContext* const pContext = *g_ppD3DImmediateContext;
	if (g_ppD3DDevice && *g_ppD3DDevice && pContext)
		R2LookDof_CaptureWorldDepth(*g_ppD3DDevice, pContext);

	if (s_pBoundOcclusion && pContext)
	{
		ID3D11ShaderResourceView* pCurrent = nullptr;
		pContext->PSGetShaderResources(R2LOOKAO_OCCLUSION_SLOT, 1, &pCurrent);
		(pCurrent == s_pBoundOcclusion ? s_nOccKept : s_nOccLost).fetch_add(1, std::memory_order_relaxed);
		if (pCurrent)
			pCurrent->Release();
	}

	s_pPendingOcclusion = nullptr;

	const bool bTiming = ShaderPacks_GetActive() && r2port_ao_timing.GetInt() != 0;
	LARGE_INTEGER start = {}, end = {};
	if (bTiming)
		QueryPerformanceCounter(&start);

	hook.Original();

	if (pContext)
		R2LookAo_BindOcclusion(pContext);

	if (bTiming)
	{
		QueryPerformanceCounter(&end);
		R2LookAo_AddCpuWrapper(end.QuadPart - start.QuadPart);
	}
}, [] { return !IsDedicated(); });

//-----------------------------------------------------------------------------
// Purpose: console
//-----------------------------------------------------------------------------
static void R2LookAo_Status_f(const CCommand&)
{
	Msg(eDLL_T::MS, "r2port_ao: build check: HBAO_Render 0x6CD50 bytes ok, GFSDK RenderAO 0xFA40 bytes ok; hook: RenderAO detour=%d wrapper calls=%llu hooked RenderAO calls=%llu "
		"composite broken=%d xegtao=%s tech=%d timing=%d blur=%d detail=%.2f luma=%.2f (lo %.2f hi %.2f) radius=%.2f intensity=%.2f exponent=%.2f\n",
		s_pfnRenderAo ? 1 : 0,
		s_nWrapperCalls.load(), s_nRenderAoCalls.load(), R2LookAo_IsCompositeBroken() ? 1 : 0, R2LookAo_XeGtaoState(),
		r2port_ao_tech.GetInt(), r2port_ao_timing.GetInt(), r2port_ao_blur.GetInt(), r2port_ao_detail.GetFloat(), r2port_ao_luma.GetFloat(),
		r2port_ao_luma_lo.GetFloat(), r2port_ao_luma_hi.GetFloat(), r2port_ao_radius.GetFloat(), r2port_ao_intensity.GetFloat(), r2port_ao_exponent.GetFloat());
	char szLevel[MAX_PATH];
	CModelLoader::GetLevelName(szLevel, sizeof(szLevel));
	const ShaderPackSettings_t* const pPack = ShaderPacks_GetActive();
	Msg(eDLL_T::MS, "r2port_sso: pack=%s live=%d active=%d strength=%.2f debug=%d level=%s converted=%d occlusion bound=%d kept=%u lost=%u foreign t31=%u\n",
		pPack ? pPack->svId.c_str() : "native", r2port_sso.GetBool() ? 1 : 0, R2LookAo_SsoActive() ? 1 : 0,
		r2port_sso_strength.GetFloat(), r2port_sso_debug.GetBool() ? 1 : 0, szLevel, CModelLoader::IsConvertedLevel() ? 1 : 0,
		s_pBoundOcclusion ? 1 : 0, s_nOccKept.load(), s_nOccLost.load(), s_nForeignT31.load());
	Msg(eDLL_T::MS, "r2port_lm_bicubic: declared=%d live=%d\n", pPack && pPack->bBicubic ? 1 : 0, r2port_lm_bicubic.GetBool() ? 1 : 0);
	R2LookAo_PrintShaderStatus();
	R2LookAo_PrintLastTiming();
}

static void R2LookAo_Dump_f(const CCommand& args)
{
	std::string svPath = AO_DUMP_DEFAULT_PATH;
	if (args.ArgC() > 1 && args.Arg(1)[0])
	{
		if (!Sec_GuardDisabled("file_write_path") && !SecFile_IsSafePlainBaseName(args.Arg(1)))
		{
			Sec_Refused("file_write_path", "r2port_ao_dump '%.64s' refused (plain filename required)", args.Arg(1));
			return;
		}
		svPath = std::string("r1delta\\r2look\\") + args.Arg(1);
	}
	{
		std::lock_guard<std::mutex> lock(s_DumpPathMutex);
		s_svDumpPath = std::move(svPath);
	}
	s_bDumpRequest = true;
	Msg(eDLL_T::MS, "r2port_ao_dump: armed, the next HBAO+ call writes the depth input (r_hbaoEnabled must be 1)\n");
}

static void R2LookAo_Probe_f(const CCommand&)
{
	R2LookAo_RequestProbe();
	Msg(eDLL_T::MS, "r2port_sso_probe: armed, the next frame with r2port_sso active logs the occlusion and AO textures\n");
}

static ConCommand r2port_ao_status("r2port_ao_status", &R2LookAo_Status_f, "Print the r2_ao build check, hook state, shader patch counters and the last timing.", FCVAR_RELEASE);
static ConCommand r2port_ao_dump("r2port_ao_dump", &R2LookAo_Dump_f, "Write the next frame's HBAO+ depth input under r1delta\\r2look\\ (default depth_dump.r2d, or the basename given).", FCVAR_RELEASE | FCVAR_CHEAT);
static ConCommand r2port_sso_probe("r2port_sso_probe", &R2LookAo_Probe_f, "Test aid: the next frame logs min/mean/max of the r2port_sso occlusion texture and of the AO texture.", FCVAR_RELEASE);

ON_DLL_LOAD_CLIENT("materialsystem_dx11.dll", VR2LookAoPatches, [](CModule&)
{
	R2LookAo_SetLiveShaderPatches(r2port_sso.GetBool(), r2port_lm_bicubic.GetBool());
	ShaderDevice_AddShutdownCallback([]
	{
		// Unbind the occlusion texture while its native context still lives.
		ID3D11DeviceContext* const pContext = g_ppD3DImmediateContext ? *g_ppD3DImmediateContext : nullptr;
		if (pContext && s_pBoundOcclusion)
		{
			ID3D11ShaderResourceView* const pNone = nullptr;
			pContext->PSSetShaderResources(R2LOOKAO_OCCLUSION_SLOT, 1, &pNone);
		}
		s_pPendingOcclusion = nullptr;
		s_pBoundOcclusion = nullptr;
	});
});
