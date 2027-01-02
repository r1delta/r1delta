// Expands the client dynamic index buffers (world ring and general dynamic IB ring) and engine draw-list cap for large maps.
#include "core/stdafx.h"

static constexpr uint32 WORLD_INDEX_BUFFER_INDICES = 0xC00000; // 12,582,912 indices (4x stock 0x300000)
static constexpr uint32 WORLD_INDEX_BUFFER_BYTES = WORLD_INDEX_BUFFER_INDICES * sizeof(uint16);

// General dynamic index buffer (used for brush models, HUD, decals, particles, etc.):
// Stock is 0x300000 indices (main) + 0x8000 (reserved UI/slot-1) in a 0x610000-byte D3D11_USAGE_DYNAMIC ring (2 buffers).
static constexpr uint32 DYNAMIC_IB_MAIN_INDICES = 0xC00000; // 12,582,912 indices (4x stock 0x300000)
static constexpr uint32 DYNAMIC_IB_RESERVED_INDICES = 0x8000;
static constexpr uint32 DYNAMIC_IB_TOTAL_BYTES = (DYNAMIC_IB_MAIN_INDICES + DYNAMIC_IB_RESERVED_INDICES) * sizeof(uint16); // 0x1810000

static void PatchImm32(const CMemory site, const size_t nImmOffset, const uint32 nValue)
{
	uint8 aBytes[sizeof(nValue)];
	memcpy(aBytes, &nValue, sizeof(nValue));
	site.Offset(nImmOffset).Patch({ aBytes[0], aBytes[1], aBytes[2], aBytes[3] });
}

ON_DLL_LOAD_CLIENT("materialsystem_dx11.dll", WorldIndexBufferMaterialSystemPatch, [](CModule& module)
{
	// CShaderDeviceDx11 general dynamic IB ring (2 x D3D11_USAGE_DYNAMIC index buffers):
	// mov dword ptr [rsp + 0x58], 0x610000 -> DYNAMIC_IB_TOTAL_BYTES
	PatchImm32(Module_CheckedRVA(module, 0x607C2, "C7 44 24 58 00 00 61 00"), 4, DYNAMIC_IB_TOTAL_BYTES);

	// Per-frame dynamic IB budget pair in .rdata loaded into qword_1801C3938 by sub_180062B20:
	// { main = 0x300000, reserved = 0x8000 } -> { DYNAMIC_IB_MAIN_INDICES, DYNAMIC_IB_RESERVED_INDICES }
	PatchImm32(Module_CheckedRVA(module, 0x161FC0, "00 00 30 00 00 80 00 00"), 0, DYNAMIC_IB_MAIN_INDICES);

	// CShaderDeviceDx11 dynamic world IB ring (3 x D3D11_USAGE_DYNAMIC index buffers):
	// mov dword ptr [rsp + 0x70], 0x600000 -> WORLD_INDEX_BUFFER_BYTES
	PatchImm32(Module_CheckedRVA(module, 0x60822, "C7 44 24 70 00 00 60 00"), 4, WORLD_INDEX_BUFFER_BYTES);
});

ON_DLL_LOAD_CLIENT("engine.dll", WorldIndexBufferEnginePatch, [](CModule& module)
{
	// World visible-mesh draw-list builder:
	// cmp eax, 0x300000 -> WORLD_INDEX_BUFFER_INDICES
	PatchImm32(Module_CheckedRVA(module, 0xD52E5, "3D 00 00 30 00 0F 87 B6 01 00 00"), 1, WORLD_INDEX_BUFFER_INDICES);

	// Batched brush-model renderer (sub_180064CA0 -> sub_180064ED0 / sub_180065A30):
	// Each 32-byte batch record stores its total index count as uint16 at +0x1A while merging up to
	// GetMaxIndicesToRender() (0x20000 queued / 0xC00000 immediate), and single large brush runs can
	// also exceed 65,535 indices (e.g. sp_s2s ships). Truncating to uint16 under-allocates the
	// dynamic index buffer and memmove overflows into adjacent draws. Store/load the full uint32
	// index count in the unused 4-byte trailing padding at +0x1C instead.
	// sub_180064CA0: mov [rdx+rax+1Ah], r15w -> nop; mov [rdx+rax+1Ch], r15d
	Module_CheckedRVA(module, 0x64DEF, "66 44 89 7C 02 1A").Patch({ 0x90, 0x44, 0x89, 0x7C, 0x02, 0x1C });
	// sub_180064CA0: mov [rdx+rcx+1Ah], r15w -> nop; mov [rdx+rcx+1Ch], r15d
	Module_CheckedRVA(module, 0x64E9E, "66 44 89 7C 0A 1A").Patch({ 0x90, 0x44, 0x89, 0x7C, 0x0A, 0x1C });
	// sub_180064ED0 (rbx = batch + 0x18): movzx edx, word ptr [rbx+2] -> mov edx, dword ptr [rbx+4]; nop
	Module_CheckedRVA(module, 0x64F77, "0F B7 53 02").Patch({ 0x8B, 0x53, 0x04, 0x90 });
	// sub_180065A30 (rbx = batch + 0x10): movzx edx, word ptr [rbx+0Ah] -> mov edx, dword ptr [rbx+0Ch]; nop
	Module_CheckedRVA(module, 0x65AD7, "0F B7 53 0A").Patch({ 0x8B, 0x53, 0x0C, 0x90 });
});
