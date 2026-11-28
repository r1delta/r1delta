//=============================================================================//
// Purpose: Native table-based shader state and CMaterial record ownership.
//=============================================================================//
#include "core/stdafx.h"
#include "security/guard.h"
#include "materialsystem/cmaterial.h"
#include "materialsystem/IShader.h"
#include <atomic>
#include <typeinfo>

static MaterialShaderRecord::AllocateFn s_pfnShaderRecordAlloc;
static int64 (*UnlitGeneric__SetMaterialShaderState)(UnlitGeneric::CShader*, void*, void*);
static int64 (*VertexLitGeneric__SetMaterialShaderState)(VertexLitGeneric::CShader*, void*, void*);
static int64 (*LightmappedGeneric__SetMaterialShaderState)(LightmappedGeneric::CShader*, void*, void*);
static std::atomic<unsigned> s_nShaderRecordRepairs{ 0 };

static bool HasRawCommandLineFlag(const char* pszFlag)
{
	const char* pszCmdLine = GetCommandLineA();
	if (!pszCmdLine || !pszFlag)
		return false;
	const size_t nLength = strlen(pszFlag);
	const char* p = pszCmdLine;
	while ((p = strstr(p, pszFlag)) != nullptr)
	{
		const bool bLeft = p == pszCmdLine || p[-1] == ' ' || p[-1] == '\t' || p[-1] == '"';
		const char cRight = p[nLength];
		if (bLeft && (!cRight || cRight == ' ' || cRight == '\t' || cRight == '"'))
			return true;
		p += nLength;
	}
	return false;
}

bool CMaterial::ShaderRecordGuardsEnabled(bool bRelease)
{
	return !Sec_GuardDisabled("shader_record")
		&& !HasRawCommandLineFlag("-r1delta_disable_material_guards")
		&& (!bRelease || !HasRawCommandLineFlag("-r1delta_no_shader_record_release_guard"));
}

// The record may be standalone; retain the guarded diagnostic lookup, but use
// the actual CMaterial RTTI and named GetName method rather than raw vptr calls.
static const char* MaterialNameOrNull(const uint8* pRecord)
{
	__try
	{
		const CMaterial* pMaterial = reinterpret_cast<const CMaterial*>(pRecord - MaterialShaderRecord::kMaterialShaderRecordOffset);
		return typeid(*pMaterial) == typeid(CMaterial) ? pMaterial->GetName() : nullptr;
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		return nullptr;
	}
}

static bool PrepareShaderRecord(const char* pszShader, size_t nTableBytes, void* pState)
{
	uint8* pRecord = static_cast<uint8*>(pState);
	uint64 nStaleHandle = 0;
	const MaterialShaderRecord::RepairResult result = MaterialShaderRecord::RepairShaderRecordTable(
		pRecord, nTableBytes, s_pfnShaderRecordAlloc, &nStaleHandle);
	if (result == MaterialShaderRecord::RepairResult::AllocationFailed)
	{
		DevWarning(eDLL_T::MS, "R1Delta: materialsystem_dx11 %s shader record held inline texture handle 0x%llX and table allocation failed; skipping state update\n",
			pszShader, nStaleHandle);
		return false;
	}
	if (result == MaterialShaderRecord::RepairResult::Repaired
		&& s_nShaderRecordRepairs.fetch_add(1, std::memory_order_relaxed) < 32)
	{
		const char* pszName = MaterialNameOrNull(pRecord);
		DevWarning(eDLL_T::MS, "R1Delta: materialsystem_dx11 %s shader record held inline texture handle 0x%llX instead of a table; replaced it with a fresh table (material=%p name=%s key=0x%08X flags=0x%08X)\n",
			pszShader, nStaleHandle, pRecord - MaterialShaderRecord::kMaterialShaderRecordOffset,
			pszName ? pszName : "<unknown>", MaterialShaderRecord::ReadDword(pRecord, 0),
			MaterialShaderRecord::ReadDword(pRecord, MaterialShaderRecord::kShaderRecordFlagsOffset));
	}
	return true;
}

int64 UnlitGeneric::CShader::SetMaterialShaderState(CShader* pShader, void* pParams, void* pState)
{
	return PrepareShaderRecord("UnlitGeneric", MaterialShaderRecord::kUnlitGenericTableBytes, pState)
		? UnlitGeneric__SetMaterialShaderState(pShader, pParams, pState) : 0;
}
int64 VertexLitGeneric::CShader::SetMaterialShaderState(CShader* pShader, void* pParams, void* pState)
{
	return PrepareShaderRecord("VertexLitGeneric", MaterialShaderRecord::kVertexLitGenericTableBytes, pState)
		? VertexLitGeneric__SetMaterialShaderState(pShader, pParams, pState) : 0;
}
int64 LightmappedGeneric::CShader::SetMaterialShaderState(CShader* pShader, void* pParams, void* pState)
{
	return PrepareShaderRecord("LightmappedGeneric", MaterialShaderRecord::kLightmappedGenericTableBytes, pState)
		? LightmappedGeneric__SetMaterialShaderState(pShader, pParams, pState) : 0;
}

ON_DLL_LOAD("materialsystem_dx11.dll", MaterialShaderRecordBindings, [](CModule& module)
{
	Module_CheckedRVA(module, 0x113A8C, "40 53 48 83 EC 20 48 8B D9 EB 21").GetPtr(s_pfnShaderRecordAlloc);
});
DECLARE_HOOK(UnlitGeneric_SetMaterialShaderState, "materialsystem_dx11.dll + 0x820A0 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 56 41 57",
	&UnlitGeneric__SetMaterialShaderState, &UnlitGeneric::CShader::SetMaterialShaderState, [] { return CMaterial::ShaderRecordGuardsEnabled(); });
DECLARE_HOOK(VertexLitGeneric_SetMaterialShaderState, "materialsystem_dx11.dll + 0x83C80 : 48 89 5C 24 08 55 56 57 41 54 41 55 41 56 41 57 48 81 EC A0 00 00 00",
	&VertexLitGeneric__SetMaterialShaderState, &VertexLitGeneric::CShader::SetMaterialShaderState, [] { return CMaterial::ShaderRecordGuardsEnabled(); });
DECLARE_HOOK(LightmappedGeneric_SetMaterialShaderState, "materialsystem_dx11.dll + 0x7B7D0 : 48 8B C4 48 89 58 08 4C 89 40 18 55 56 57 41 54 41 55 41 56",
	&LightmappedGeneric__SetMaterialShaderState, &LightmappedGeneric::CShader::SetMaterialShaderState, [] { return CMaterial::ShaderRecordGuardsEnabled(); });
