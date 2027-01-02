//=============================================================================//
//
// Purpose: Optional shader-pack screenspace post effects.
//
// The active addon owns the HLSL, display lookup and authored parameters.
// Materials are prepared on the main thread and namespaced by generated shader
// identity. The render thread never loads content or finishes a material.
//
// Interfaces use the recovered TFO C++ contracts (docs/re/r2look.md, U15).
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/convar.h"
#include "tier1/cvar.h"
#include "materialsystem/shaderpacks.h"
#include "materialsystem/r2look_hdr_post.h"
#include "engine/host.h"
#include "tier1/KeyValues.h"
#include "game/client/r2look_postfx.h"
#include "game/client/rendertexture.h"

#include "materialsystem/imaterialsystem.h"
#include "materialsystem/imaterialinternal.h"
#include "materialsystem/itexture.h"
#include "tier0/basetypes.h"

#include <algorithm>
static IMaterialSystem** g_ppClientMaterialSystem;


constexpr int CREATE_MATERIAL_CONTEXT = 9;
constexpr MaterialVarHandle_t MATERIAL_VAR_INVALID = -1;
constexpr float SHARPEN_WIDTH_MIN = 1.0f;
constexpr float SHARPEN_WIDTH_MAX = 4.0f;
constexpr unsigned int STATS_FRAMES = 300;

static constexpr const char* const POSTFX_VARS[] = { "$c0_x", "$c0_y", "$c0_z", "$c0_w", "$c1_x", "$c1_y", "$c1_z" };
constexpr int POSTFX_VAR_COUNT = static_cast<int>(ARRAYSIZE(POSTFX_VARS));


constexpr int POSTFX_PROFILE_FLAGS = FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE;
static ConVar r2port_display_curve("r2port_display_curve", "-1", POSTFX_PROFILE_FLAGS,
	"Active shader pack's display curve override: -1 = authored setting, 0..1 = strength. No effect without a matching pack.",
	true, -1.0f, true, 1.0f);
static ConVar r2port_sharpen_amount("r2port_sharpen_amount", "-1", POSTFX_PROFILE_FLAGS,
	"Active shader pack's sharpening override: -1 = authored setting, 0..1 = strength. No effect without a matching pack.",
	true, -1.0f, true, 1.0f);
static ConVar r2port_sharpen_denoise("r2port_sharpen_denoise", "-1", POSTFX_PROFILE_FLAGS,
	"Active shader pack's sharpening noise attenuation: -1 = authored setting, 0..1 = override.", true, -1.0f, true, 1.0f);
static ConVar r2port_sharpen_width("r2port_sharpen_width", "-1", POSTFX_PROFILE_FLAGS,
	"Active shader pack's sharpening tap distance: -1 = authored setting, 1..4 = pixels.", true, -1.0f, true, SHARPEN_WIDTH_MAX);
static ConVar r2port_postfx_stats("r2port_postfx_stats", "0", FCVAR_CLIENTDLL,
	"1: log the average frame time every 300 frames while a matching shader pack is selected.", true, 0.0f, true, 1.0f);
static ConVar r2port_postfx_srgb("r2port_postfx_srgb", "1", FCVAR_CLIENTDLL,
	"Diagnostic: 1 (default) = the pass converts between the sRGB views of the frame and display values; 0 = it treats the "
	"sampled values as display values.", true, 0.0f, true, 1.0f);


// Built on the main thread, published for the render thread; 'flLast' is
// touched by the thread that draws only.
struct R2LookPostFxMaterial_t
{
	IMaterialInternal* pMaterial = nullptr;
	const ShaderPackSettings_t* pPack = nullptr;
	uint64 nGeneration = 0;
	std::string svName;
	MaterialVarHandle_t nVar[POSTFX_VAR_COUNT]{};
	float flLast[POSTFX_VAR_COUNT]{};
};

enum ER2LookPostFxSkip
{
	SKIP_NONE,
	SKIP_VIEW_ORIGIN,
	SKIP_VIEW_SIZE,
	SKIP_HALF_DEST,
	SKIP_TARGET_SIZE,
	SKIP_NO_MATERIAL,
	SKIP_NO_TEXTURE,
	SKIP_NO_CONTEXT,
	SKIP_NOT_READY,
};

static const char* R2LookPostFx_SkipText(const int nReason)
{
	switch (nReason)
	{
	case SKIP_VIEW_ORIGIN: return "the view rectangle does not start at 0,0 (split screen)";
	case SKIP_VIEW_SIZE: return "the view rectangle is empty";
	case SKIP_HALF_DEST: return "the engine_post destination is halved (mat_debug_postprocessing_effects)";
	case SKIP_TARGET_SIZE: return "the render target is not the size of _rt_FullFrameFB or smaller than the view";
	case SKIP_NO_MATERIAL: return "the selected shader pack's material is not usable";
	case SKIP_NO_TEXTURE: return "_rt_FullFrameFB is not available";
	case SKIP_NO_CONTEXT: return "no render context";
	case SKIP_NOT_READY: return "the main thread has not prepared the selected shader pack's material yet";
	default: return "none";
	}
}

static DWORD s_nMainThreadId = 0;
static std::atomic<bool> s_bActive{ false };
static std::atomic<bool> s_bDead{ false };     // fail closed after a fault: never draws again this session
static bool s_bMaterialFailed = false;         // main thread only
static std::atomic<R2LookPostFxMaterial_t*> s_pMaterialSet{ nullptr };
static const ShaderPackSettings_t* s_pPreparedPack = nullptr; // main thread only
static uint64 s_nPreparedGeneration = 0; // main thread only
static std::vector<std::unique_ptr<R2LookPostFxMaterial_t>> s_Materials;
static ConVar* s_pHalfDestVar = nullptr;

static std::atomic<uint64> s_nPasses{ 0 };
static std::atomic<uint64> s_nSkips{ 0 };
static std::atomic<int> s_nLastSkip{ SKIP_NONE };
static std::atomic<unsigned int> s_nSkipLogged{ 0 };

static LARGE_INTEGER s_Frequency{};
static LARGE_INTEGER s_LastFrame{};
static double s_flFrameSumMs = 0.0;
static unsigned int s_nFrameSamples = 0;

static float R2LookPostFx_Clamp01(const float flValue)
{
	return std::isfinite(flValue) ? std::clamp(flValue, 0.0f, 1.0f) : 0.0f;
}

static float R2LookPostFx_Setting(const ConVar& variable, const float flAuthored)
{
	const float flOverride = variable.GetFloat();
	return std::isfinite(flOverride) && flOverride >= 0.0f ? flOverride : flAuthored;
}

static float R2LookPostFx_Curve(const ShaderPackSettings_t& pack)
{
	// When r2look_hdr_post applies the Apex PQ LUT + Frostbite tonemapper inside
	// Engine_Post, suppress the legacy 65-entry R2 display curve so r2port_maps.cfg
	// never stacks two curves on top of each other.
	if (R2LookHdrPost_IsActive())
		return 0.0f;
	return R2LookPostFx_Clamp01(R2LookPostFx_Setting(r2port_display_curve, pack.flDisplayCurve));
}

static float R2LookPostFx_Sharpen(const ShaderPackSettings_t& pack)
{
	return R2LookPostFx_Clamp01(R2LookPostFx_Setting(r2port_sharpen_amount, pack.flSharpenAmount));
}

static bool R2LookPostFx_FindParameters(R2LookPostFxMaterial_t& set)
{
	bool bReady = set.pMaterial->IsPrecached();
	for (int i = 0; i < POSTFX_VAR_COUNT; ++i)
	{
		set.nVar[i] = set.pMaterial->FindVar(POSTFX_VARS[i], 1, 0);
		set.flLast[i] = std::nanf("");
		bReady = bReady && set.nVar[i] != MATERIAL_VAR_INVALID;
	}
	return bReady;
}

static void R2LookPostFx_Reconcile()
{
	const ShaderPackSettings_t* const pPack = ShaderPacks_GetActive();
	const uint64 nGeneration = ShaderPacks_GetMaterialGeneration();
	if (pPack != s_pPreparedPack || nGeneration != s_nPreparedGeneration)
	{
		s_bActive.store(false, std::memory_order_release);
		s_pMaterialSet.store(nullptr, std::memory_order_release);
		s_bMaterialFailed = false;
		s_pPreparedPack = pPack;
		s_nPreparedGeneration = nGeneration;
	}
	const bool bWant = pPack && ShaderPacks_HasRole("postfx")
		&& (R2LookPostFx_Curve(*pPack) > 0.0f || R2LookPostFx_Sharpen(*pPack) > 0.0f || r2port_postfx_stats.GetBool());
	if (bWant && !s_pHalfDestVar && g_pCVar)
		s_pHalfDestVar = g_pCVar->FindVar("mat_debug_postprocessing_effects");
	s_bActive.store(bWant && !s_bDead.load(std::memory_order_relaxed), std::memory_order_release);
}

static void R2LookPostFx_NoteSkip(const int nReason)
{
	s_nSkips.fetch_add(1, std::memory_order_relaxed);
	s_nLastSkip.store(nReason, std::memory_order_relaxed);
	if (nReason == SKIP_NOT_READY)
		return; // normal for the first frame after a change: the main thread prepares the material first

	const unsigned int nBit = 1u << nReason;
	if (!(s_nSkipLogged.fetch_or(nBit) & nBit))
		Warning(eDLL_T::CLIENT, "R2 post effects skipped the pass: %s (reported once per reason)\n", R2LookPostFx_SkipText(nReason));
}

//-----------------------------------------------------------------------------
// Purpose: constructs a generic screenspace material on the main thread.
//-----------------------------------------------------------------------------
static void R2LookPostFx_PrepareMaterial(void)
{
	const ShaderPackSettings_t* const pPack = s_pPreparedPack;
	if (!pPack || s_bMaterialFailed || s_pMaterialSet.load(std::memory_order_acquire))
		return;
	IMaterialSystem* const pMaterials = *g_ppClientMaterialSystem;
	if (!pMaterials)
		return;

	for (const auto& set : s_Materials)
	{
		if (set->pPack == pPack)
		{
			// Native level-boundary ReloadMaterials rebuilt the snapshot; refresh
			// variable handles and force all constants back into the new state.
			if (!set->pMaterial->IsPrecached())
				set->pMaterial->Precache();
			if (!R2LookPostFx_FindParameters(*set))
			{
				s_bMaterialFailed = true;
				Warning(eDLL_T::CLIENT, "Shader pack '%s': postfx material lost its program or parameters after reload; native post pass kept\n",
					pPack->svId.c_str());
				return;
			}
			set->nGeneration = s_nPreparedGeneration;
			s_pMaterialSet.store(set.get(), std::memory_order_release);
			return;
		}
	}

	const char* pszPixel = nullptr;
	const char* pszVertex = nullptr;
	if (!ShaderPacks_GetShader("postfx", &pszPixel, &pszVertex) || !pszPixel)
	{
		s_bMaterialFailed = true;
		Warning(eDLL_T::CLIENT, "Shader pack '%s': postfx program unavailable; native post pass kept\n", pPack->svId.c_str());
		return;
	}
	std::string svPixel = pszPixel;
	if (svPixel.ends_with("_ps40"))
		svPixel.resize(svPixel.size() - 5);
	KeyValues* const values = KeyValues::Create("screenspace_general");
	if (!values)
		return;
	values->FindKey("$pixshader", true)->SetStringValue(svPixel.c_str());
	if (pszVertex)
	{
		std::string svVertex = pszVertex;
		if (svVertex.ends_with("_vs40"))
			svVertex.resize(svVertex.size() - 5);
		values->FindKey("$vertexshader", true)->SetStringValue(svVertex.c_str());
	}
	values->FindKey("$basetexture", true)->SetStringValue("_rt_FullFrameFB");
	values->SetInt("$ignorez", 1);
	values->SetInt("$additive", 0);
	values->SetInt("$linearread_basetexture", 1);
	values->SetInt("$linearwrite", 1);
	for (const char* const pszVar : POSTFX_VARS)
		values->FindKey(pszVar, true)->SetStringValue("0");

	auto set = std::make_unique<R2LookPostFxMaterial_t>();
	set->pPack = pPack;
	set->nGeneration = s_nPreparedGeneration;
	set->svName = "__shaderpacks/postfx/" + svPixel;
	IMaterial* const pMaterial = pMaterials->FindProceduralMaterial(set->svName.c_str(), nullptr, CREATE_MATERIAL_CONTEXT, values);
	if (!IsErrorMaterial(pMaterial))
	{
		set->pMaterial = static_cast<IMaterialInternal*>(pMaterial);
		set->pMaterial->IncrementReferenceCount();
		if (!set->pMaterial->IsPrecached())
			set->pMaterial->Precache();
	}
	const bool bReady = set->pMaterial && R2LookPostFx_FindParameters(*set);
	if (!bReady)
	{
		if (set->pMaterial)
			set->pMaterial->DecrementReferenceCount();
		s_bMaterialFailed = true;
		Warning(eDLL_T::CLIENT, "Shader pack '%s': postfx material '%s' could not be prepared; native post pass kept\n",
			pPack->svId.c_str(), set->svName.c_str());
		return;
	}
	R2LookPostFxMaterial_t* const pSet = set.get();
	s_Materials.push_back(std::move(set));
	s_pMaterialSet.store(pSet, std::memory_order_release);
	Msg(eDLL_T::CLIENT, "Shader pack '%s': postfx material '%s' ready\n", pPack->svId.c_str(), pSet->svName.c_str());
}

static void R2LookPostFx_Stats(const float flCurve, const float flAmount)
{
	if (!r2port_postfx_stats.GetBool())
	{
		s_LastFrame.QuadPart = 0;
		return;
	}

	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	if (s_LastFrame.QuadPart)
	{
		s_flFrameSumMs += static_cast<double>(now.QuadPart - s_LastFrame.QuadPart) * 1000.0 / static_cast<double>(s_Frequency.QuadPart);
		++s_nFrameSamples;
	}
	s_LastFrame = now;
	if (s_nFrameSamples >= STATS_FRAMES)
	{
		const double flAverage = s_flFrameSumMs / s_nFrameSamples;
		Msg(eDLL_T::CLIENT, "R2 post effects stats frames=%u frame_ms=%.3f fps=%.1f curve=%.2f sharpen=%.2f\n",
			s_nFrameSamples, flAverage, 1000.0 / flAverage, flCurve, flAmount);
		s_flFrameSumMs = 0.0;
		s_nFrameSamples = 0;
	}
}

//-----------------------------------------------------------------------------
// Purpose: the extra pass, after engine_post was drawn
//-----------------------------------------------------------------------------
static void R2LookPostFx_Apply(const int* const pView)
{
	const ShaderPackSettings_t* const pPack = ShaderPacks_GetActive();
	if (!pPack)
		return;
	const float flCurve = R2LookPostFx_Curve(*pPack);
	const float flAmount = R2LookPostFx_Sharpen(*pPack);
	R2LookPostFx_Stats(flCurve, flAmount);
	if (flCurve <= 0.0f && flAmount <= 0.0f)
		return;

	if (pView[0] != 0 || pView[1] != 0)
	{
		R2LookPostFx_NoteSkip(SKIP_VIEW_ORIGIN);
		return;
	}
	const int nWidth = pView[2];
	const int nHeight = pView[3];
	if (nWidth <= 0 || nHeight <= 0)
	{
		R2LookPostFx_NoteSkip(SKIP_VIEW_SIZE);
		return;
	}
	if (s_pHalfDestVar && s_pHalfDestVar->GetInt() != 0)
	{
		R2LookPostFx_NoteSkip(SKIP_HALF_DEST);
		return;
	}

	IMaterialSystem* const pMaterials = *g_ppClientMaterialSystem;
	if (!pMaterials)
	{
		R2LookPostFx_NoteSkip(SKIP_NO_CONTEXT);
		return;
	}
	R2LookPostFxMaterial_t* const pSet = s_pMaterialSet.load(std::memory_order_acquire);
	if (!pSet || pSet->pPack != pPack || pSet->nGeneration != ShaderPacks_GetMaterialGeneration())
	{
		R2LookPostFx_NoteSkip(SKIP_NOT_READY);
		return;
	}
	ITexture* const pFrameBuffer = GetFullFrameFrameBufferTexture(0);
	if (!pFrameBuffer)
	{
		R2LookPostFx_NoteSkip(SKIP_NO_TEXTURE);
		return;
	}
	IMatRenderContext* const pContext = pMaterials->GetRenderContext();
	if (!pContext)
	{
		R2LookPostFx_NoteSkip(SKIP_NO_CONTEXT);
		return;
	}
	pContext->BeginRender();

	int nTargetWidth = 0;
	int nTargetHeight = 0;
	pContext->GetRenderTargetDimensions(nTargetWidth, nTargetHeight);
	const int nTextureWidth = pFrameBuffer->GetActualWidth();
	const int nTextureHeight = pFrameBuffer->GetActualHeight();
	if (nTargetWidth != nTextureWidth || nTargetHeight != nTextureHeight || nWidth > nTargetWidth || nHeight > nTargetHeight)
	{
		pContext->EndRender();
		pContext->Release();
		R2LookPostFx_NoteSkip(SKIP_TARGET_SIZE);
		return;
	}

	const float flWidth = R2LookPostFx_Setting(r2port_sharpen_width, pPack->flSharpenWidth);
	const float values[POSTFX_VAR_COUNT] =
	{
		flAmount,
		R2LookPostFx_Clamp01(R2LookPostFx_Setting(r2port_sharpen_denoise, pPack->flSharpenDenoise)),
		std::isfinite(flWidth) ? std::clamp(flWidth, SHARPEN_WIDTH_MIN, SHARPEN_WIDTH_MAX) : SHARPEN_WIDTH_MIN,
		r2port_postfx_srgb.GetInt() == 0 ? 0.0f : 1.0f,
		flCurve,
		static_cast<float>(nWidth),
		static_cast<float>(nHeight),
	};
	for (int i = 0; i < POSTFX_VAR_COUNT; ++i)
	{
		if (!(values[i] == pSet->flLast[i]))
		{
			pSet->pMaterial->SetFloatValue(pSet->nVar[i], values[i]);
			pSet->flLast[i] = values[i];
		}
	}

	Rect_t rect{ 0, 0, nWidth, nHeight };
	pContext->CopyRenderTargetToTextureEx(pFrameBuffer, 0, &rect, &rect);
	pContext->DrawScreenSpaceRectangle(pSet->pMaterial, 0, 0, nWidth, nHeight,
		0.0f, 0.0f, static_cast<float>(nWidth), static_cast<float>(nHeight), nTextureWidth, nTextureHeight, nullptr, 1, 1);

	pContext->EndRender();
	pContext->Release();
	s_nPasses.fetch_add(1, std::memory_order_relaxed);
}

static unsigned long R2LookPostFx_GuardedPrepare(void)
{
	__try
	{
		R2LookPostFx_PrepareMaterial();
		return 0;
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		return GetExceptionCode();
	}
}

static unsigned long R2LookPostFx_GuardedApply(const int* const pView)
{
	__try
	{
		R2LookPostFx_Apply(pView);
		return 0;
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		return GetExceptionCode();
	}
}

void R2LookPostFx_PrepareNativePostPass()
{
	if (s_bActive.load(std::memory_order_relaxed) && GetCurrentThreadId() == s_nMainThreadId)
	{
		if (const unsigned long nFault = R2LookPostFx_GuardedPrepare())
		{
			s_bDead.store(true);
			s_bActive.store(false);
			Warning(eDLL_T::CLIENT, "R2 post effects faulted (exception 0x%08lX) preparing the material; off for this session\n", nFault);
		}
	}

}

void R2LookPostFx_ApplyNativePostPass(const int* const pView)
{
	if (s_bActive.load(std::memory_order_relaxed))
	{
		if (const unsigned long nFault = R2LookPostFx_GuardedApply(pView))
		{
			s_bDead.store(true);
			s_bActive.store(false);
			Warning(eDLL_T::CLIENT, "R2 post effects faulted (exception 0x%08lX) in the post pass; off for this session\n", nFault);
		}
	}
}


static void R2LookPostFx_Status_f(const CCommand& /*args*/)
{
	Msg(eDLL_T::CLIENT, "R2 post effects: hook=%s active=%d dead=%d passes=%llu skipped=%llu last_skip=%s\n",
		s_nMainThreadId ? "installed" : "not installed", s_bActive.load() ? 1 : 0, s_bDead.load() ? 1 : 0,
		static_cast<unsigned long long>(s_nPasses.load()), static_cast<unsigned long long>(s_nSkips.load()), R2LookPostFx_SkipText(s_nLastSkip.load()));
	Msg(eDLL_T::CLIENT, "  r2port_display_curve=%.3f r2port_sharpen_amount=%.3f r2port_sharpen_denoise=%.3f r2port_sharpen_width=%.1f "
		"r2port_postfx_srgb=%d r2port_postfx_stats=%d\n", r2port_display_curve.GetFloat(), r2port_sharpen_amount.GetFloat(),
		r2port_sharpen_denoise.GetFloat(), r2port_sharpen_width.GetFloat(), r2port_postfx_srgb.GetInt(), r2port_postfx_stats.GetInt());
	const R2LookPostFxMaterial_t* const pSet = s_pMaterialSet.load(std::memory_order_acquire);
	Msg(eDLL_T::CLIENT, "  main_thread=%lu material=%s pack=%s\n", s_nMainThreadId,
		pSet ? pSet->svName.c_str() : (s_bMaterialFailed ? "FAILED" : "not loaded yet"),
		ShaderPacks_GetActive() ? ShaderPacks_GetActive()->svId.c_str() : "native");
}

static ConCommand r2port_postfx_status("r2port_postfx_status", R2LookPostFx_Status_f,
	"Show the R2 post effects (display curve, RCAS sharpening) state", FCVAR_CLIENTDLL);

ON_DLL_LOAD_CLIENT("client.dll", VR2LookPostFxBindings, [](CModule&)
{
	g_ppClientMaterialSystem = g_ClientDll.Offset(0xC7D020).RCast<IMaterialSystem**>();
	LogVarAdr("g_pMaterialSystem (client)", g_ppClientMaterialSystem);
});

ON_DLL_LOAD_CLIENT("client.dll", VR2LookPostFxPatches, [](CModule&)
{
	// client.dll is mapped by the thread that runs the game's frame.
	s_nMainThreadId = GetCurrentThreadId();
	QueryPerformanceFrequency(&s_Frequency);
});

ON_DLL_LOAD_CLIENT("engine.dll", R2LookPostFxLifecycle, [](CModule&)
{
	Host_AddFrameCallback([](double) { R2LookPostFx_Reconcile(); });
	Host_AddShutdownCallback([]
	{
		s_bActive.store(false, std::memory_order_release);
		s_pMaterialSet.store(nullptr, std::memory_order_release);
		// Device shutdown runs after native materials have already been freed.
		// Stop new passes and drain queued draws while these references live.
		if (!s_Materials.empty() && g_ppClientMaterialSystem && *g_ppClientMaterialSystem)
			(*g_ppClientMaterialSystem)->Flush();
		for (const auto& set : s_Materials)
			set->pMaterial->DecrementReferenceCount();
		s_Materials.clear();
		s_pPreparedPack = nullptr;
		s_bMaterialFailed = false;
	});
});
