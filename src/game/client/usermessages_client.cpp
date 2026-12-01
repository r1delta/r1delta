//=============================================================================//
//
// Purpose: Client handlers for user messages the stock client registers but
//          does not handle.
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/usermessage_bitbuf.h"
#include "game/shared/usermessages.h"
#include "game/client/r1/sound_internal.h"

#include <cmath>


// TextMsg destinations (game/shared/shareddefs.h).
enum class TextMsgPrintType_t : int
{
	HUD_PRINTNOTIFY = 1,
	HUD_PRINTCONSOLE,
	HUD_PRINTTALK,
	HUD_PRINTCENTER
};

// Largest 'TextMsg' text, terminator included.
constexpr int TEXTMSG_MAX_LENGTH = 256;

//-----------------------------------------------------------------------------
// Purpose: 'TextMsg' (byte destination, string text): prints text sent to the
//          console destination, without its own line break; the other
//          destinations are not shown
//-----------------------------------------------------------------------------
static void MsgFunc_TextMsg(CUserMessageReader* pMsg)
{
	const TextMsgPrintType_t eDest = static_cast<TextMsgPrintType_t>(pMsg->ReadByte());

	char szText[TEXTMSG_MAX_LENGTH];
	pMsg->ReadString(szText, sizeof(szText));

	if (eDest != TextMsgPrintType_t::HUD_PRINTCONSOLE)
		return;

	const size_t nLen = strlen(szText);

	if (nLen && szText[nLen - 1] == '\n')
		szText[nLen - 1] = '\0';

	Msg(eDLL_T::NONE, "%s\n", szText);
}



static float MilesEvent_ReadFloat(CUserMessageReader* pMsg)
{
	const uint32 nBits = pMsg->ReadUBitLong(32);
	float flValue;
	memcpy(&flValue, &nBits, sizeof(flValue));
	return flValue;
}

static void MsgFunc_MilesEvent(CUserMessageReader* pMsg)
{
	const MilesEventCommand_t command = static_cast<MilesEventCommand_t>(pMsg->ReadByte());
	const uint64 nLow = pMsg->ReadUBitLong(32);
	const SoundId_t soundId = nLow | (static_cast<uint64>(pMsg->ReadUBitLong(32)) << 32);
	const int32 nEntity = static_cast<int32>(pMsg->ReadUBitLong(32));
	const bool bPosition = pMsg->ReadOneBit();
	Vector origin;
	if (bPosition)
	{
		origin.x = MilesEvent_ReadFloat(pMsg);
		origin.y = MilesEvent_ReadFloat(pMsg);
		origin.z = MilesEvent_ReadFloat(pMsg);
	}
	const float flValue = MilesEvent_ReadFloat(pMsg);
	if (pMsg->IsOverflowed() || !std::isfinite(flValue)
		|| (bPosition && !origin.IsValid()))
		return;

	if (command == MilesEventCommand_t::StopAll)
	{
		MilesAudio_StopAll();
		return;
	}
	// A client without an enabled bank of the event (no Titanfall 2 install
	// here, while the server has one) plays the alias of the same name instead.
	const bool bBank = MilesAudio_FindEvent(soundId) != nullptr;

	switch (command)
	{
	case MilesEventCommand_t::Emit:
		if (bBank)
			MilesAudio_Emit(soundId, nEntity, bPosition ? &origin : nullptr, flValue);
		else
			SoundMiles_EmitFallback(soundId, nEntity, bPosition ? &origin : nullptr, flValue);
		break;
	case MilesEventCommand_t::Stop:
		if (bBank)
			MilesAudio_Stop(soundId, nEntity);
		else
			SoundMiles_StopFallback(soundId, nEntity);
		break;
	case MilesEventCommand_t::StopAtPosition:
		if (!bPosition)
			break;
		if (bBank)
			MilesAudio_StopAtPosition(soundId, origin);
		else
			SoundMiles_StopFallbackAtPosition(soundId, origin);
		break;
	default:
		break;
	}
}

// Message definitions exist during static initialization; handlers require the
// initialized client engine, just like the stock SayText hook.
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(HookSayTextMessage, "client.dll + 0x1E31B0 : 40 53 48 83 EC 50 48 C7 44 24 20 FE FF FF FF 48 8B 0D ?? ?? ?? ??",
	[](auto& hook) -> void
{
	hook.Original();
	CUserMessages::HookMessage(nullptr, "TextMsg", &MsgFunc_TextMsg);
	CUserMessages::HookMessage(nullptr, "MilesEvent", &MsgFunc_MilesEvent);
});
