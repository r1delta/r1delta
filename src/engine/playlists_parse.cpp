#include "core/stdafx.h"
#include "security/message_policy.h"
#include "common/netmessages.h"
#include "engine/net_chan.h"
#include "engine/playlists.h"
#include "security/guard.h"

static constexpr const char* SEC_GUARD_PLAYLIST_OVERRIDES = "playlist_overrides";

//-----------------------------------------------------------------------------
// Purpose: applies the playlist overrides of a message after a pre-read;
//          a malformed payload disconnects instead of the engine's fatal
//          Error
//-----------------------------------------------------------------------------
DECLARE_HOOK(CL_ApplyPlaylistOverrides, "engine.dll + 0x1A1350 : 48 89 5C 24 18 48 89 74 24 20 57 41 54 41 57 48 83 EC 20 8B 41 4C 48 8D",
	[](auto& hook, SVC_PlaylistOverrides* pMsg) -> uint64
{
	if (Sec_GuardDisabled(SEC_GUARD_PLAYLIST_OVERRIDES))
	{
		const uint64 nResult = hook.Original(pMsg);
		Playlist_OnOverridesApplied();
		return nResult;
	}

	CSecBitReader reader(pMsg->m_DataIn, static_cast<size_t>(std::max(pMsg->m_nLength, 0)));
	const char* const pszReason = Sec_CheckPlaylistOverrides(reader);

	if (pszReason)
	{
		Sec_Refused(SEC_GUARD_PLAYLIST_OVERRIDES, "%s", pszReason);

		char szDisconnect[128];
		snprintf(szDisconnect, sizeof(szDisconnect), "malformed playlist overrides from the server (%s)", pszReason);
		CNetChan* const pChannel = pMsg->GetNetChannel();
		if (pChannel)
			pChannel->AbortMessageProcessing(szDisconnect);
		return 0;
	}

	const uint64 nResult = hook.Original(pMsg);
	Playlist_OnOverridesApplied();
	return nResult;
});
