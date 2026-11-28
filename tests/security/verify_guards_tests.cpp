//===========================================================================//
//
// Purpose: Unit tests for the TFO VERIFY crash guards (docs/re/tfo_verify_guards.md):
//          weapon-info table lookup (#2), world light probes (#3), CMaterial
//          shader record (#4), DX11 texture-alias lifetime (#5), and missing
//          VMT error-material fallback (#6).
//
//===========================================================================//
#include "core/stdafx.h"
#include "tier0/platform.h"
#include "engine/gl_rmain.h"
#include "game/client/weaponinfo.h"
#include "materialsystem/cmaterialstate.h"
#include "materialsystem/shaderapidx11/texturealias.h"
#include "security_tests.h"

#include <array>
#include <cstdlib>
#include <unordered_map>
#include <utility>
#include <vector>

//-----------------------------------------------------------------------------
// #2: Weapon info dictionary bounds check (314b78d)
//-----------------------------------------------------------------------------
namespace
{
struct FakeWeaponDictNode
{
	uint8 header[16];
	void* pRecord;
};
static_assert(sizeof(FakeWeaponDictNode) == WeaponInfo::kNodeSize);
static_assert(offsetof(FakeWeaponDictNode, pRecord) == WeaponInfo::kNodeValueOffset);

void WriteDictField(uint8* pDict, size_t nOffset, const void* pValue, size_t nSize)
{
	memcpy(pDict + nOffset, pValue, nSize);
}
} // namespace

static void VerifyGuards_TestWeaponInfo()
{
	uint8 dummyRecordA[256] = {};
	uint8 dummyRecordB[256] = {};
	FakeWeaponDictNode nodes[4] = {};
	nodes[0].pRecord = dummyRecordA;
	nodes[1].pRecord = dummyRecordB;
	nodes[2].pRecord = reinterpret_cast<void*>(static_cast<uintp>(0x40)); // bogus low address
	nodes[3].pRecord = nullptr;

	uint8 dict[64] = {};
	const uintp pElems = reinterpret_cast<uintp>(nodes);
	const int64 nAllocCount = 4;
	const uint16 nNumElements = 2;
	const uint16 nLastAlloc = 2;
	WriteDictField(dict, WeaponInfo::kElementsOffset, &pElems, sizeof(pElems));
	WriteDictField(dict, WeaponInfo::kAllocCountOffset, &nAllocCount, sizeof(nAllocCount));
	WriteDictField(dict, WeaponInfo::kNumElementsOffset, &nNumElements, sizeof(nNumElements));
	WriteDictField(dict, WeaponInfo::kLastAllocOffset, &nLastAlloc, sizeof(nLastAlloc));

	Check(WeaponInfo::ResolveRecord(dict, 0) == dummyRecordA, "weaponinfo: valid index 0 resolved");
	Check(WeaponInfo::ResolveRecord(dict, 1) == dummyRecordB, "weaponinfo: valid index 1 resolved");
	Check(WeaponInfo::ResolveRecord(dict, 2) == nullptr, "weaponinfo: sub-64KiB record pointer rejected");
	Check(WeaponInfo::ResolveRecord(dict, 3) == nullptr, "weaponinfo: index past m_LastAlloc rejected");
	Check(WeaponInfo::ResolveRecord(dict, WeaponInfo::kInvalidIndex) == nullptr, "weaponinfo: 0xFFFF rejected");
	Check(WeaponInfo::ResolveRecord(nullptr, 0) == nullptr, "weaponinfo: null dict rejected");
	Check(WeaponInfo::NumElements(dict) == 2, "weaponinfo: NumElements reads +0x2A");

	// Empty dict (m_LastAlloc == 0xFFFF) rejects index 0.
	const uint16 nEmptyLast = WeaponInfo::kInvalidIndex;
	WriteDictField(dict, WeaponInfo::kLastAllocOffset, &nEmptyLast, sizeof(nEmptyLast));
	Check(WeaponInfo::ResolveRecord(dict, 0) == nullptr, "weaponinfo: empty dict rejects index 0");

	// Freed/null elements pointer rejected.
	WriteDictField(dict, WeaponInfo::kLastAllocOffset, &nLastAlloc, sizeof(nLastAlloc));
	const uintp nNullElems = 0;
	WriteDictField(dict, WeaponInfo::kElementsOffset, &nNullElems, sizeof(nNullElems));
	Check(WeaponInfo::ResolveRecord(dict, 0) == nullptr, "weaponinfo: null m_pElements rejected");
}

//-----------------------------------------------------------------------------
// #3: World light probes guard (875e4b4)
//-----------------------------------------------------------------------------
static void VerifyGuards_TestWorldLight()
{
	Check(WorldLight::WorldLightProbesUnavailable(nullptr), "worldlight: null worldbrush unavailable");

	uint8 brush[0x200] = {};
	Check(WorldLight::WorldLightProbesUnavailable(brush), "worldlight: null probe table at +0x178 unavailable");

	int dummyProbes = 1;
	const void* pProbes = &dummyProbes;
	memcpy(brush + WorldLight::kBrushProbeTableOffset, &pProbes, sizeof(pProbes));
	Check(!WorldLight::WorldLightProbesUnavailable(brush), "worldlight: non-null probe table available");

	float out[3] = { 0.0f, 0.25f, 0.5f };
	Check(WorldLight::WriteDefaultWhite(out) == out, "worldlight: WriteDefaultWhite returns pOut");
	Check(out[0] == 1.0f && out[1] == 1.0f && out[2] == 1.0f, "worldlight: WriteDefaultWhite sets (1,1,1)");
	Check(WorldLight::WriteDefaultWhite(nullptr) == nullptr, "worldlight: WriteDefaultWhite tolerates null");
}

//-----------------------------------------------------------------------------
// #4: CMaterial shader record guard (b72d273 / e865452)
//-----------------------------------------------------------------------------
namespace
{
static void* s_pLastAllocatedBlock = nullptr;
static size_t s_nLastAllocatedSize = 0;
static bool s_bFailAlloc = false;

void* FakeShaderAlloc(const size_t nBytes)
{
	s_nLastAllocatedSize = nBytes;
	if (s_bFailAlloc)
		return nullptr;

	s_pLastAllocatedBlock = malloc(nBytes);
	if (s_pLastAllocatedBlock)
		memset(s_pLastAllocatedBlock, 0xCC, nBytes); // fill non-zero so we verify zero-init
	return s_pLastAllocatedBlock;
}
} // namespace

static void VerifyGuards_TestShaderRecord()
{
	// Inline texture handle predicate.
	Check(!MaterialShaderRecord::IsInlineTextureHandle(0), "shaderrecord: 0 is not an inline handle");
	Check(MaterialShaderRecord::IsInlineTextureHandle(0x0F87), "shaderrecord: 0xF87 is an inline handle");
	Check(MaterialShaderRecord::IsInlineTextureHandle(0xFFFF), "shaderrecord: 0xFFFF is an inline handle");
	Check(!MaterialShaderRecord::IsInlineTextureHandle(0x10000), "shaderrecord: 0x10000 is user pointer space");
	Check(!MaterialShaderRecord::IsInlineTextureHandle(0x00007FF700000000ull), "shaderrecord: 64-bit heap pointer is not inline");

	// ClearUnownedShaderRecordTable: clears unowned non-zero slot, preserves owned heap table.
	uint8 record[24] = {};
	MaterialShaderRecord::WriteDword(record, MaterialShaderRecord::kShaderRecordFlagsOffset, 0);
	MaterialShaderRecord::WriteQword(record, MaterialShaderRecord::kShaderRecordTableOffset, 0x0FC5);
	Check(MaterialShaderRecord::ClearUnownedShaderRecordTable(record), "shaderrecord: unowned inline handle cleared");
	Check(MaterialShaderRecord::ReadQword(record, MaterialShaderRecord::kShaderRecordTableOffset) == 0, "shaderrecord: cleared slot is 0");
	Check(!MaterialShaderRecord::ClearUnownedShaderRecordTable(record), "shaderrecord: already-zero slot returns false");

	const uint64 nOwnedPtr = 0x0000018000040000ull;
	MaterialShaderRecord::WriteDword(record, MaterialShaderRecord::kShaderRecordFlagsOffset, MaterialShaderRecord::kShaderRecordOwnsTableFlag | 0x5u);
	MaterialShaderRecord::WriteQword(record, MaterialShaderRecord::kShaderRecordTableOffset, nOwnedPtr);
	Check(!MaterialShaderRecord::ClearUnownedShaderRecordTable(record), "shaderrecord: owned heap table preserved");
	Check(MaterialShaderRecord::ReadQword(record, MaterialShaderRecord::kShaderRecordTableOffset) == nOwnedPtr, "shaderrecord: owned pointer intact");

	// RepairShaderRecordTable: replaces inline handle with zeroed heap block and sets owns-table bit.
	memset(record, 0, sizeof(record));
	MaterialShaderRecord::WriteDword(record, MaterialShaderRecord::kShaderRecordFlagsOffset, 0x1234u);
	MaterialShaderRecord::WriteQword(record, MaterialShaderRecord::kShaderRecordTableOffset, 0x0F87u);
	s_pLastAllocatedBlock = nullptr;
	s_nLastAllocatedSize = 0;
	s_bFailAlloc = false;

	uint64 nStale = 0;
	const MaterialShaderRecord::RepairResult res = MaterialShaderRecord::RepairShaderRecordTable(
		record, MaterialShaderRecord::kLightmappedGenericTableBytes, &FakeShaderAlloc, &nStale);
	Check(res == MaterialShaderRecord::RepairResult::Repaired, "shaderrecord: inline handle repaired");
	Check(nStale == 0x0F87u, "shaderrecord: stale value reported");
	Check(s_nLastAllocatedSize == 34, "shaderrecord: LightmappedGeneric allocates 34 bytes");
	Check(s_pLastAllocatedBlock != nullptr, "shaderrecord: table block allocated");
	Check(MaterialShaderRecord::ReadQword(record, MaterialShaderRecord::kShaderRecordTableOffset) == reinterpret_cast<uintp>(s_pLastAllocatedBlock),
		"shaderrecord: record slot updated to allocated block");
	Check((MaterialShaderRecord::ReadDword(record, MaterialShaderRecord::kShaderRecordFlagsOffset) & MaterialShaderRecord::kShaderRecordOwnsTableFlag) != 0,
		"shaderrecord: owns-table bit set");
	Check((MaterialShaderRecord::ReadDword(record, MaterialShaderRecord::kShaderRecordFlagsOffset) & 0x1234u) == 0x1234u,
		"shaderrecord: existing flag bits preserved");

	bool bAllZero = true;
	const uint8* pBlockBytes = static_cast<const uint8*>(s_pLastAllocatedBlock);
	for (size_t i = 0; i < 34; ++i)
	{
		if (pBlockBytes[i] != 0)
			bAllZero = false;
	}
	Check(bAllZero, "shaderrecord: allocated table zero-initialized");

	// Already-repaired record is intact on second pass.
	Check(MaterialShaderRecord::RepairShaderRecordTable(record, 34, &FakeShaderAlloc) == MaterialShaderRecord::RepairResult::Intact,
		"shaderrecord: valid pointer left intact");
	free(s_pLastAllocatedBlock);
	s_pLastAllocatedBlock = nullptr;

	// Allocation failure reported without corrupting the record.
	MaterialShaderRecord::WriteDword(record, MaterialShaderRecord::kShaderRecordFlagsOffset, 0);
	MaterialShaderRecord::WriteQword(record, MaterialShaderRecord::kShaderRecordTableOffset, 0x0F87u);
	s_bFailAlloc = true;
	Check(MaterialShaderRecord::RepairShaderRecordTable(record, 32, &FakeShaderAlloc) == MaterialShaderRecord::RepairResult::AllocationFailed,
		"shaderrecord: allocation failure returned");
	Check(MaterialShaderRecord::ReadQword(record, MaterialShaderRecord::kShaderRecordTableOffset) == 0x0F87u,
		"shaderrecord: slot unchanged on alloc failure");
	s_bFailAlloc = false;
}

//-----------------------------------------------------------------------------
// #5: Texture alias lifetime tracker (de62354)
//-----------------------------------------------------------------------------
static void VerifyGuards_TestTextureAlias()
{
	TextureAlias::CTextureAliasTracker tracker;
	std::unordered_map<int16, void*> table;

	int resFb0 = 1;
	int resFb1 = 2;
	int resFb0Recreated = 3;

	// Native code aliases slot 12 (handle 13 = _rt_FullFrameFB) -> handle 100
	// and slot 13 (handle 14 = _rt_FullFrameFB1) -> handle 101.
	table[100] = &resFb0;
	table[101] = &resFb1;
	table[13] = &resFb0;
	table[14] = &resFb1;
	tracker.OnNativeWriteAlias(12, 100);
	tracker.OnNativeWriteAlias(13, 101);

	auto lookup = [&](int16 h) -> const void*
	{
		auto it = table.find(h);
		return it != table.end() ? it->second : nullptr;
	};

	std::vector<std::pair<int16, int16>> cleared;
	const int nCleared = tracker.ClearAliasesOf(100, lookup, [&](int16 h, int16 slot)
	{
		cleared.emplace_back(h, slot);
		table[h] = nullptr;
	});
	Check(nCleared == 1 && cleared.size() == 1 && cleared[0].first == 13 && cleared[0].second == 12,
		"texturealias: release of 100 clears alias handle 13 (slot 12)");
	Check(table[14] == &resFb1, "texturealias: unrelated alias 14 untouched");

	// Recreating handle 100 restores alias 13 (slot 12), and only once.
	table[100] = &resFb0Recreated;
	std::vector<std::pair<int16, int16>> restored;
	const int nRestored = tracker.RestoreAliasesOf(100, [&](int16 h, int16 slot)
	{
		restored.emplace_back(h, slot);
		table[h] = table[100];
	});
	Check(nRestored == 1 && restored.size() == 1 && restored[0].first == 13 && restored[0].second == 12,
		"texturealias: recreate of 100 restores alias handle 13");
	Check(table[13] == &resFb0Recreated, "texturealias: restored alias points to recreated resource");
	Check(tracker.RestoreAliasesOf(100, [&](int16, int16) {}) == 0,
		"texturealias: second recreate does not double-restore");

	// Native teardown clears alias 14 before releasing 101 -> recreate of 101 must NOT revive it.
	tracker.OnNativeWriteAlias(13, 0);
	table[14] = nullptr;
	Check(tracker.ClearAliasesOf(101, lookup, [&](int16, int16) {}) == 0,
		"texturealias: already-cleared alias not cleared again");
	Check(tracker.RestoreAliasesOf(101, [&](int16, int16) {}) == 0,
		"texturealias: natively-cleared alias is never revived");

	// Native code reassigns alias 13 to handle 101 after release of 100 cleared it -> recreating 100 must NOT clobber 13.
	tracker.ClearAliasesOf(100, lookup, [&](int16 h, int16) { table[h] = nullptr; });
	tracker.OnNativeWriteAlias(12, 101);
	table[13] = &resFb1;
	Check(tracker.RestoreAliasesOf(100, [&](int16, int16) {}) == 0,
		"texturealias: reassigned alias is not overwritten by old source recreate");
}

//-----------------------------------------------------------------------------
// #6: Missing VMT error-material fallback (68f0f6b)
//-----------------------------------------------------------------------------
static void VerifyGuards_TestMaterialLoad()
{
	MaterialLoad::State_t mat = {};
	Check(MaterialLoad::FailedToReadVmt(mat), "materialload: zeroed uninitialized material matches failed VMT read");
	Check(!MaterialLoad::HasValidContexts(mat), "materialload: null contexts reported invalid");

	// Initialized bit set -> not a failed read.
	mat.nFlags = MaterialLoad::kMaterialInitializedFlag;
	Check(!MaterialLoad::FailedToReadVmt(mat), "materialload: initialized flag prevents fallback");
	mat.nFlags = 0;

	// KeyValues-backed material -> not a failed VMT file read.
	int dummy = 1;
	mat.pKeyValues = &dummy;
	Check(!MaterialLoad::FailedToReadVmt(mat), "materialload: KeyValues-backed material skipped");
	mat.pKeyValues = nullptr;

	// Already has shader -> skipped.
	mat.pShader = &dummy;
	Check(!MaterialLoad::FailedToReadVmt(mat), "materialload: material with shader skipped");
	mat.pShader = nullptr;

	// One context set -> skipped, and HasValidContexts requires both.
	mat.pContexts[0] = &dummy;
	Check(!MaterialLoad::FailedToReadVmt(mat), "materialload: material with context[0] skipped");
	Check(!MaterialLoad::HasValidContexts(mat), "materialload: single context is not both valid");

	mat.pContexts[1] = &dummy;
	Check(MaterialLoad::HasValidContexts(mat), "materialload: both contexts valid");
}

void VerifyGuards_RunTests()
{
	VerifyGuards_TestWeaponInfo();
	VerifyGuards_TestWorldLight();
	VerifyGuards_TestShaderRecord();
	VerifyGuards_TestTextureAlias();
	VerifyGuards_TestMaterialLoad();
}
