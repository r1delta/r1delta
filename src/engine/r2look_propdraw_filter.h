//=============================================================================//
//
// Purpose: Engine-free request validation for the static prop draw guard.
//
// The draw list builder (engine.dll 0x1BDDF0) allocates pEntryMap for only
// (nPropCount - nSecondClass) uint16 entries (prop indices in
// [nSecondClass, nPropCount)). Only when nTransEntryCount > 0 (list+0x8024)
// does it memset those entries to 0xFFFF, shift pEntryMap backwards by
// -nSecondClass uint16s, and populate pEntryMap[prop] = entry for each
// translucent entry in [nEntryCount - nTransEntryCount, nEntryCount).
//
// Checking nTransEntryCount > 0 and nSecondClass <= nProp < nPropCount before
// indexing pEntryMap prevents out-of-bounds reads both before pEntryMap (into
// the preceding request buffer at list+0x2C060) and past pEntryMap (when
// nTransEntryCount == 0 leaves the pointer unshifted and uninitialized).
//
//=============================================================================//
#ifndef ENGINE_R2LOOK_PROPDRAW_FILTER_H
#define ENGINE_R2LOOK_PROPDRAW_FILTER_H

#include <algorithm>
#include "tier0/platform.h"
#include <cstring>
#include <vector>

// Entry array at list+0xC038 runs to list+0x2C038: 0x20000 bytes = 0x4000
// 8-byte entries. The builder breaks after a 64-prop word once esi > 0x3FC0,
// so esi can reach at most 0x3FC0 + 64 = 0x4000.
constexpr uint32 DRAW_LIST_ENTRY_CAPACITY = 0x4000u;
constexpr uint32 DRAW_LIST_MAX_ENTRIES = 0x3FC1u; // 'cmp esi, 3FC0h; ja done' at 0x1BE22F

// Draw request layout (8 bytes, u16 objectId at +2).
constexpr size_t DRAW_REQUEST_SIZE = 8;
constexpr size_t DRAW_REQUEST_PROP = 2;

struct PropDrawView_t
{
	const uint16* m_pEntryMap = nullptr;
	uint32 m_nBase = 0;
	uint32 m_nPropCount = 0;
	uint32 m_nSecondClass = 0;
	uint32 m_nEntryCount = 0;
	uint32 m_nTransEntryCount = 0;
};

//-----------------------------------------------------------------------------
// Purpose: true when the builder initialized and shifted pEntryMap for this view
//-----------------------------------------------------------------------------
inline bool R2LookPropDraw_HasValidEntryMap(const PropDrawView_t& view)
{
	return view.m_pEntryMap != nullptr
		&& view.m_nPropCount > 0
		&& view.m_nSecondClass <= view.m_nPropCount
		&& view.m_nTransEntryCount > 0
		&& view.m_nTransEntryCount <= view.m_nEntryCount;
}

//-----------------------------------------------------------------------------
// Purpose: true when the request names a prop in [nSecondClass, nPropCount)
//          whose draw list entry lies in the view's translucent entry range
//-----------------------------------------------------------------------------
inline bool R2LookPropDraw_IsListed(const uint8* const pRequest, const PropDrawView_t& view)
{
	if (!pRequest || !R2LookPropDraw_HasValidEntryMap(view))
		return false;

	uint16 nRequested = 0;
	memcpy(&nRequested, pRequest + DRAW_REQUEST_PROP, sizeof(nRequested));

	// The engine computes the prop index as an unsigned 32-bit difference.
	const uint32 nProp = static_cast<uint32>(nRequested) - view.m_nBase;
	if (nProp < view.m_nSecondClass || nProp >= view.m_nPropCount)
		return false;

	const uint32 nFirstTransEntry = view.m_nEntryCount - view.m_nTransEntryCount;
	const uint32 nValidEntryLimit = (std::min)(view.m_nEntryCount, DRAW_LIST_ENTRY_CAPACITY);
	const uint16 nEntry = view.m_pEntryMap[nProp];
	return nEntry >= nFirstTransEntry && nEntry < nValidEntryLimit;
}

//-----------------------------------------------------------------------------
// Purpose: checks all requests and compacts the valid ones into vecOut only
//          when at least one request must be dropped
// Output : true when every request was valid (vecOut untouched, nKept == nCount)
//-----------------------------------------------------------------------------
inline bool R2LookPropDraw_FilterRequests(const uint8* const pIn, const unsigned int nCount,
	const PropDrawView_t& view, std::vector<uint8>& vecOut, unsigned int& nKept)
{
	unsigned int nFirstBad = 0;
	while (nFirstBad < nCount && R2LookPropDraw_IsListed(pIn + static_cast<size_t>(nFirstBad) * DRAW_REQUEST_SIZE, view))
		++nFirstBad;

	if (nFirstBad == nCount)
	{
		nKept = nCount;
		return true;
	}

	vecOut.resize(static_cast<size_t>(nCount) * DRAW_REQUEST_SIZE);
	if (nFirstBad > 0)
		memcpy(vecOut.data(), pIn, static_cast<size_t>(nFirstBad) * DRAW_REQUEST_SIZE);

	nKept = nFirstBad;
	for (unsigned int i = nFirstBad + 1; i < nCount; ++i)
	{
		const uint8* const pRequest = pIn + static_cast<size_t>(i) * DRAW_REQUEST_SIZE;
		if (R2LookPropDraw_IsListed(pRequest, view))
		{
			memcpy(vecOut.data() + static_cast<size_t>(nKept) * DRAW_REQUEST_SIZE, pRequest, DRAW_REQUEST_SIZE);
			++nKept;
		}
	}

	return false;
}

#endif // ENGINE_R2LOOK_PROPDRAW_FILTER_H
