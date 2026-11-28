//===========================================================================//
//
// Purpose: Unit tests for the static prop draw request filter
//          (src/engine/r2look_propdraw_filter.h).
//
//===========================================================================//
#include "rendering_tests.h"
#include "tier0/platform.h"
#include "engine/r2look_propdraw_filter.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <vector>

namespace
{

std::array<uint8, DRAW_REQUEST_SIZE> MakeRequest(const uint16 nObjectId, const uint16 nTag = 0x1234)
{
	std::array<uint8, DRAW_REQUEST_SIZE> req = {};
	memcpy(req.data() + 0, &nTag, sizeof(nTag));
	memcpy(req.data() + DRAW_REQUEST_PROP, &nObjectId, sizeof(nObjectId));
	req[4] = 0xAA;
	req[5] = 0xBB;
	req[6] = 0xCC;
	req[7] = 0xDD;
	return req;
}

bool CheckPropDraw(const bool bCond, const char* const pszName, int& nFailures)
{
	if (bCond)
		return true;

	++nFailures;
	std::printf("FAILED [r2look_propdraw]: %s\n", pszName);
	return false;
}

} // namespace

int RunR2LookPropDrawTests()
{
	int nFailures = 0;

	// Layout modeling mp_colony02: propBase = 4160, nPropCount = 18056,
	// b2 (nSecondClass) = 17937 -> allocated pEntryMap holds 119 entries.
	// Place valid-looking canary entry indices *before* the allocated slice to
	// prove R2LookPropDraw_IsListed rejects prop < b2 without reading below b2.
	constexpr uint32 kBase = 4160;
	constexpr uint32 kPropCount = 18056;
	constexpr uint32 kSecondClass = 17937;
	constexpr uint32 kOpaqueEntries = 5000;
	constexpr uint32 kTransEntries = 63;
	constexpr uint32 kTotalEntries = kOpaqueEntries + kTransEntries;
	constexpr size_t kCanaryBefore = 32;

	std::vector<uint16> backing(kCanaryBefore + (kPropCount - kSecondClass), 0xFFFF);
	// Fill canary slots before b2 with an entry index that WOULD look valid
	// (kOpaqueEntries) if the lower bound check were missing.
	for (size_t i = 0; i < kCanaryBefore; ++i)
		backing[i] = static_cast<uint16>(kOpaqueEntries);

	// The builder shifts pEntryMap backwards by -b2 so pEntryMap[b2] == backing[kCanaryBefore].
	uint16* const pAllocStart = backing.data() + kCanaryBefore;
	pAllocStart[0] = static_cast<uint16>(kOpaqueEntries);          // prop 17937 -> valid translucent entry 5000
	pAllocStart[1] = static_cast<uint16>(kOpaqueEntries - 1);      // prop 17938 -> opaque entry (invalid for translucent draw)
	pAllocStart[2] = static_cast<uint16>(kTotalEntries);           // prop 17939 -> past nEntryCount
	pAllocStart[3] = 0xFFFF;                                         // prop 17940 -> explicitly unlisted
	pAllocStart[118] = static_cast<uint16>(kTotalEntries - 1);     // prop 18055 -> last valid translucent entry

	PropDrawView_t view;
	view.m_pEntryMap = pAllocStart - kSecondClass;
	view.m_nBase = kBase;
	view.m_nPropCount = kPropCount;
	view.m_nSecondClass = kSecondClass;
	view.m_nEntryCount = kTotalEntries;
	view.m_nTransEntryCount = kTransEntries;

	// Valid first and last translucent props.
	const auto reqValidFirst = MakeRequest(static_cast<uint16>(kBase + kSecondClass));
	const auto reqValidLast = MakeRequest(static_cast<uint16>(kBase + kPropCount - 1));
	CheckPropDraw(R2LookPropDraw_IsListed(reqValidFirst.data(), view), "valid first translucent prop accepted", nFailures);
	CheckPropDraw(R2LookPropDraw_IsListed(reqValidLast.data(), view), "valid last translucent prop accepted", nFailures);

	// Prop just below b2 (would hit canary containing valid entry 5000 if unchecked).
	const auto reqBelowB2 = MakeRequest(static_cast<uint16>(kBase + kSecondClass - 1));
	CheckPropDraw(!R2LookPropDraw_IsListed(reqBelowB2.data(), view), "prop below b2 rejected without reading before pEntryMap", nFailures);

	// Prop far below b2 (simulating world/opaque prop request).
	const auto reqOpaqueProp = MakeRequest(static_cast<uint16>(kBase + 100));
	CheckPropDraw(!R2LookPropDraw_IsListed(reqOpaqueProp.data(), view), "opaque-range prop rejected", nFailures);

	// Object ID below propBase (unsigned underflow wraps above nPropCount).
	const auto reqBelowBase = MakeRequest(static_cast<uint16>(kBase - 1));
	CheckPropDraw(!R2LookPropDraw_IsListed(reqBelowBase.data(), view), "objectId below base rejected", nFailures);

	// Prop at or above nPropCount.
	const auto reqAtCount = MakeRequest(static_cast<uint16>(kBase + kPropCount));
	CheckPropDraw(!R2LookPropDraw_IsListed(reqAtCount.data(), view), "prop >= nPropCount rejected", nFailures);

	// Entry pointing into opaque range, past nEntryCount, or 0xFFFF.
	const auto reqOpaqueEntry = MakeRequest(static_cast<uint16>(kBase + kSecondClass + 1));
	const auto reqPastEntries = MakeRequest(static_cast<uint16>(kBase + kSecondClass + 2));
	const auto reqUnlisted = MakeRequest(static_cast<uint16>(kBase + kSecondClass + 3));
	CheckPropDraw(!R2LookPropDraw_IsListed(reqOpaqueEntry.data(), view), "entry below first translucent entry rejected", nFailures);
	CheckPropDraw(!R2LookPropDraw_IsListed(reqPastEntries.data(), view), "entry >= nEntryCount rejected", nFailures);
	CheckPropDraw(!R2LookPropDraw_IsListed(reqUnlisted.data(), view), "0xFFFF entry rejected", nFailures);

	// nTransEntryCount == 0: builder never memset or shifted pEntryMap; must reject safely.
	PropDrawView_t emptyTransView = view;
	emptyTransView.m_nTransEntryCount = 0;
	CheckPropDraw(!R2LookPropDraw_HasValidEntryMap(emptyTransView), "nTransEntryCount == 0 marks map invalid", nFailures);
	CheckPropDraw(!R2LookPropDraw_IsListed(reqValidFirst.data(), emptyTransView), "nTransEntryCount == 0 rejects without reading pEntryMap", nFailures);

	// Null entry map rejected.
	PropDrawView_t nullMapView = view;
	nullMapView.m_pEntryMap = nullptr;
	CheckPropDraw(!R2LookPropDraw_IsListed(reqValidFirst.data(), nullMapView), "null pEntryMap rejected", nFailures);

	// Entry count above physical capacity (0x4000) is clamped.
	PropDrawView_t overCapView = view;
	overCapView.m_nEntryCount = DRAW_LIST_ENTRY_CAPACITY + 16;
	overCapView.m_nTransEntryCount = 32;
	pAllocStart[4] = static_cast<uint16>(DRAW_LIST_ENTRY_CAPACITY - 1); // valid (0x3FFF)
	pAllocStart[5] = static_cast<uint16>(DRAW_LIST_ENTRY_CAPACITY);     // past capacity (0x4000)
	const auto reqCapOk = MakeRequest(static_cast<uint16>(kBase + kSecondClass + 4));
	const auto reqCapBad = MakeRequest(static_cast<uint16>(kBase + kSecondClass + 5));
	CheckPropDraw(R2LookPropDraw_IsListed(reqCapOk.data(), overCapView), "entry 0x3FFF accepted at capacity", nFailures);
	CheckPropDraw(!R2LookPropDraw_IsListed(reqCapBad.data(), overCapView), "entry 0x4000 rejected past capacity", nFailures);

	// FilterRequests fast path (all valid: returns true, vecOut untouched).
	std::vector<uint8> allValid;
	allValid.insert(allValid.end(), reqValidFirst.begin(), reqValidFirst.end());
	allValid.insert(allValid.end(), reqValidLast.begin(), reqValidLast.end());
	std::vector<uint8> vecOut;
	unsigned int nKept = 0;
	const bool bAllValid = R2LookPropDraw_FilterRequests(allValid.data(), 2, view, vecOut, nKept);
	CheckPropDraw(bAllValid && nKept == 2 && vecOut.empty(), "FilterRequests fast path skips copy", nFailures);

	// FilterRequests slow path (drops bad requests and preserves exact bytes of kept ones).
	const auto reqValidTagged = MakeRequest(static_cast<uint16>(kBase + kPropCount - 1), 0xBEEF);
	std::vector<uint8> mixed;
	mixed.insert(mixed.end(), reqValidFirst.begin(), reqValidFirst.end());
	mixed.insert(mixed.end(), reqBelowB2.begin(), reqBelowB2.end());
	mixed.insert(mixed.end(), reqUnlisted.begin(), reqUnlisted.end());
	mixed.insert(mixed.end(), reqValidTagged.begin(), reqValidTagged.end());
	const bool bMixedAllValid = R2LookPropDraw_FilterRequests(mixed.data(), 4, view, vecOut, nKept);
	CheckPropDraw(!bMixedAllValid && nKept == 2, "FilterRequests compacts mixed list", nFailures);
	CheckPropDraw(memcmp(vecOut.data(), reqValidFirst.data(), DRAW_REQUEST_SIZE) == 0, "FilterRequests keeps first valid request verbatim", nFailures);
	CheckPropDraw(memcmp(vecOut.data() + DRAW_REQUEST_SIZE, reqValidTagged.data(), DRAW_REQUEST_SIZE) == 0, "FilterRequests keeps second valid request verbatim", nFailures);

	if (nFailures == 0)
		std::printf("r2look_propdraw tests passed\n");

	return nFailures;
}
