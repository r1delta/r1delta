//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/util_server.h"
#include "game/server/usermessages.h"
#include "game/server/recipientfilter.h"
#include "tier0/memstd.h"
#include "tier1/bitbuf.h"


// Last argument of IVEngineServer::UserMessageBegin; the game's own SayText
// (CServerGameDLL::OnReceivedSayTextMessage, server_local.dll 0x148730) passes false.
constexpr bool USERMESSAGE_BEGIN_FLAG = false;
constexpr int USERMESSAGE_UNREGISTERED = -1;

//-----------------------------------------------------------------------------
// Purpose: starts a registered user message for the recipients
//-----------------------------------------------------------------------------
bool UserMessage_Begin(IRecipientFilter& filter, const char* const pszMessageName)
{
	IVEngineServer* const pEngine = UTIL_GetServerEngine();

	if (!pEngine)
		return false;

	const char* pszName = pszMessageName;
	const int nIndex = v_UserMessage_LookupIndex(nullptr, &pszName);

	if (nIndex == USERMESSAGE_UNREGISTERED)
	{
		Warning(eDLL_T::SERVER, "UserMessageBegin: Unregistered message '%s'\n", pszMessageName);
		return false;
	}

	bf_write* const pMessage = pEngine->UserMessageBegin(&filter, nIndex, pszMessageName, USERMESSAGE_BEGIN_FLAG);

	*g_ppActiveUserMessage = pMessage;
	return pMessage != nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: sends the message started by UserMessage_Begin
//-----------------------------------------------------------------------------
void UserMessage_End()
{
	UTIL_GetServerEngine()->MessageEnd();
	*g_ppActiveUserMessage = nullptr;
}

void UserMessage_WriteBits(const unsigned int nValue, const int nBits)
{
	bf_write::WriteUBitLong(*g_ppActiveUserMessage, nValue, nBits);
}

void UserMessage_WriteBool(const bool bValue)
{
	v_MessageWriteBool(bValue);
}

void UserMessage_WriteString(const char* const pszValue)
{
	v_MessageWriteString(nullptr, pszValue);
}


ON_DLL_LOAD("server_local.dll", VUserMessages, [](CModule&)
{
	// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
	Module_CheckedRVA(g_ServerDll, 0x629910, "40 53 48 83 EC 30 48 8B 1D ?? ?? ?? ?? 48 8B 02").GetPtr(v_UserMessage_LookupIndex);
	Module_CheckedRVA(g_ServerDll, 0x663AF0, "48 89 5C 24 08 57 48 83 EC 30 48 8B 3D ?? ?? ?? ?? 48 8B DA").GetPtr(v_MessageWriteString);
	Module_CheckedRVA(g_ServerDll, 0x14AB60, "40 53 48 83 EC 20 4C 8B 05 ?? ?? ?? ?? 0F B6 D9").GetPtr(v_MessageWriteBool);
	g_ppActiveUserMessage = g_ServerDll.Offset(0xC31058).RCast<bf_write**>();
	LogFunAdr("UserMessage_LookupIndex", v_UserMessage_LookupIndex);
	LogFunAdr("MessageWriteString", v_MessageWriteString);
	LogFunAdr("MessageWriteBool", v_MessageWriteBool);
	LogVarAdr("g_ppActiveUserMessage", g_ppActiveUserMessage);
});
