//=============================================================================//
//
// Purpose: Input layout cache bounds and missing input signatures.
//
// BindInputLayout appends a new layout at the cache count without checking
// the 1024-entry capacity. The 1025th distinct layout writes its key over
// the first layout pointer and its layout over the shader stage cache that
// follows the table. The cache is now released and emptied when full; the
// layouts are recreated on demand.
//
// ShMgr_CreateInputLayout calls GetBufferSize and GetBufferPointer on the
// signature blob without a null check. The blob is null when
// D3DGetInputSignatureBlob failed for the vertex shader (its result is not
// checked) and after the shader manager's shutdown released the blobs.
// A missing blob now yields no layout, which is what the function returns
// when CreateInputLayout fails.
//
// -----------------------------------------------------------------------------
// See docs/re/security.md, REND-25 and REND-29.
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include <d3d11.h>
#include "materialsystem/shaderapidx11/shadermanager.h"
#include "materialsystem/shaderapidx11/shaderdevicedx11.h"
#include "materialsystem/r2look_ao_internal.h"

constexpr uint64 INPUT_LAYOUT_NO_VERTEX_FORMAT = ~0ull;
constexpr int INPUT_LAYOUT_LOG_BUDGET = 8;

static int s_nInputLayoutLogBudget = INPUT_LAYOUT_LOG_BUDGET;

//-----------------------------------------------------------------------------
// Purpose: releases every cached layout and empties the cache
//-----------------------------------------------------------------------------
static void InputLayoutCache_Reset(const uint64 nVertexFormat)
{
	ID3D11DeviceContext* const pContext = *g_ppImmediateContext;
	if (!pContext)
	{
		Error(eDLL_T::MS, SDK_FATAL_EXIT_CODE, "Input layout cache is full and the immediate context does not exist\n");
		return;
	}

	// The context holds its own reference on the bound layout.
	pContext->IASetInputLayout(nullptr);

	InputLayoutCache_t* const pCache = g_pInputLayoutCache;
	const unsigned int nCount = *g_pnInputLayoutCount;
	unsigned int nReleased = 0;

	for (size_t i = 0; i < INPUT_LAYOUT_CACHE_CAPACITY; ++i)
	{
		if (pCache->m_pLayouts[i])
		{
			pCache->m_pLayouts[i]->Release();
			++nReleased;
		}

		pCache->m_pLayouts[i] = nullptr;
		pCache->m_nVertexFormats[i] = 0;
		pCache->m_nNext[i] = INPUT_LAYOUT_INVALID_INDEX;
	}

	for (unsigned short& nHead : pCache->m_nBucketHeads)
		nHead = INPUT_LAYOUT_INVALID_INDEX;

	*g_pnInputLayoutCount = 0;
	*g_pnCurrentVertexFormat = INPUT_LAYOUT_NO_VERTEX_FORMAT;
	*g_ppCurrentInputLayout = nullptr;

	DevWarning(eDLL_T::MS, "R1Delta: materialsystem_dx11 input-layout cache reset count=%u released=%u vertexFormat=0x%llx\n",
		nCount, nReleased, nVertexFormat);
}

//-----------------------------------------------------------------------------
// Purpose: binds the layout of a vertex format, emptying a full cache first
//-----------------------------------------------------------------------------
DECLARE_HOOK(BindInputLayout, "materialsystem_dx11.dll + 0x712D0 : 48 83 EC 28 0F B6 05 15 11 23 00 4C 8B C1 48 89 0D E3 8E 13",
	[](auto& hook, const uint64 nVertexFormat) -> int64
{
	const unsigned int nCount = *g_pnInputLayoutCount;

	if (nCount > INPUT_LAYOUT_CACHE_CAPACITY)
	{
		Error(eDLL_T::MS, SDK_FATAL_EXIT_CODE, "Input layout cache count %u exceeds its capacity of %zu\n",
			nCount, INPUT_LAYOUT_CACHE_CAPACITY);
	}

	if (nCount == INPUT_LAYOUT_CACHE_CAPACITY)
		InputLayoutCache_Reset(nVertexFormat);

	return hook.Original(nVertexFormat);
});

//-----------------------------------------------------------------------------
// Purpose: creates no layout for a vertex shader without an input signature
//-----------------------------------------------------------------------------
DECLARE_HOOK(ShMgr_CreateInputLayout, "materialsystem_dx11.dll + 0x70C80 : 4C 89 44 24 18 48 89 4C 24 08 55 53 56 57 41 54 41 57 48 8D",
	[](auto& hook, const int64 nLayoutIndex, const uint64 nSignatureFormat, ID3D10Blob* const pSignature) -> ID3D11InputLayout*
{
	if (!pSignature)
	{
		if (s_nInputLayoutLogBudget > 0)
		{
			--s_nInputLayoutLogBudget;
			DevWarning(eDLL_T::MS, "R1Delta: materialsystem_dx11 input-layout guard reason=%s vertex=0x%llx stream=0x%llx shaderProvider=%p\n",
				"shader-provider-invalid", *g_pnCurrentVertexFormat, nSignatureFormat, static_cast<void*>(pSignature));
		}

		return nullptr;
	}

	return hook.Original(nLayoutIndex, nSignatureFormat, pSignature);
});

ON_DLL_LOAD("materialsystem_dx11.dll", VInputLayoutGuardBindings, [](CModule&)
{
	g_pInputLayoutCache = g_MaterialSystemDll.Offset(0x29C440).RCast<InputLayoutCache_t*>();
	g_pnInputLayoutCount = g_MaterialSystemDll.Offset(0x2A23EC).RCast<unsigned int*>();
	g_pnCurrentVertexFormat = g_MaterialSystemDll.Offset(0x1AA1C8).RCast<uint64*>();
	g_ppCurrentInputLayout = g_MaterialSystemDll.Offset(0x1C3EF8).RCast<ID3D11InputLayout**>();
	g_ppImmediateContext = g_MaterialSystemDll.Offset(0x1C1D88).RCast<ID3D11DeviceContext**>();
	LogVarAdr("g_pInputLayoutCache", g_pInputLayoutCache);
	LogVarAdr("g_pnInputLayoutCount", g_pnInputLayoutCount);
	LogVarAdr("g_pnCurrentVertexFormat", g_pnCurrentVertexFormat);
	LogVarAdr("g_ppCurrentInputLayout", g_ppCurrentInputLayout);
	LogVarAdr("g_ppImmediateContext", g_ppImmediateContext);
});

namespace
{
std::atomic<unsigned> s_RequestedPackCapabilities{ 0 };
std::atomic<unsigned> s_PreparedPackCapabilities{ 0 };
std::atomic<bool> s_PackShaderPurgePending{ false };
std::atomic<unsigned> s_PackShaderPurges{ 0 };
void (*s_PurgeUnusedVertexAndPixelShaders)();
}

void ShaderManager_RequestShaderPackCapabilities(const bool sso, const bool bicubic)
{
	const unsigned requested = (sso ? 1u : 0u) | (bicubic ? 2u : 0u);
	s_RequestedPackCapabilities.store(requested, std::memory_order_release);
	// Called only by the level-boundary material rebuild. Catalog discovery
	// must not arm a shader purge while the current map is still rendering.
	s_PackShaderPurgePending.store(
		(requested & ~s_PreparedPackCapabilities.load(std::memory_order_acquire)) != 0, std::memory_order_release);
}

void ShaderManager_PrintShaderPackStatus()
{
	Msg(eDLL_T::MS, "  Native shader capabilities: requested=%u prepared=%u reset-purge pending=%d completed=%u.\n",
		s_RequestedPackCapabilities.load(), s_PreparedPackCapabilities.load(),
		s_PackShaderPurgePending.load(), s_PackShaderPurges.load());
}

// Native RecomputeAllStateSnapshots -> queued render reset +0x739D0 first
// destroys render snapshots, then calls this six-stage refcount reset, and
// finally rebuilds material snapshots. Purging earlier on the loading thread
// leaves referenced native chunks alive and cannot replay missing shader twins.
DECLARE_HOOK(ShaderManager_ResetShaderRefCounts,
	"materialsystem_dx11.dll + 0x70B00 : 48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18",
	[](auto& hook) -> void
{
	hook.Original();
	if (!s_PackShaderPurgePending.exchange(false, std::memory_order_acq_rel))
		return;
	const unsigned requested = s_RequestedPackCapabilities.load(std::memory_order_acquire);
	if (!(requested & ~s_PreparedPackCapabilities.load(std::memory_order_acquire)))
		return;
	// Twins own COM objects but key borrowed stock pointers. Retire both maps
	// before native shader objects can be released and their addresses reused.
	R2LookAo_ClearShaderTwins();
	s_PurgeUnusedVertexAndPixelShaders();
	s_PreparedPackCapabilities.fetch_or(requested, std::memory_order_acq_rel);
	s_PackShaderPurges.fetch_add(1, std::memory_order_relaxed);
	if (s_RequestedPackCapabilities.load(std::memory_order_acquire)
		& ~s_PreparedPackCapabilities.load(std::memory_order_acquire))
		s_PackShaderPurgePending.store(true, std::memory_order_release);
}, [] { return !IsDedicated(); });

ON_DLL_LOAD_CLIENT("materialsystem_dx11.dll", ShaderPackNativeShaderLifecycle, [](CModule& module)
{
	Module_CheckedRVA(module, 0x70BD0, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57")
		.GetPtr(s_PurgeUnusedVertexAndPixelShaders);
	ShaderDevice_AddShutdownCompleteCallback([]
	{
		s_PreparedPackCapabilities.store(0, std::memory_order_release);
		s_PackShaderPurgePending.store(s_RequestedPackCapabilities.load(std::memory_order_acquire) != 0, std::memory_order_release);
	});
});
