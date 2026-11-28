//=============================================================================//
//
// Purpose: Native client connectionless and server-command handlers.
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/baseclientstate.h"
#include "engine/common.h"
#include "engine/net_chan.h"
#include "security/datagram_policy.h"
#include "security/guard.h"
#include "security/command_policy.h"
#include "common/netmessages.h"
#include "engine/cmd.h"
#include "inetchannel.h"
#include "game/shared/persistentdata_client.h"
#include "game/shared/movement/movement_runtime.h"
#include "game/shared/dlc_ownership.h"
#include "game/shared/parity_common.h"

bool Remote_t::Resolve()
{
	if ( !m_adrRemote.SetFromString( m_szRetryAddress ) )
	{
		return false;
	}

	if ( m_adrRemote.GetPort() == 0 )
	{
		m_adrRemote.SetPort( PORT_SERVER );
	}

	return true;
}

bool CAddressList::IsRemoteInList( char const *pchAdrCheck ) const
{
	for ( int i = 0; i < m_List.Count(); ++i )
	{
		if ( !Q_stricmp( pchAdrCheck, Get( i ).m_szRetryAddress.String() ) )
			return true;
	}
	return false;
}

bool CAddressList::IsAddressInList( const netadr_t &adr ) const
{
	for ( int i = 0; i < m_List.Count(); ++i )
	{
		if ( adr.CompareAdr( Get( i ).m_adrRemote ) )
			return true;
	}
	return false;
}

void CAddressList::RemoveAll()
{
	m_List.RemoveAll();
}

void CAddressList::Describe( CUtlString &str )
{
	for ( int i = 0; i < m_List.Count(); ++i )
	{
		str += va( "%s(%s) ", Get( i ).m_szAlias.String(), CUtlNetAdrRender( Get( i ).m_adrRemote ).String() );
	}
}

int	CAddressList::Count() const
{
	return m_List.Count();
}

Remote_t &CAddressList::Get( int index )
{
	Assert( index >= 0 && index < m_List.Count() );
	return m_List[ index ];
}

const Remote_t &CAddressList::Get( int index ) const
{
	Assert( index >= 0 && index < m_List.Count() );
	return m_List[ index ];
}

void CAddressList::AddRemote( char const *pchAddress, char const *pchAlias )
{
	if ( IsRemoteInList( pchAddress ) )
		return;

	Remote_t remote;
	remote.m_szRetryAddress = pchAddress;
	remote.m_szAlias = pchAlias;
	remote.Resolve();

	m_List.AddToTail( remote );
}


static constexpr const char* SEC_GUARD_CLIENT_SOURCE = "client_oob_source";
static constexpr const char* SEC_GUARD_LEVEL_NAME = "connaccept_level_name";

ClientClass* CBaseClientState::FindClientClass(const char* pszName)
{
	return CBaseClientState__FindClientClass(pszName);
}

static bool CL_IsConnectAddress(const CBaseClientState* pState, const netadr_t& from)
{
	if (!pState->m_Remote.Base())
		return false;

	for (int i = 0; i < pState->m_Remote.Count(); ++i)
	{
		if (Sec_IsFromNetAdr(from, pState->m_Remote.Get(i).m_adrRemote))
			return true;
	}
	return false;
}

static bool CL_IsLobbyLevelName(const char* const pszLevelName)
{
	return pszLevelName &&
		(_stricmp(pszLevelName, "mp_lobby") == 0 || _stricmp(pszLevelName, "mp_lobby_02") == 0);
}

// TFO removed the "mp_lobby" -> 1 branch when setting m_nLevelType (+0x1AC) in
// ProcessConnectionlessPacket (S2C_CONNACCEPT) and ProcessServerInfo, leaving
// CEngineClient::GetLevelIsLobby() (engine.dll+0x6E1B0) permanently false.
static void CL_FixupLobbyLevelType(CBaseClientState* const pState)
{
	if (pState->m_nLevelType == 0 && CL_IsLobbyLevelName(pState->m_szLevelNameShort))
		pState->m_nLevelType = 1;
}

bool CBaseClientState::ProcessConnectionlessPacket(IConnectionlessPacketHandler* thisptr, netpacket_t* pPacket)
{
	const uint8* const pData = pPacket->data;
	const size_t nSize = pPacket->size > 0 ? static_cast<size_t>(pPacket->size) : 0;
	const int nType = Sec_ConnectionlessType(pData, nSize);
	CBaseClientState* const pState = FromConnectionlessHandler(thisptr);

	if (!Sec_GuardDisabled(SEC_GUARD_CLIENT_SOURCE))
	{
		if (nType == S2C_CHALLENGE || nType == S2C_CONNACCEPT || nType == S2C_CONNREJECT)
		{
			if (!CL_IsConnectAddress(pState, pPacket->from))
			{
				Sec_Refused(SEC_GUARD_CLIENT_SOURCE, "'%c' from an address the client is not connecting to", nType);
				return true;
			}
		}
		else if (nType == S2C_DATABLOCK_FRAGMENT)
		{
			const CNetChan* const pChannel = pState->GetNetChannel();
			if (!pChannel || !Sec_IsFromNetAdr(pPacket->from, pChannel->GetRemoteAddress()))
			{
				Sec_Refused(SEC_GUARD_CLIENT_SOURCE, "data block fragment from an address other than the server's");
				return true;
			}
		}
	}

	if (nType == S2C_CONNACCEPT && !Sec_GuardDisabled(SEC_GUARD_LEVEL_NAME))
	{
		size_t nOffset = CONNECTIONLESS_HEADER_SIZE + 1;
		char szLevel[CONNECT_STRING_BUFFER];
		if (!Sec_ReadConnectionlessString(pData, nSize, nOffset, szLevel, sizeof(szLevel)) || !Sec_IsPlainLevelName(szLevel))
		{
			Sec_Refused(SEC_GUARD_LEVEL_NAME, "S2C_CONNACCEPT level name \"%.64s\" is not a plain map name", szLevel);
			return true;
		}
	}
	const bool bResult = CBaseClientState__ProcessConnectionlessPacket(thisptr, pPacket);
	if (bResult && nType == S2C_CONNACCEPT)
		CL_FixupLobbyLevelType(pState);
	return bResult;
}

// Intentionally refuses the server's arbitrary client-convar query without a reply.
bool CBaseClientState::ProcessGetCvarValue(IServerMessageHandler* pHandler, SVC_GetCvarValue* pMsg)
{
	NOTE_UNUSED(pHandler);
	NOTE_UNUSED(pMsg);
	return true;
}

void CBaseClientState::EnforceServerCommandRestriction()
{
	if (Sec_GuardDisabled("server_cmd_restrict"))
		return;
	bool& bRestrict = RestrictServerCommands();
	if (!bRestrict)
	{
		bRestrict = true;
		Sec_Refused("server_cmd_restrict", "server-command restriction was off; set");
	}
}

void CBaseClientState::ForwardStringCmdToServer(const char* pszCommand)
{
	CNetChan* const pChannel = g_pClientState->GetNetChannel();
	if (!pChannel)
		return;

	NET_StringCmd msg(pszCommand);
	pChannel->SendNetMsg(msg, false, false);
}

char CBaseClientState::InternalProcessStringCmd(NET_StringCmd* pMsg, char bIsHLTV)
{
	const char* const pszCommand = pMsg->m_szCommand;
	if (!pszCommand)
		return 1;

	EnforceServerCommandRestriction();
	if (Movement_ConsumeAuthorityCommand(pszCommand))
		return 1;

	if (!SecServerCmd_IsAllowed(pszCommand))
	{
		ForwardStringCmdToServer(pszCommand);
		return 1;
	}

	const bool bPreviousServerCommand = PData_ClientSetServerCommand(true);
	const char bResult = CBaseClientState__InternalProcessStringCmd(this, pMsg, bIsHLTV);
	Cbuf_Execute();
	PData_ClientSetServerCommand(bPreviousServerCommand);
	return bResult;
}

bool CBaseClientState::ProcessServerInfo(IServerMessageHandler* pHandler, SVC_ServerInfo* pMsg)
{
	const char* const pszMap = pMsg ? pMsg->m_szMapName : nullptr;
	std::string svReason;
	if (pszMap && pszMap[0] && !Dlc_LocalMayLoadMap(pszMap, svReason))
	{
		Parity_Report(true, "R1Delta DLC: refusing to load %s: %s\n", pszMap, svReason.c_str());
		Parity_DisconnectWithReason(svReason.c_str());
		return true;
	}
	const bool bResult = CBaseClientState__ProcessServerInfo(pHandler, pMsg);
	if (bResult)
		CL_FixupLobbyLevelType(FromMessageHandler(pHandler));
	return bResult;
}

DECLARE_HOOK(CBaseClientState_ProcessServerInfo,
	"engine.dll + 0x61970 : 40 55 56 57 41 54 41 56 48 81 EC 50 01 00 00 48 C7 44 24 30 FE FF FF FF",
	&CBaseClientState__ProcessServerInfo, static_cast<decltype(CBaseClientState__ProcessServerInfo)>(&CBaseClientState::ProcessServerInfo));

void CBaseClientState::SendConnectPacket(CBaseClientState* pState, const netadr_t& target, const int challenge)
{
	CL_AccountHold_OnConnectPacket(target);
	CBaseClientState__SendConnectPacket(pState, target, challenge);
}

DECLARE_HOOK(CBaseClientState_SendConnectPacket,
	"engine.dll + 0x05E950 : 48 89 54 24 10 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 80 FB FF FF",
	&CBaseClientState__SendConnectPacket, static_cast<decltype(CBaseClientState__SendConnectPacket)>(&CBaseClientState::SendConnectPacket));

ON_DLL_LOAD("engine.dll", VSecConnectionlessClientBindings, [](CModule&)
{
	Module_CheckedRVA(g_EngineDll, 0x062A70, "48 89 5C 24 08 57 48 83 EC 20 48 8B F9 48 8B 0D ?? ?? ?? ?? 48 85 C9 74").GetPtr(CBaseClientState__FindClientClass);
	Module_CheckedRVA(g_EngineDll, 0x952D0, "48 83 EC 38 83 3D 79 27 40 02 08 75 73 48 8B 15");
	g_pClientState = g_EngineDll.Offset(CBaseClientState::NATIVE_RVA).RCast<CBaseClientState*>();
	LogFunAdr("CBaseClientState::FindClientClass", CBaseClientState__FindClientClass);
	LogVarAdr("g_pClientState", g_pClientState);
});

DECLARE_HOOK(VSecConnectionless_CBaseClientState__ProcessConnectionlessPacket, "engine.dll + 0x0603F0 : 40 53 55 56 57 41 57 48 81 EC 00 0C 00 00 8B 42 54", &CBaseClientState__ProcessConnectionlessPacket, static_cast<decltype(CBaseClientState__ProcessConnectionlessPacket)>(&CBaseClientState::ProcessConnectionlessPacket));
DECLARE_HOOK(VSecurityFixes_CBaseClientState__ProcessGetCvarValue, "engine.dll + 0x062FA0 : 48 8B C4 41 56 48 81 EC 70 03 00 00 48 C7 44 24 20 FE FF FF FF", &CBaseClientState__ProcessGetCvarValue, static_cast<decltype(CBaseClientState__ProcessGetCvarValue)>(&CBaseClientState::ProcessGetCvarValue));
DECLARE_HOOK(VPersistentNetProcessStringCmd, "engine.dll + 0x61650 : 48 89 5C 24 10 57 48 81 EC 30 06 00 00 80 B9 78 0B 01 00 00 41 0F B6 F8", &CBaseClientState__InternalProcessStringCmd, &CBaseClientState::InternalProcessStringCmd);
