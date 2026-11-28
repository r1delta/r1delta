//=============================================================================//
//
// Purpose: Receive-table stream decoding and send-table validation guards.
//
//=============================================================================//
#include "core/stdafx.h"
#include "security/guard.h"
#include "security/message_policy.h"
#include "engine/dt_recv_eng.h"
#include "engine/dt_encode.h"
#include "engine/dt_recv_decoder.h"
#include "engine/baseclientstate.h"
#include "engine/net_chan.h"

static constexpr const char* SEC_GUARD_RECV_DELTA_PROP_INDEX = "delta_prop_index";
static constexpr const char* SEC_GUARD_SENDTABLE_PROP_TYPE = "sendtable_prop_type";
//-----------------------------------------------------------------------------
// Purpose: bounds ReadNextPropIndex by a table's decoder for one call
//-----------------------------------------------------------------------------
class CSecDeltaScope
{
public:
	explicit CSecDeltaScope(const RecvTable* const pTable)
		: m_nPreviousLimit(s_nDeltaPropLimit), m_bPreviousRefused(s_bDeltaIndexRefused)
	{
		const CRecvDecoder* const pDecoder = pTable ? pTable->m_pDecoder : nullptr;
		s_nDeltaPropLimit = pDecoder ? pDecoder->GetNumProps() : 0;
		s_bDeltaIndexRefused = false;
	}

	~CSecDeltaScope()
	{
		const bool bRefused = s_bDeltaIndexRefused;
		s_nDeltaPropLimit = m_nPreviousLimit;
		s_bDeltaIndexRefused = m_bPreviousRefused;

		if (bRefused)
		{
			CNetChan* const pChannel = g_pClientState->GetNetChannel();
			if (pChannel)
				pChannel->AbortMessageProcessing("malformed entity delta from the server (prop index outside the table)");
		}
	}

private:
	int m_nPreviousLimit;
	bool m_bPreviousRefused;
};

//-----------------------------------------------------------------------------
// Purpose: merges two delta streams with the prop index bounded
//-----------------------------------------------------------------------------
DECLARE_HOOK(RecvTable_MergeDeltas, "engine.dll + 0x1EA400 : 48 8B C4 48 89 48 08 57 41 54 41 55 41 56 41 57 48 81 EC 80 00 00 00",
	[](auto& hook, RecvTable* pTable, bf_read* pOldState, bf_read* pNewState, void* pOut) -> int
{
	if (Sec_GuardDisabled(SEC_GUARD_RECV_DELTA_PROP_INDEX))
		return hook.Original(pTable, pOldState, pNewState, pOut);

	CSecDeltaScope scope(pTable);
	return hook.Original(pTable, pOldState, pNewState, pOut);
});

//-----------------------------------------------------------------------------
// Purpose: decodes a delta stream with the prop index bounded
//-----------------------------------------------------------------------------
DECLARE_HOOK(RecvTable_Decode, "engine.dll + 0x1EA000 : 48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 55 48 8D AC 24 30 FE FF FF",
	[](auto& hook, void* pUnused, RecvTable* pTable, void* pStruct, bf_read* pIn, int nObjectID) -> bool
{
	if (Sec_GuardDisabled(SEC_GUARD_RECV_DELTA_PROP_INDEX))
		return hook.Original(pUnused, pTable, pStruct, pIn, nObjectID);

	CSecDeltaScope scope(pTable);
	return hook.Original(pUnused, pTable, pStruct, pIn, nObjectID);
});
//-----------------------------------------------------------------------------
// Purpose: reads a send table; a prop type outside the decoder table refuses
//          the whole table
//-----------------------------------------------------------------------------
DECLARE_HOOK(RecvTable_ReadInfos, "engine.dll + 0x1E8CD0 : 89 54 24 10 53 55 56 57 41 54 41 55 41 56 41 57 48 81 EC 48 08 00 00",
	[](auto& hook, bf_read* pBuffer, int nProtocolVersion) -> SendTable*
{
	SendTable* const pSendTable = hook.Original(pBuffer, nProtocolVersion);

	if (!pSendTable || Sec_GuardDisabled(SEC_GUARD_SENDTABLE_PROP_TYPE))
		return pSendTable;

	const SendProp* const pProps = pSendTable->m_pProps;
	const int nProps = pSendTable->GetNumProps();

	for (int i = 0; pProps && i < nProps; i++)
	{
		const SendPropType nType = pProps[i].GetType();
		if (Sec_SendPropTypeValid(nType))
			continue;

		Sec_Refused(SEC_GUARD_SENDTABLE_PROP_TYPE, "send prop %d of %d has type %d", i, nProps, nType);
		v_RecvTable_FreeSendTable(pSendTable);
		return nullptr;
	}

	return pSendTable;
});

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("engine.dll", VSecDeltaBindings, [](CModule&)
{
	Module_CheckedRVA(g_EngineDll, 0x1E8C30, "40 56 48 83 EC 20 48 89 7C 24 38 48 8B F1 33 FF 39 79 08 7E 41").GetPtr(v_RecvTable_FreeSendTable);

	g_pPropTypeFns = g_EngineDll.Offset(0x6BB420).RCast<const PropTypeFns*>();

	LogFunAdr("RecvTable_FreeSendTable", v_RecvTable_FreeSendTable);
	LogVarAdr("g_PropTypeFns", g_pPropTypeFns);
});
