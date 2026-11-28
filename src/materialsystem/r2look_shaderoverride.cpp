//=============================================================================//
//
// Purpose: Native material-combo adapters for explicitly selected shader packs
//
// The replicas reproduce the Titanfall 1 shader records TFO runs: TFO draws
// R1 content with the R1 compiled shaders of the content (docs/re/foliage_sky.md)
// and its LightmappedGeneric and UnlitTwoTexture selectors compute the same
// static combo indices as R1's; its VertexLitGeneric indices are translated
// to the R1 layout by VR1ContentShaderCombos, which calls this file's
// VertexLitGeneric handler after the translation. The optional pack supplies
// the programs and shading terms; without one, selectors keep native results.
// `r2port_shaders_verify` checks the native files against the combo ABI.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/convar.h"
#include "filesystem/basefilesystem.h"
#include "materialsystem/r1content_shadercombos.h"
#include "materialsystem/shaderpacks.h"
#include "materialsystem/r2look_shaderoverride.h"
#include "materialsystem/IShader.h"

#include <set>

// Selector output (pComboOut).
constexpr size_t COMBO_OUT_VERTEX_FORMAT = 16;
constexpr size_t COMBO_OUT_PIXEL_SHADER_NAME = 24;
constexpr size_t COMBO_OUT_VERTEX_SHADER_NAME = 32;
constexpr size_t COMBO_OUT_PIXEL_SHADER_INDEX = 72;
constexpr size_t COMBO_OUT_VERTEX_SHADER_INDEX = 76;

// lightmappedgeneric_ps50: 18 dynamic combos per static in the stock file,
// 12 in the replica file (the replica's dynamic index is what slot 10 selects).
constexpr uint32 LMG_STOCK_DYNAMIC_COMBOS = 18;
constexpr uint32 LMG_UBER_DYNAMIC_COMBOS = 12;
constexpr uint32 LMG_VERTEX_COMBO_STRIDE = 2;
constexpr uint64 VERTEX_FORMAT_COLOR1 = 0x800000;   // godray / two-colour formats

// Render flags (g_pnShaderRenderFlags).
constexpr uint32 RENDER_FLAGS_RT_LIGHT_MASK = 0x1400000;
constexpr uint32 RENDER_FLAGS_RT_LIGHT = 0x400000;
constexpr uint32 RENDER_FLAGS_SHADOW_ARRAY = 0x2000000;
constexpr uint32 LMG_ARRAY_STATIC_BITS = 0x4800;      // +18432 on the stock static id

// LightmappedGeneric parameter block (byte offsets): 0 flags (0x10 $alphatest),
// 24 $treesway (marker), 32 $basetexture, 80 $detailColor, 88 $detailNormal,
// 96 $detailColor2, 104 $detailNormal2, 112..124 detail modes, 128 $detailScale (float2),
// 136 $envmap, 164 $envmapLightScale, 168 $envmapLightScale2, 232 $reflectionTint,
// 240 $reflectionTint2, 304 $bumpmap, 320 $bumpmap2, 328 $baseTexture2,
// 336 $blendModulateTexture, 344 $blendModulateUseLayer2, 348 $blendLayer2Transform (2 x 2 matrix, translation).
// The TFO selector 0x7B1C0 reads the same offsets.
constexpr size_t LMG_FLAGS = 0;
constexpr size_t LMG_TREESWAY = 24;
constexpr size_t LMG_BASETEXTURE = 32;
constexpr size_t LMG_DETAILCOLOR = 80;
constexpr size_t LMG_DETAILNORMAL = 88;
constexpr size_t LMG_DETAILCOLOR2 = 96;
constexpr size_t LMG_DETAILNORMAL2 = 104;
constexpr size_t LMG_DETAILCOLOR_MODE = 112;
constexpr size_t LMG_DETAILNORMAL_MODE = 116;
constexpr size_t LMG_DETAILCOLOR2_MODE = 120;
constexpr size_t LMG_DETAILNORMAL2_MODE = 124;
constexpr size_t LMG_ENVMAP = 136;
constexpr size_t LMG_ENVMAP_LIGHTSCALE = 164;
constexpr size_t LMG_ENVMAP_LIGHTSCALE2 = 168;
constexpr size_t LMG_REFLECTIONTINT = 232;
constexpr size_t LMG_REFLECTIONTINT2 = 240;
constexpr size_t LMG_BUMPMAP = 304;
constexpr size_t LMG_BUMPMAP2 = 320;
constexpr size_t LMG_BASETEXTURE2 = 328;
constexpr size_t LMG_BLENDMODULATE = 336;
constexpr size_t LMG_BLENDMODULATE_USELAYER2 = 344;
constexpr uint32 MATERIAL_FLAG_ALPHATEST = 0x10;
constexpr int LMG_PACK_MARKER = 7701;                // $treesway 7701: converted material with AO / cavity in $detailColor (single) or $blendModulateTexture (layered)
// $treesway 7710 + 3 * A + B: converted two-layer ground with an Apex detail texture on each layer ($detailColor = the R1 base layer,
// $detailColor2 = layer 2, $detailScale = [scale base, scale layer 2]); A, B = 0 none, 1 mod2x, 2 Apex overlay (R2_DETAIL in the LMG source)
constexpr int LMG_DETAIL_MARKER = 7710;
constexpr int LMG_DETAIL_MARKER_COUNT = 9;

// VertexLitGeneric (R1-layout static ids after VR1ContentShaderCombos).
constexpr uint32 VLG_STOCK_DYNAMIC_COMBOS = 36;
constexpr uint32 VLG_VERTEX_STATIC_STRIDE = 48;
constexpr uint32 VLG_MAX_VERTEX_STATIC = 3;
constexpr uint32 VLG_ARRAY_BIT = 0x4000;
constexpr uint32 VLG_DITHER_BIT = 0x8000;
constexpr uint32 VLG_STATIC_PLAIN = 4180;
constexpr uint32 VLG_STATIC_SELFILLUM = 4212;
constexpr uint32 VLG_STATIC_ALPHATEST_ENV = 135252;
constexpr size_t VLG_FLAGS2 = 4;
constexpr uint32 VLG_FLAGS2_REJECT = 0x2000000;
constexpr size_t VLG_BASETEXTURE = 32;
constexpr size_t VLG_DETAIL = 88;
constexpr size_t VLG_DETAIL2 = 96;
constexpr size_t VLG_DETAIL_MODE = 104;
constexpr size_t VLG_DETAIL2_MODE = 108;
constexpr size_t VLG_ENVMAP = 136;
constexpr size_t VLG_BUMPMAP = 144;
constexpr size_t VLG_LIGHTWARP = 200;
constexpr size_t VLG_SELFILLUMMASK = 208;
constexpr size_t VLG_REJECT_TEXTURES[] = { 216, 224, 232, 240 };
constexpr size_t VLG_REFLECTIONTINT = 248;

// UnlitTwoTexture: dword 51 of the parameter block is $godrayMinFadeDist, which
// the class ignores while $godray is 0; 7700 + id selects an override.
constexpr int UT2_MARKER_DWORD = 51;
constexpr float UT2_MARKER_BASE = 7700.0f;


// Stock shader files the replicas were proven against (CRC32 of the whole
// file = the englishclient_mp_common VPK entry CRC, identical in the Steam
// Titanfall install the original's tools/uberdiff read and in C:\whatever).
struct R2LookStockShaderFile_t
{
	const char* pszPath;
	uint32 nCrc;
};
static constexpr R2LookStockShaderFile_t s_StockShaderFiles[] =
{
	{ "shaders\\fxc\\lightmappedgeneric_ps50.vcs", 0x58BA47A2 },
	{ "shaders\\fxc\\vertexlit_and_unlit_generic_ps50.vcs", 0x8FDEEFDB },
	{ "shaders\\fxc\\unlittwotexture_ps40.vcs", 0x05E4DD04 },
};


static std::atomic<int> s_nLmgApplied{ 0 };
static std::atomic<int> s_nLmgRejected[16];
static std::atomic<int> s_nVlgApplied{ 0 };
static std::atomic<int> s_nVlgRejected[16];
static std::atomic<int> s_nUt2Applied{ 0 };
static std::atomic<bool> s_bLmgBuildFailed{ false };
static std::atomic<bool> s_bVlgBuildFailed{ false };
static std::atomic<bool> s_bUt2Missing{ false };

template <typename T>
static T R2LookParam(const unsigned char* const pParams, const size_t nOffset)
{
	T value;
	memcpy(&value, pParams + nOffset, sizeof(T));
	return value;
}

static bool R2LookParamSet(const unsigned char* const pParams, const size_t nOffset)
{
	return R2LookParam<uintp>(pParams, nOffset) != 0;
}

template <typename T>
static T& R2LookComboOut(void* const pComboOut, const size_t nOffset)
{
	return *reinterpret_cast<T*>(static_cast<char*>(pComboOut) + nOffset);
}

//-----------------------------------------------------------------------------
// Purpose: the engine keeps the pixel shader name as a bare pointer in the
//          snapshot: storage that never moves, one entry per name
//-----------------------------------------------------------------------------
static const char* R2LookShaderOverride_StableName(const std::string& svName)
{
	static std::mutex s_Mutex;
	static std::set<std::string> s_Names;
	std::lock_guard<std::mutex> lock(s_Mutex);
	return s_Names.insert(svName).first->c_str();
}

struct R2LookLmgFeatures_t
{
	int nStaticIndex = 0;   // 0 single layer, 1 + detail UV, 2 two layers, 3 two layers + detail UV, 4 two layers + detail normals,
	                        // 5 / 6 detail layers + $blendLayer2Transform (blend mask at the base / layer-2 UV; R2_DETAIL only)
	int nEnv = 0;           // 0 none, 1 $envmap, 2 $envmap with $envmapLightScale > 0
	bool bAlphaTest = false;
	bool bPack = false;
	bool bArray = false;    // shadow-array statics (t7 light shadow maps)
	int nDetailA = -1;      // detail layers (R2_DETAIL): mode of the R1 base layer's detail, -1 = no detail layers
	int nDetailB = 0;       // mode of layer 2's detail (0 none, 1 mod2x, 2 Apex overlay)
};

//-----------------------------------------------------------------------------
// Purpose: 0 when a LightmappedGeneric snapshot has exactly the inputs the
//          replica declares, otherwise the reason code of the first failed
//          condition
//-----------------------------------------------------------------------------
static int R2LookShaderOverride_LmgEligible(const unsigned char* const pParams, void* const pComboOut, const bool bAllowPack, const bool bAllowDetail, R2LookLmgFeatures_t& features)
{
	const char* const pszPixel = R2LookComboOut<const char*>(pComboOut, COMBO_OUT_PIXEL_SHADER_NAME);
	const char* const pszVertex = R2LookComboOut<const char*>(pComboOut, COMBO_OUT_VERTEX_SHADER_NAME);
	if (!pszPixel || !pszVertex || strcmp(pszPixel, "lightmappedgeneric_ps50") != 0 || strcmp(pszVertex, "lightmappedgeneric_vs40") != 0)
		return 1;

	const uint32 nRenderFlags = *g_pnShaderRenderFlags;
	if ((nRenderFlags & RENDER_FLAGS_RT_LIGHT_MASK) != RENDER_FLAGS_RT_LIGHT)
		return 2;

	// Render flag 0x2000000 selects the shadow-array statics, where the
	// real-time lights read a variance shadow map array at t7 (R2_ARR).
	const uint32 nStockStatic = R2LookComboOut<uint32>(pComboOut, COMBO_OUT_PIXEL_SHADER_INDEX) / LMG_STOCK_DYNAMIC_COMBOS;
	const bool bArrayStatic = (nRenderFlags & RENDER_FLAGS_SHADOW_ARRAY) != 0 && (nStockStatic & LMG_ARRAY_STATIC_BITS) == LMG_ARRAY_STATIC_BITS;
	if ((nRenderFlags & RENDER_FLAGS_SHADOW_ARRAY) != 0 && !bArrayStatic)
		return 2;

	if (R2LookComboOut<uint64>(pComboOut, COMBO_OUT_VERTEX_FORMAT) & VERTEX_FORMAT_COLOR1)
		return 3;

	// Vertex combo / 2 = 2 * bump + 3 * detail + 6 * x, x bits 8, 16, 32 =
	// TEXCOORD1 as float4 ($blendLayer2Transform is not the identity: zw = layer-2 UV, xy = detail UV), COLOR1 outputs
	// (TFO 0x7B1C0: v49, v52, v60; vertex shader statics 17 / 65 read: TEXCOORD1.xy = base UV * $detailScale, .zw = M * mesh UV + t).
	const uint32 nVertexCombo = R2LookComboOut<uint32>(pComboOut, COMBO_OUT_VERTEX_SHADER_INDEX) / LMG_VERTEX_COMBO_STRIDE;
	if (nVertexCombo % 6 != 2 && nVertexCombo % 6 != 5)
		return 4;
	if ((nVertexCombo / 6) & (16 | 32))
		return 3;
	const bool bLayer2Uv = ((nVertexCombo / 6) & 8) != 0;
	const bool bDetailUv = nVertexCombo % 6 == 5;

	if (!R2LookParamSet(pParams, LMG_BASETEXTURE) || !R2LookParamSet(pParams, LMG_BUMPMAP) || !R2LookParamSet(pParams, LMG_REFLECTIONTINT))
		return 5;

	const bool bLayered = R2LookParamSet(pParams, LMG_REFLECTIONTINT2) || R2LookParamSet(pParams, LMG_BUMPMAP2)
		|| R2LookParamSet(pParams, LMG_BASETEXTURE2) || R2LookParamSet(pParams, LMG_BLENDMODULATE);
	if (bLayered && !(R2LookParamSet(pParams, LMG_REFLECTIONTINT2) && R2LookParamSet(pParams, LMG_BUMPMAP2)
		&& R2LookParamSet(pParams, LMG_BASETEXTURE2) && R2LookParamSet(pParams, LMG_BLENDMODULATE)))
	{
		return 6;
	}

	// Detail textures count only with a non-zero mode (the selector ignores them otherwise). Two detail colours on a layered
	// material are drawn only for the converter's detail marker (R2_DETAIL), which also allows a $blendLayer2Transform.
	const bool bDetailColor = R2LookParamSet(pParams, LMG_DETAILCOLOR) && R2LookParam<uint32>(pParams, LMG_DETAILCOLOR_MODE) != 0;
	const bool bDetailColor2 = R2LookParamSet(pParams, LMG_DETAILCOLOR2) && R2LookParam<uint32>(pParams, LMG_DETAILCOLOR2_MODE) != 0;
	const int nDetailMarker = R2LookParam<int>(pParams, LMG_TREESWAY) - LMG_DETAIL_MARKER;
	const bool bDetailLayers = bAllowDetail && bLayered && bDetailColor && bDetailColor2 && bDetailUv
		&& nDetailMarker >= 1 && nDetailMarker < LMG_DETAIL_MARKER_COUNT;
	if ((bDetailColor2 && !bDetailLayers) || (R2LookParamSet(pParams, LMG_DETAILNORMAL2) && R2LookParam<uint32>(pParams, LMG_DETAILNORMAL2_MODE) != 0))
		return 6;

	const bool bDetailNormal = R2LookParamSet(pParams, LMG_DETAILNORMAL) && R2LookParam<uint32>(pParams, LMG_DETAILNORMAL_MODE) != 0;
	if (bDetailNormal && (!bLayered || !bDetailUv || bDetailLayers))
		return 6;
	if (bLayer2Uv && !bDetailLayers)
		return 3;

	bool bPack = false;
	if (bLayered)
	{
		if (bDetailColor && !bDetailLayers)
			return 8;
		bPack = bAllowPack && !bDetailLayers && R2LookParam<int>(pParams, LMG_TREESWAY) == LMG_PACK_MARKER;
	}
	else if (bDetailColor)
	{
		// A stock detail colour (Titanfall 1 maps) is not reproduced; only r2tex's AO / cavity carrier (marked) is drawn by the uber shader.
		if (!bAllowPack || R2LookParam<int>(pParams, LMG_TREESWAY) != LMG_PACK_MARKER)
			return 8;
		bPack = true;
	}

	int nEnv = 0;
	if (R2LookParamSet(pParams, LMG_ENVMAP))
	{
		const float flLightScale = R2LookParam<float>(pParams, LMG_ENVMAP_LIGHTSCALE);
		const float flLightScale2 = R2LookParam<float>(pParams, LMG_ENVMAP_LIGHTSCALE2);
		nEnv = (flLightScale > 0.0f || (bLayered && flLightScale2 > 0.0f)) ? 2 : 1;
	}

	features.nStaticIndex = bLayered ? (bDetailNormal ? 4 : bLayer2Uv ? (R2LookParam<int>(pParams, LMG_BLENDMODULATE_USELAYER2) != 0 ? 6 : 5) : bDetailUv ? 3 : 2) : (bDetailUv ? 1 : 0);
	if (bDetailLayers)
	{
		features.nDetailA = nDetailMarker / 3;
		features.nDetailB = nDetailMarker % 3;
	}
	features.nEnv = nEnv;
	features.bAlphaTest = (R2LookParam<uint32>(pParams, LMG_FLAGS) & MATERIAL_FLAG_ALPHATEST) != 0;
	features.bPack = bPack;
	features.bArray = bArrayStatic;
	return 0;
}

static void R2LookShaderOverride_CountReject(std::atomic<int>* const pCounters, const int nReason)
{
	pCounters[nReason < 16 ? nReason : 15].fetch_add(1, std::memory_order_relaxed);
}

int64 LightmappedGeneric::CShader::SelectStaticCombos(CShader* const thisptr, void* const pParams, void* const pShadowState, void* const pComboOut)
{
	const int64 nResult = SelectStaticCombosOriginal(thisptr, pParams, pShadowState, pComboOut);
	const ShaderPackSettings_t* const pPack = ShaderPacks_GetActive();
	if (!nResult || !pParams || !pComboOut || !pPack || !pPack->bWorld)
		return nResult;

	const unsigned char* const pBlock = *static_cast<const unsigned char* const*>(pParams);
	if (!pBlock)
		return nResult;

	R2LookLmgFeatures_t features;
	const int nReason = R2LookShaderOverride_LmgEligible(pBlock, pComboOut, pPack->bPackedMaterials, true, features);
	if (nReason != 0)
	{
		R2LookShaderOverride_CountReject(s_nLmgRejected, nReason);
		return nResult;
	}

	// Preserve the native family input and dynamic-combo ABI. Shading terms
	// and source text belong to the selected addon, not this adapter.
	char szVariant[64];
	char szMacros[256];
	char szDetailName[8] = "";
	char szDetailMacros[64] = "";
	if (features.nDetailA >= 0)
	{
		snprintf(szDetailName, sizeof(szDetailName), "d%d%d", features.nDetailA, features.nDetailB);
		snprintf(szDetailMacros, sizeof(szDetailMacros), "R2_DETAIL=1;R2_DETAIL_A=%d;R2_DETAIL_B=%d;", features.nDetailA, features.nDetailB);
	}
	snprintf(szVariant, sizeof(szVariant), "lmg_e%da%dp%ds%d%s", features.nEnv, features.bAlphaTest ? 1 : 0, features.bPack ? 1 : 0,
		features.bArray ? 1 : 0, szDetailName);
	snprintf(szMacros, sizeof(szMacros), "R2_ENV=%d;R2_ATEST=%d;%s%s%s", features.nEnv, features.bAlphaTest ? 1 : 0,
		features.bPack ? "R2_T_PACK=1;" : "", features.bArray ? "R2_ARR=1;" : "", szDetailMacros);
	const std::string svMacros = std::string(szMacros) + pPack->svWorldDefines;
	std::string svPixelName;
	if (!ShaderPacks_EnsureVariant("world", szVariant, svMacros.c_str(), svPixelName))
	{
		if (!s_bLmgBuildFailed.exchange(true))
			Warning(eDLL_T::MS, "Shader pack '%s': world program failed; native shader retained\n", pPack->svId.c_str());
		return nResult;
	}

	R2LookComboOut<const char*>(pComboOut, COMBO_OUT_PIXEL_SHADER_NAME) = R2LookShaderOverride_StableName(svPixelName);
	R2LookComboOut<uint32>(pComboOut, COMBO_OUT_PIXEL_SHADER_INDEX) = static_cast<uint32>(features.nStaticIndex) * LMG_UBER_DYNAMIC_COMBOS;
	if (s_nLmgApplied.fetch_add(1, std::memory_order_relaxed) == 0)
		Msg(eDLL_T::MS, "Shader pack '%s': world program active (%s)\n", pPack->svId.c_str(), svPixelName.c_str());
	return nResult;
}

DECLARE_HOOK(LightmappedGeneric_SelectStaticCombos, "materialsystem_dx11.dll + 0x7B1C0 : 48 89 5C 24 08 48 89 54 24 10 55 56 57 41 54 41 55 41 56 41 57 48 83 EC 50",
	&LightmappedGeneric::CShader::SelectStaticCombosOriginal, &LightmappedGeneric::CShader::SelectStaticCombos,
	[] { return !IsDedicated(); });

//-----------------------------------------------------------------------------
// Purpose: 0 when a VertexLitGeneric snapshot (R1-layout static id) is one the
//          replica reproduces exactly
//-----------------------------------------------------------------------------
static int R2LookShaderOverride_VlgEligible(const unsigned char* const pParams, void* const pComboOut)
{
	const char* const pszPixel = R2LookComboOut<const char*>(pComboOut, COMBO_OUT_PIXEL_SHADER_NAME);
	const char* const pszVertex = R2LookComboOut<const char*>(pComboOut, COMBO_OUT_VERTEX_SHADER_NAME);
	if (!pszPixel || !pszVertex || strcmp(pszPixel, "vertexlit_and_unlit_generic_ps50") != 0 || strcmp(pszVertex, "vertexlit_and_unlit_generic_vs40") != 0)
		return 1;

	const uint32 nStock = R2LookComboOut<uint32>(pComboOut, COMBO_OUT_PIXEL_SHADER_INDEX) / VLG_STOCK_DYNAMIC_COMBOS;
	const uint32 nPlain = nStock & ~(VLG_ARRAY_BIT | VLG_DITHER_BIT);
	if (nPlain != VLG_STATIC_PLAIN && nPlain != VLG_STATIC_SELFILLUM && nPlain != VLG_STATIC_ALPHATEST_ENV)
		return 2;
	if ((nStock & VLG_DITHER_BIT) && !(nStock & VLG_ARRAY_BIT))
		return 2;

	// Vertex statics 0..3 differ only in vertex colour / alpha; 0 and 2 have matching output signatures.
	if (R2LookComboOut<uint32>(pComboOut, COMBO_OUT_VERTEX_SHADER_INDEX) / VLG_VERTEX_STATIC_STRIDE > VLG_MAX_VERTEX_STATIC)
		return 3;
	if (!R2LookParamSet(pParams, VLG_BASETEXTURE) || !R2LookParamSet(pParams, VLG_ENVMAP) || !R2LookParamSet(pParams, VLG_BUMPMAP)
		|| !R2LookParamSet(pParams, VLG_REFLECTIONTINT))
	{
		return 4;
	}
	if ((R2LookParam<uint32>(pParams, VLG_FLAGS2) & VLG_FLAGS2_REJECT) || R2LookParamSet(pParams, VLG_LIGHTWARP))
		return 5;
	for (const size_t nOffset : VLG_REJECT_TEXTURES)
	{
		if (R2LookParamSet(pParams, nOffset))
			return 5;
	}
	if ((R2LookParamSet(pParams, VLG_DETAIL) && R2LookParam<uint32>(pParams, VLG_DETAIL_MODE))
		|| (R2LookParamSet(pParams, VLG_DETAIL2) && R2LookParam<uint32>(pParams, VLG_DETAIL2_MODE)))
	{
		return 6;
	}
	if (nPlain == VLG_STATIC_SELFILLUM && !R2LookParamSet(pParams, VLG_SELFILLUMMASK))
		return 7;
	return 0;
}

static void R2LookShaderOverride_VertexLitGeneric(void* const pParams, void* const pComboOut, const bool bTranslated)
{
	const ShaderPackSettings_t* const pPack = ShaderPacks_GetActive();
	if (!pParams || !pComboOut || !pPack || !pPack->bModels)
		return;

	const unsigned char* const pBlock = *static_cast<const unsigned char* const*>(pParams);
	if (!pBlock)
		return;

	// An index that uses a TFO-only combo is not an R1 static id.
	const int nReason = bTranslated ? R2LookShaderOverride_VlgEligible(pBlock, pComboOut) : 9;
	if (nReason != 0)
	{
		R2LookShaderOverride_CountReject(s_nVlgRejected, nReason);
		return;
	}

	const uint32 nStock = R2LookComboOut<uint32>(pComboOut, COMBO_OUT_PIXEL_SHADER_INDEX) / VLG_STOCK_DYNAMIC_COMBOS;
	const uint32 nPlain = nStock & ~(VLG_ARRAY_BIT | VLG_DITHER_BIT);
	char szVariant[48];
	char szMacros[128];
	snprintf(szVariant, sizeof(szVariant), "vlg_s%u", nStock);
	snprintf(szMacros, sizeof(szMacros), "R2_SELFILLUM=%d;R2_ATEST=%d;R2_ARR=%d;R2_DITHER=%d;",
		nPlain == VLG_STATIC_SELFILLUM ? 1 : 0, nPlain == VLG_STATIC_ALPHATEST_ENV ? 1 : 0,
		(nStock & VLG_ARRAY_BIT) ? 1 : 0, (nStock & VLG_DITHER_BIT) ? 1 : 0);
	const std::string svMacros = std::string(szMacros) + pPack->svModelDefines;
	std::string svPixelName;
	if (!ShaderPacks_EnsureVariant("models", szVariant, svMacros.c_str(), svPixelName))
	{
		if (!s_bVlgBuildFailed.exchange(true))
			Warning(eDLL_T::MS, "Shader pack '%s': model program failed; native shader retained\n", pPack->svId.c_str());
		return;
	}

	R2LookComboOut<const char*>(pComboOut, COMBO_OUT_PIXEL_SHADER_NAME) = R2LookShaderOverride_StableName(svPixelName);
	R2LookComboOut<uint32>(pComboOut, COMBO_OUT_PIXEL_SHADER_INDEX) = 0; // one static, 24 dynamic records
	if (s_nVlgApplied.fetch_add(1, std::memory_order_relaxed) == 0)
		Msg(eDLL_T::MS, "Shader pack '%s': model program active (%s)\n", pPack->svId.c_str(), svPixelName.c_str());
}

int64 UnlitTwoTexture::CShader::SelectStaticCombos(CShader* const thisptr, void* const pParams, void* const pShadowState, void* const pComboOut)
{
	const int64 nResult = SelectStaticCombosOriginal(thisptr, pParams, pShadowState, pComboOut);
	if (!nResult || !pParams || !pComboOut || !ShaderPacks_GetActive())
		return nResult;

	const unsigned char* const pBlock = *static_cast<const unsigned char* const*>(pParams);
	if (!pBlock)
		return nResult;

	const float flMarker = R2LookParam<float>(pBlock, UT2_MARKER_DWORD * sizeof(int));
	if (!(flMarker >= UT2_MARKER_BASE + 1.0f && flMarker < UT2_MARKER_BASE + 2.0f)
		|| static_cast<int>(flMarker - UT2_MARKER_BASE + 0.5f) != 1)
		return nResult;

	const char* pszPixelName = nullptr;
	if (!ShaderPacks_GetShader("dome", &pszPixelName))
	{
		if (!s_bUt2Missing.exchange(true))
			Warning(eDLL_T::MS, "Selected shader pack has no usable dome program; native shader retained\n");
		return nResult;
	}

	R2LookComboOut<const char*>(pComboOut, COMBO_OUT_PIXEL_SHADER_NAME) = pszPixelName;
	R2LookComboOut<uint32>(pComboOut, COMBO_OUT_PIXEL_SHADER_INDEX) = 0;
	if (s_nUt2Applied.fetch_add(1, std::memory_order_relaxed) == 0)
		Msg(eDLL_T::MS, "Shader pack dome program active (%s)\n", pszPixelName);
	return nResult;
}

DECLARE_HOOK(UnlitTwoTexture_SelectStaticCombos, "materialsystem_dx11.dll + 0x826B0 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 20 4C 89 44 24 18 57 41 54 41 55 41 56 41 57",
	&UnlitTwoTexture::CShader::SelectStaticCombosOriginal, &UnlitTwoTexture::CShader::SelectStaticCombos,
	[] { return !IsDedicated(); });

//-----------------------------------------------------------------------------
// Purpose: CRC32 (IEEE, as the VPK entry CRC)
//-----------------------------------------------------------------------------
static uint32 R2LookShaderOverride_Crc32(uint32 nCrc, const uint8* const pData, const size_t nSize)
{
	static const std::array<uint32, 256> s_Table = []()
	{
		std::array<uint32, 256> table{};
		for (uint32 i = 0; i < 256; ++i)
		{
			uint32 c = i;
			for (int k = 0; k < 8; ++k)
				c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
			table[i] = c;
		}
		return table;
	}();

	nCrc = ~nCrc;
	for (size_t i = 0; i < nSize; ++i)
		nCrc = s_Table[(nCrc ^ pData[i]) & 0xFF] ^ (nCrc >> 8);
	return ~nCrc;
}

//-----------------------------------------------------------------------------
// Purpose: reads a stock shader file the way TFO's ShaderCombo_Load does
//          (path ID PLATFORM, through the filesystem hooks) and compares it
//          with the file the replicas were proven against
//-----------------------------------------------------------------------------
static void R2LookShaderOverride_CheckStockFile(const R2LookStockShaderFile_t& file)
{
	if (!g_pFullFileSystem)
	{
		Msg(eDLL_T::MS, "  %s: filesystem not ready\n", file.pszPath);
		return;
	}

	IFileHandle* const pHandle = g_pFullFileSystem->OpenEx(file.pszPath, "rb", 0, "PLATFORM", nullptr);
	if (!pHandle)
	{
		Msg(eDLL_T::MS, "  %s: NOT FOUND\n", file.pszPath);
		return;
	}

	// The files are large (lightmappedgeneric_ps50 about 0.5 GB): read in pieces.
	constexpr int64 CHUNK_BYTES = 1 << 20;
	std::vector<uint8> chunk(CHUNK_BYTES);
	const int64 nSize = pHandle->Size();
	int64 nTotal = 0;
	uint32 nCrc = 0;
	while (nTotal < nSize)
	{
		const int64 nWant = (std::min)(CHUNK_BYTES, nSize - nTotal);
		const int64 nRead = pHandle->Read(chunk.data(), CHUNK_BYTES, nWant);
		if (nRead <= 0)
			break;
		nCrc = R2LookShaderOverride_Crc32(nCrc, chunk.data(), static_cast<size_t>(nRead));
		nTotal += nRead;
	}
	g_pFullFileSystem->Close(pHandle);

	Msg(eDLL_T::MS, "  %s: %lld of %lld bytes, crc32 %08X: %s\n", file.pszPath, static_cast<long long>(nTotal), static_cast<long long>(nSize), nCrc,
		nTotal == nSize && nCrc == file.nCrc ? "the file the replicas reproduce" : "DIFFERS from the file the replicas reproduce");
}

void R2LookShaderOverride_PrintStatus(void)
{
	const ShaderPackSettings_t* const pPack = ShaderPacks_GetActive();
	Msg(eDLL_T::MS, "Material shader overrides: pack=%s world=%d models=%d\n",
		pPack ? pPack->svId.c_str() : "none", pPack && pPack->bWorld ? 1 : 0, pPack && pPack->bModels ? 1 : 0);

	char szReasons[256];
	int nWritten = 0;
	for (int i = 1; i < 16; ++i)
	{
		if (const int nCount = s_nLmgRejected[i].load())
			nWritten += snprintf(szReasons + nWritten, sizeof(szReasons) - nWritten, " r%d=%d", i, nCount);
	}
	szReasons[nWritten] = '\0';
	Msg(eDLL_T::MS, "  LightmappedGeneric: applied %d, rejected%s\n", s_nLmgApplied.load(), nWritten ? szReasons : " 0");

	nWritten = 0;
	for (int i = 1; i < 16; ++i)
	{
		if (const int nCount = s_nVlgRejected[i].load())
			nWritten += snprintf(szReasons + nWritten, sizeof(szReasons) - nWritten, " r%d=%d", i, nCount);
	}
	szReasons[nWritten] = '\0';
	Msg(eDLL_T::MS, "  VertexLitGeneric: applied %d, rejected%s\n", s_nVlgApplied.load(), nWritten ? szReasons : " 0");
	Msg(eDLL_T::MS, "  UnlitTwoTexture dome: applied %d\n", s_nUt2Applied.load());
	Msg(eDLL_T::MS, "  (r2port_shaders_verify compares the stock shader files with the ones the replicas reproduce)\n");
}

static void R2LookShadersVerify_f(const CCommand& /*args*/)
{
	Msg(eDLL_T::MS, "R2 uber replicas: stock shader files as the game opens them (path ID PLATFORM):\n");
	for (const R2LookStockShaderFile_t& file : s_StockShaderFiles)
		R2LookShaderOverride_CheckStockFile(file);
}

static ConCommand r2port_shaders_verify("r2port_shaders_verify", R2LookShadersVerify_f,
	"Check that the stock lightmappedgeneric / vertexlit / unlittwotexture shader files the game opens are the ones the R2 uber "
	"replicas reproduce (CRC32 of the whole file; reads about 2.5 GB)", FCVAR_CLIENTDLL);


ON_DLL_LOAD("materialsystem_dx11.dll", VR2LookShaderOverrideBindings, [](CModule&)
{
	g_pnShaderRenderFlags = g_MaterialSystemDll.Offset(0x2A91FC).RCast<const uint32*>();
	LogVarAdr("g_nShaderRenderFlags", g_pnShaderRenderFlags);
});


ON_DLL_LOAD_CLIENT("materialsystem_dx11.dll", VR2LookShaderOverridePatches, [](CModule&)
{
	R1Content_SetVertexLitGenericCallback(&R2LookShaderOverride_VertexLitGeneric);
});

ON_DLL_UNLOAD("materialsystem_dx11.dll", VR2LookShaderOverrideCleanup, [](CModule&)
{
	if (!IsDedicated())
		R1Content_SetVertexLitGenericCallback(nullptr);
});
