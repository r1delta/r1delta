//=============================================================================//
//
// Purpose: Sizes of the dynamic geometry pools.
//
// Everything built per frame (particles, trails, the VGUI) takes its vertices
// and indices from one dynamic buffer pair. The engine splits each into two
// pools, refilled at the start of a frame; a request its pool has no room for
// returns null and the caller draws nothing. The scene draws first and can
// empty the default pool, so what must not go missing takes the reserved pool:
// the full-screen quads below and the VGUI (vguimatsurface/
// MatSystemSurface.cpp). At the stock size of 2730 vertices that pool does not
// hold a HUD.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "materialsystem/cmaterialsystem.h"
#include "materialsystem/cmatrendercontext.h"

// Stock sizes of the default pool, which stay as they are.
constexpr uint32 DYNGEO_DEFAULT_VERTEX_BYTES = 0x600000;
constexpr uint32 DYNGEO_DEFAULT_INDICES = 0x300000;

// Reserved pool: 0x10000 bytes and 0x8000 indices in the stock engine. A
// console full of text takes a bit over 1 MB of vertices.
constexpr uint32 DYNGEO_RESERVED_VERTEX_BYTES = 0x410000;
constexpr uint32 DYNGEO_RESERVED_INDICES = 0x108000;

constexpr uint32 DYNGEO_VERTEX_BUFFER_BYTES = DYNGEO_DEFAULT_VERTEX_BYTES + DYNGEO_RESERVED_VERTEX_BYTES;
constexpr uint32 DYNGEO_INDEX_BUFFER_BYTES = (DYNGEO_DEFAULT_INDICES + DYNGEO_RESERVED_INDICES) * sizeof(uint16);

// The ByteWidth immediates in the function that creates the buffers.
constexpr ptrdiff_t DYNGEO_VERTEX_BYTEWIDTH_OFFSET = 3;
constexpr ptrdiff_t DYNGEO_INDEX_BYTEWIDTH_OFFSET = 4;

// The refill values: { default, reserved } indices, then vertex bytes.
constexpr ptrdiff_t DYNGEO_RESERVED_INDICES_OFFSET = 4;
constexpr ptrdiff_t DYNGEO_RESERVED_VERTEX_BYTES_OFFSET = 12;

static void DynamicGeoPools_PatchValue(const CMemory address, const uint32 nValue)
{
	const uint8* const pBytes = reinterpret_cast<const uint8*>(&nValue);
	address.Patch({ pBytes, pBytes + sizeof(nValue) });
}

//-----------------------------------------------------------------------------
// Purpose: post-processing and the copy of the finished scene to the screen.
//          Without them the image of earlier frames stays, HUD included.
//-----------------------------------------------------------------------------
DECLARE_HOOK(VDynamicGeoPools_CMatRenderContext__DrawScreenSpaceRectangle, "materialsystem_dx11.dll + 0xAF2B0 : 40 53 48 81 EC 80 00 00 00 8B 84 24 00 01 00 00 0F 57 C0 F3 0F 10 8C 24 D0 00 00 00",
	[](auto& hook, CMatRenderContext* thisptr, IMaterial* pMaterial, int nDestX, int nDestY, int nWidth, int nHeight, float flSrcX0, float flSrcY0, float flSrcX1, float flSrcY1,
		int nSrcWidth, int nSrcHeight, void* pClientRenderable, int nXDice, int nYDice) -> void
{
	thisptr->PushDynamicGeoPool(DYN_GEO_POOL_RESERVED);
	hook.Original(thisptr, pMaterial, nDestX, nDestY, nWidth, nHeight, flSrcX0, flSrcY0, flSrcX1, flSrcY1, nSrcWidth, nSrcHeight, pClientRenderable, nXDice, nYDice);
	thisptr->PopDynamicGeoPool();
}, [] { return !IsDedicated(); });

DECLARE_HOOK(VDynamicGeoPools_CMatRenderContext__DrawScreenSpaceQuad, "materialsystem_dx11.dll + 0xAEF40 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 81 EC 80 00 00 00 8B 41 70",
	[](auto& hook, CMatRenderContext* thisptr, IMaterial* pMaterial) -> void
{
	thisptr->PushDynamicGeoPool(DYN_GEO_POOL_RESERVED);
	hook.Original(thisptr, pMaterial);
	thisptr->PopDynamicGeoPool();
}, [] { return !IsDedicated(); });

//-----------------------------------------------------------------------------
// Purpose: clears that are drawn (those that obey the stencil or a mask)
//-----------------------------------------------------------------------------
DECLARE_HOOK(VDynamicGeoPools_CMatRenderContext__DrawClearBufferQuad, "materialsystem_dx11.dll + 0xAF520 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 56 41 57 48 83 EC 40 44 0F B6 94 24 98 00 00 00",
	[](auto& hook, CMatRenderContext* thisptr, unsigned char r, unsigned char g, unsigned char b, unsigned char a, bool bClearColor, bool bClearAlpha, bool bClearDepth) -> void
{
	thisptr->PushDynamicGeoPool(DYN_GEO_POOL_RESERVED);
	hook.Original(thisptr, r, g, b, a, bClearColor, bClearAlpha, bClearDepth);
	thisptr->PopDynamicGeoPool();
}, [] { return !IsDedicated(); });

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD_CLIENT("materialsystem_dx11.dll", VDynamicGeoPools, [](CModule&)
{
	const CMemory vertexDesc = Module_CheckedRVA(g_MaterialSystemDll, 0x60775, "C7 40 A8 00 00 61 00 C7 40 AC 02 00 00 00");
	const CMemory indexDesc = Module_CheckedRVA(g_MaterialSystemDll, 0x607C2, "C7 44 24 58 00 00 61 00 48 8D 1D");
	const CMemory poolSizes = Module_CheckedRVA(g_MaterialSystemDll, 0x161FC0, "00 00 30 00 00 80 00 00 00 00 60 00 00 00 01 00");

	DynamicGeoPools_PatchValue(vertexDesc.Offset(DYNGEO_VERTEX_BYTEWIDTH_OFFSET), DYNGEO_VERTEX_BUFFER_BYTES);
	DynamicGeoPools_PatchValue(indexDesc.Offset(DYNGEO_INDEX_BYTEWIDTH_OFFSET), DYNGEO_INDEX_BUFFER_BYTES);
	DynamicGeoPools_PatchValue(poolSizes.Offset(DYNGEO_RESERVED_INDICES_OFFSET), DYNGEO_RESERVED_INDICES);
	DynamicGeoPools_PatchValue(poolSizes.Offset(DYNGEO_RESERVED_VERTEX_BYTES_OFFSET), DYNGEO_RESERVED_VERTEX_BYTES);
});
