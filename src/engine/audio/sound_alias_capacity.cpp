//=============================================================================//
//
// Purpose: More room in the native sound-alias tables (LOCAL CHANGE, not
//          upstream; see sound_alias_capacity.h and docs/LOCAL_CHANGES.md).
//
// Static layout of the stock tables (engine.dll .data):
//   names       0x1883710  { const char* lowercased name; int index; int pad }
//                          16 bytes x 18552, sorted by name after the load
//   variations  0x100B130  400 bytes x 22204 ("ranges"; an alias holds up to
//                          16 indexes at +0x190)
//   aliases     0x6F9110   512 bytes x 18552 (+0 index, +0x1E0 interned name)
// The globals that follow a table (0x18CBE90 after the names, the mixgroup
// array 0x1008110 after the aliases) are separate and stay where they are.
//
// Every instruction that addresses a table (52 rip-relative, 2 image-relative)
// is pointed at the new allocation, and the capacity checks and the clears in
// S_LoadSoundScripts get the new sizes. Ported from the relocation upstream
// had before 6fd00b8 (5ebd4c2 engine/r2look_sound.cpp), without its hidden
// generated-alias tail: every alias here belongs to the native table and CRC.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/audio/sound_audio_file.h"
#include "engine/audio/sound_alias_capacity.h"

// Capacities. The wire carries an alias index as a signed 16-bit value
// (SVC_Sounds), so 32767 is the hard ceiling. The stock scripts take about
// 18480 aliases and 22200 variations; this leaves about 6000 aliases and
// 10500 variations for addons.
constexpr uint32 SOUND_ALIAS_CAPACITY = 24576;
constexpr uint32 SOUND_VARIATION_CAPACITY = 32768;
constexpr uint32 SOUND_ALIAS_CAPACITY_STOCK = 18552;
constexpr uint32 SOUND_VARIATION_CAPACITY_STOCK = 22204;
static_assert(SOUND_ALIAS_CAPACITY <= 32767, "alias indexes are signed 16-bit on the wire");

constexpr size_t SOUND_VARIATION_RECORD_BYTES = 400;

constexpr int SOUND_TABLE_RIP_REFERENCES = 52;
constexpr int SOUND_TABLE_IMAGE_REFERENCES = 2;
constexpr int SOUND_TABLE_BOUNDS = 7;
static CMemory s_RipSites[SOUND_TABLE_RIP_REFERENCES];
static CMemory s_ImageSites[SOUND_TABLE_IMAGE_REFERENCES];
static CMemory s_BoundSites[SOUND_TABLE_BOUNDS];

// The name lookup reads entry -1 of an empty table and the enumerator one
// terminal null entry past the last name: both belong to the allocation (a
// 16-byte lead and one trailing entry) instead of the globals around it.
constexpr size_t SOUND_NAME_BYTES = (SOUND_ALIAS_CAPACITY + 2ull) * SOUND_NAME_RECORD_BYTES;
constexpr size_t SOUND_VARIATION_BYTES = SOUND_VARIATION_CAPACITY * SOUND_VARIATION_RECORD_BYTES;
constexpr size_t SOUND_ALIAS_BYTES = SOUND_ALIAS_CAPACITY * SOUND_ALIAS_RECORD_BYTES;
constexpr size_t SOUND_STORAGE_BYTES = SOUND_NAME_BYTES + SOUND_VARIATION_BYTES + SOUND_ALIAS_BYTES;
static_assert(SOUND_STORAGE_BYTES < 0x4000000, "the allocation must stay far inside rip-relative reach");

enum SoundTable_t : uint8
{
	SOUND_TABLE_NAMES,
	SOUND_TABLE_VARIATIONS,
	SOUND_TABLE_ALIASES,
};

// Start of each table in the allocation, and its logical size.
constexpr size_t s_TableOffsets[] = { SOUND_NAME_RECORD_BYTES, SOUND_NAME_BYTES, SOUND_NAME_BYTES + SOUND_VARIATION_BYTES };
constexpr size_t s_TableBytes[] = { SOUND_ALIAS_CAPACITY * SOUND_NAME_RECORD_BYTES, SOUND_VARIATION_BYTES, SOUND_ALIAS_BYTES };

struct SoundTableReference_t
{
	uint32 m_nRva;
	uint8 m_nSize;          // instruction length
	uint8 m_nDisplacement;  // offset of the disp32 in the instruction
	SoundTable_t m_eTable;
	uint32 m_nOffset;       // operand address - table start
};

// 'lea/movss reg, [rip+disp32]': disp32 is relative to the end of the
// instruction. Same order as s_RipSites (bindings below).
static const SoundTableReference_t s_RipReferences[SOUND_TABLE_RIP_REFERENCES] =
{
	{ 0x41CE2, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x425D2, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x439A3, 7, 3, SOUND_TABLE_ALIASES, 0x0 },
	{ 0x43AB1, 7, 3, SOUND_TABLE_ALIASES, 0x1E8 },
	{ 0x44961, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x46251, 7, 3, SOUND_TABLE_ALIASES, 0x0 },
	{ 0x46265, 7, 3, SOUND_TABLE_NAMES, 0x0 },
	{ 0x4627C, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x46678, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x466A7, 7, 3, SOUND_TABLE_ALIASES, 0x1FE },
	{ 0x4677E, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x46841, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x46900, 7, 3, SOUND_TABLE_NAMES, 0x0 },
	{ 0x469C6, 7, 3, SOUND_TABLE_ALIASES, 0x0 },
	{ 0x46CDD, 7, 3, SOUND_TABLE_NAMES, 0x0 },
	{ 0x492E9, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x49E72, 7, 3, SOUND_TABLE_ALIASES, 0x0 },
	{ 0x49FB1, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x4A009, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x4A070, 7, 3, SOUND_TABLE_ALIASES, 0x1FE },
	{ 0x4A14C, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x4A34E, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x4A4E3, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x4A677, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x4AF3C, 7, 3, SOUND_TABLE_ALIASES, 0x0 },
	{ 0x4C0DE, 7, 3, SOUND_TABLE_ALIASES, 0x1FE },
	{ 0x4C266, 7, 3, SOUND_TABLE_ALIASES, 0x0 },
	{ 0x4C271, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x4CA54, 7, 3, SOUND_TABLE_ALIASES, 0x0 },
	{ 0x4DED5, 7, 3, SOUND_TABLE_ALIASES, 0x0 },
	{ 0x4EFF1, 7, 3, SOUND_TABLE_ALIASES, 0x0 },
	{ 0x4F052, 7, 3, SOUND_TABLE_ALIASES, 0x0 },
	{ 0x4F6C9, 7, 3, SOUND_TABLE_ALIASES, 0x0 },
	{ 0x4F7B0, 7, 3, SOUND_TABLE_ALIASES, 0x0 },
	{ 0x4F7C7, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x4F933, 7, 3, SOUND_TABLE_ALIASES, 0x0 },
	{ 0x4FA82, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x4FA93, 7, 3, SOUND_TABLE_ALIASES, 0x0 },
	{ 0x503D2, 7, 3, SOUND_TABLE_ALIASES, 0x10A },
	{ 0x503D9, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x504C0, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x50C33, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x50E08, 7, 3, SOUND_TABLE_ALIASES, 0x0 },
	{ 0x50F92, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x50F9D, 7, 3, SOUND_TABLE_ALIASES, 0x0 },
	{ 0x51B93, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x51CB7, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x51F37, 7, 3, SOUND_TABLE_ALIASES, 0x0 },
	{ 0x52237, 7, 3, SOUND_TABLE_ALIASES, 0x0 },
	{ 0x52275, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x52782, 7, 3, SOUND_TABLE_VARIATIONS, 0x0 },
	{ 0x541A4, 7, 3, SOUND_TABLE_ALIASES, 0x1FE },
};

// 'mov [rdi+rcx*8+disp32], reg' in the alias parser (0x43900): rdi holds the
// image base ('lea rdi, __ImageBase'), so disp32 is the table address minus
// the image base. Same order as s_ImageSites.
static const SoundTableReference_t s_ImageReferences[SOUND_TABLE_IMAGE_REFERENCES] =
{
	{ 0x43E25, 8, 4, SOUND_TABLE_NAMES, 0x0 },
	{ 0x43E30, 7, 3, SOUND_TABLE_NAMES, 0x8 },
};

struct SoundTableBound_t
{
	uint32 m_nRva;
	uint8 m_nImmediate;  // offset of the imm32 in the instruction
	uint32 m_nStock;     // what the instruction holds
	uint32 m_nValue;     // what it gets
};

// Same order as s_BoundSites.
static const SoundTableBound_t s_Bounds[SOUND_TABLE_BOUNDS] =
{
	{ 0x43937, 1, SOUND_ALIAS_CAPACITY_STOCK, SOUND_ALIAS_CAPACITY },          // cmp eax, 18552: "Too many sound aliases"
	{ 0x4393E, 2, SOUND_ALIAS_CAPACITY_STOCK, SOUND_ALIAS_CAPACITY },          // mov r9d, 18552: the message's limit
	{ 0x41CA1, 3, SOUND_VARIATION_CAPACITY_STOCK, SOUND_VARIATION_CAPACITY },  // cmp r8d, 22204: MAX_SOUND_RANGES (one-wave adder)
	{ 0x42553, 2, SOUND_VARIATION_CAPACITY_STOCK, SOUND_VARIATION_CAPACITY },  // cmp ecx, 22204: MAX_SOUND_RANGES (rndwave adder)
	{ 0x4624B, 2, 0x90F000, static_cast<uint32>(SOUND_ALIAS_BYTES) },       // S_LoadSoundScripts: memset(aliases, 0, 0x90F000)
	{ 0x4625F, 2, 0x48780, static_cast<uint32>(SOUND_NAME_BYTES - SOUND_NAME_RECORD_BYTES) }, // memset(names, 0, 0x48780): names + terminal entry
	{ 0x46276, 2, 0x8785C0, static_cast<uint32>(SOUND_VARIATION_BYTES) },   // memset(variations, 0, 0x8785C0)
};

static uint8* s_pStorage = nullptr; // process lifetime: code points into it

const uint8* SoundAliasCapacity_GetAliasRecords(void)
{
	return s_pStorage ? s_pStorage + s_TableOffsets[SOUND_TABLE_ALIASES] : nullptr;
}

const uint8* SoundAliasCapacity_GetVariationRecords(void)
{
	return s_pStorage ? s_pStorage + s_TableOffsets[SOUND_TABLE_VARIATIONS] : nullptr;
}

void SoundAliasCapacity_Report(void)
{
	const uint32 nAliases = s_pStorage ? SOUND_ALIAS_CAPACITY : SOUND_ALIAS_CAPACITY_STOCK;
	const uint32 nVariations = s_pStorage ? SOUND_VARIATION_CAPACITY : SOUND_VARIATION_CAPACITY_STOCK;
	Msg(eDLL_T::AUDIO, "delta_soundtable_info: tables %s: aliases %d of %u (%d free), variations %d of %u (%d free); stock capacity %u / %u\n",
		s_pStorage ? "moved" : "stock", SoundAlias_GetCount(), nAliases, static_cast<int>(nAliases) - SoundAlias_GetCount(),
		SoundAlias_GetVariationCount(), nVariations, static_cast<int>(nVariations) - SoundAlias_GetVariationCount(),
		SOUND_ALIAS_CAPACITY_STOCK, SOUND_VARIATION_CAPACITY_STOCK);
}

//-----------------------------------------------------------------------------
// Purpose: a free region within +-2 GB of the image, so every rip-relative and
//          image-relative disp32 reaches each byte of it
//-----------------------------------------------------------------------------
static uint8* SoundAliasCapacity_AllocateNear(const uintp nImage, const size_t nImageSize)
{
	SYSTEM_INFO info = {};
	GetSystemInfo(&info);
	const uintp nGranularity = info.dwAllocationGranularity;
	const uintp nAppMin = reinterpret_cast<uintp>(info.lpMinimumApplicationAddress);
	const uintp nAppMax = reinterpret_cast<uintp>(info.lpMaximumApplicationAddress);
	const uintp nReach = 0x7FFFFFFFull - SOUND_STORAGE_BYTES - nImageSize;
	const uintp nLower = Max(nImage > nReach ? nImage - nReach : nAppMin, nAppMin);
	const uintp nUpper = nImage < nAppMax - nReach ? nImage + nReach : nAppMax;

	for (uintp nCursor = nLower; nCursor < nUpper;)
	{
		MEMORY_BASIC_INFORMATION region = {};
		if (!VirtualQuery(reinterpret_cast<const void*>(nCursor), &region, sizeof(region)))
			return nullptr;

		const uintp nBegin = reinterpret_cast<uintp>(region.BaseAddress);
		const uintp nEnd = nBegin + region.RegionSize;

		if (region.State == MEM_FREE)
		{
			const uintp nCandidate = (Max(nBegin, nLower) + nGranularity - 1) & ~(nGranularity - 1);
			if (nCandidate < nEnd && SOUND_STORAGE_BYTES <= nEnd - nCandidate && nCandidate + SOUND_STORAGE_BYTES <= nUpper)
			{
				void* const pBlock = VirtualAlloc(reinterpret_cast<void*>(nCandidate), SOUND_STORAGE_BYTES, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
				if (pBlock)
					return static_cast<uint8*>(pBlock);
			}
		}
		if (nEnd <= nCursor)
			return nullptr;
		nCursor = nEnd;
	}
	return nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: the new disp32 of a reference: relative to the end of the
//          instruction, or to the image base for the image-relative forms
//-----------------------------------------------------------------------------
static int64 SoundAliasCapacity_Displacement(const SoundTableReference_t& ref, const uint8* const pStorage, const uintp nImage, const bool bImageRelative)
{
	const int64 nTarget = reinterpret_cast<int64>(pStorage + s_TableOffsets[ref.m_eTable] + ref.m_nOffset);
	return nTarget - static_cast<int64>(bImageRelative ? nImage : nImage + ref.m_nRva + ref.m_nSize);
}

static bool SoundAliasCapacity_FitsDisp32(const int64 nDisplacement)
{
	return nDisplacement >= INT32_MIN && nDisplacement <= INT32_MAX;
}

static void SoundAliasCapacity_PatchDisplacement(const CMemory& site, const SoundTableReference_t& ref, const int64 nDisplacement)
{
	vector<uint8> bytes(site.RCast<const uint8*>(), site.RCast<const uint8*>() + ref.m_nSize);
	const int32 nValue = static_cast<int32>(nDisplacement);
	memcpy(bytes.data() + ref.m_nDisplacement, &nValue, sizeof(nValue));
	site.Patch(bytes);
}

//-----------------------------------------------------------------------------
// Purpose: moves the tables while engine.dll loads (the stock tables are still
//          empty; detours attach after the load callbacks)
//-----------------------------------------------------------------------------
static bool SoundAliasCapacity_Relocate(void)
{
	const uintp nImage = g_EngineDll.GetModuleBase();
	uint8* const pStorage = SoundAliasCapacity_AllocateNear(nImage, g_EngineDll.GetModuleSize());
	if (!pStorage)
	{
		Warning(eDLL_T::AUDIO, "Sound tables: cannot allocate %zu bytes within reach of engine.dll; stock capacity (%u aliases)\n",
			SOUND_STORAGE_BYTES, SOUND_ALIAS_CAPACITY_STOCK);
		return false;
	}

	// Every displacement is checked before the first write, so the code is
	// either fully patched or untouched.
	bool bReachable = true;
	for (int i = 0; i < SOUND_TABLE_RIP_REFERENCES; ++i)
		bReachable = bReachable && SoundAliasCapacity_FitsDisp32(SoundAliasCapacity_Displacement(s_RipReferences[i], pStorage, nImage, false));
	for (int i = 0; i < SOUND_TABLE_IMAGE_REFERENCES; ++i)
		bReachable = bReachable && SoundAliasCapacity_FitsDisp32(SoundAliasCapacity_Displacement(s_ImageReferences[i], pStorage, nImage, true));

	if (!bReachable)
	{
		VirtualFree(pStorage, 0, MEM_RELEASE);
		Warning(eDLL_T::AUDIO, "Sound tables: allocation out of disp32 reach of engine.dll; stock capacity (%u aliases)\n",
			SOUND_ALIAS_CAPACITY_STOCK);
		return false;
	}

	for (int i = 0; i < SOUND_TABLE_RIP_REFERENCES; ++i)
	{
		const SoundTableReference_t& ref = s_RipReferences[i];
		Assert(s_RipSites[i].GetPtr() == nImage + ref.m_nRva && ref.m_nOffset < s_TableBytes[ref.m_eTable]);
		SoundAliasCapacity_PatchDisplacement(s_RipSites[i], ref, SoundAliasCapacity_Displacement(ref, pStorage, nImage, false));
	}
	for (int i = 0; i < SOUND_TABLE_IMAGE_REFERENCES; ++i)
	{
		const SoundTableReference_t& ref = s_ImageReferences[i];
		Assert(s_ImageSites[i].GetPtr() == nImage + ref.m_nRva);
		SoundAliasCapacity_PatchDisplacement(s_ImageSites[i], ref, SoundAliasCapacity_Displacement(ref, pStorage, nImage, true));
	}
	for (int i = 0; i < SOUND_TABLE_BOUNDS; ++i)
	{
		const SoundTableBound_t& bound = s_Bounds[i];
		const CMemory& site = s_BoundSites[i];
		vector<uint8> bytes(site.RCast<const uint8*>(), site.RCast<const uint8*>() + bound.m_nImmediate + sizeof(uint32));
		Assert(memcmp(bytes.data() + bound.m_nImmediate, &bound.m_nStock, sizeof(uint32)) == 0);
		memcpy(bytes.data() + bound.m_nImmediate, &bound.m_nValue, sizeof(uint32));
		site.Patch(bytes);
	}
	FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(nImage), g_EngineDll.GetModuleSize());

	s_pStorage = pStorage;
	return true;
}

ON_DLL_LOAD("engine.dll", VSoundAliasCapacityBindings, [](CModule&)
{
	// Complete instructions (lea/movss reg, [rip+table]).
	s_RipSites[0] = Module_CheckedRVA(g_EngineDll, 0x41CE2, "48 8D 05 47 94 FC 00");
	s_RipSites[1] = Module_CheckedRVA(g_EngineDll, 0x425D2, "48 8D 05 57 8B FC 00");
	s_RipSites[2] = Module_CheckedRVA(g_EngineDll, 0x439A3, "48 8D 05 66 57 6B 00");
	s_RipSites[3] = Module_CheckedRVA(g_EngineDll, 0x43AB1, "4C 8D 0D 40 58 6B 00");
	s_RipSites[4] = Module_CheckedRVA(g_EngineDll, 0x44961, "4C 8D 2D C8 67 FC 00");
	s_RipSites[5] = Module_CheckedRVA(g_EngineDll, 0x46251, "48 8D 0D B8 2E 6B 00");
	s_RipSites[6] = Module_CheckedRVA(g_EngineDll, 0x46265, "48 8D 35 A4 D4 83 01");
	s_RipSites[7] = Module_CheckedRVA(g_EngineDll, 0x4627C, "48 8D 0D AD 4E FC 00");
	s_RipSites[8] = Module_CheckedRVA(g_EngineDll, 0x46678, "48 8D 0D B1 4A FC 00");
	s_RipSites[9] = Module_CheckedRVA(g_EngineDll, 0x466A7, "4C 8D 3D 60 2C 6B 00");
	s_RipSites[10] = Module_CheckedRVA(g_EngineDll, 0x4677E, "48 8D 0D AB 49 FC 00");
	s_RipSites[11] = Module_CheckedRVA(g_EngineDll, 0x46841, "48 8D 0D E8 48 FC 00");
	s_RipSites[12] = Module_CheckedRVA(g_EngineDll, 0x46900, "48 8D 2D 09 CE 83 01");
	s_RipSites[13] = Module_CheckedRVA(g_EngineDll, 0x469C6, "48 8D 0D 43 27 6B 00");
	s_RipSites[14] = Module_CheckedRVA(g_EngineDll, 0x46CDD, "4C 8D 3D 2C CA 83 01");
	s_RipSites[15] = Module_CheckedRVA(g_EngineDll, 0x492E9, "48 8D 35 40 1E FC 00");
	s_RipSites[16] = Module_CheckedRVA(g_EngineDll, 0x49E72, "48 8D 05 97 F2 6A 00");
	s_RipSites[17] = Module_CheckedRVA(g_EngineDll, 0x49FB1, "48 8D 05 78 11 FC 00");
	s_RipSites[18] = Module_CheckedRVA(g_EngineDll, 0x4A009, "48 8D 05 20 11 FC 00");
	s_RipSites[19] = Module_CheckedRVA(g_EngineDll, 0x4A070, "4C 8D 35 97 F2 6A 00");
	s_RipSites[20] = Module_CheckedRVA(g_EngineDll, 0x4A14C, "48 8D 35 DD 0F FC 00");
	s_RipSites[21] = Module_CheckedRVA(g_EngineDll, 0x4A34E, "48 8D 35 DB 0D FC 00");
	s_RipSites[22] = Module_CheckedRVA(g_EngineDll, 0x4A4E3, "48 8D 35 46 0C FC 00");
	s_RipSites[23] = Module_CheckedRVA(g_EngineDll, 0x4A677, "48 8D 2D B2 0A FC 00");
	s_RipSites[24] = Module_CheckedRVA(g_EngineDll, 0x4AF3C, "48 8D 0D CD E1 6A 00");
	s_RipSites[25] = Module_CheckedRVA(g_EngineDll, 0x4C0DE, "48 8D 0D 29 D2 6A 00");
	s_RipSites[26] = Module_CheckedRVA(g_EngineDll, 0x4C266, "4C 8D 3D A3 CE 6A 00");
	s_RipSites[27] = Module_CheckedRVA(g_EngineDll, 0x4C271, "4C 8D 25 B8 EE FB 00");
	s_RipSites[28] = Module_CheckedRVA(g_EngineDll, 0x4CA54, "4C 8D 2D B5 C6 6A 00");
	s_RipSites[29] = Module_CheckedRVA(g_EngineDll, 0x4DED5, "4C 8D 2D 34 B2 6A 00");
	s_RipSites[30] = Module_CheckedRVA(g_EngineDll, 0x4EFF1, "48 8D 15 18 A1 6A 00");
	s_RipSites[31] = Module_CheckedRVA(g_EngineDll, 0x4F052, "48 8D 15 B7 A0 6A 00");
	s_RipSites[32] = Module_CheckedRVA(g_EngineDll, 0x4F6C9, "48 8D 15 40 9A 6A 00");
	s_RipSites[33] = Module_CheckedRVA(g_EngineDll, 0x4F7B0, "48 8D 0D 59 99 6A 00");
	s_RipSites[34] = Module_CheckedRVA(g_EngineDll, 0x4F7C7, "48 8D 3D 62 B9 FB 00");
	s_RipSites[35] = Module_CheckedRVA(g_EngineDll, 0x4F933, "48 8D 05 D6 97 6A 00");
	s_RipSites[36] = Module_CheckedRVA(g_EngineDll, 0x4FA82, "48 8D 3D A7 B6 FB 00");
	s_RipSites[37] = Module_CheckedRVA(g_EngineDll, 0x4FA93, "48 8D 0D 76 96 6A 00");
	s_RipSites[38] = Module_CheckedRVA(g_EngineDll, 0x503D2, "4C 8D 2D 41 8E 6A 00");
	s_RipSites[39] = Module_CheckedRVA(g_EngineDll, 0x503D9, "48 8D 0D 50 AD FB 00");
	s_RipSites[40] = Module_CheckedRVA(g_EngineDll, 0x504C0, "48 8D 0D 69 AC FB 00");
	s_RipSites[41] = Module_CheckedRVA(g_EngineDll, 0x50C33, "48 8D 05 F6 A4 FB 00");
	s_RipSites[42] = Module_CheckedRVA(g_EngineDll, 0x50E08, "48 8D 15 01 83 6A 00");
	s_RipSites[43] = Module_CheckedRVA(g_EngineDll, 0x50F92, "48 8D 05 97 A1 FB 00");
	s_RipSites[44] = Module_CheckedRVA(g_EngineDll, 0x50F9D, "48 8D 0D 6C 81 6A 00");
	s_RipSites[45] = Module_CheckedRVA(g_EngineDll, 0x51B93, "4C 8D 05 96 95 FB 00");
	s_RipSites[46] = Module_CheckedRVA(g_EngineDll, 0x51CB7, "48 8D 05 72 94 FB 00");
	s_RipSites[47] = Module_CheckedRVA(g_EngineDll, 0x51F37, "4C 8D 15 D2 71 6A 00");
	s_RipSites[48] = Module_CheckedRVA(g_EngineDll, 0x52237, "48 8D 2D D2 6E 6A 00");
	s_RipSites[49] = Module_CheckedRVA(g_EngineDll, 0x52275, "4C 8D 35 B4 8E FB 00");
	s_RipSites[50] = Module_CheckedRVA(g_EngineDll, 0x52782, "4C 8D 35 A7 89 FB 00");
	s_RipSites[51] = Module_CheckedRVA(g_EngineDll, 0x541A4, "48 8D 0D 63 51 6A 00");

	// mov [rdi+rcx*8+names-__ImageBase], rax / eax
	s_ImageSites[0] = Module_CheckedRVA(g_EngineDll, 0x43E25, "48 89 84 CF 10 37 88 01");
	s_ImageSites[1] = Module_CheckedRVA(g_EngineDll, 0x43E30, "89 84 CF 18 37 88 01");

	// Capacity checks and clear extents.
	s_BoundSites[0] = Module_CheckedRVA(g_EngineDll, 0x43937, "3D 78 48 00 00");
	s_BoundSites[1] = Module_CheckedRVA(g_EngineDll, 0x4393E, "41 B9 78 48 00 00");
	s_BoundSites[2] = Module_CheckedRVA(g_EngineDll, 0x41CA1, "41 81 F8 BC 56 00 00");
	s_BoundSites[3] = Module_CheckedRVA(g_EngineDll, 0x42553, "81 F9 BC 56 00 00");
	s_BoundSites[4] = Module_CheckedRVA(g_EngineDll, 0x4624B, "41 B8 00 F0 90 00");
	s_BoundSites[5] = Module_CheckedRVA(g_EngineDll, 0x4625F, "41 B8 80 87 04 00");
	s_BoundSites[6] = Module_CheckedRVA(g_EngineDll, 0x46276, "41 B8 C0 85 87 00");
});

ON_DLL_LOAD_RELIESON("engine.dll", VSoundAliasCapacityPatches, (VSoundAliasCapacityBindings, VSoundAliasBindings), [](CModule&)
{
	// The stock tables must still be empty: never move live storage.
	if (s_pStorage || SoundAlias_GetCount() != 0 || SoundAlias_GetVariationCount() != 0 || !SoundAliasCapacity_Relocate())
		return;

	Msg(eDLL_T::AUDIO, "Sound tables: moved (%d references, %d bounds) to %p: %u aliases / %u variations (stock %u / %u)\n",
		SOUND_TABLE_RIP_REFERENCES + SOUND_TABLE_IMAGE_REFERENCES, SOUND_TABLE_BOUNDS, s_pStorage,
		SOUND_ALIAS_CAPACITY, SOUND_VARIATION_CAPACITY, SOUND_ALIAS_CAPACITY_STOCK, SOUND_VARIATION_CAPACITY_STOCK);
});
