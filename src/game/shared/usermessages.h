#ifndef SHARED_USERMESSAGES_H
#define SHARED_USERMESSAGES_H

#include "tier0/platform.h"

enum class MilesEventCommand_t : uint8
{
	Emit,
	Stop,
	StopAtPosition,
	StopAll,
};

class CUserMessageReader;

// Handler of a user message; gets its own copy of the message reader.
typedef void (*pfnUserMsgHook)(CUserMessageReader* pMsg);

class CUserMessages
{
public:
	CUserMessages() = delete;
	CUserMessages(const CUserMessages&) = delete;
	CUserMessages& operator=(const CUserMessages&) = delete;
	~CUserMessages() = delete;

	// The native entry ignores its receiver, including the caller's null value.
	static void HookMessage(CUserMessages* pMessages, const char* pszName, pfnUserMsgHook pfnHook);
};



#endif // SHARED_USERMESSAGES_H
