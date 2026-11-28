//=============================================================================//
//
// Purpose: Model LOD selection when no LOD switch distance matches.
//
// CModelRenderSystem::ComputeModelLODs compares the squared distance of each
// model instance against eight LOD switch distances and takes the first one
// it is below ('bsf' over the compare mask). Unused slots hold FLT_MAX, so the
// mask is only empty for a NaN or infinite distance (an instance at a
// non-finite origin); the stock default is then 32, which is packed into the
// instance's LOD bits and reaches studiorender as an unchecked index into
// studiohwdata_t::m_pLODs. The default becomes the model's root LOD.
//
// -----------------------------------------------------------------------------
// See docs/re/security.md (REND-33).
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/modelrendersystem.h"
#include "core/limitstats.h"

// CModelRenderSystem::DrawModels (client.dll+0x20D1A0, this = 0xE61488 from
// its caller +0x33435B) sets up the bones of every model of the call in the
// CMemoryStack at client.dll+0xE61490 ('CModelRenderSystem::m_BoneToWorld'),
// then calls +0x20C7F0 with this - 0x18 to hand the model list to the studio
// renderer, and then frees the stack back to its base (+0x20D379). +0x20C7F0
// allocates nothing from the stack, so at its entry the stack holds the whole
// call's bone matrices. The caller passes rcx, edx, r8 and a dword at [rsp+20h].
static int64(*v_CModelRenderSystem__SubmitModels)(CModelRenderSystem* pRenderSystem, int nModels, void* pModelList, void* pUnused, int nFlags);

// The bone matrix stack (operand of 'lea rcx, [stack]' before CMemoryStack::Init
// in the static constructor +0x20AC70). CMemoryStack: +0x00 next allocation,
// +0x08 committed end, +0x10 allocation limit (base + reserve), +0x18 base.
static const uint8* g_pBoneToWorldStack;

// 'mov ecx, 20h; cmovnz ecx, eax' in CModelRenderSystem::ComputeModelLODs
// (client.dll+0x20B5D0): the LOD of a model instance is the first LOD switch
// distance its distance is below, found with 'bsf'; no match leaves 32.
static CMemory g_pComputeModelLODsNoMatchLod;

ON_DLL_LOAD_CLIENT("client.dll", VSecModelLodBindings, [](CModule&)
{
	g_pComputeModelLODsNoMatchLod = Module_CheckedRVA(g_ClientDll, 0x20B84A, "B9 20 00 00 00 0F 45 C8 81 63 18 FF FF FF 01");
	LogVarAdr("g_pComputeModelLODsNoMatchLod", g_pComputeModelLODsNoMatchLod);
});

ON_DLL_LOAD_CLIENT_RELIESON("client.dll", VSecModelLodPatches, VSecModelLodBindings, [](CModule&)
{
	// 'mov ecx, 20h' is the no-match LOD. rdi points at the model's entry,
	// whose first member is its studiohwdata_t, and studiohwdata_t starts
	// with m_RootLOD. Moves leave the 'bsf' flags for the 'cmovnz' after it.
	g_pComputeModelLODsNoMatchLod.Patch({
		0x48, 0x8B, 0x0F, // mov rcx, [rdi]    ; studiohwdata_t*
		0x8B, 0x09        // mov ecx, [rcx]    ; m_RootLOD
	});
});

// CMemoryStack (CMemoryStack::Init +0x681A60): next allocation, committed end,
// allocation limit (base + reserve), base.
constexpr ptrdiff_t MEMORY_STACK_NEXT_OFFSET = 0x00;
constexpr ptrdiff_t MEMORY_STACK_LIMIT_OFFSET = 0x10;
constexpr ptrdiff_t MEMORY_STACK_BASE_OFFSET = 0x18;

//-----------------------------------------------------------------------------
// Purpose: records the bone matrix bytes of the DrawModels call before its
//          stack is freed
//-----------------------------------------------------------------------------
int64 CModelRenderSystem::SubmitModels(const int nModels, void* const pModelList, void* const pUnused, const int nFlags)
{
	const uint8* const pStack = GetBoneToWorldStack();

	if (pStack == g_pBoneToWorldStack)
	{
		const uintp nNext = *reinterpret_cast<const uintp*>(pStack + MEMORY_STACK_NEXT_OFFSET);
		const uintp nLimit = *reinterpret_cast<const uintp*>(pStack + MEMORY_STACK_LIMIT_OFFSET);
		const uintp nBase = *reinterpret_cast<const uintp*>(pStack + MEMORY_STACK_BASE_OFFSET);

		if (nBase && nNext >= nBase && nLimit >= nBase)
			LimitStats_Record(LimitStat_t::CLIENT_BONE_STACK, static_cast<int64>(nNext - nBase), static_cast<int64>(nLimit - nBase), nModels);
	}

	return v_CModelRenderSystem__SubmitModels(this, nModels, pModelList, pUnused, nFlags);
}

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD_CLIENT("client.dll", VLimitStatsBonesBindings, [](CModule&)
{
	// lea rcx, [stack]; call CMemoryStack::Init
	g_pBoneToWorldStack = Module_CheckedRVA(g_ClientDll, 0x20AD77, "48 8D 0D 12 67 C5 00 E8").ResolveRelativeAddress(3, 7).RCast<const uint8*>();
	LogVarAdr("g_pBoneToWorldStack", g_pBoneToWorldStack);
});

// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(VLimitStatsBones_v_CModelRenderSystem__SubmitModels, "client.dll + 0x20C7F0 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 30", &v_CModelRenderSystem__SubmitModels, &CModelRenderSystem::SubmitModels, [] { return LimitStats_Enabled(); });
/* ==== BONE MEMORY ===================================================================================================================================================== */
// The reserve size argument (r8d) of CMemoryStack::Init (client.dll+0x681A60)
// as the static constructor at client.dll+0x20AC70 passes it. Stock value
// 1 MiB, SDK value 8 MiB.
constexpr uint32 CLIENT_BONE_MEMORY_RESERVE_STOCK = 0x100000;
constexpr uint32 CLIENT_BONE_MEMORY_RESERVE_SDK = 0x800000;

// Start of the three argument loads in front of the call: 'mov r9d,8000h'
// (32 KiB commit step), 'mov r8d,100000h' (the reserve), 'lea rdx,[name]'.
// Only the 'mov r8d' is changed; see CLIENT_BONE_MEMORY_RESERVE_MOV_OFFSET.
inline CMemory g_pClientBoneMemoryArgs;
// The patched instruction, 'mov r8d, imm32' (41 B8 and the immediate), follows
// the 6-byte 'mov r9d, 8000h' at the start of the checked site
// (client.dll+0x20AD64): it is at client.dll+0x20AD6A, its immediate at +0x20AD6C.
constexpr ptrdiff_t CLIENT_BONE_MEMORY_RESERVE_MOV_OFFSET = 6;

static_assert(CLIENT_BONE_MEMORY_RESERVE_SDK > CLIENT_BONE_MEMORY_RESERVE_STOCK);
static_assert(CLIENT_BONE_MEMORY_RESERVE_SDK % 0x8000 == 0, "the reserve is a multiple of the 32 KiB commit step");

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD_CLIENT("client.dll", VClientBoneMemoryBindings, [](CModule&)
{
	g_pClientBoneMemoryArgs = Module_CheckedRVA(g_ClientDll, 0x20AD64, "41 B9 00 80 00 00 41 B8 00 00 10 00 48 8D 15 59 5C 68 00");
	LogVarAdr("g_pClientBoneMemoryArgs", g_pClientBoneMemoryArgs);
});

ON_DLL_LOAD_CLIENT_RELIESON("client.dll", VClientBoneMemoryPatches, VClientBoneMemoryBindings, [](CModule&)
{
	// This runs from the loader notification, before client.dll's entry
	// point. The static constructor at +0x20AC70 is reached from the
	// dynamic initializer at +0x33090 (an entry of the CRT initializer table
	// that the module's entry point runs), so it reads the patched bytes.
	//
	// 'mov r8d, 100000h' (41 B8 00 00 10 00) is the reserve of the
	// CMemoryStack for the per-view bone-to-world matrices; the stack is
	// reset after each DrawModels, and an allocation past the reserve is a
	// fatal error. Same length, no relocation in the immediate: only the
	// immediate changes to 800000h.
	g_pClientBoneMemoryArgs.Offset(CLIENT_BONE_MEMORY_RESERVE_MOV_OFFSET).Patch({
		0x41, 0xB8,
		static_cast<uint8>(CLIENT_BONE_MEMORY_RESERVE_SDK),
		static_cast<uint8>(CLIENT_BONE_MEMORY_RESERVE_SDK >> 8),
		static_cast<uint8>(CLIENT_BONE_MEMORY_RESERVE_SDK >> 16),
		static_cast<uint8>(CLIENT_BONE_MEMORY_RESERVE_SDK >> 24) });

	DevMsg(eDLL_T::CLIENT, "Raised the client bone matrix memory from %u KiB to %u KiB\n",
		CLIENT_BONE_MEMORY_RESERVE_STOCK / 1024, CLIENT_BONE_MEMORY_RESERVE_SDK / 1024);
});
