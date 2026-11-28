//=============================================================================//
//
// Purpose: R1 static combo layout for the vertexlit_and_unlit_generic shaders.
//
// The pixel shader static combo index of vertexlit_and_unlit_generic_ps40/ps50
// is a mixed-radix number of 18 combos in the R1 shader files (2^18 static
// combos, 36 dynamic). TFO's shader classes compute it with three combos more
// (TFO-only material parameters) inserted below the top combo, the alpha test
// combo: TFO puts alpha test at static bit 20, R1 at bit 17. For an
// alpha-tested material the index points past the end of the R1 file, the
// combo is not found and the material draws with no pixel shader: depth only,
// so leaves and sky cards show the clear colour.
//
// Both selectors that use this shader file are translated: UnlitGeneric and
// VertexLitGeneric. Every other bit and the vertex shader index are identical
// in both layouts.
//
// -----------------------------------------------------------------------------
// See docs/re/foliage_sky.md.
//=============================================================================//
#include "core/stdafx.h"
#include "materialsystem/r1content_shadercombos.h"
#include "materialsystem/IShader.h"

#include <atomic>

// Selector output: pixel shader combo index (static index * dynamic count).
constexpr size_t COMBO_OUT_PIXEL_SHADER_INDEX = 72;

// vertexlit_and_unlit_generic_ps40/ps50.vcs: dynamic combos per static combo,
// in the R1 file header and in TFO's selectors alike.
constexpr unsigned int VLG_PS_DYNAMIC_COMBO_COUNT = 36;

// Static combo bits.
constexpr unsigned int R1_ALPHATEST_COMBO_BIT = 17;   // R1: top combo, 2^18 static combos.
constexpr unsigned int TFO_ALPHATEST_COMBO_BIT = 20;  // TFO: top combo.
constexpr unsigned int TFO_ONLY_COMBO_MASK = 0x7u << R1_ALPHATEST_COMBO_BIT;  // TFO bits 17..19.
constexpr unsigned int SHARED_COMBO_MASK = (1u << R1_ALPHATEST_COMBO_BIT) - 1; // Bits 0..16, same in both.

static std::atomic<bool> s_bReportedUntranslatable{ false };
static std::atomic<R1ContentComboCallback_t> s_pfnVertexLitGenericCallback{ nullptr };

void R1Content_SetVertexLitGenericCallback(const R1ContentComboCallback_t pCallback)
{
	s_pfnVertexLitGenericCallback.store(pCallback);
}

//-----------------------------------------------------------------------------
// Purpose: rewrites a TFO pixel shader combo index in the R1 layout. Returns
//          false when the index uses a combo that the R1 shaders do not have.
//-----------------------------------------------------------------------------
static bool R1Content_TranslatePixelShaderIndex(unsigned int& nIndex)
{
	const unsigned int nStatic = nIndex / VLG_PS_DYNAMIC_COMBO_COUNT;
	const unsigned int nDynamic = nIndex % VLG_PS_DYNAMIC_COMBO_COUNT;

	if ((nStatic & TFO_ONLY_COMBO_MASK) != 0 || (nStatic >> (TFO_ALPHATEST_COMBO_BIT + 1)) != 0)
		return false;

	const unsigned int nAlphaTest = (nStatic >> TFO_ALPHATEST_COMBO_BIT) & 1;
	const unsigned int nR1Static = (nStatic & SHARED_COMBO_MASK) | (nAlphaTest << R1_ALPHATEST_COMBO_BIT);

	nIndex = nR1Static * VLG_PS_DYNAMIC_COMBO_COUNT + nDynamic;
	return true;
}

static bool R1Content_FixPixelShaderIndex(void* pComboOut, const char* pszShader)
{
	unsigned int& nIndex = *reinterpret_cast<unsigned int*>(static_cast<char*>(pComboOut) + COMBO_OUT_PIXEL_SHADER_INDEX);
	const unsigned int nTfoIndex = nIndex;

	if (R1Content_TranslatePixelShaderIndex(nIndex))
		return true;

	if (!s_bReportedUntranslatable.exchange(true))
	{
		Warning(eDLL_T::MS, "%s: pixel shader combo %u uses TFO-only combos that the R1 vertexlit_and_unlit_generic shaders do not have\n",
			pszShader, nTfoIndex);
	}
	return false;
}

int64 UnlitGeneric::CShader::SelectStaticCombos(CShader* thisptr, void* pParams, void* pShadowState, void* pComboOut)
{
	const int64 nResult = SelectStaticCombosOriginal(thisptr, pParams, pShadowState, pComboOut);
	R1Content_FixPixelShaderIndex(pComboOut, "UnlitGeneric");
	return nResult;
}

DECLARE_HOOK(UnlitGeneric_SelectStaticCombos, "materialsystem_dx11.dll + 0x81E30 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 56 41 57 48 83 EC 20",
	&UnlitGeneric::CShader::SelectStaticCombosOriginal, &UnlitGeneric::CShader::SelectStaticCombos);

int64 VertexLitGeneric::CShader::SelectStaticCombos(CShader* thisptr, void* pParams, void* pShadowState, void* pComboOut)
{
	const int64 nResult = SelectStaticCombosOriginal(thisptr, pParams, pShadowState, pComboOut);
	const bool bTranslated = R1Content_FixPixelShaderIndex(pComboOut, "VertexLitGeneric");

	if (const R1ContentComboCallback_t pfnCallback = s_pfnVertexLitGenericCallback.load())
		pfnCallback(pParams, pComboOut, bTranslated);
	return nResult;
}

DECLARE_HOOK(VertexLitGeneric_SelectStaticCombos, "materialsystem_dx11.dll + 0x83560 : 48 89 5C 24 08 55 56 57 41 54 41 55 41 56 41 57 48 83 EC 50 49 83 78 10",
	&VertexLitGeneric::CShader::SelectStaticCombosOriginal, &VertexLitGeneric::CShader::SelectStaticCombos);

