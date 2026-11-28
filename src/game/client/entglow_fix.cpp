//=============================================================================//
// Purpose: Repair missing outline materials without writing scene depth or
//          leaking render-target/stencil state into viewmodel rendering.
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "game/client/entglow_fix.h"
#include "game/client/entglow_policy.h"
#include "materialsystem/imaterialsystem.h"
#include "materialsystem/imaterial.h"
#include "shaderapi/ishaderapi.h"
#include "tier1/KeyValues.h"

static void(*CEntGlowEffect__Init)(CEntGlowEffect*);
static void(*CEntGlowEffect__Render)(CEntGlowEffect*, void*, int, int, int, int);
static void(*CEntGlowEffect__RenderViewModel)(CEntGlowEffect*, void*, int, int, int, int);
static void(*CEntGlowEffect__AddEnt)(CEntGlowEffect*, const uint32*, const char*, bool);

constexpr int ENTGLOW_CREATE_MATERIAL_CONTEXT = 9;
constexpr MaterialVarHandle_t ENTGLOW_MATERIAL_VAR_INVALID = -1;
static IMaterial* s_pFallbackOutlineMats[3] = {};

static void EntGlow_DisableStencil(IMatRenderContext* pContext)
{
	const ShaderStencilState_t state;
	pContext->SetStencilState(state);
}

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
	values->FindKey("$alpha", true)->SetStringValue("1");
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
	for (IMaterial*& material : s_pFallbackOutlineMats)
		material = nullptr;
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

ON_DLL_LOAD_CLIENT("client.dll", EntGlowDepthStencilPatches, [](CModule& module)
{
	// Three trailing clears must preserve the shared scene depth buffer.
	Module_CheckedRVA(module, 0x90C24, "45 0F B6 C1 33 D2").Patch({ 0x45, 0x31, 0xC0, 0x90 });
	Module_CheckedRVA(module, 0x90C51, "45 0F B6 C1 33 D2").Patch({ 0x45, 0x31, 0xC0, 0x90 });
	Module_CheckedRVA(module, 0x90C63, "45 0F B6 C1 33 D2").Patch({ 0x45, 0x31, 0xC0, 0x90 });
	// Keep STENCIL == 0 through composite, masking the unblurred interior.
	// Both replacement entries disable stencil immediately after returning.
	Module_CheckedRVA(module, 0x9038F, "FF 90 10 04 00 00 48 8B 03").Patch({ 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 });
	Module_CheckedRVA(module, 0x90B7F, "FF 90 10 04 00 00 48 8B 03").Patch({ 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 });
});
