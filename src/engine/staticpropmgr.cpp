#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/convar.h"
#include "engine/gl_model_private.h"
#include "engine/modelloader.h"
#include "engine/staticpropmgr.h"
#include "engine/r2look_propdraw_filter.h"
#include "engine/wide_staticprops.h"
#include <algorithm>


constexpr float PROP_FADE_SCALE_MIN = 0.25f;
constexpr float PROP_FADE_SCALE_MAX = 8.0f;

static void R2LookPropFade_ScaleChanged(IConVar* pVar, const char* pszOldValue, float flOldValue, ChangeUserData_t pUserData);

static ConVar r2port_prop_fade_scale("r2port_prop_fade_scale", "2.25", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Fade distance scale of static props on converted Titanfall 2 / Apex maps (Titanfall 2 model draw distance: "
	"1 Normal, 1.5 Far, 2.25 Very Far). Stock maps are unchanged. Applies to the loaded level at once.",
	true, PROP_FADE_SCALE_MIN, true, PROP_FADE_SCALE_MAX, &R2LookPropFade_ScaleChanged);

// Scale baked into the props of the current level: 1 on a stock level.
static std::atomic<float> s_flAppliedScale{ 1.0f };
static std::atomic<bool> s_bLevelConverted{ false };
static std::atomic<int> s_nScaledProps{ 0 };

float R2LookPropFade_GetAppliedScale()
{
	return s_flAppliedScale.load(std::memory_order_relaxed);
}

static float R2LookPropFade_CvarScale(void)
{
	const float flScale = r2port_prop_fade_scale.GetFloat();
	if (!std::isfinite(flScale))
		return 1.0f;
	return std::clamp(flScale, PROP_FADE_SCALE_MIN, PROP_FADE_SCALE_MAX);
}

static CStaticProp* R2LookPropFade_GetProps(int& nCount)
{
	nCount = g_pStaticPropMgr->GetPropCount();
	return g_pStaticPropMgr->GetProps();
}

//-----------------------------------------------------------------------------
// Purpose: a level's BSP is requested: decide its scale before any prop loads
//-----------------------------------------------------------------------------
static void R2LookPropFade_LevelRequested(const char* const pszMapName, const bool bConverted)
{
	s_bLevelConverted.store(bConverted);
	s_flAppliedScale.store(bConverted ? R2LookPropFade_CvarScale() : 1.0f);
	s_nScaledProps.store(0);

	if (bConverted)
		Msg(eDLL_T::ENGINE, "Converted map %s: static prop fade distance scale %.2f (r2port_prop_fade_scale)\n",
			pszMapName, s_flAppliedScale.load());
}

bool CStaticProp::Init(const int nIndex, const void* const pRecord, void* const pModel)
{
	const bool bResult = v_CStaticProp__Init(this, nIndex, pRecord, pModel);

	const float flScale = s_flAppliedScale.load(std::memory_order_relaxed);
	if (flScale != 1.0f)
	{
		FadeDistanceSquared() *= flScale * flScale;
		s_nScaledProps.fetch_add(1, std::memory_order_relaxed);
	}
	return bResult;
}

//-----------------------------------------------------------------------------
// Purpose: the convar changed while a converted level is loaded: rescale the
//          baked fade distances by new / applied
//-----------------------------------------------------------------------------
static void R2LookPropFade_ScaleChanged(IConVar* /*pVar*/, const char* /*pszOldValue*/, float /*flOldValue*/, ChangeUserData_t /*pUserData*/)
{
	if (IsDedicated() || !s_bLevelConverted.load())
		return;

	const float flFrom = s_flAppliedScale.load();
	const float flTo = R2LookPropFade_CvarScale();
	if (flFrom == flTo)
		return;

	int nCount = 0;
	CStaticProp* const pProps = R2LookPropFade_GetProps(nCount);
	const float flRatioSq = (flTo / flFrom) * (flTo / flFrom);
	int nScaled = 0;

	if (pProps && nCount > 0 && nCount <= CStaticPropMgr::MAX_STATIC_PROPS)
	{
		for (int i = 0; i < nCount; ++i)
		{
			CStaticProp* const pProp = &pProps[i];
			// Props whose model has not loaded yet are not set up; their Init applies the new scale.
			if (pProp->GetTaggedIndex() != (i | CStaticProp::INDEX_TAG))
				continue;
			pProp->FadeDistanceSquared() *= flRatioSq;
			++nScaled;
		}
	}

	WideStaticProps_RescaleFade(flRatioSq);

	s_flAppliedScale.store(flTo);
	Msg(eDLL_T::ENGINE, "Static prop fade distance scale %.2f -> %.2f on %d of %d native props (+ %u wide props)\n",
		flFrom, flTo, nScaled, nCount, WideStaticProps_GetPropCount());
}

static void R2LookPropFade_Status_f(const CCommand& /*args*/)
{
	char szLevel[MAX_PATH];
	CModelLoader::GetLevelName(szLevel, sizeof(szLevel));

	int nCount = 0;
	const CStaticProp* const pProps = R2LookPropFade_GetProps(nCount);
	Msg(eDLL_T::ENGINE, "R2 prop fade: hook=%s level=%s converted=%d applied=%.3f cvar=%.3f props=%d scaled_at_init=%d\n",
		v_CStaticProp__Init ? "installed" : "not installed", szLevel[0] ? szLevel : "(none)", s_bLevelConverted.load() ? 1 : 0,
		s_flAppliedScale.load(), R2LookPropFade_CvarScale(), nCount, s_nScaledProps.load());

	if (pProps && nCount > 0 && nCount <= CStaticPropMgr::MAX_STATIC_PROPS && pProps->GetTaggedIndex() == CStaticProp::INDEX_TAG)
	{
		const float flFadeSq = pProps->FadeDistanceSquared();
		Msg(eDLL_T::ENGINE, "  prop 0 fade distance %.1f (squared %.1f)\n", std::sqrt(flFadeSq), flFadeSq);
	}
}

static ConCommand r2port_prop_fade_status("r2port_prop_fade_status", R2LookPropFade_Status_f,
	"Show the static prop fade distance scale of the loaded level (r2port_prop_fade_scale)", FCVAR_CLIENTDLL);

ON_DLL_LOAD("engine.dll", VR2LookPropFadeBindings, [](CModule&)
{

	g_pStaticPropMgr = g_EngineDll.Offset(0x6DD590).RCast<CStaticPropMgr*>();

	LogVarAdr("g_StaticPropMgr", g_pStaticPropMgr);
});

ON_DLL_LOAD_CLIENT("engine.dll", VR2LookPropFadePatches, [](CModule&)
{
	CModelLoader::AddLevelCallback(&R2LookPropFade_LevelRequested);
});

DECLARE_HOOK(VR2LookPropFade_v_CStaticProp__Init, "engine.dll + 0x1BBE10 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 54 41 55 41 56 41 57 48 81 EC 60 01 00 00", &v_CStaticProp__Init, &CStaticProp::Init, [] { return !IsDedicated(); });


static std::atomic<uint64> s_nDroppedRequests{ 0 };
static std::atomic<uint64> s_nGuardedCalls{ 0 };
static std::atomic<uint32> s_nLastEntryCount{ 0 };
static std::atomic<bool> s_bReported{ false };

static std::atomic<uint64> s_nDrawCalls{ 0 };
static std::atomic<uint64> s_nRequests{ 0 };
static std::atomic<int> s_nLastPropCount{ 0 };
static std::atomic<int> s_nLastFirstClass{ 0 };
static std::atomic<int> s_nLastSecondClass{ 0 };

int64 CStaticPropMgr::DrawStaticProps(CStaticPropMgr* const pMgr, void* const pList, const void* const pRequests, const unsigned int nCount)
{
	if (!pMgr || !pList || !pRequests || nCount == 0)
		return v_CStaticPropMgr__DrawStaticProps(pMgr, pList, pRequests, nCount);

	const auto* const pDrawList = static_cast<const StaticPropDrawList*>(pList);
	const int nPropCount = pMgr->GetPropCount();
	const int nSecondClass = pMgr->GetSecondClass();
	if (nPropCount <= 0 || nSecondClass < 0 || nSecondClass > nPropCount)
		return v_CStaticPropMgr__DrawStaticProps(pMgr, pList, pRequests, nCount);

	s_nDrawCalls.fetch_add(1, std::memory_order_relaxed);
	s_nRequests.fetch_add(nCount, std::memory_order_relaxed);
	s_nLastPropCount.store(nPropCount, std::memory_order_relaxed);
	s_nLastFirstClass.store(pMgr->GetFirstClass(), std::memory_order_relaxed);
	s_nLastSecondClass.store(nSecondClass, std::memory_order_relaxed);

	PropDrawView_t view;
	view.m_pEntryMap = pDrawList->m_pEntryMap;
	view.m_nBase = pDrawList->GetPropIndexBase();
	view.m_nPropCount = static_cast<uint32>(nPropCount);
	view.m_nSecondClass = static_cast<uint32>(nSecondClass);
	view.m_nEntryCount = pDrawList->m_nEntryCount;
	view.m_nTransEntryCount = pDrawList->m_nTransEntryCount;

	// Preserve the original request array without allocation or copying when
	// every request belongs to this view's initialized translucent map.
	thread_local std::vector<uint8> s_Requests;
	unsigned int nKept = 0;
	if (R2LookPropDraw_FilterRequests(static_cast<const uint8*>(pRequests), nCount, view, s_Requests, nKept))
		return v_CStaticPropMgr__DrawStaticProps(pMgr, pList, pRequests, nCount);

	s_nDroppedRequests.fetch_add(nCount - nKept, std::memory_order_relaxed);
	s_nGuardedCalls.fetch_add(1, std::memory_order_relaxed);
	s_nLastEntryCount.store(view.m_nEntryCount, std::memory_order_relaxed);
	if (!s_bReported.exchange(true))
	{
		Warning(eDLL_T::ENGINE, "Static prop draw: %u of %u requested props have no entry in the view's draw list (%u entries, %u translucent, limit %u); "
			"they are not drawn (r2port_prop_draw_status)\n", nCount - nKept, nCount, view.m_nEntryCount, view.m_nTransEntryCount, DRAW_LIST_MAX_ENTRIES);
	}

	if (nKept == 0)
		return 0;
	return v_CStaticPropMgr__DrawStaticProps(pMgr, pList, s_Requests.data(), nKept);
}

static void R2LookPropDraw_Status_f(const CCommand& /*args*/)
{
	Msg(eDLL_T::ENGINE, "Static prop draw guard: calls with unlisted props %llu of %llu draw calls, props not drawn %llu of %llu requested, last list size %u (limit %u), "
		"prop classes (%d props, request class from %d, entry class from %d)\n",
		static_cast<unsigned long long>(s_nGuardedCalls.load()), static_cast<unsigned long long>(s_nDrawCalls.load()),
		static_cast<unsigned long long>(s_nDroppedRequests.load()), static_cast<unsigned long long>(s_nRequests.load()),
		s_nLastEntryCount.load(), DRAW_LIST_MAX_ENTRIES, s_nLastPropCount.load(), s_nLastFirstClass.load(), s_nLastSecondClass.load());
}

static ConCommand r2port_prop_draw_status("r2port_prop_draw_status", R2LookPropDraw_Status_f,
	"Show how often the static prop draw was asked for props beyond the per-view draw list limit", FCVAR_CLIENTDLL);


DECLARE_HOOK(VR2LookPropDraw_v_CStaticPropMgr__DrawStaticProps, "engine.dll + 0x1BF350 : 44 89 4C 24 20 48 89 54 24 10 48 89 4C 24 08 55 56 57 41 54 41 55 41 56 41 57 B8 A0 50 00 00", &v_CStaticPropMgr__DrawStaticProps, &CStaticPropMgr::DrawStaticProps, [] { return !IsDedicated(); });

//-----------------------------------------------------------------------------
// Purpose: a prop that does not exist is never in range
//-----------------------------------------------------------------------------
bool CStaticPropMgr::DistanceTest(int nProp, const float* vecOrigin, float flMaxDistSqr)
{
	const CStaticProp* const pProps = GetProps();

	if (!pProps)
		return false;

	return CStaticPropMgr__DistanceTest(this, nProp, vecOrigin, flMaxDistSqr);
}



DECLARE_HOOK(VSecRenderStaticProp_CStaticPropMgr__DistanceTest, "engine.dll + 0x1C0210 : 48 83 EC 38 F3 41 0F 10 40 08 0F 29 74 24 20 F3 41 0F 10 30", &CStaticPropMgr__DistanceTest, &CStaticPropMgr::DistanceTest);

// Dedicated props retain collision/model setup, but have no renderer hardware
// data. Init's final material enumeration must not dereference that state.
static CMemory s_pStaticPropRenderDataLookup;
ON_DLL_LOAD("engine.dll", VStaticPropDedicatedBindings, [](CModule&)
{
	s_pStaticPropRenderDataLookup = Module_CheckedRVA(g_EngineDll, 0x1BC277, "48 8B 0D 12 F4 13 02 48 8B 43 30");
	LogVarAdr("g_pStaticPropRenderDataLookup", s_pStaticPropRenderDataLookup);
});
ON_DLL_LOAD_DEDI_RELIESON("engine.dll", VStaticPropDedicatedPatches, VStaticPropDedicatedBindings, [](CModule&)
{
	// Skip only the render-data lookup/material enumeration, to Init's return.
	s_pStaticPropRenderDataLookup.Patch({ 0xE9, 0xAE, 0x00, 0x00, 0x00, 0x90, 0x90 });
});
