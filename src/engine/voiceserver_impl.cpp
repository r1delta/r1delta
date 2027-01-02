//=============================================================================//
//
// Purpose: Native voice server, extended listen masks and all-talk relay.
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/voiceserver_impl.h"
#include "engine/server/sv_client.h"
#include "engine/server/sv_server.h"
#include "common/netmessages.h"
#include "engine/net_chan.h"
#include "game/shared/voice_gamemgr.h"

static constexpr int LISTEN_MASK_WORD_BITS = 64;
static constexpr int LISTEN_MASK_WORDS = (MAX_CLIENTS_SDK + LISTEN_MASK_WORD_BITS - 1) / LISTEN_MASK_WORD_BITS;
static uint64 s_ListenMasks[MAX_CLIENTS_SDK][LISTEN_MASK_WORDS];


bool VoiceServer_GetListenBit(const int nSlot, const int nBit)
{
	return (s_ListenMasks[nSlot][nBit / LISTEN_MASK_WORD_BITS] >> (nBit % LISTEN_MASK_WORD_BITS)) & 1;
}

void VoiceServer_ClearListenMask(IClient* const pClient)
{
	const uint8* const pFirst = MaxPlayers_GetClientSlots();
	const uint8* const p = reinterpret_cast<const uint8*>(pClient);
	if (p < pFirst)
		return;

	const size_t nOffset = static_cast<size_t>(p - pFirst);
	const size_t nSlot = nOffset / GAMECLIENT_SIZE;
	if (nOffset % GAMECLIENT_SIZE != 0 || nSlot >= static_cast<size_t>(MaxPlayers_GetServerSlotCount()) || nSlot >= MAX_CLIENTS_SDK)
		return;

	memset(s_ListenMasks[nSlot], 0, sizeof(s_ListenMasks[nSlot]));
	VoiceGameMgr_OnListenMaskCleared(static_cast<int>(nSlot));
}


bool CVoiceServer::SetClientListening(CVoiceServer*, const int iOther, const int iClient, const bool bListen)
{
	const int nBit = iOther - 1;
	const int nSlot = iClient - 1;
	const int nMaxClients = SV_GetClientCount();
	if (nBit < 0 || nBit >= nMaxClients || nSlot < 0 || nSlot >= nMaxClients || nSlot >= MAX_CLIENTS_SDK || nBit >= MAX_CLIENTS_SDK)
		return false;

	const uint64 nMask = uint64(1) << (nBit % LISTEN_MASK_WORD_BITS);
	if (bListen)
		s_ListenMasks[nSlot][nBit / LISTEN_MASK_WORD_BITS] |= nMask;
	else
		s_ListenMasks[nSlot][nBit / LISTEN_MASK_WORD_BITS] &= ~nMask;

	// Preserve the native dword for every unmodified native consumer.
	CGameClient* const pClient = reinterpret_cast<CGameClient*>(MaxPlayers_GetGameClients() + nSlot * GAMECLIENT_SIZE);
	pClient->SetVoiceStreams(static_cast<uint32>(s_ListenMasks[nSlot][0]));
	return true;
}

void SV_BroadcastVoiceDataAllTalk(IClient* const pSender, const void* const pData, const int nBytes, const uint64 nXuid)
{
	SVC_VoiceData msg;
	msg.m_nFromClient = pSender->GetPlayerSlot();
	msg.m_nLength = nBytes;
	msg.m_xuid = nXuid;
	msg.m_DataOut = pData;

	const int nNeededBits = msg.GetHeaderBits() + msg.GetFixedBits() + nBytes * 8;
	const int nClients = std::min(SV_GetClientCount(), MaxPlayers_GetServerSlotCount());
	for (int i = 0; i < nClients; i++)
	{
		IClient* const pClient = SV_GetClient(i);
		if (pClient == pSender || !pClient->IsActive())
			continue;

		CNetChan* const pChannel = static_cast<CNetChan*>(CBaseClient::FromIClient(pClient)->GetNetChannel());
		if (!pChannel)
			continue;

		if (pChannel->GetStreamVoice().GetNumBitsLeft() < nNeededBits)
			continue;

		pClient->SendNetMsg(msg, false, false, true);
	}
}

ON_DLL_LOAD("engine.dll", VMaxPlayersVoiceBindings, [](CModule&)
{
	Module_CheckedRVA(g_EngineDll, 0x1D30A0, "41 FF C8 83 EA 01 78 51 8B 05 ?? ?? ?? ?? 3B D0 7D 47").GetPtr(CVoiceServer__GetClientListening);
	LogFunAdr("CVoiceServer::GetClientListening", CVoiceServer__GetClientListening);
});

DECLARE_HOOK(VMaxPlayersVoice_CVoiceServer__SetClientListening, "engine.dll + 0x1D3100 : 44 8B D2 41 FF C8 41 83 EA 01 78 49 8B 05 ?? ?? ?? ?? 44 3B", &CVoiceServer__SetClientListening, &CVoiceServer::SetClientListening);
