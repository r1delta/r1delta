//=============================================================================//
//
// Purpose: Fix the Ogre first-person cockpit ultrawide screen hole/flicker (#15).
//
// The CockpitScreen material proxy (CCockpitScreenMaterialProxy) owns a 4x4
// dynamic RGBA8 mask texture (proxy+0x10) backed by a 0x50-byte
// CockpitScreenRegenerator (proxy+0x18, 16 dwords at +0xC). Each texel stores
// RGBA = (unbooted, glitch, uvOffsetX, uvOffsetY). The stock shader computes
//   color = base * (lights * R) + (1 - R) * screen
// where screen = $cockpitScreenTexture (_rt_FullFrameFB1) sampled at screen UV
// plus (B - 0.5, A - 0.5). R=0 shows the outside world; R=1 shows opaque
// $basetexture (cockpit_screen_col.vtf) lit only by cockpit interior lighting.
//
// On ogrepov_cockpit.mdl, Mesh 4 (titan_atlas_int_screen) has 12 disjoint
// rear-tunnel backdrop quads (vertices 12380..12427, 48 verts, 0 shared with
// the 5 real viewport panels) whose UVs span U=[0.411, 0.589], V=[0.790, 0.967].
// That straddles the U=0.5 boundary between BOT panel texel (1,3) and
// uninitialized non-panel texel (2,3). On 16:9 the rear tunnel is hidden behind
// the left pillar and right console; on ultrawide, the left-side tunnel quad is
// exposed between the pillar and far-left console, causing half of it to flicker
// (uninitialized texel (2,3)) and half to be transparent (panel texel (1,3)).
//
// Fix (self-contained in r1delta.dll, zero modified assets in CORE):
//   1. Reserve unused mask texel (3,0) (center UV (0.875, 0.125), >1 texel away
//      from every panel of Ogre, Atlas and Stryder) as an opaque black sentinel
//      (0x7F7F00FF: R=1, G=0, B=A=0.5). Mirror the remaining border texels from
//      their adjacent panels so Atlas corner vertices in (0,3)/(2,3) never
//      flicker or turn black.
//   2. Patch the stock ogrepov_cockpit.vvd in memory on load: remap the 48
//      disjoint rear-tunnel vertices to UV (0.875, 0.125) inside texel (3,0).
//   3. Patch the stock cockpit_screen_col.vtf in memory on load: zero the DXT1
//      blocks of quadrant (3,0) across mips 16..256 so R=1 * base renders pure
//      black while all 5 panel quadrants keep their stock boot texture.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "game/client/cockpit_screen_fix.h"

#include <cmath>
#include <cstring>

namespace
{
// The regenerator object is 0x50 bytes: vtable at +0x0, refcount at +0x8,
// 16-dword (4x4) mask data at +0xC, then 4 trailing bytes.
constexpr ptrdiff_t REGENERATOR_MASK_OFFSET = 0xC;
constexpr size_t REGENERATOR_MASK_COUNT = 16;

// Proxy layout: +0x10 holds ITexture*, +0x18 holds CockpitScreenRegenerator*.
constexpr ptrdiff_t PROXY_TEXTURE_OFFSET = 0x10;
constexpr ptrdiff_t PROXY_REGENERATOR_OFFSET = 0x18;

// ITexture::Download(Rect_t*, int, int) is at vtable +0x88 (136).
constexpr size_t ITEXTURE_DOWNLOAD_SLOT = 0x88 / sizeof(void*);

// Neutral booted texel: R=0.0 (0x00), G=0.0 (0x00), B=0.5 (0x7F), A=0.5 (0x7F).
constexpr uint32 COCKPIT_MASK_NEUTRAL_TEXEL = 0x7F7F0000u;
// Opaque black sentinel texel: R=1.0 (0xFF), G=0.0 (0x00), B=0.5 (0x7F), A=0.5 (0x7F).
constexpr uint32 COCKPIT_MASK_BLACK_TEXEL = 0x7F7F00FFu;
// Dedicated mask texel (3, 0) -> index 3 + 4 * 0 = 3; center UV = (0.875, 0.125).
constexpr size_t COCKPIT_MASK_BLACK_INDEX = 3 + 4 * 0;
constexpr float COCKPIT_BLACK_QUAD_U = 0.875f;
constexpr float COCKPIT_BLACK_QUAD_V = 0.125f;

constexpr char OGRE_VVD_PATH[] = "models/weapons/arms/ogrepov_cockpit.vvd";
constexpr char COCKPIT_COL_VTF_PATH[] = "materials/models/weapons/arms/cockpit_screen_col.vtf";

// Stock ogrepov_cockpit.vvd invariants (VVD v4, 12643 LOD0 verts, 0 fixups).
constexpr uint32 VVD_MAGIC = 0x56534449u; // "IDSV"
constexpr int32 OGRE_VVD_VERSION = 4;
constexpr uint32 OGRE_VVD_CHECKSUM = 0x272D2E1Fu;
constexpr int32 OGRE_VVD_LOD0_VERTS = 12643;
constexpr size_t OGRE_VVD_VERTEX_STRIDE = 48;
constexpr size_t OGRE_VVD_UV_OFFSET = 40;
constexpr size_t OGRE_VVD_TUNNEL_START = 12380;
constexpr size_t OGRE_VVD_TUNNEL_COUNT = 48;
constexpr float OGRE_TUNNEL_U0 = 0.411348f;
constexpr float OGRE_TUNNEL_U1 = 0.588652f;
constexpr float OGRE_TUNNEL_V0 = 0.790192f;
constexpr float OGRE_TUNNEL_V1 = 0.967497f;
constexpr float OGRE_TUNNEL_UV_EPS = 0.002f;

// Stock cockpit_screen_col.vtf invariants (VTF 7.5, 256x256, DXT1, 9 mips).
constexpr uint32 VTF_MAGIC = 0x00465456u; // "VTF\0"
constexpr size_t COCKPIT_VTF_SIZE = 43936;
constexpr uint16 COCKPIT_VTF_DIM = 256;
constexpr uint32 COCKPIT_VTF_FMT_DXT1 = 13;
constexpr uint8 COCKPIT_VTF_MIPS = 9;
constexpr size_t COCKPIT_VTF_RES_TABLE_OFFSET = 80;
constexpr uint32 COCKPIT_VTF_HIRES_OFFSET = 232;
constexpr size_t DXT1_BLOCK_BYTES = 8;

template <typename T>
T ReadLE(const std::vector<uint8>& vec, const size_t nOffset)
{
	T value{};
	std::memcpy(&value, vec.data() + nOffset, sizeof(T));
	return value;
}

bool PathMatchesCanonical(const std::string_view svRelative, const std::string_view svExpected)
{
	if (svRelative.size() != svExpected.size())
		return false;

	for (size_t i = 0; i < svRelative.size(); ++i)
	{
		char c = svRelative[i];
		if (c == '\\')
			c = '/';
		else if (c >= 'A' && c <= 'Z')
			c = static_cast<char>(c - 'A' + 'a');

		if (c != svExpected[i])
			return false;
	}

	return true;
}

bool IsNearEither(const float fVal, const float fA, const float fB)
{
	return std::fabs(fVal - fA) <= OGRE_TUNNEL_UV_EPS || std::fabs(fVal - fB) <= OGRE_TUNNEL_UV_EPS;
}

bool PatchStockOgreVvd(std::vector<uint8>& vecBytes)
{
	if (vecBytes.size() < 64)
		return false;

	const uint32 uMagic = ReadLE<uint32>(vecBytes, 0);
	const int32 nVersion = ReadLE<int32>(vecBytes, 4);
	const uint32 uChecksum = ReadLE<uint32>(vecBytes, 8);
	const int32 nLod0Verts = ReadLE<int32>(vecBytes, 16);
	const int32 nNumFixups = ReadLE<int32>(vecBytes, 48);
	const int32 nVertOffset = ReadLE<int32>(vecBytes, 56);

	if (uMagic != VVD_MAGIC || nVersion != OGRE_VVD_VERSION || uChecksum != OGRE_VVD_CHECKSUM ||
		nLod0Verts != OGRE_VVD_LOD0_VERTS || nNumFixups != 0 || nVertOffset < 64)
		return false;

	const size_t nEnd = static_cast<size_t>(nVertOffset) + static_cast<size_t>(nLod0Verts) * OGRE_VVD_VERTEX_STRIDE;
	if (nEnd > vecBytes.size())
		return false;

	// Verify all 48 rear-tunnel vertices have the stock straddling UVs before mutating.
	for (size_t i = 0; i < OGRE_VVD_TUNNEL_COUNT; ++i)
	{
		const size_t nUvPos = static_cast<size_t>(nVertOffset) +
			(OGRE_VVD_TUNNEL_START + i) * OGRE_VVD_VERTEX_STRIDE + OGRE_VVD_UV_OFFSET;
		const float u = ReadLE<float>(vecBytes, nUvPos);
		const float v = ReadLE<float>(vecBytes, nUvPos + sizeof(float));
		if (!IsNearEither(u, OGRE_TUNNEL_U0, OGRE_TUNNEL_U1) || !IsNearEither(v, OGRE_TUNNEL_V0, OGRE_TUNNEL_V1))
			return false;
	}

	for (size_t i = 0; i < OGRE_VVD_TUNNEL_COUNT; ++i)
	{
		const size_t nUvPos = static_cast<size_t>(nVertOffset) +
			(OGRE_VVD_TUNNEL_START + i) * OGRE_VVD_VERTEX_STRIDE + OGRE_VVD_UV_OFFSET;
		std::memcpy(vecBytes.data() + nUvPos, &COCKPIT_BLACK_QUAD_U, sizeof(float));
		std::memcpy(vecBytes.data() + nUvPos + sizeof(float), &COCKPIT_BLACK_QUAD_V, sizeof(float));
	}

	return true;
}

bool PatchStockCockpitColVtf(std::vector<uint8>& vecBytes)
{
	if (vecBytes.size() != COCKPIT_VTF_SIZE)
		return false;

	const uint32 uMagic = ReadLE<uint32>(vecBytes, 0);
	const uint32 uVerMajor = ReadLE<uint32>(vecBytes, 4);
	const uint32 uVerMinor = ReadLE<uint32>(vecBytes, 8);
	const uint16 uWidth = ReadLE<uint16>(vecBytes, 16);
	const uint16 uHeight = ReadLE<uint16>(vecBytes, 18);
	const uint32 uFormat = ReadLE<uint32>(vecBytes, 52);
	const uint8 uMips = vecBytes[56];
	const uint32 uNumResources = ReadLE<uint32>(vecBytes, 68);

	if (uMagic != VTF_MAGIC || uVerMajor != 7 || uVerMinor != 5 ||
		uWidth != COCKPIT_VTF_DIM || uHeight != COCKPIT_VTF_DIM ||
		uFormat != COCKPIT_VTF_FMT_DXT1 || uMips != COCKPIT_VTF_MIPS || uNumResources < 2)
		return false;

	uint32 uHiResOffset = 0;
	for (uint32 i = 0; i < uNumResources && i < 16; ++i)
	{
		const size_t nEntry = COCKPIT_VTF_RES_TABLE_OFFSET + static_cast<size_t>(i) * 8;
		if (nEntry + 8 > vecBytes.size())
			return false;
		if (vecBytes[nEntry] == 0x30 && vecBytes[nEntry + 1] == 0x00 && vecBytes[nEntry + 2] == 0x00)
		{
			uHiResOffset = ReadLE<uint32>(vecBytes, nEntry + 4);
			break;
		}
	}

	if (uHiResOffset != COCKPIT_VTF_HIRES_OFFSET)
		return false;

	// VTF 7.5 stores mips smallest-first (1x1 -> 256x256). Zero quadrant (3, 0)
	// (U in [0.75, 1.0], V in [0.0, 0.25]) in every mip >= 16x16.
	size_t nCursor = uHiResOffset;
	for (uint32 nMip = 0; nMip < COCKPIT_VTF_MIPS; ++nMip)
	{
		const uint32 nDim = 1u << nMip;
		const uint32 nBlocks = (nDim >= 4) ? (nDim / 4) : 1u;
		const size_t nMipBytes = static_cast<size_t>(nBlocks) * nBlocks * DXT1_BLOCK_BYTES;
		if (nCursor + nMipBytes > vecBytes.size())
			return false;

		if (nDim >= 16)
		{
			const uint32 nMinBx = (3u * nBlocks) / 4u;
			const uint32 nMaxBy = nBlocks / 4u;
			for (uint32 by = 0; by < nMaxBy; ++by)
			{
				const size_t nRowStart = nCursor + (static_cast<size_t>(by) * nBlocks + nMinBx) * DXT1_BLOCK_BYTES;
				const size_t nRowBytes = static_cast<size_t>(nBlocks - nMinBx) * DXT1_BLOCK_BYTES;
				std::memset(vecBytes.data() + nRowStart, 0, nRowBytes);
			}
		}

		nCursor += nMipBytes;
	}

	return true;
}

uint32* CockpitScreen_GetMaskTexels(void* pProxy)
{
	if (!pProxy)
		return nullptr;

	uint8* const pRegenerator = *reinterpret_cast<uint8**>(
		static_cast<uint8*>(pProxy) + PROXY_REGENERATOR_OFFSET);
	if (!pRegenerator)
		return nullptr;

	return reinterpret_cast<uint32*>(pRegenerator + REGENERATOR_MASK_OFFSET);
}

void CockpitScreen_InitMask(void* pProxy, bool bRedownload)
{
	uint32* const pTexels = CockpitScreen_GetMaskTexels(pProxy);
	if (!pTexels)
		return;

	for (size_t i = 0; i < REGENERATOR_MASK_COUNT; ++i)
		pTexels[i] = COCKPIT_MASK_NEUTRAL_TEXEL;
	pTexels[COCKPIT_MASK_BLACK_INDEX] = COCKPIT_MASK_BLACK_TEXEL;

	if (bRedownload)
	{
		void* const pTexture = *reinterpret_cast<void**>(
			static_cast<uint8*>(pProxy) + PROXY_TEXTURE_OFFSET);
		if (pTexture)
		{
			void** const pVTable = *reinterpret_cast<void***>(pTexture);
			if (pVTable && pVTable[ITEXTURE_DOWNLOAD_SLOT])
			{
				using Download_t = void (*)(void*, void*, int, int);
				reinterpret_cast<Download_t>(pVTable[ITEXTURE_DOWNLOAD_SLOT])(pTexture, nullptr, 0, 0);
			}
		}
	}
}
}

bool CockpitScreen_IsPatchedStockAsset(const std::string_view svRelative)
{
	return PathMatchesCanonical(svRelative, OGRE_VVD_PATH) ||
	       PathMatchesCanonical(svRelative, COCKPIT_COL_VTF_PATH);
}

bool CockpitScreen_PatchStockAsset(const std::string_view svRelative, std::vector<uint8>& vecBytes)
{
	if (PathMatchesCanonical(svRelative, OGRE_VVD_PATH))
		return PatchStockOgreVvd(vecBytes);
	if (PathMatchesCanonical(svRelative, COCKPIT_COL_VTF_PATH))
		return PatchStockCockpitColVtf(vecBytes);
	return false;
}

// sub_18046DC50: allocates and returns a new CCockpitScreenMaterialProxy
// (with its CockpitScreenRegenerator at proxy+0x18).
DECLARE_HOOK(CockpitScreen_ProxyCreate,
	"client.dll + 0x46DC50 : 48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8B F9 48 8B DA B9 20 00 00 00 E8 89 3F 2E 00 48",
	[](auto& hook, void* pThis, void* pArg) -> void*
{
	void* const pProxy = hook.Original(pThis, pArg);
	CockpitScreen_InitMask(pProxy, false);
	return pProxy;
});

// sub_18046DD10: CCockpitScreenMaterialProxy::Init; creates/binds the
// dynamic 4x4 mask texture and installs CockpitScreenRegenerator.
DECLARE_HOOK(CockpitScreen_ProxyInit,
	"client.dll + 0x46DD10 : 48 89 5C 24 10 57 48 83 EC 20 48 8B D9 48 8B FA 48 8B 0D F9 F2 80 00 48 8D 15 E2 A9 4B 00 41 B0",
	[](auto& hook, void* pProxy, void* pArg2, void* pArg3) -> char
{
	const char result = hook.Original(pProxy, pArg2, pArg3);
	CockpitScreen_InitMask(pProxy, true);
	return result;
});

// sub_18046DDC0: writes one packed RGBA8 texel into the 4x4 mask texture at (x, y).
// Mirror perimeter panels into adjacent border texels (for Atlas corners in
// (0,3)/(2,3)), while keeping texel (3,0) locked at the opaque black sentinel
// for Ogre's patched rear-tunnel geometry.
DECLARE_HOOK(CockpitScreen_SetMaskTexel,
	"client.dll + 0x46DDC0 : F3 0F 10 25 08 27 58 00 0F 57 C9 0F 2F D9 4C 8B C9 73 05 0F 28 D9 EB 04",
	[](auto& hook, void* pProxy, int x, int y, float r, float g, float b, float a) -> uint32
{
	const uint32 texel = hook.Original(pProxy, x, y, r, g, b, a);
	uint32* const pTexels = CockpitScreen_GetMaskTexels(pProxy);
	if (!pTexels)
		return texel;

	if (x == 0 && y == 2) // LEFT panel -> left column (0,0), (0,1), (0,3)
	{
		pTexels[0 + 4 * 0] = texel;
		pTexels[0 + 4 * 1] = texel;
		pTexels[0 + 4 * 3] = texel;
	}
	else if (x == 2 && y == 2) // RIGHT panel -> adjacent right texels (except (3,0))
	{
		pTexels[2 + 4 * 0] = texel;
		pTexels[2 + 4 * 1] = texel;
		pTexels[2 + 4 * 3] = texel;
		pTexels[3 + 4 * 1] = texel;
		pTexels[3 + 4 * 2] = texel;
		pTexels[3 + 4 * 3] = texel;
	}
	else if (x == 1 && y == 1) // TOP panel -> top edge (1,0)
	{
		pTexels[1 + 4 * 0] = texel;
	}

	pTexels[COCKPIT_MASK_BLACK_INDEX] = COCKPIT_MASK_BLACK_TEXEL;
	return texel;
});
