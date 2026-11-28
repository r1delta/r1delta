//=============================================================================//
//
// Purpose: Native shared string-table update decoding and bounded validation.
//
//=============================================================================//
#include "core/stdafx.h"
#include <typeinfo>
#include "security/guard.h"
#include "security/message_policy.h"
#include "engine/networkstringtable.h"
#include "engine/baseclientstate.h"
#include "engine/net_chan.h"

static constexpr const char* SEC_GUARD_STRINGTABLE_UPDATE = "stringtable_update";

//-----------------------------------------------------------------------------
// Purpose: refuses a message and disconnects from the server
//-----------------------------------------------------------------------------
void SecStringTable_Refuse(const char* const pszGuard, CNetChan* const pNetChannel, const char* const pszReason, const char* const pszTable)
{
	Sec_Refused(pszGuard, "%s (table '%s')", pszReason, pszTable ? pszTable : "?");

	char szDisconnect[256];
	snprintf(szDisconnect, sizeof(szDisconnect), "malformed string table message from the server (%s)", pszReason);
	if (pNetChannel)
		pNetChannel->AbortMessageProcessing(szDisconnect);
}


//-----------------------------------------------------------------------------
// Purpose: reads a table's changed entries after a pre-read of the update
//-----------------------------------------------------------------------------
void CNetworkStringTable::ParseUpdate(CNetworkStringTable* thisptr, bf_read* pBuffer, int nEntries)
{
	if (Sec_GuardDisabled(SEC_GUARD_STRINGTABLE_UPDATE) || !thisptr || typeid(*thisptr) != typeid(CNetworkStringTable))
	{
		CNetworkStringTable__ParseUpdate(thisptr, pBuffer, nEntries);
		return;
	}

	SecStringTableInfo_t table = {};
	table.m_nMaxEntries = thisptr->GetMaxEntries();
	table.m_nEntryBits = thisptr->GetEntryBits();
	table.m_bFixedUserData = thisptr->HasFixedUserData();
	table.m_nUserDataSizeBits = thisptr->GetUserDataSizeBits();
	table.m_nDictionaryBits = *g_pnStringTableDictionaryBits;

	CSecBitReader reader(*pBuffer);
	const char* const pszReason = Sec_CheckStringTableUpdate(reader, table, nEntries);

	if (pszReason)
	{
		// Stops the caller's message: its consumed-bits test fails, and the
		// overflow flag marks the reader as unusable.
		pBuffer->m_bOverflow = true;
		SecStringTable_Refuse(SEC_GUARD_STRINGTABLE_UPDATE, g_pClientState->GetNetChannel(), pszReason,
			thisptr->GetTableName());
		return;
	}

	CNetworkStringTable__ParseUpdate(thisptr, pBuffer, nEntries);
}

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("engine.dll", VSecStringTableBindings, [](CModule&)
{

	g_pnStringTableDictionaryBits = g_EngineDll.Offset(0x2A760EC).RCast<const int*>();

	LogVarAdr("string table dictionary bits", g_pnStringTableDictionaryBits);
});


DECLARE_HOOK(VSecStringTable_CNetworkStringTable__ParseUpdate, "engine.dll + 0x228370 : 44 89 44 24 18 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 70 B8 FF FF", &CNetworkStringTable__ParseUpdate, &CNetworkStringTable::ParseUpdate);
