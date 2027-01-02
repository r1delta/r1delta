//=============================================================================//
// Purpose: TFO client server-message handlers. Native owner: client/clientstate.cpp.
//=============================================================================//
#include "core/stdafx.h"
#include <typeinfo>
#include "engine/client/clientstate.h"
#include "engine/networkstringtable.h"
#include "security/message_policy.h"
#include "security/bounded_lzss.h"
#include "common/netmessages.h"
#include "security/guard.h"
#include "engine/audio/valve_voice/voice.h"
#include "engine/client/ents_shared.h"
#include "engine/host.h"

static constexpr const char* SEC_GUARD_CREATE_STRINGTABLE = "create_stringtable";
static constexpr const char* SEC_GUARD_UPDATE_STRINGTABLE_ID = "update_stringtable_id";


//-----------------------------------------------------------------------------
// Purpose: SVC_CreateStringTable on the client
// Output : false refuses the message (the client disconnects)
//-----------------------------------------------------------------------------
bool CClientState::ProcessCreateStringTable(IServerMessageHandler* thisptr, SVC_CreateStringTable* pMsg)
{
	if (Sec_GuardDisabled(SEC_GUARD_CREATE_STRINGTABLE))
		return CClientState__ProcessCreateStringTable(thisptr, pMsg);

	const char* const pszName = pMsg->m_pszTableName ? pMsg->m_pszTableName : "";

	SecCreateStringTable_t check = {};
	check.m_pszName = pszName;
	check.m_nMaxEntries = pMsg->m_nMaxEntries;
	check.m_nNumEntries = pMsg->m_nNumEntries;
	check.m_nPayloadBits = pMsg->m_nLength;
	check.m_bCompressed = pMsg->m_bDataCompressed;

	if (check.m_bCompressed)
	{
		CSecBitReader reader(pMsg->m_DataIn, static_cast<size_t>(std::max(pMsg->m_nLength, 0)));
		check.m_nUncompressedSize = reader.ReadUBits(SEC_STRINGTABLE_SIZE_FIELD_BITS);
		check.m_nCompressedSize = reader.ReadUBits(SEC_STRINGTABLE_SIZE_FIELD_BITS);
	}

	const CNetworkStringTableContainer* const pContainer = CBaseClientState::FromMessageHandler(thisptr)->GetStringTableContainer();
	// Preserve the native dynamic-type check before accessing container storage.
	if (pContainer && typeid(*pContainer) == typeid(CNetworkStringTableContainer))
	{
		check.m_nTableCount = pContainer->GetNumTables();
		CNetworkStringTable* const* const ppTables = pContainer->GetTables();

		for (int i = 0; ppTables && i < check.m_nTableCount; i++)
		{
			const char* const pszTable = ppTables[i] ? ppTables[i]->GetTableName() : nullptr;
			if (pszTable && strcmp(pszTable, pszName) == 0)
				check.m_bNameExists = true;
		}
	}

	const char* const pszReason = Sec_CheckCreateStringTable(check);
	if (pszReason)
	{
		SecStringTable_Refuse(SEC_GUARD_CREATE_STRINGTABLE, pMsg->GetNetChannel(), pszReason, pszName);
		return false;
	}

	if (check.m_bCompressed && check.m_nCompressedSize > 0)
	{
		CSecLzssInputScope scope(nullptr, static_cast<size_t>(check.m_nCompressedSize));
		return CClientState__ProcessCreateStringTable(thisptr, pMsg);
	}

	return CClientState__ProcessCreateStringTable(thisptr, pMsg);
}

//-----------------------------------------------------------------------------
// Purpose: SVC_UpdateStringTable on the client
// Output : false refuses the message (the client disconnects)
//-----------------------------------------------------------------------------
bool CClientState::ProcessUpdateStringTable(IServerMessageHandler* thisptr, SVC_UpdateStringTable* pMsg)
{
	if (Sec_GuardDisabled(SEC_GUARD_UPDATE_STRINGTABLE_ID))
		return CClientState__ProcessUpdateStringTable(thisptr, pMsg);

	const CNetworkStringTableContainer* const pContainer = CBaseClientState::FromMessageHandler(thisptr)->GetStringTableContainer();
	// Preserve the native dynamic-type check before accessing container storage.
	const bool bNativeContainer = pContainer && typeid(*pContainer) == typeid(CNetworkStringTableContainer);
	const int nTables = bNativeContainer ? pContainer->GetNumTables() : 0;

	if (bNativeContainer && (pMsg->m_nTableID < 0 || pMsg->m_nTableID >= nTables))
	{
		char szReason[64];
		snprintf(szReason, sizeof(szReason), "table id %d, %d table(s) exist", pMsg->m_nTableID, nTables);
		SecStringTable_Refuse(SEC_GUARD_UPDATE_STRINGTABLE_ID, pMsg->GetNetChannel(), szReason, nullptr);
		return false;
	}

	return CClientState__ProcessUpdateStringTable(thisptr, pMsg);
}


DECLARE_HOOK(VSecStringTable_CClientState__ProcessCreateStringTable, "engine.dll + 0x062320 : 48 89 4C 24 08 53 56 57 41 57 48 81 EC 88 00 00 00", &CClientState__ProcessCreateStringTable, static_cast<decltype(CClientState__ProcessCreateStringTable)>(&CClientState::ProcessCreateStringTable));

DECLARE_HOOK(VSecStringTable_CClientState__ProcessUpdateStringTable, "engine.dll + 0x0627C0 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83", &CClientState__ProcessUpdateStringTable, static_cast<decltype(CClientState__ProcessUpdateStringTable)>(&CClientState::ProcessUpdateStringTable));

bool CClientState::ProcessVoiceData(IServerMessageHandler* const pHandler, SVC_VoiceData* const pMsg)
{
	if (pMsg->m_nFromClient < 0 || pMsg->m_nFromClient >= VOICE_MAX_SENDERS)
	{
		DevWarning(eDLL_T::ENGINE, "CClientState::ProcessVoiceData: sender %d out of range\n", pMsg->m_nFromClient);
		return false;
	}
	return CClientState__ProcessVoiceData(pHandler, pMsg);
}


DECLARE_HOOK(VSecVoice_CClientState__ProcessVoiceData, "engine.dll + 0x1B2A60 : 48 89 5C 24 08 57 B8 30 10 00 00 E8 80 A6 2E 00 48 2B E0 8B 7A 24", &CClientState__ProcessVoiceData, static_cast<decltype(CClientState__ProcessVoiceData)>(&CClientState::ProcessVoiceData));

// Legacy Source net_File requests are unused in TFO, yet with cl_allowupload 1
// a hostile server can request a UNC path (\\attacker\share\x) to leak the
// client's real IP and NTLM hash over SMB. Always deny on the net channel.
DECLARE_HOOK(CClientState_FileRequested,
	"engine.dll + 0x1B23F0 : 48 8B 05 A9 AF 52 00 48 8B 49 20 83 78 64 00 48 8B 01 75 07 48 FF A0 60",
	[](auto& hook, void* pHandler, const char* pszFileName, unsigned int nTransferID, bool bIsReplayDemo) -> void
{
	if (Sec_GuardDisabled("net_file"))
	{
		hook.Original(pHandler, pszFileName, nTransferID, bIsReplayDemo);
		return;
	}
	Sec_Refused("net_file", "denied server file request '%.64s'", pszFileName ? pszFileName : "");
	void* const pNetChannel = *reinterpret_cast<void**>(reinterpret_cast<uint8*>(pHandler) + 0x20);
	if (pNetChannel)
	{
		using DenyFileFn = void(*)(void*, const char*, unsigned int, bool);
		void** const pVtable = *reinterpret_cast<void***>(pNetChannel);
		reinterpret_cast<DenyFileFn>(pVtable[0x160 / sizeof(void*)])(pNetChannel, pszFileName, nTransferID, bIsReplayDemo);
	}
});
//-----------------------------------------------------------------------------
// Purpose: reads an entity header and rejects an entity index outside the
//          entity list
// Input  : *pInfo - the packet entities reader state
//-----------------------------------------------------------------------------
DECLARE_HOOK(CL_ParseDeltaHeader, "engine.dll + 0x0A88C0 : 48 89 5C 24 18 56 48 83 EC 20 33 F6 4C 89 74 24 38 81 79 2C 00 10 00 00",
	[](auto& hook, CEntityReadInfo* pInfo) -> void
{
	hook.Original(pInfo);

	// The engine only rejects indices >= MAX_EDICTS with a signed compare;
	// the index is the previous one plus 1 plus a 32 bit delta from the
	// packet, so a large delta wraps it negative, and the update paths then
	// write per-entity arrays (and CL_CopyExistingEntity's bit vectors) at
	// that index.
	if (pInfo->m_nNewEntity >= 0 && pInfo->m_nNewEntity < MAX_EDICTS)
		return;

	const int nNewEntity = pInfo->m_nNewEntity;

	// End the update if Host_Error returns: no more headers, and this one is
	// not an entity (the preserve path rejects indices >= MAX_EDICTS itself,
	// so the index is reset to 0 rather than left out of range).
	pInfo->m_nHeaderCount = 0;
	pInfo->m_bIsEntity = false;
	pInfo->m_nNewEntity = 0;

	v_Host_Error("CL_ParseDeltaHeader: u.m_nNewEntity (%d) out of bounds.\n", nNewEntity);
});

