// Apply playlist documents and server overrides to the engine's playlist state.
#include "core/stdafx.h"
#include "tier1/KeyValues.h"
#include "tier1/checksum_crc.h"
#include "security/message_policy.h"
#include "common/netmessages.h"
#include "engine/net_chan.h"
#include "engine/playlists.h"
#include "security/guard.h"

static constexpr const char* SEC_GUARD_PLAYLIST_OVERRIDES = "playlist_overrides";

static KeyValues** s_ppPlaylistDocument;
static const char** s_ppLocalPlaylistText;

ON_DLL_LOAD("engine.dll", VPlaylistDocumentBindings, [](CModule& module)
{
	s_ppPlaylistDocument = Module_CheckedRVA(module, 0x1A1F48, "48 8B 3D 71 27 B2 02")
		.ResolveRelativeAddress(3, 7).RCast<KeyValues**>();
	s_ppLocalPlaylistText = Module_CheckedRVA(module, 0x1A1F27, "4C 8B 05 CA 29 B2 02")
		.ResolveRelativeAddress(3, 7).RCast<const char**>();
});

static int Playlist_ContentVersion(const char* const text)
{
	// Match the parser's text boundary, not the file buffer or packet padding.
	const bool utf16 = static_cast<uint8>(text[0]) == 0xFF && static_cast<uint8>(text[1]) == 0xFE;
	const size_t bytes = utf16 ? wcslen(reinterpret_cast<const wchar_t*>(text)) * sizeof(wchar_t) : strlen(text);
	const CRC32_t checksum = CRC32_ProcessSingleBuffer(text, static_cast<int>(bytes));
	// The engine requires a positive signed versionNum.
	return std::max(1, static_cast<int>(checksum & INT_MAX));
}

// SendConnectPacket and SendServerInfo both read versionNum from this root.
// Leave the source bytes intact: the receiving peer hashes the same document.
DECLARE_HOOK(Playlist_LoadDocument, "engine.dll + 0x1A1E60 : 40 57 48 83 EC 40 48 C7 44 24 30 FE FF FF FF 48 89 5C 24 58",
	[](auto& hook, const char* const suppliedText) -> bool
{
	KeyValues* const previous = *s_ppPlaylistDocument;
	const bool loaded = hook.Original(suppliedText);
	KeyValues* const document = *s_ppPlaylistDocument;
	// A failed validation can return success after restoring the old root.
	if (loaded && document != previous)
	{
		const int version = Playlist_ContentVersion(suppliedText ? suppliedText : *s_ppLocalPlaylistText);
		document->SetInt("versionNum", version);
		DevMsg(eDLL_T::ENGINE, "Playlist content version: %d (%s)\n", version, suppliedText ? "received" : "local");
	}
	return loaded;
});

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
