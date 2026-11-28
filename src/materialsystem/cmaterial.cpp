//=============================================================================//
// Purpose: Native material initialization and shader ownership.
//=============================================================================//
#include "core/stdafx.h"
#include "security/guard.h"
#include "materialsystem/cmaterial.h"
#include "tier1/KeyValues.h"
#include <atomic>

static char (*CMaterial__Initialize)(CMaterial*, KeyValues*, KeyValues*, void*);
static int64 (*CMaterial__ReleaseShader)(CMaterial*);
static CMaterial* const* g_ppErrorMaterial;
static std::atomic<unsigned> s_nMaterialLoadFallbacks{ 0 };
static std::atomic<unsigned> s_nShaderRecordReleases{ 0 };

char CMaterial::Initialize(CMaterial* pMaterial, KeyValues* pKeyValues, KeyValues* pPatchKeyValues, void* pPatches)
{
	const char bInitialized = CMaterial__Initialize(pMaterial, pKeyValues, pPatchKeyValues, pPatches);
	if (bInitialized || pKeyValues || !pMaterial || !MaterialLoad::FailedToReadVmt(pMaterial->m_NativeState))
		return bInitialized;
	const CMaterial* pErrorMaterial = g_ppErrorMaterial ? *g_ppErrorMaterial : nullptr;
	if (!pErrorMaterial || !pErrorMaterial->m_NativeState.pKeyValues)
		return bInitialized;
	KeyValues* pFallback = KeyValues::CreateMaterialSystem("Basic");
	if (!pFallback)
		return bInitialized;
	pFallback->CopySubkeysMaterialSystem(static_cast<const KeyValues*>(pErrorMaterial->m_NativeState.pKeyValues));
	const char bFallbackInit = CMaterial__Initialize(pMaterial, pFallback, nullptr, nullptr);
	pFallback->DeleteMaterialSystem();
	if (MaterialLoad::HasValidContexts(pMaterial->m_NativeState)
		&& s_nMaterialLoadFallbacks.fetch_add(1, std::memory_order_relaxed) < 32)
	{
		const char* pszName = pMaterial->GetName();
		DevWarning(eDLL_T::MS, "R1Delta: material %s could not read its VMT; it uses the error material\n",
			pszName ? pszName : "<unnamed>");
	}
	return bFallbackInit;
}

int64 CMaterial::ReleaseShader(CMaterial* pMaterial)
{
	const int64 nResult = CMaterial__ReleaseShader(pMaterial);
	if (pMaterial && MaterialShaderRecord::ClearUnownedShaderRecordTable(pMaterial->m_NativeState.shaderRecord)
		&& s_nShaderRecordReleases.fetch_add(1, std::memory_order_relaxed) < 32)
	{
		DevMsg(eDLL_T::MS, "R1Delta: materialsystem_dx11 material %p released its shader with an unowned shader-record slot; cleared it\n", pMaterial);
	}
	return nResult;
}

ON_DLL_LOAD("materialsystem_dx11.dll", CMaterialBindings, [](CModule& module)
{
	g_ppErrorMaterial = module.Offset(0x1C8808).RCast<CMaterial* const*>();
});
DECLARE_HOOK(CMaterial_Initialize, "materialsystem_dx11.dll + 0x8AD40 : 48 8B C4 57 41 54 41 55 41 56 41 57 48 83 EC 40 48 C7 40 C8 FE FF FF FF",
	&CMaterial__Initialize, &CMaterial::Initialize, [] { return !Sec_GuardDisabled("material_load"); });
DECLARE_HOOK(CMaterial_ReleaseShader, "materialsystem_dx11.dll + 0x88A10 : 40 53 48 83 EC 20 48 8B 41 10 48 8B D9 48 85 C0",
	&CMaterial__ReleaseShader, &CMaterial::ReleaseShader, [] { return CMaterial::ShaderRecordGuardsEnabled(true); });
