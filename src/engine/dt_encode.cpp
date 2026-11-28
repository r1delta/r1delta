//=============================================================================//
//
// Purpose: Delta index reading and property-type decoding guards.
//
//=============================================================================//
#include "core/stdafx.h"
#include "security/guard.h"
#include "security/message_policy.h"
#include "engine/dt_encode.h"
#include "engine/dt.h"

static constexpr const char* SEC_GUARD_DELTA_PROP_INDEX = "delta_prop_index";
static constexpr const char* SEC_GUARD_DELTA_ARRAY_COUNT = "delta_array_count";

// ReadNextPropIndex's end of stream.
constexpr int DELTA_PROP_INDEX_END = PROP_SENTINEL;





//-----------------------------------------------------------------------------
// Purpose: next changed-prop index; inside a bounded decode an index outside
//          the decoder ends the stream
//-----------------------------------------------------------------------------
int CDeltaBitsReader::ReadNextPropIndex()
{
	const int nIndex = CDeltaBitsReader__ReadNextPropIndex(this);

	if (s_nDeltaPropLimit <= 0 || nIndex == DELTA_PROP_INDEX_END || (nIndex >= 0 && nIndex < s_nDeltaPropLimit))
		return nIndex;

	Sec_Refused(SEC_GUARD_DELTA_PROP_INDEX, "prop index %d, decoder has %d props", nIndex, s_nDeltaPropLimit);
	s_bDeltaIndexRefused = true;
	m_bFinished = true;
	return DELTA_PROP_INDEX_END;
}


//-----------------------------------------------------------------------------
// Purpose: array prop decode with the element count clamped to the client's
//          array; the excess elements are skipped in the stream
//-----------------------------------------------------------------------------
DECLARE_HOOK(Array_Decode, "engine.dll + 0x1E2CD0 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 56 41 57 48 83 EC 70",
	[](auto& hook, DecodeInfo* pInfo) -> void
{
	const RecvProp* const pRecvProp = pInfo->m_pRecvProp;
	const SendProp* const pSendProp = pInfo->m_pProp;

	if (!pRecvProp || Sec_GuardDisabled(SEC_GUARD_DELTA_ARRAY_COUNT))
	{
		hook.Original(pInfo);
		return;
	}

	const int nRecvElements = pRecvProp->GetNumElements();
	const int nCountBits = pSendProp->GetNumArrayLengthBits();

	CSecBitReader peek(*pInfo->m_pIn);
	const int nCount = static_cast<int>(peek.ReadUBits(nCountBits));

	if (nCount <= nRecvElements)
	{
		hook.Original(pInfo);
		return;
	}

	const SendProp* const pSendElement = pSendProp->GetArrayProp();
	const SendPropType nType = pSendElement->GetType();

	Sec_Refused(SEC_GUARD_DELTA_ARRAY_COUNT, "array count %d, client array has %d elements", nCount, nRecvElements);

	if (!Sec_DecodablePropType(nType))
	{
		// No skip function to keep the stream aligned: stop reading it.
		pInfo->m_pIn->m_bOverflow = true;
		return;
	}

	uint32 nRead = 0;
	pInfo->m_pIn->ReadBits(&nRead, nCountBits);

	const ArrayLengthRecvProxyFn pfnLengthProxy = pRecvProp->GetArrayLengthProxy();
	if (pfnLengthProxy)
		pfnLengthProxy(pInfo->m_pStruct, pInfo->m_ObjectID, nRecvElements);

	const RecvProp* const pRecvElement = pRecvProp->GetArrayProp();
	const int nStride = pRecvProp->GetElementStride();

	DecodeInfo element = *pInfo;
	element.m_Value.m_Type = DPT_Float;
	element.m_pRecvProp = pRecvElement;
	element.m_pData = static_cast<unsigned char*>(pInfo->m_pData) + pRecvElement->GetOffset();
	element.m_pProp = pSendElement;

	const auto pfnDecode = g_pPropTypeFns[nType].Decode;
	const auto pfnSkip = g_pPropTypeFns[nType].SkipProp;

	for (int i = 0; i < nCount; i++)
	{
		if (i >= nRecvElements)
		{
			pfnSkip(pSendElement, pInfo->m_pIn);
			continue;
		}

		element.m_iElement = i;
		pfnDecode(&element);
		element.m_pData = static_cast<unsigned char*>(element.m_pData) + nStride;
	}
});


DECLARE_HOOK(VSecDelta_CDeltaBitsReader__ReadNextPropIndex, "engine.dll + 0x1D9C40 : 48 89 7C 24 20 41 57 4C 8B 09 45 33 D2 4C 8B F9 41 8B 41 20 41 8D 7A 20", &CDeltaBitsReader__ReadNextPropIndex, &CDeltaBitsReader::ReadNextPropIndex);
