//=============================================================================//
//
// Purpose: world bound of the SDK's coordinate patches (docs/re/limits.md 2,
//          docs/KINGS_CANYON_EXTENTS.md "Raising TFO's world limit").
//
// TFO 2017's stock world is [-32768, +32768] with 15-bit coordinate integers.
// The SDK keeps the negative bound at -32768 and raises the positive bound to
// +65536, so a map such as Kings Canyon (whose island is placed against the
// negative corner) fits at its original scale. Every engine.dll,
// server_local.dll and client.dll site below is byte-checked when its module
// is mapped; the negative clamps, the cell bias (-32768) and the client's
// integer cell decode stay unchanged.
//
// Wire format: entity cell width doubled (cellbits 5 -> 6, 10 -> 11; the
// 11-bit cell index and its -32768 bias are unchanged, and client grenade /
// missile constructors match at cellbits 11 / cellwidth 2048), classic and
// MP-integral BitCoord 15 -> 16 bits across engine/server/client (including
// Float_SkipProp), and +1 bit in the ranged SendProps. Breaks wire
// compatibility with unpatched builds.
//
//=============================================================================//
#include "core/stdafx.h"
#include "public/engine/maxplayers.h"

// Byte-checks the original instruction/data with Module_CheckedRVA, then
// writes the replacement bytes.
#define WB_PATCH(module, rva, pattern, ...) \
	Module_CheckedRVA(module, rva, pattern).Patch({ __VA_ARGS__ })

//-----------------------------------------------------------------------------
// Purpose: a scalar within 32-bit displacement range of 'module'
//-----------------------------------------------------------------------------
static float* WorldBounds_AllocScalar(const CModule& module, const float flValue, const char* const pszSite)
{
	uint8* const pBytes = MaxPlayers_AllocNearModule(module, sizeof(float), PAGE_READWRITE);
	if (!pBytes)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "WorldBounds: no free data page near %s for %s\n",
			module.GetModuleName().c_str(), pszSite);
	}

	float* const pValue = reinterpret_cast<float*>(pBytes);
	*pValue = flValue;
	return pValue;
}

//-----------------------------------------------------------------------------
// Purpose: rewrites the RIP-relative displacement of a checked 8-byte
//          movss/addss/mulss instruction (disp32 at offset 4) from
//          nOldTargetRVA to a scalar allocated near the module
//-----------------------------------------------------------------------------
static void WorldBounds_RepointScalar(const CModule& module, const CMemory site, const QWORD nRVA,
	const QWORD nOldTargetRVA, const float* const pNewTarget, const char* const pszSite)
{
	int32 nOldDisp = 0;
	memcpy(&nOldDisp, site.Offset(4).RCast<const void*>(), sizeof(nOldDisp));
	const int64 nResolved = int64(nRVA) + 8 + nOldDisp;
	if (nResolved != int64(nOldTargetRVA))
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "WorldBounds: %s+0x%llX (%s) refers to +0x%llX, expected +0x%llX; %s is not the supported build\n",
			module.GetModuleName().c_str(), nRVA, pszSite, static_cast<unsigned long long>(nResolved),
			static_cast<unsigned long long>(nOldTargetRVA), module.GetModuleName().c_str());
	}

	const int64 nDisp = int64(reinterpret_cast<uintp>(pNewTarget)) - int64(module.GetModuleBase() + nRVA + 8);
	if (nDisp < INT32_MIN || nDisp > INT32_MAX)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "WorldBounds: %s+0x%llX (%s) cannot reach the new scalar (%lld)\n",
			module.GetModuleName().c_str(), nRVA, pszSite, static_cast<long long>(nDisp));
	}

	const int32 nNewDisp = static_cast<int32>(nDisp);
	uint8 bytes[sizeof(nNewDisp)];
	memcpy(bytes, &nNewDisp, sizeof(bytes));
	site.Offset(4).Patch({ bytes[0], bytes[1], bytes[2], bytes[3] });
}

#define WB_REPOINT(module, rva, pattern, oldTargetRVA, pNew, site) \
	WorldBounds_RepointScalar(module, Module_CheckedRVA(module, rva, pattern), rva, oldTargetRVA, pNew, site)

//-----------------------------------------------------------------------------
// engine.dll: world box, extent check, ray clip, voxel grid, coordinate bits
//-----------------------------------------------------------------------------
ON_DLL_LOAD("engine.dll", VWorldBoundsEnginePatches, [](CModule& module)
{
	// Upper world bound of the extent check, sound-origin check and ray-clip
	// tests: +32768 -> +65536. The -32768 scalar (0x5A75E8) stays.
	WB_PATCH(module, 0x5A751C, "00 00 00 47", 0x00, 0x00, 0x80, 0x47);

	// Spatial partition world box maxs: +32768 x3 -> +65536 x3.
	// The mins at 0x6DD578 stay -32768 x3.
	WB_PATCH(module, 0x6DD538, "00 00 00 47 00 00 00 47 00 00 00 47",
		0x00, 0x00, 0x80, 0x47, 0x00, 0x00, 0x80, 0x47, 0x00, 0x00, 0x80, 0x47);

	// Ray-clip target for the raised upper bound: 32763 -> 65531 (5 units
	// inside +65536). The lower target 0x5A75E4 stays -32763.
	WB_PATCH(module, 0x5A7514, "00 F6 FF 46", 0x00, 0xFB, 0x7F, 0x47);

	// CVoxelTree per-level init: base 256 -> 512 for m_nGridSize (levels hold
	// 512/128/32/8 cells covering [-32768, +98304] from the -32768 origin).
	// VWorldBounds_CVoxelTree__Init restores m_flVoxelSize (+0x208C) back to
	// 256/1024/4096/16384 so it matches m_nShift (+0x2090) and the ray walkers.
	WB_PATCH(module, 0x1B4E13, "BD 00 01 00 00", 0xBD, 0x00, 0x02, 0x00, 0x00);

	// Voxel ray walker "no hit" sentinel distances: 65536 -> 131072 so rays
	// longer than the old 65536-unit world still register hits.
	WB_PATCH(module, 0x1B614F, "00 00 80 47", 0x00, 0x00, 0x00, 0x48);
	WB_PATCH(module, 0x1B6157, "00 00 80 47", 0x00, 0x00, 0x00, 0x48);
	WB_PATCH(module, 0x1B6340, "00 00 80 47", 0x00, 0x00, 0x00, 0x48);
	WB_PATCH(module, 0x1B6349, "00 00 80 47", 0x00, 0x00, 0x00, 0x48);
	WB_PATCH(module, 0x1B6352, "00 00 80 47", 0x00, 0x00, 0x00, 0x48);
	WB_PATCH(module, 0x1B6419, "00 00 80 47", 0x00, 0x00, 0x00, 0x48);
	WB_PATCH(module, 0x1B6422, "00 00 80 47", 0x00, 0x00, 0x00, 0x48);
	WB_PATCH(module, 0x1B6462, "00 00 80 47", 0x00, 0x00, 0x00, 0x48);

	// WriteBitCoord (classic) and MP-integral WriteBitCoord out-of-bounds
	// path: 15 -> 16 integer bits.
	WB_PATCH(module, 0x27826B, "41 B8 0F 00 00 00", 0x41, 0xB8, 0x10, 0x00, 0x00, 0x00);
	WB_PATCH(module, 0x27839B, "41 B8 0F 00 00 00", 0x41, 0xB8, 0x10, 0x00, 0x00, 0x00);

	// Float_SkipProp (SPROP_COORD): integer+sign skip count 16 -> 17.
	WB_PATCH(module, 0x1E0D1E, "B8 10 00 00 00", 0xB8, 0x11, 0x00, 0x00, 0x00);

	// MP-integral ReadBitCoord out-of-bounds path: 15 -> 16 integer bits
	// (compare, mask, bits consumed, shift and slow-path bit count).
	WB_PATCH(module, 0x27C2F2, "83 F8 0F", 0x83, 0xF8, 0x10);
	WB_PATCH(module, 0x27C2FE, "41 81 E2 FF 7F 00 00", 0x41, 0x81, 0xE2, 0xFF, 0xFF, 0x00, 0x00);
	WB_PATCH(module, 0x27C305, "83 C0 F1", 0x83, 0xC0, 0xF0);
	WB_PATCH(module, 0x27C30E, "C1 E9 0F", 0xC1, 0xE9, 0x10);
	WB_PATCH(module, 0x27C364, "BB 0F 00 00 00", 0xBB, 0x10, 0x00, 0x00, 0x00);

	// ReadBitCoord (classic) out-of-bounds path: 15 -> 16 integer bits.
	WB_PATCH(module, 0x27BF64, "83 F8 0F", 0x83, 0xF8, 0x10);
	WB_PATCH(module, 0x27BF70, "41 81 E3 FF 7F 00 00", 0x41, 0x81, 0xE3, 0xFF, 0xFF, 0x00, 0x00);
	WB_PATCH(module, 0x27BF77, "83 C0 F1", 0x83, 0xC0, 0xF0);
	WB_PATCH(module, 0x27BF80, "C1 E9 0F", 0xC1, 0xE9, 0x10);
	WB_PATCH(module, 0x27BFDA, "BB 0F 00 00 00", 0xBB, 0x10, 0x00, 0x00, 0x00);

	DevMsg(eDLL_T::ENGINE, "WorldBounds: engine.dll patched (world [-32768, +65536], 16-bit coordinates)\n");
});

// Keep CVoxelTree::m_flVoxelSize (+0x208C) at 256 << (2 * nLevel) after the
// 0x1B4E13 patch doubles m_nGridSize to 512 >> (2 * nLevel).
DECLARE_HOOK(VWorldBounds_CVoxelTree__Init,
	"engine.dll + 0x1B4DF0 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 44 8B 44 24 50",
	[](auto& hook, void* pThis, void* a2, void* a3, void* a4, int nLevel) -> int64
{
	const int64 nRet = hook.Original(pThis, a2, a3, a4, nLevel);
	if (pThis && nLevel >= 0 && nLevel < 8)
		*reinterpret_cast<float*>(static_cast<uint8*>(pThis) + 0x208C) = static_cast<float>(256u << (2 * nLevel));
	return nRet;
});

//-----------------------------------------------------------------------------
// server_local.dll: clamps, cell encoding, SendProps, coordinate bits
//-----------------------------------------------------------------------------
ON_DLL_LOAD("server_local.dll", VWorldBoundsServerPatches, [](CModule& module)
{
	// Positive clamp scalars in .rdata. The negative scalars at 0x9EA9D0,
	// 0x9EA9D4 and 0x9EA9D8 stay unchanged.
	WB_PATCH(module, 0x9EA770, "FB FF FF 46", 0xFB, 0xFF, 0x7F, 0x47);
	WB_PATCH(module, 0x9EA76C, "00 FE FF 46", 0x00, 0xFF, 0x7F, 0x47);
	WB_PATCH(module, 0x9EA774, "00 00 00 47", 0x00, 0x00, 0x80, 0x47);

	// The four UpdateCell/second-cell-computation users of 0x9EA774 are the
	// -32768 cell bias, not a position clamp: keep them at 32768.0.
	float* const pCellBias = WorldBounds_AllocScalar(module, 32768.0f, "server cell bias");
	WB_REPOINT(module, 0x3BB44D, "F3 0F 58 05 1F F3 62 00", 0x9EA774, pCellBias, "UpdateCell x bias");
	WB_REPOINT(module, 0x3BB4B9, "F3 0F 58 05 B3 F2 62 00", 0x9EA774, pCellBias, "UpdateCell y bias");
	WB_REPOINT(module, 0x3BB52A, "F3 0F 58 05 42 F2 62 00", 0x9EA774, pCellBias, "UpdateCell z bias");
	WB_REPOINT(module, 0x3BC35E, "F3 0F 10 0D 0E E4 62 00", 0x9EA774, pCellBias, "second cell computation bias");

	// Positive immediate clamps: 32767.99/32768/32767 -> 65535.99/65536/65535.
	WB_PATCH(module, 0x91E37, "C7 44 24 20 FB FF FF 46", 0xC7, 0x44, 0x24, 0x20, 0xFB, 0xFF, 0x7F, 0x47);
	WB_PATCH(module, 0x91E59, "C7 44 24 24 FB FF FF 46", 0xC7, 0x44, 0x24, 0x24, 0xFB, 0xFF, 0x7F, 0x47);
	WB_PATCH(module, 0x91E7B, "C7 44 24 28 FB FF FF 46", 0xC7, 0x44, 0x24, 0x28, 0xFB, 0xFF, 0x7F, 0x47);
	WB_PATCH(module, 0x16DC9C, "C7 45 D0 FB FF FF 46", 0xC7, 0x45, 0xD0, 0xFB, 0xFF, 0x7F, 0x47);
	WB_PATCH(module, 0x16DCBB, "C7 45 D4 FB FF FF 46", 0xC7, 0x45, 0xD4, 0xFB, 0xFF, 0x7F, 0x47);
	WB_PATCH(module, 0x16DCDA, "C7 45 D8 FB FF FF 46", 0xC7, 0x45, 0xD8, 0xFB, 0xFF, 0x7F, 0x47);
	WB_PATCH(module, 0x264150, "C7 45 C0 FB FF FF 46", 0xC7, 0x45, 0xC0, 0xFB, 0xFF, 0x7F, 0x47);
	WB_PATCH(module, 0x264157, "C7 45 C4 FB FF FF 46", 0xC7, 0x45, 0xC4, 0xFB, 0xFF, 0x7F, 0x47);
	WB_PATCH(module, 0x26415E, "C7 45 C8 FB FF FF 46", 0xC7, 0x45, 0xC8, 0xFB, 0xFF, 0x7F, 0x47);
	WB_PATCH(module, 0x15616F, "C7 01 00 00 00 47", 0xC7, 0x01, 0x00, 0x00, 0x80, 0x47);
	WB_PATCH(module, 0x4A89EB, "C7 44 0C 30 00 FE FF 46", 0xC7, 0x44, 0x0C, 0x30, 0x00, 0xFF, 0x7F, 0x47);

	// Cell width: cellbits 5 -> 6 (CBaseEntity, cell width 32 -> 64) and
	// 10 -> 11 (grenade, missile). The 11-bit cell index and -32768 bias stay.
	WB_PATCH(module, 0x3A31B2, "8D 53 05", 0x8D, 0x53, 0x06);
	WB_PATCH(module, 0xC0CAC, "8D 56 0A", 0x8D, 0x56, 0x0B);
	WB_PATCH(module, 0x5DB1D7, "8D 57 0A", 0x8D, 0x57, 0x0B);

	// m_localOrigin integer bits +1 for the doubled cell widths.
	WB_PATCH(module, 0x3A2713, "C7 44 24 20 05 00 00 00", 0xC7, 0x44, 0x24, 0x20, 0x06, 0x00, 0x00, 0x00);
	WB_PATCH(module, 0x54D7BD, "C7 44 24 20 05 00 00 00", 0xC7, 0x44, 0x24, 0x20, 0x06, 0x00, 0x00, 0x00);
	WB_PATCH(module, 0x54D80E, "C7 44 24 20 05 00 00 00", 0xC7, 0x44, 0x24, 0x20, 0x06, 0x00, 0x00, 0x00);
	WB_PATCH(module, 0xBD48D, "C7 44 24 20 0A 00 00 00", 0xC7, 0x44, 0x24, 0x20, 0x0B, 0x00, 0x00, 0x00);
	WB_PATCH(module, 0x5D95DD, "C7 44 24 20 0A 00 00 00", 0xC7, 0x44, 0x24, 0x20, 0x0B, 0x00, 0x00, 0x00);

	// Ranged SendProps: the high bound of all four is the shared 0x9EA774
	// scalar patched above (+65536); the bit counts gain one bit. Their low
	// bound (0x9EA9D8, -32768) stays.
	WB_PATCH(module, 0xC5191, "C7 44 24 20 13 00 00 00", 0xC7, 0x44, 0x24, 0x20, 0x14, 0x00, 0x00, 0x00);
	WB_PATCH(module, 0xF6899, "C7 44 24 20 12 00 00 00", 0xC7, 0x44, 0x24, 0x20, 0x13, 0x00, 0x00, 0x00);
	WB_PATCH(module, 0xF68D4, "C7 44 24 20 12 00 00 00", 0xC7, 0x44, 0x24, 0x20, 0x13, 0x00, 0x00, 0x00);
	WB_PATCH(module, 0xF690F, "C7 44 24 20 12 00 00 00", 0xC7, 0x44, 0x24, 0x20, 0x13, 0x00, 0x00, 0x00);
	WB_PATCH(module, 0xF694A, "C7 44 24 20 12 00 00 00", 0xC7, 0x44, 0x24, 0x20, 0x13, 0x00, 0x00, 0x00);
	WB_PATCH(module, 0xF6985, "C7 44 24 20 12 00 00 00", 0xC7, 0x44, 0x24, 0x20, 0x13, 0x00, 0x00, 0x00);
	WB_PATCH(module, 0xF69C0, "C7 44 24 20 12 00 00 00", 0xC7, 0x44, 0x24, 0x20, 0x13, 0x00, 0x00, 0x00);
	WB_PATCH(module, 0x61F284, "C7 44 24 20 11 00 00 00", 0xC7, 0x44, 0x24, 0x20, 0x12, 0x00, 0x00, 0x00);
	WB_PATCH(module, 0x61F2F4, "C7 44 24 20 11 00 00 00", 0xC7, 0x44, 0x24, 0x20, 0x12, 0x00, 0x00, 0x00);
	WB_PATCH(module, 0x61FA34, "C7 44 24 20 11 00 00 00", 0xC7, 0x44, 0x24, 0x20, 0x12, 0x00, 0x00, 0x00);
	WB_PATCH(module, 0x61FAA4, "C7 44 24 20 11 00 00 00", 0xC7, 0x44, 0x24, 0x20, 0x12, 0x00, 0x00, 0x00);

	// bf_write/bf_read BitCoord: 15 -> 16 integer bits.
	WB_PATCH(module, 0x6637DB, "41 B8 0F 00 00 00", 0x41, 0xB8, 0x10, 0x00, 0x00, 0x00);
	WB_PATCH(module, 0x6648E4, "83 F8 0F", 0x83, 0xF8, 0x10);
	WB_PATCH(module, 0x6648F0, "41 81 E3 FF 7F 00 00", 0x41, 0x81, 0xE3, 0xFF, 0xFF, 0x00, 0x00);
	WB_PATCH(module, 0x6648F7, "83 C0 F1", 0x83, 0xC0, 0xF0);
	WB_PATCH(module, 0x664900, "C1 E9 0F", 0xC1, 0xE9, 0x10);
	WB_PATCH(module, 0x66495A, "BB 0F 00 00 00", 0xBB, 0x10, 0x00, 0x00, 0x00);

	DevMsg(eDLL_T::SERVER, "WorldBounds: server_local.dll patched (world [-32768, +65536], 16-bit coordinates)\n");
});

//-----------------------------------------------------------------------------
// client.dll: clamps, grenade/missile cell size, coordinate bits (cell bias stays)
//-----------------------------------------------------------------------------
ON_DLL_LOAD_CLIENT("client.dll", VWorldBoundsClientPatches, [](CModule& module)
{
	// Positive clamp scalars in .rdata. The negative scalars at 0x9F0CD8,
	// 0x9F0CDC and 0x9F0CE0 stay unchanged.
	WB_PATCH(module, 0x9F0A9C, "FB FF FF 46", 0xFB, 0xFF, 0x7F, 0x47);
	WB_PATCH(module, 0x9F0A98, "00 FE FF 46", 0x00, 0xFF, 0x7F, 0x47);
	WB_PATCH(module, 0x9F0AA0, "00 00 00 47", 0x00, 0x00, 0x80, 0x47);

	// The voice UI level scale at +0x3EC019 multiplies by the same 32768.0
	// scalar; keep it at 32768.0 so voice bars do not double.
	float* const pVoiceScale = WorldBounds_AllocScalar(module, 32768.0f, "client voice level scale");
	WB_REPOINT(module, 0x3EC019, "F3 0F 59 0D 7F 4A 60 00", 0x9F0AA0, pVoiceScale, "voice level scale");

	// Positive immediate clamps: 32767.99/32768/32767 -> 65535.99/65536/65535.
	WB_PATCH(module, 0x9D33A, "C7 44 24 20 FB FF FF 46", 0xC7, 0x44, 0x24, 0x20, 0xFB, 0xFF, 0x7F, 0x47);
	WB_PATCH(module, 0x9D35C, "C7 44 24 24 FB FF FF 46", 0xC7, 0x44, 0x24, 0x24, 0xFB, 0xFF, 0x7F, 0x47);
	WB_PATCH(module, 0x9D37E, "C7 44 24 28 FB FF FF 46", 0xC7, 0x44, 0x24, 0x28, 0xFB, 0xFF, 0x7F, 0x47);
	WB_PATCH(module, 0x1D4B7F, "C7 01 00 00 00 47", 0xC7, 0x01, 0x00, 0x00, 0x80, 0x47);
	WB_PATCH(module, 0x23970B, "C7 44 0C 30 00 FE FF 46", 0xC7, 0x44, 0x0C, 0x30, 0x00, 0xFF, 0x7F, 0x47);
	WB_PATCH(module, 0x2ACBA0, "C7 45 C0 FB FF FF 46", 0xC7, 0x45, 0xC0, 0xFB, 0xFF, 0x7F, 0x47);
	WB_PATCH(module, 0x2ACBA7, "C7 45 C4 FB FF FF 46", 0xC7, 0x45, 0xC4, 0xFB, 0xFF, 0x7F, 0x47);
	WB_PATCH(module, 0x2ACBAE, "C7 45 C8 FB FF FF 46", 0xC7, 0x45, 0xC8, 0xFB, 0xFF, 0x7F, 0x47);

	// bf_write/bf_read BitCoord: 15 -> 16 integer bits.
	WB_PATCH(module, 0x68188B, "41 B8 0F 00 00 00", 0x41, 0xB8, 0x10, 0x00, 0x00, 0x00);
	WB_PATCH(module, 0x67E1F4, "83 F8 0F", 0x83, 0xF8, 0x10);
	WB_PATCH(module, 0x67E200, "41 81 E3 FF 7F 00 00", 0x41, 0x81, 0xE3, 0xFF, 0xFF, 0x00, 0x00);
	WB_PATCH(module, 0x67E207, "83 C0 F1", 0x83, 0xC0, 0xF0);
	WB_PATCH(module, 0x67E210, "C1 E9 0F", 0xC1, 0xE9, 0x10);
	WB_PATCH(module, 0x67E26A, "BB 0F 00 00 00", 0xBB, 0x10, 0x00, 0x00, 0x00);

	// C_BaseGrenade and C_Missile exclude m_cellBits and hardcode cellbits 10 /
	// cellwidth 1024 in their constructors; match server_local.dll (11 / 2048)
	// so reconstructed grenade and missile origins are not shifted by -16384.
	WB_PATCH(module, 0xB5DD1, "83 BB 20 01 00 00 0A 74 14 C7 83 20 01 00 00 0A 00 00 00 C7 83 24 01 00 00 00 04 00 00",
		0x83, 0xBB, 0x20, 0x01, 0x00, 0x00, 0x0B, 0x74, 0x14, 0xC7, 0x83, 0x20, 0x01, 0x00, 0x00, 0x0B, 0x00, 0x00, 0x00, 0xC7, 0x83, 0x24, 0x01, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00);
	WB_PATCH(module, 0x4EF71E, "83 BB 20 01 00 00 0A 74 14 C7 83 20 01 00 00 0A 00 00 00 C7 83 24 01 00 00 00 04 00 00",
		0x83, 0xBB, 0x20, 0x01, 0x00, 0x00, 0x0B, 0x74, 0x14, 0xC7, 0x83, 0x20, 0x01, 0x00, 0x00, 0x0B, 0x00, 0x00, 0x00, 0xC7, 0x83, 0x24, 0x01, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00);

	DevMsg(eDLL_T::CLIENT, "WorldBounds: client.dll patched (world [-32768, +65536], 16-bit coordinates)\n");
});
