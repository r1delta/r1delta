//=============================================================================//
// Purpose: Repair missing outline materials without writing scene depth or
//          leaking render-target/stencil state into viewmodel rendering.
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "game/client/entglow_fix.h"
#include "game/client/entglow_policy.h"
#include "engine/host.h"
#include "materialsystem/imaterialsystem.h"
#include "materialsystem/imaterial.h"
#include "materialsystem/shaderpacks.h"
#include "shaderapi/ishaderapi.h"
#include "tier1/KeyValues.h"

#include <cstdlib>

static void(*CEntGlowEffect__Init)(CEntGlowEffect*);
static void(*CEntGlowEffect__Render)(CEntGlowEffect*, void*, int, int, int, int);
static void(*CEntGlowEffect__RenderViewModel)(CEntGlowEffect*, void*, int, int, int, int);
static void(*CEntGlowEffect__AddEnt)(CEntGlowEffect*, const uint32*, const char*, bool);

constexpr int ENTGLOW_CREATE_MATERIAL_CONTEXT = 9;
constexpr MaterialVarHandle_t ENTGLOW_MATERIAL_VAR_INVALID = -1;
constexpr ptrdiff_t CLIENT_ENGINE_INTERFACE_RVA = 0xC702D8;
constexpr size_t ENGINE_CLIENT_GET_PLAYLIST_VAR_SLOT = 472 / sizeof(void*);
constexpr ptrdiff_t COMBATCHAR_ENEMY_OUTLINE_ENABLED_OFFSET = 9288;
constexpr ptrdiff_t COMBATCHAR_OUTLINE_ACTIVE_OFFSET = 9290;
constexpr ptrdiff_t COMBATCHAR_OUTLINE_DELAY_OFFSET = 9296;

static IMaterial* s_pFallbackOutlineMats[3] = {};
static uint64 s_nFallbackMaterialGen = 0;
static void** g_ppEntGlowEngineClient = nullptr;

static void EntGlow_ReleaseFallbackMaterials()
{
	for (IMaterial*& pMat : s_pFallbackOutlineMats)
	{
		if (pMat)
		{
			pMat->DecrementReferenceCount();
			pMat = nullptr;
		}
	}
}

static bool EntGlow_ReadEnemyOutlinePlaylistVar()
{
	void* const pEngine = g_ppEntGlowEngineClient ? *g_ppEntGlowEngineClient : nullptr;
	if (!pEngine)
		return true;
	void** const ppVtable = *reinterpret_cast<void***>(pEngine);
	if (!ppVtable)
		return true;
	using GetPlaylistVarFn = const char* (*)(void*, const char*);
	const char* const pszVal = reinterpret_cast<GetPlaylistVarFn>(ppVtable[ENGINE_CLIENT_GET_PLAYLIST_VAR_SLOT])(
		pEngine, "enemy_outline");
	if (!pszVal)
		return true;
	return atoi(pszVal) != 0;
}

static void EntGlow_DisableStencil(IMatRenderContext* pContext)
{
	const ShaderStencilState_t state;
	pContext->SetStencilState(state);
}


// Callers in client.dll (return address RVA after the 6-byte call).
enum EntGlowCallSite : uintptr_t
{
	ENTGLOW_CALL_RENDER_MASK = 0x9006C,
	ENTGLOW_CALL_RENDER_COLOR_TOON = 0x90196,
	ENTGLOW_CALL_RENDER_COLOR_PLAIN = 0x901D8,
	ENTGLOW_CALL_RENDER_HALO = 0x902DA,
	ENTGLOW_CALL_RENDER_COMPOSITE = 0x90395,
	ENTGLOW_CALL_VIEWMODEL_MASK = 0x908D9,
	ENTGLOW_CALL_VIEWMODEL_COLOR = 0x909C5,
	ENTGLOW_CALL_VIEWMODEL_HALO = 0x90ACA,
	ENTGLOW_CALL_VIEWMODEL_COMPOSITE = 0x90B85,
	ENTGLOW_CALL_DRAW_COLOR_A = 0x90F4D,
	ENTGLOW_CALL_DRAW_COLOR_B = 0x90F9F,
};

// The April render context encodes depth-test-on as D3D11_COMPARISON_LESS
// (OverrideDepthEnable forces DepthFunc=LESS). The scene depth target is
// 24-bit D24_UNORM_S8_UINT (materialsystem_dx11.dll+0xCF1B0), so 4/2^24
// breaks identical-vertex z-ties cleanly without letting occluded enemies
// bleed through nearby cover walls (8/2^16 = 1/8192 bled through thin walls).
constexpr float ENTGLOW_FAR_DEPTH = 1.0f - 4.0f / 16777216.0f;
constexpr uint32 ENTGLOW_INTERIOR = 1;

// Queue the color and mask in one draw: only pixels that pass scene depth
// supply blur input. Both blur axes need the entire image; exclude the
// original silhouette only when compositing the result over the scene.
DECLARE_HOOK(EntGlow_SetStencilState,
	"materialsystem_dx11.dll + 0x942F0 : 40 53 48 83 EC 40 0F 10 02 48 8B 99 D8 00 00 00 48 8D 0D 09 24 01 00",
	[](auto& hook, IMatRenderContext* context, const ShaderStencilState_t* native) -> void
{
	const auto caller = reinterpret_cast<uintptr_t>(hook.ReturnAddress()) - g_ClientDll.GetModuleBase();
	ShaderStencilState_t state;
	switch (caller)
	{
	case ENTGLOW_CALL_RENDER_MASK:
	case ENTGLOW_CALL_VIEWMODEL_MASK:
		// Native NEVER/REPLACE marks even hidden geometry. Keep this empty
		// model pass from touching either the color target or the stencil.
		state.m_bEnable = true;
		state.m_CompareFunc = SHADER_STENCILFUNC_NEVER;
		break;
	case ENTGLOW_CALL_RENDER_COLOR_TOON:
	case ENTGLOW_CALL_RENDER_COLOR_PLAIN:
	case ENTGLOW_CALL_VIEWMODEL_COLOR:
	case ENTGLOW_CALL_DRAW_COLOR_A:
	case ENTGLOW_CALL_DRAW_COLOR_B:
		context->OverrideDepthEnable(true, false, true);
		context->DepthRange(0.0f, ENTGLOW_FAR_DEPTH);
		state.m_bEnable = true;
		state.m_PassOp = SHADER_STENCILOP_SET_TO_REFERENCE;
		state.m_nReferenceValue = ENTGLOW_INTERIOR;
		state.m_nWriteMask = ENTGLOW_INTERIOR;
		break;
	case ENTGLOW_CALL_RENDER_HALO:
	case ENTGLOW_CALL_VIEWMODEL_HALO:
		context->DepthRange(0.0f, 1.0f);
		context->OverrideDepthEnable(true, false, false);
		break;
	case ENTGLOW_CALL_RENDER_COMPOSITE:
	case ENTGLOW_CALL_VIEWMODEL_COMPOSITE:
		state.m_bEnable = true;
		state.m_CompareFunc = SHADER_STENCILFUNC_EQUAL;
		state.m_nTestMask = ENTGLOW_INTERIOR;
		state.m_nWriteMask = 0;
		break;
	default:
		hook.Original(context, native);
		return;
	}
	hook.Original(context, &state);
});

static void EntGlow_ReplaceMaterialSlot(IMaterial** ppSlot, IMaterial* pMaterial)
{
	if (!ppSlot || *ppSlot == pMaterial)
		return;
	if (*ppSlot)
		(*ppSlot)->DecrementReferenceCount();
	*ppSlot = pMaterial;
	if (pMaterial)
	{
		pMaterial->IncrementReferenceCount();
		pMaterial->Refresh();
	}
}

static void EntGlow_BindBaseTexture(IMaterial* pMaterial, ITexture* pTexture)
{
	if (!pMaterial || !pTexture)
		return;
	const MaterialVarHandle_t variable = pMaterial->FindVar("$basetexture", 8, 0);
	if (variable != ENTGLOW_MATERIAL_VAR_INVALID)
		pMaterial->SetTextureValue(variable, pTexture);
}

static IMaterial* EntGlow_CreateBlurMaterial(IMaterialSystem* pMaterials, bool vertical)
{
	KeyValues* const values = KeyValues::Create(vertical ? "BlurFilterY" : "BlurFilterX");
	if (!values)
		return nullptr;
	values->FindKey("$basetexture", true)->SetStringValue(vertical ? "_rt_geglowbuff2" : "_rt_geglowbuff1");
	if (vertical)
		values->SetInt("$KERNEL", 1);
	else
		values->FindKey("$bloomscale", true)->SetStringValue("1");
	values->SetInt("$ignorez", 1);
	IMaterial* const material = pMaterials->FindProceduralMaterial(vertical ? "__geglowblury" : "__geglowblurx",
		nullptr, ENTGLOW_CREATE_MATERIAL_CONTEXT, values);
	return IsErrorMaterial(material) ? nullptr : material;
}

static IMaterial* EntGlow_GetOrCreateFallbackOutlineMaterial(IMaterialSystem* pMaterials, const char* requested)
{
	const uint64 nGen = ShaderPacks_GetMaterialGeneration();
	if (nGen != s_nFallbackMaterialGen)
	{
		EntGlow_ReleaseFallbackMaterials();
		s_nFallbackMaterialGen = nGen;
	}

	const EntGlowFallbackSpec_t spec = EntGlow_ClassifyFallbackMaterial(requested);
	const size_t index = static_cast<size_t>(spec.m_Kind);
	if (!IsErrorMaterial(s_pFallbackOutlineMats[index]))
		return s_pFallbackOutlineMats[index];

	KeyValues* const values = KeyValues::Create("UnlitGeneric");
	if (!values)
		return nullptr;
	values->FindKey("$basetexture", true)->SetStringValue("white");
	values->SetInt("$model", 1);
	values->FindKey("$color", true)->SetStringValue(spec.m_pszColor);
	values->FindKey("$alpha", true)->SetStringValue(spec.m_Kind == EEntGlowKind::Enemy ? "0.2" : "1");
	values->SetInt("$writealpha", 1);
	IMaterial* const material = pMaterials->FindProceduralMaterial(spec.m_pszMaterialName,
		nullptr, ENTGLOW_CREATE_MATERIAL_CONTEXT, values);
	if (IsErrorMaterial(material))
		return nullptr;

	// The native entries may release their copies independently of this cache.
	material->IncrementReferenceCount();
	material->Refresh();
	s_pFallbackOutlineMats[index] = material;
	DevMsg(eDLL_T::CLIENT, "entglow: created procedural fallback outline material '%s' for '%s'\n",
		spec.m_pszMaterialName, requested ? requested : "<null>");
	return material;
}

void CEntGlowEffect::Init(CEntGlowEffect* effect)
{
	// The fallback outline materials hold their own reference and are shared
	// by every player effect; Init runs for each new character (spawn, respawn,
	// map transition), so clearing the cache here duplicated/leaked the
	// materials and could orphan an existing effect's entry.
	CEntGlowEffect__Init(effect);
	IMaterialSystem* const pMaterials = g_pMaterialSystem;
	if (!effect || !pMaterials)
		return;

	if (EntGlow_ShouldReplaceMaterial(effect->m_pBlurXMat == nullptr, IsErrorMaterial(effect->m_pBlurXMat)))
	{
		if (IMaterial* const material = EntGlow_CreateBlurMaterial(pMaterials, false))
		{
			EntGlow_BindBaseTexture(material, effect->m_pGlowBuff1);
			EntGlow_ReplaceMaterialSlot(&effect->m_pBlurXMat, material);
			DevMsg(eDLL_T::CLIENT, "entglow: replaced missing dev/blurfilterx_outline with procedural __geglowblurx\n");
		}
	}
	if (EntGlow_ShouldReplaceMaterial(effect->m_pBlurYMat == nullptr, IsErrorMaterial(effect->m_pBlurYMat)))
	{
		if (IMaterial* const material = EntGlow_CreateBlurMaterial(pMaterials, true))
		{
			EntGlow_BindBaseTexture(material, effect->m_pGlowBuff2);
			EntGlow_ReplaceMaterialSlot(&effect->m_pBlurYMat, material);
			DevMsg(eDLL_T::CLIENT, "entglow: replaced missing dev/blurfiltery_outline with procedural __geglowblury\n");
		}
	}
}

void CEntGlowEffect::AddEnt(CEntGlowEffect* effect, const uint32* handle, const char* materialName, bool worldList)
{
	CEntGlowEffect__AddEnt(effect, handle, materialName, worldList);
	IMaterialSystem* const pMaterials = g_pMaterialSystem;
	if (!effect || !handle || !pMaterials)
		return;
	EntGlowUtlVector_t& entries = worldList ? effect->m_WorldEntries : effect->m_ViewEntries;
	if (!entries.m_pElements || entries.m_nCount <= 0)
		return;
	EntGlowEntry_t* const entry = entries.m_pElements[entries.m_nCount - 1];
	if (!entry || entry->m_hEntity != *handle
		|| !EntGlow_ShouldReplaceMaterial(entry->m_pMaterial == nullptr, IsErrorMaterial(entry->m_pMaterial)))
		return;
	if (IMaterial* const material = EntGlow_GetOrCreateFallbackOutlineMaterial(pMaterials, materialName))
		EntGlow_ReplaceMaterialSlot(&entry->m_pMaterial, material);
}

void CEntGlowEffect::Render(CEntGlowEffect* effect, void* renderList, int x, int y, int width, int height)
{
	IMaterialSystem* const pMaterials = g_pMaterialSystem;
	IMatRenderContext* const context = effect && effect->m_WorldEntries.m_nCount > 0 && pMaterials
		? pMaterials->GetRenderContext() : nullptr;
	if (!context)
	{
		CEntGlowEffect__Render(effect, renderList, x, y, width, height);
		return;
	}
	context->BeginRender();
	context->OverrideDepthEnable(true, false, false);
	static bool s_bLoggedFirstRender = false;
	if (!s_bLoggedFirstRender)
	{
		s_bLoggedFirstRender = true;
		DevMsg(eDLL_T::CLIENT, "entglow: Render executed with %d world entries under depth-write guard\n",
			effect->m_WorldEntries.m_nCount);
	}
	CEntGlowEffect__Render(effect, renderList, x, y, width, height);
	EntGlow_DisableStencil(context);
	context->OverrideDepthEnable(false, false, false);
	context->ClearBuffers(false, false, true);
	context->EndRender();
	context->Release();
}

void CEntGlowEffect::RenderViewModel(CEntGlowEffect* effect, void* renderList, int x, int y, int width, int height)
{
	IMaterialSystem* const pMaterials = g_pMaterialSystem;
	IMatRenderContext* const context = effect && effect->m_ViewEntries.m_nCount > 0 && pMaterials
		? pMaterials->GetRenderContext() : nullptr;
	if (!context)
	{
		CEntGlowEffect__RenderViewModel(effect, renderList, x, y, width, height);
		return;
	}
	context->BeginRender();
	context->PushRenderTargetAndViewport();
	context->OverrideDepthEnable(true, false, false);
	CEntGlowEffect__RenderViewModel(effect, renderList, x, y, width, height);
	EntGlow_DisableStencil(context);
	context->OverrideDepthEnable(false, false, false);
	context->PopRenderTargetAndViewport();
	context->ClearBuffers(false, false, true);
	context->EndRender();
	context->Release();
}

DECLARE_HOOK(EntGlow_Init, "client.dll + 0x8F2F0 : 40 55 53 56 57 41 54 41 55 41 56 41 57 48 8B EC 48 83 EC 68 48 C7 45 E8 FE FF FF FF",
	&CEntGlowEffect__Init, &CEntGlowEffect::Init, [] { return !IsDedicated(); });
DECLARE_HOOK(EntGlow_Render, "client.dll + 0x8FCD0 : 48 8B C4 44 89 48 20 44 89 40 18 55 56 57 41 54 41 55 41 56 41 57 48 8D 68 B1",
	&CEntGlowEffect__Render, &CEntGlowEffect::Render, [] { return !IsDedicated(); });
DECLARE_HOOK(EntGlow_RenderViewModel, "client.dll + 0x90530 : 44 89 4C 24 20 44 89 44 24 18 55 56 57 41 54 41 55 41 56 41 57 48 8B EC 48 83 EC 70",
	&CEntGlowEffect__RenderViewModel, &CEntGlowEffect::RenderViewModel, [] { return !IsDedicated(); });
DECLARE_HOOK(EntGlow_AddEnt, "client.dll + 0x910C0 : 40 57 41 56 41 57 48 83 EC 40 48 C7 44 24 30 FE FF FF FF 48 89 5C 24 60",
	&CEntGlowEffect__AddEnt, &CEntGlowEffect::AddEnt, [] { return !IsDedicated(); });

// Refresh each C_BaseCombatCharacter's cached enemy_outline flag dynamically
// from the live playlist var so playlist_setVar enemy_outline 0/1 updates
// existing entities immediately without waiting for respawn.
DECLARE_HOOK(EntGlow_UpdateEnemyOutline,
	"client.dll + 0xF7240 : 40 53 48 83 EC 50 48 8B 01 48 8B D9 0F 29 7C 24 30 0F 28 FA 44 0F 29 44",
	[](auto& hook, void* pEntity, float flPrevTime, float flCurTime) -> void*
{
	if (pEntity)
	{
		uint8* const pBytes = static_cast<uint8*>(pEntity);
		const uint8 nDesired = EntGlow_ReadEnemyOutlinePlaylistVar() ? 1u : 0u;
		uint8& nEnabled = *(pBytes + COMBATCHAR_ENEMY_OUTLINE_ENABLED_OFFSET);
		if (nEnabled != nDesired)
		{
			nEnabled = nDesired;
			if (!nDesired)
			{
				// Reset active/delay state so re-enabling later cleanly re-adds
				// the entity to ge_entglow after the native else-branch removes it.
				*(pBytes + COMBATCHAR_OUTLINE_ACTIVE_OFFSET) = 0;
				*reinterpret_cast<float*>(pBytes + COMBATCHAR_OUTLINE_DELAY_OFFSET) = 0.0f;
			}
		}
	}
	return hook.Original(pEntity, flPrevTime, flCurTime);
}, [] { return !IsDedicated(); });

ON_DLL_LOAD_CLIENT("client.dll", EntGlowDepthStencilPatches, [](CModule& module)
{
	g_ppEntGlowEngineClient = module.Offset(CLIENT_ENGINE_INTERFACE_RVA).RCast<void**>();
	// Three trailing clears must preserve the shared scene depth buffer.
	Module_CheckedRVA(module, 0x90C24, "45 0F B6 C1 33 D2").Patch({ 0x45, 0x31, 0xC0, 0x90 });
	Module_CheckedRVA(module, 0x90C51, "45 0F B6 C1 33 D2").Patch({ 0x45, 0x31, 0xC0, 0x90 });
	Module_CheckedRVA(module, 0x90C63, "45 0F B6 C1 33 D2").Patch({ 0x45, 0x31, 0xC0, 0x90 });
});

ON_DLL_LOAD_CLIENT("engine.dll", EntGlowLifecycle, [](CModule&)
{
	Host_AddShutdownCallback([] { EntGlow_ReleaseFallbackMaterials(); });
});
