//=============================================================================//
// Purpose: Native material initialization and shader ownership.
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "security/guard.h"
#include "materialsystem/cmaterial.h"
#include "tier1/KeyValues.h"
#include <unknwn.h>
#include <atomic>
#include <cstring>

static char (*CMaterial__Initialize)(CMaterial*, KeyValues*, KeyValues*, void*);
static int64 (*CMaterial__ReleaseShader)(CMaterial*);
static CMaterial* const* g_ppErrorMaterial;
static const uint32* g_pRenderThreadId;
static const int32* g_pMaterialSystemMode;
static void*** g_pShaderSystem;
static uint64* g_pRenderQueueSlots;
static void* g_pfnQueueWrapSentinel;
static int64 (*g_pfnCreateConstantBuffer)(void* ppOutBuf, uint32 nSizeBytes);
static char (*g_pfnUncacheShaderInstance)(void* pMaterial);
static void* (*g_pfnVarBlockCopyToRender)(void* pVarBlock);
static uint64 (*g_pfnVarBlockReleaseVars)(void* pVarBlock, int nSide);
static void (*g_pfnMatsysFree)(void* pBlock);
static uint8* g_pIndexBufferTable = nullptr;

static std::atomic<unsigned> s_nMaterialLoadFallbacks{ 0 };
static std::atomic<unsigned> s_nUninitializedMaterialLogs{ 0 };
static std::atomic<unsigned> s_nShaderRecordReleases{ 0 };
static std::atomic<unsigned> s_nRenderThreadPrecaches{ 0 };
static std::atomic<unsigned> s_nRenderThreadQueueFallbacks{ 0 };
static std::atomic<unsigned> s_nRenderThreadFlushSkips{ 0 };

static bool IsOnRenderThread() noexcept
{
	if (!g_pRenderThreadId)
		return false;
	const uint32 nRenderTid = *g_pRenderThreadId;
	return nRenderTid != 0 && nRenderTid != 0xFFFFFFFFu && GetCurrentThreadId() == nRenderTid;
}

template <typename Ret, typename... Args>
static Ret CallVFunc(void* pObj, size_t nByteOffset, Args... args)
{
	auto** pVtbl = *reinterpret_cast<void***>(pObj);
	auto pfn = reinterpret_cast<Ret(__fastcall*)(void*, Args...)>(pVtbl[nByteOffset / sizeof(void*)]);
	return pfn(pObj, args...);
}

static void LogIfMaterialRemainsUninitialized(CMaterial* pMaterial, const MaterialLoad::State_t& state, const KeyValues* pKeyValues, char bResult)
{
	if (!pMaterial || !MaterialLoad::FailedToReadVmt(state))
		return;
	if (s_nUninitializedMaterialLogs.fetch_add(1, std::memory_order_relaxed) < 32)
	{
		const char* pszName = pMaterial->GetName();
		DevWarning(eDLL_T::MS, "R1Delta: material %s remained uninitialized after CMaterial::Initialize (pKeyValues=%p, ret=%d)\n",
			pszName ? pszName : "<unnamed>", pKeyValues, static_cast<int>(bResult));
	}
}

char CMaterial::Initialize(CMaterial* pMaterial, KeyValues* pKeyValues, KeyValues* pPatchKeyValues, void* pPatches)
{
	const char bInitialized = CMaterial__Initialize(pMaterial, pKeyValues, pPatchKeyValues, pPatches);
	if (bInitialized || pKeyValues || !pMaterial || !MaterialLoad::FailedToReadVmt(pMaterial->m_NativeState))
	{
		if (pMaterial)
			LogIfMaterialRemainsUninitialized(pMaterial, pMaterial->m_NativeState, pKeyValues, bInitialized);
		return bInitialized;
	}
	const CMaterial* pErrorMaterial = g_ppErrorMaterial ? *g_ppErrorMaterial : nullptr;
	if (!pErrorMaterial || !pErrorMaterial->m_NativeState.pKeyValues)
	{
		LogIfMaterialRemainsUninitialized(pMaterial, pMaterial->m_NativeState, pKeyValues, bInitialized);
		return bInitialized;
	}
	KeyValues* pFallback = KeyValues::CreateMaterialSystem("Basic");
	if (!pFallback)
	{
		LogIfMaterialRemainsUninitialized(pMaterial, pMaterial->m_NativeState, pKeyValues, bInitialized);
		return bInitialized;
	}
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
	LogIfMaterialRemainsUninitialized(pMaterial, pMaterial->m_NativeState, pKeyValues, bFallbackInit);
	return bFallbackInit;
}

int64 CMaterial::ReleaseShader(CMaterial* pMaterial)
{
	int64 nResult = 0;
	if (pMaterial && IsOnRenderThread())
	{
		// Stock sub_180088A10 marshals COM Release() calls through the main->render
		// queue (and inlines qword_1802A9428/30 writes + FlushRenderThread). When
		// CMatRenderContext::Bind precaches an unprecached material on the render
		// thread and falls back through sub_180089F00, running the native body
		// corrupts the active main->render queue and self-deadlocks. Release the
		// D3D11 constant buffers directly inline on the render thread instead.
		uint8* const pRaw = reinterpret_cast<uint8*>(pMaterial);
		uint8* const pShader = *reinterpret_cast<uint8**>(pRaw + 0x10);
		if (pShader)
		{
			int32& nShaderRef = *reinterpret_cast<int32*>(pShader + 0x10);
			if (--nShaderRef == 0)
			{
				IUnknown*& pStaticCb = *reinterpret_cast<IUnknown**>(pShader + 0x08);
				if (pStaticCb)
				{
					pStaticCb->Release();
					pStaticCb = nullptr;
				}
			}
			IUnknown*& pMatCb = *reinterpret_cast<IUnknown**>(pRaw + 0x70);
			if (pMatCb)
			{
				pMatCb->Release();
				pMatCb = nullptr;
			}
		}
	}
	else
	{
		nResult = CMaterial__ReleaseShader(pMaterial);
	}

	if (pMaterial && CMaterial::ShaderRecordGuardsEnabled(true)
		&& MaterialShaderRecord::ClearUnownedShaderRecordTable(pMaterial->m_NativeState.shaderRecord)
		&& s_nShaderRecordReleases.fetch_add(1, std::memory_order_relaxed) < 32)
	{
		DevMsg(eDLL_T::MS, "R1Delta: materialsystem_dx11 material %p released its shader with an unowned shader-record slot; cleared it\n", pMaterial);
	}
	return nResult;
}

ON_DLL_LOAD("materialsystem_dx11.dll", CMaterialBindings, [](CModule& module)
{
	g_ppErrorMaterial = module.Offset(0x1C8808).RCast<CMaterial* const*>();
	g_pRenderThreadId = Module_CheckedRVA(module, 0xBEBC0, "89 05 BA 45 1E 00")
		.ResolveRelativeAddress(2, 6).RCast<const uint32*>();
	g_pMaterialSystemMode = Module_CheckedRVA(module, 0x7A510, "83 3D AD FC 12 00 02")
		.ResolveRelativeAddress(2, 7).RCast<const int32*>();
	g_pShaderSystem = Module_CheckedRVA(module, 0x761B2, "48 8D 0D 57 1B 14 00")
		.ResolveRelativeAddress(3, 7).RCast<void***>();
	g_pRenderQueueSlots = Module_CheckedRVA(module, 0xBE202, "48 8D 0D 1F B2 1E 00")
		.ResolveRelativeAddress(3, 7).RCast<uint64*>();
	g_pfnQueueWrapSentinel = Module_CheckedRVA(module, 0xBE1C0, "48 8B 41 10 48 8B 10 48 89 51 10 C3").RCast<void*>();
	Module_CheckedRVA(module, 0x79120, "48 83 EC 48 33 C0 89 54 24 20 4C 8B C9 C7 44 24 24 02 00 00").GetPtr(g_pfnCreateConstantBuffer);
	Module_CheckedRVA(module, 0x89E90, "40 53 48 83 EC 20 0F B6 41 26 48 8B D9 C0 E8 03 A8 01 74 47").GetPtr(g_pfnUncacheShaderInstance);
	Module_CheckedRVA(module, 0xBC3D0, "48 89 6C 24 18 48 89 7C 24 20 41 56 48 83 EC 20 44 8B 41 1C").GetPtr(g_pfnVarBlockCopyToRender);
	Module_CheckedRVA(module, 0xBC250, "48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC").GetPtr(g_pfnVarBlockReleaseVars);
	Module_CheckedRVA(module, 0xBC3A2, "E8 5D 77 05 00").ResolveRelativeAddress(1, 5).GetPtr(g_pfnMatsysFree);
	g_pIndexBufferTable = module.Offset(0x1D2728).RCast<uint8*>();
});

DECLARE_HOOK(CMaterial_Initialize, "materialsystem_dx11.dll + 0x8AD40 : 48 8B C4 57 41 54 41 55 41 56 41 57 48 83 EC 40 48 C7 40 C8 FE FF FF FF",
	&CMaterial__Initialize, &CMaterial::Initialize, [] { return !Sec_GuardDisabled("material_load"); });

DECLARE_HOOK(CMaterial_ReleaseShader, "materialsystem_dx11.dll + 0x88A10 : 40 53 48 83 EC 20 48 8B 41 10 48 8B D9 48 85 C0",
	&CMaterial__ReleaseShader, &CMaterial::ReleaseShader, [] { return !IsDedicated() || CMaterial::ShaderRecordGuardsEnabled(true); });

//-----------------------------------------------------------------------------
// Purpose: CMatRenderContext::Bind (+0xADAE0) runs on the render thread inside
//          queued studiorender draw packets and calls CMaterial::Precache() if
//          a material is not precached. The native precache helpers assume
//          they run on the main thread, so they submit work to the main->render
//          queue (+0xBE930) and flush (+0xBE7D0), which overwrites the active
//          main->render queue pointers and self-deadlocks the render thread.
//          When invoked on the render thread, execute the D3D11/ShaderSystem
//          operations directly inline instead of touching either command queue.
//-----------------------------------------------------------------------------
DECLARE_HOOK(CMaterial_InitShaderParamsAndCB,
	"materialsystem_dx11.dll + 0x88B30 : 48 89 5C 24 10 48 89 6C 24 18 56 48 83 EC 40 8B 41 2C 48 8D",
	[](auto& hook, void* pMaterial, const char* pszName, int nArg3) -> void*
{
	if (!pMaterial || !IsOnRenderThread() || !g_pShaderSystem || !g_pMaterialSystemMode
		|| !g_pfnCreateConstantBuffer || !g_pfnVarBlockCopyToRender)
	{
		return hook.Original(pMaterial, pszName, nArg3);
	}

	uint8* const pRaw = reinterpret_cast<uint8*>(pMaterial);
	void* const pShader = *reinterpret_cast<void**>(pRaw + 0x10);
	void* const pVarBlock = pRaw + 0x30;
	void* const pRenderState = pRaw + 0x68;
	void* const pVars = *reinterpret_cast<void**>(pRaw + 0x50);
	const uint32 nVarCount = *reinterpret_cast<uint32*>(pRaw + 0x2C);

	using InitShaderParamsFn = void(__fastcall*)(void*, void*, void*, void*, uint32, void*, const char*, int);
	reinterpret_cast<InitShaderParamsFn>((*g_pShaderSystem)[10])(
		g_pShaderSystem, pShader, pVarBlock, pVars, nVarCount, pRenderState, pszName, nArg3);

	if (*g_pMaterialSystemMode < 2 && pShader)
	{
		IUnknown*& pCb = *reinterpret_cast<IUnknown**>(pRaw + 0x70);
		if (pCb)
		{
			pCb->Release();
			pCb = nullptr;
		}
		const uint32 nCbSize = CallVFunc<uint32>(pShader, 56, pVarBlock, pRenderState);
		if (nCbSize != 0)
			g_pfnCreateConstantBuffer(&pCb, nCbSize);
	}

	return g_pfnVarBlockCopyToRender(pVarBlock);
}, [] { return !IsDedicated(); });

DECLARE_HOOK(CMaterial_PrecacheShaderInstance,
	"materialsystem_dx11.dll + 0x89D50 : 48 89 5C 24 18 57 48 83 EC 30 48 8B 01 48 8D 1D EC CF 0E 00",
	[](auto& hook, CMaterial* pMaterial) -> char
{
	if (!pMaterial || !IsOnRenderThread() || !g_pShaderSystem || !g_pMaterialSystemMode || !g_pfnUncacheShaderInstance)
		return hook.Original(pMaterial);

	uint8* const pRaw = reinterpret_cast<uint8*>(pMaterial);
	const bool bPrecached = CallVFunc<uint8>(pMaterial, 776) != 0;
	if (!bPrecached)
		return 1;

	if (*g_pMaterialSystemMode < 2)
	{
		g_pfnUncacheShaderInstance(pMaterial);
		void* const pShader = *reinterpret_cast<void**>(pRaw + 0x10);
		if (pShader)
		{
			const char* const pszName = CallVFunc<const char*>(pMaterial, 0);
			if (s_nRenderThreadPrecaches.fetch_add(1, std::memory_order_relaxed) < 16)
			{
				DevWarning(eDLL_T::MS, "R1Delta: precaching '%s' inline on RenderThread (avoiding self-deadlock)\n",
					pszName ? pszName : "<unnamed>");
			}
			using InitShaderInstanceFn = uint8(__fastcall*)(void*, void*, void*, void*, const char*);
			const uint8 bOk = reinterpret_cast<InitShaderInstanceFn>((*g_pShaderSystem)[11])(
				g_pShaderSystem, pShader, pRaw + 0x30, pRaw + 0x58, pszName);
			if (bOk == 0)
				return 0;
		}
	}

	*reinterpret_cast<uint16*>(pRaw + 0x26) |= 8u;
	return 1;
}, [] { return !IsDedicated(); });

DECLARE_HOOK(CMaterial_CreateShaderCB,
	"materialsystem_dx11.dll + 0x8E670 : 48 89 5C 24 08 57 48 83 EC 20 48 8B DA 48 8D 0D 0C 04 00 00",
	[](auto& hook, void* pShader, void* pOutCb, uint32 nSizeBytes) -> char
{
	if (IsOnRenderThread() && g_pfnCreateConstantBuffer)
	{
		g_pfnCreateConstantBuffer(pOutCb, nSizeBytes);
		return 0;
	}
	return hook.Original(pShader, pOutCb, nSizeBytes);
}, [] { return !IsDedicated(); });

DECLARE_HOOK(CMaterialVarBlock_Destroy,
	"materialsystem_dx11.dll + 0xBC330 : 48 89 5C 24 08 57 48 83 EC 20 48 83 79 10 00 0F B6 FA 48 8B",
	[](auto& hook, void* pBlock, char bFreeMemory) -> int64
{
	if (!pBlock || !IsOnRenderThread() || !g_pfnVarBlockReleaseVars || !g_pfnMatsysFree)
		return hook.Original(pBlock, bFreeMemory);

	uint64* const pFields = reinterpret_cast<uint64*>(pBlock);
	if (pFields[2] != 0)
		g_pfnVarBlockReleaseVars(pBlock, 1);
	g_pfnVarBlockReleaseVars(pBlock, 0);
	if (bFreeMemory != 0 && pFields[1] != 0)
		g_pfnMatsysFree(reinterpret_cast<void*>(pFields[1]));
	pFields[0] = 0;
	pFields[1] = 0;
	pFields[2] = 0;
	pFields[3] = 0;
	return 0;
}, [] { return !IsDedicated(); });

// Universal render-thread guard for any remaining main->render queue submitter
// (e.g. CMaterial::InitializeShader 0x89310 static CB / fallback cleanup).
// Executes the just-allocated slot-1 command inline from a stack copy and rolls
// back slot1[0] without corrupting slot0 (qword_1802A9428/30).
DECLARE_HOOK(MaterialSystem_SubmitRenderQueue,
	"materialsystem_dx11.dll + 0xBE930 : 48 83 EC 28 48 89 0D ED AA 1E 00 48 89 0D EE AA 1E 00 8B 05",
	[](auto& hook, uint64 nEndPtr) -> char
{
	if (!IsOnRenderThread() || !g_pRenderQueueSlots || !g_pfnQueueWrapSentinel)
		return hook.Original(nEndPtr);

	uint64* const pSlot1 = g_pRenderQueueSlots + 4;
	const uint64 nSavedCommit = pSlot1[1];
	const uint64 nPayloadStart = pSlot1[0];
	uint64 nCmdStart = nSavedCommit;
	const bool bWrapped = nSavedCommit != 0
		&& *reinterpret_cast<void* const*>(nSavedCommit) == g_pfnQueueWrapSentinel;
	if (bWrapped)
		nCmdStart = *reinterpret_cast<const uint64*>(nSavedCommit + 8);

	using QueueHandlerFn = void(__fastcall*)(uint64*);
	const QueueHandlerFn pfnHandler = nCmdStart ? *reinterpret_cast<const QueueHandlerFn*>(nCmdStart) : nullptr;
	const size_t nPayloadBytes = (nEndPtr >= nPayloadStart) ? static_cast<size_t>(nEndPtr - nPayloadStart) : 0;

	if (pfnHandler && nPayloadBytes <= 4096)
	{
		alignas(16) uint8 aPayload[4096];
		if (nPayloadBytes > 0)
			memcpy(aPayload, reinterpret_cast<const void*>(nPayloadStart), nPayloadBytes);
		// Restore slot1 write cursor before running handler in case of re-entrancy.
		pSlot1[0] = nSavedCommit;
		if (bWrapped)
		{
			*reinterpret_cast<uint64*>(nSavedCommit) = 0;
			*reinterpret_cast<uint64*>(nSavedCommit + 8) = 0;
		}
		if (s_nRenderThreadQueueFallbacks.fetch_add(1, std::memory_order_relaxed) < 16)
		{
			DevWarning(eDLL_T::MS, "R1Delta: executed main->render queue op %p (%zu B) inline on RenderThread\n",
				reinterpret_cast<const void*>(pfnHandler), nPayloadBytes);
		}
		uint64 aLocalQueue[4] = {
			reinterpret_cast<uint64>(aPayload + nPayloadBytes),
			reinterpret_cast<uint64>(aPayload + nPayloadBytes),
			reinterpret_cast<uint64>(aPayload),
			reinterpret_cast<uint64>(aPayload),
		};
		pfnHandler(aLocalQueue);
		return 2;
	}

	pSlot1[0] = nSavedCommit;
	if (s_nRenderThreadQueueFallbacks.fetch_add(1, std::memory_order_relaxed) < 16)
	{
		Warning(eDLL_T::MS, "R1Delta: skipped malformed RenderThread SubmitRenderQueue (handler=%p bytes=%zu)\n",
			reinterpret_cast<const void*>(pfnHandler), nPayloadBytes);
	}
	return 2;
}, [] { return !IsDedicated(); });

DECLARE_HOOK(MaterialSystem_FlushRenderThread,
	"materialsystem_dx11.dll + 0xBE7D0 : 48 83 EC 38 8B 05 CE AB 1E 00 83 F8 01 0F 84 3F 01 00 00 48",
	[](auto& hook) -> int64
{
	if (IsOnRenderThread())
	{
		if (s_nRenderThreadFlushSkips.fetch_add(1, std::memory_order_relaxed) < 8)
			DevWarning(eDLL_T::MS, "R1Delta: skipped FlushRenderThread() called on RenderThread (would self-deadlock)\n");
		return 1;
	}
	return hook.Original();
}, [] { return !IsDedicated(); });

// Guard CShaderDeviceDx11::DestroyIndexBuffer (+0x60690) against double-free on
// large consecutive R5 map transitions: stock never clears the table's ID3D11Buffer*
// pointer after Release(), so a duplicate handle dereferences a freed/zeroed vtable.
DECLARE_HOOK(ShaderDevice_DestroyIndexBuffer,
	"materialsystem_dx11.dll + 0x60690 : 48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 0F B7 79 04 48 8B F1 8B 15",
	[](auto& hook, void* pDesc) -> int64
{
	if (!pDesc)
		return 0;
	uint16& nHandle = *reinterpret_cast<uint16*>(reinterpret_cast<uint8*>(pDesc) + 4);
	if (nHandle < 2)
	{
		nHandle = 0;
		return 0;
	}
	if (g_pIndexBufferTable)
	{
		const uint16 nIdx = static_cast<uint16>(nHandle - 2);
		const uint8* const* const ppBlocks = *reinterpret_cast<uint8* const* const*>(g_pIndexBufferTable);
		const int32 nNumBlocks = *reinterpret_cast<const int32*>(g_pIndexBufferTable + 8);
		const int32 nShiftMask = *reinterpret_cast<const int32*>(g_pIndexBufferTable + 12);
		const uint16 nMaxIdx = *reinterpret_cast<const uint16*>(g_pIndexBufferTable + 26);
		const int32 nShift = nShiftMask >> 27;
		const int32 nBlockIdx = static_cast<int32>(nIdx >> nShift);
		if (!ppBlocks || nBlockIdx >= nNumBlocks || nIdx > nMaxIdx)
		{
			nHandle = 0;
			return 0;
		}
		const uint64 nMask = static_cast<uint64>((static_cast<int64>(32) * nShiftMask) >> 5);
		uint8* const pSlot = const_cast<uint8*>(ppBlocks[nBlockIdx]) + 16ull * (nIdx & nMask);
		void** const ppBuf = reinterpret_cast<void**>(pSlot);
		const uint16 nPrev = *reinterpret_cast<const uint16*>(pSlot + 8);
		if (!*ppBuf || nPrev == nIdx)
		{
			nHandle = 0;
			return 0;
		}
		const int64 nRes = hook.Original(pDesc);
		*ppBuf = nullptr;
		return nRes;
	}
	return hook.Original(pDesc);
}, [] { return !IsDedicated(); });

// Prevent material refcount underflow (observed live at -148 on models/error/error),
// which caused UncacheUnusedMaterials to evict still-bound materials across level loads.
DECLARE_HOOK(CMaterial_DecrementReferenceCount,
	"materialsystem_dx11.dll + 0x8B690 : F0 FF 49 28 C3 CC CC CC CC CC CC CC CC CC CC CC",
	[](auto& /*hook*/, CMaterial* pMaterial) -> void
{
	if (!pMaterial)
		return;
	volatile LONG* const pRefCount = reinterpret_cast<volatile LONG*>(reinterpret_cast<uint8*>(pMaterial) + 0x28);
	for (;;)
	{
		const LONG nCur = *pRefCount;
		if (nCur <= 0)
			return;
		if (InterlockedCompareExchange(pRefCount, nCur - 1, nCur) == nCur)
			return;
	}
});
