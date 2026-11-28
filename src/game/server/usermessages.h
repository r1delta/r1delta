//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: Server usermessage writing.
//
//=============================================================================//
#ifndef SERVER_USERMESSAGES_H
#define SERVER_USERMESSAGES_H
#ifdef _WIN32
#pragma once
#endif

#include "tier1/bitbuf.h"

class IRecipientFilter;

//-----------------------------------------------------------------------------
// Purpose: starts a registered user message for the recipients
// Output : false when the message is not registered or no engine is present
//-----------------------------------------------------------------------------
bool UserMessage_Begin(IRecipientFilter& filter, const char* const pszMessageName);
// Sends the message started by UserMessage_Begin.
void UserMessage_End();

// Writers for the active message.
void UserMessage_WriteBits(const unsigned int nValue, const int nBits);
void UserMessage_WriteBool(const bool bValue);
void UserMessage_WriteString(const char* const pszValue);

inline int(*v_UserMessage_LookupIndex)(void* unused, const char** ppszName);
inline void(*v_MessageWriteString)(void* unused, const char* pszValue);
inline void(*v_MessageWriteBool)(bool bValue);

// The message being written (bf_write*), set between begin and end.
inline bf_write** g_ppActiveUserMessage;

#endif // SERVER_USERMESSAGES_H
