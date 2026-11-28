//========= Copyright © 1996-2005, Valve Corporation, All rights reserved. ============//
//
// Purpose: This module implements the IVoiceServer interface.
//
// $NoKeywords: $
//=============================================================================//


#ifndef ENGINE_VOICESERVER_IMPL_H
#define ENGINE_VOICESERVER_IMPL_H
#include "public/ivoiceserver.h"
#include "public/iclient.h"
#include "tier0/platform.h"

int SV_GetClientCount();
IClient* SV_GetClient(int nSlot);

class CVoiceServer : public IVoiceServer
{
public:
	
	virtual bool	GetClientListening(int iReceiver, int iSender)
	{
		// Make into client indices..
		--iReceiver;
		--iSender;

		if(iReceiver < 0 || iReceiver >= SV_GetClientCount() || iSender < 0 || iSender >= SV_GetClientCount() )
			return false;

		return SV_GetClient(iSender)->IsHearingClient( iReceiver );
	}
	
	static bool SetClientListening(CVoiceServer* self, int iOther, int iClient, bool bListen);
private:
	CVoiceServer() = delete;
	~CVoiceServer() override;
};

static_assert(sizeof(CVoiceServer) == sizeof(void*));

inline bool(*CVoiceServer__GetClientListening)(CVoiceServer* pThis, int iReceiver, int iSender);
inline bool(*CVoiceServer__SetClientListening)(CVoiceServer* pThis, int iOther, int iClient, bool bListen);

// Shared extended masks: zero-based receiver row and sender bit. Callers have
// already validated both indices against MAX_CLIENTS_SDK.
bool VoiceServer_GetListenBit(int nSlot, int nBit);
// Clear only the SDK row after native Inactivate/Clear have cleared native state.
void VoiceServer_ClearListenMask(IClient* pClient);

// SDK all-talk variant of the native SV_BroadcastVoiceData relay. Checks each
// active recipient's voice-stream space and never sends back to the sender.
void SV_BroadcastVoiceDataAllTalk(IClient* pSender, const void* pData, int nBytes, uint64 nXuid);


#endif // ENGINE_VOICESERVER_IMPL_H
