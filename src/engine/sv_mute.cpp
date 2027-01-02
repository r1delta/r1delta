//=============================================================================//
//
// Purpose: Server chat mutes.
//
// A muted player's chat lines and voice are dropped by the server, and the
// player is shown as "Pilot" until the mute ends. Mutes are kept by
// platform_user_id, with the commands and rules of the user ban list
// (sv_filter.cpp) and of kick (host_cmd.cpp):
//
//   mute <name>                          permanent, by name as for kick
//   muteid <minutes> <userid | uniqueid> 0 minutes is permanent
//   unmuteid <slot | uniqueid>           slot as listed by listmuteid
//   listmuteid, writemuteid, removeallmuteids
//
// Permanent mutes are written to cfg/muted_user.cfg (autoexec_delta.cfg
// executes it) when sv_mutelist_autosave is on.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "common/timeconstants.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "public/engine/maxplayers.h"
#include "engine/baseclient.h"
#include "engine/server/sv_client.h"
#include "engine/server/sv_server.h"
#include "engine/host.h"
#include "engine/host_cmd.h"
#include "engine/sv_filter.h"
#include "engine/sv_mute.h"

// What a muted player is shown as.
static constexpr const char* MUTE_PLAYER_NAME = "Pilot";

static constexpr const char* MUTELIST_USER_FILE = "muted_user.cfg";

// First and last line of the file: executing it must not rewrite it.
static constexpr const char* MUTELIST_FILE_HEADER = "sv_mutelist_autosave 0\r\n";
static constexpr const char* MUTELIST_FILE_FOOTER = "sv_mutelist_autosave 1\r\n";

static constexpr int MUTEID_ARGS = 3;
static constexpr int UNMUTEID_ARGS = 2;
static constexpr size_t MUTE_NAME_ARG_MAX = 128;

static ConVar sv_mutelist_autosave("sv_mutelist_autosave", "1", FCVAR_ARCHIVE, "Automatically save the mute list after modification commands.");

struct MuteEntry_t
{
	uint64 m_nPlatformUserId;
	float  m_flMuteEndTime;   // realtime the mute ends, 0 = permanent
	float  m_flMuteTime;      // duration in minutes, 0 = permanent
};

static std::vector<MuteEntry_t> s_Mutes;

// Keep the name before the engine numbers collisions, not the userinfo
// "name" that already includes the prefix.
static char s_szOwnNames[MAX_CLIENTS_SDK][CBaseClient::NAME_CAPACITY];
static bool s_bRecheckNameCollisions;

void Mute_OnNameReleased()
{
	s_bRecheckNameCollisions = true;
}

// Connecting players whose name is checked on the next frame.
struct PendingRename_t
{
	IClient* m_pClient;
	int      m_nUserID;
};

static std::vector<PendingRename_t> s_PendingRenames;

// True while Mute_RefreshName runs the engine's settings update, which reads
// the platform_user_id again.
static bool s_bRefreshingName;

// void CBaseClient::SetUserCVar(const char* pszName, const char* pszValue):
// sets a userinfo value in m_ConVars.
static void(*v_CBaseClient__SetUserCVar)(CBaseClient* pClient, const char* pszName, const char* pszValue);

// void CGameClient::UpdateUserSettings(): applies m_ConVars: SetName with its
// "name", rates, the userinfo table, then the game DLL's
// ClientSettingsChanged (the player entity's name).
static void(*v_CGameClient__UpdateUserSettings)(CBaseClient* pClient);

//-----------------------------------------------------------------------------
// Purpose: true when a timed mute has ended
//-----------------------------------------------------------------------------
static bool Mute_HasEnded(const MuteEntry_t& entry)
{
	return entry.m_flMuteEndTime != 0.0f && entry.m_flMuteEndTime <= *g_pRealTime;
}

//-----------------------------------------------------------------------------
// Purpose: index of the platform_user_id's entry, -1 when it has none
//-----------------------------------------------------------------------------
static int Mute_Find(const uint64 nPlatformUserId)
{
	for (size_t i = 0; i < s_Mutes.size(); i++)
	{
		if (s_Mutes[i].m_nPlatformUserId == nPlatformUserId)
			return static_cast<int>(i);
	}

	return -1;
}

static uint64 Mute_GetPlatformUserId(IClient* const pClient)
{
	return pClient->IsFakeClient() ? 0 : CGameClient::FromIClient(pClient)->GetPlatformUserId();
}

bool Mute_IsClientMuted(IClient* const pClient)
{
	// Voice packets ask for every frame a player talks.
	if (s_Mutes.empty())
		return false;

	const uint64 nPlatformUserId = Mute_GetPlatformUserId(pClient);
	if (!nPlatformUserId)
		return false;

	const int nIndex = Mute_Find(nPlatformUserId);
	return nIndex != -1 && !Mute_HasEnded(s_Mutes[nIndex]);
}

bool Mute_IsPlayerMuted(const int nEntityIndex)
{
	if (s_Mutes.empty())
		return false;

	for (int i = 0; i < SV_GetClientCount(); i++)
	{
		IClient* const pClient = SV_GetClient(i);

		if (pClient->IsConnected() && CBaseClient::FromIClient(pClient)->m_nEntityIndex == nEntityIndex)
			return Mute_IsClientMuted(pClient);
	}

	return false;
}

void Mute_SetName(CBaseClient* const pClient, const char* const pszName)
{
	const int nSlot = pClient->m_nClientSlot;
	const bool bMuted = Mute_IsClientMuted(pClient->GetIClient());

	// Once a player has a name, the engine keeps it while the server is
	// active: only a first name is sure to be taken.
	const bool bFirstName = pClient->m_Name[0] == '\0';

	CBaseClient__SetName(pClient, bMuted ? MUTE_PLAYER_NAME : pszName);

	// The settings update calls SetName with the userinfo "name", then gives
	// that name to the player entity: a muted player's stays the mute name.
	if (bMuted)
		v_CBaseClient__SetUserCVar(pClient, "name",
			strcmp(pClient->m_NameBeforeCollisionCheck, MUTE_PLAYER_NAME) == 0 ? pClient->m_Name : MUTE_PLAYER_NAME);

	if (nSlot < 0 || nSlot >= MAX_CLIENTS_SDK)
		return;

	if (!bMuted)
		snprintf(s_szOwnNames[nSlot], sizeof(s_szOwnNames[nSlot]), "%s", pClient->m_NameBeforeCollisionCheck);
	else if (bFirstName)
		snprintf(s_szOwnNames[nSlot], sizeof(s_szOwnNames[nSlot]), "%s", pszName);
}

//-----------------------------------------------------------------------------
// Purpose: gives the client the name its mute state calls for: "Pilot" while
//          muted, else its own
//-----------------------------------------------------------------------------
static void Mute_RefreshName(IClient* const pClient)
{
	CBaseClient* const pBase = CBaseClient::FromIClient(pClient);
	const int nSlot = pBase->m_nClientSlot;

	if (nSlot < 0 || nSlot >= MAX_CLIENTS_SDK)
		return;

	if (!s_szOwnNames[nSlot][0])
		snprintf(s_szOwnNames[nSlot], sizeof(s_szOwnNames[nSlot]), "%s", pBase->m_NameBeforeCollisionCheck);

	const char* const pszWanted = Mute_IsClientMuted(pClient) ? MUTE_PLAYER_NAME : s_szOwnNames[nSlot];

	if (strcmp(pBase->m_Name, pszWanted) == 0)
		return;
	if (strcmp(pBase->m_NameBeforeCollisionCheck, pszWanted) == 0)
	{
		// A route change can leave the old netchannel connected until its
		// timeout. A rotated platform id or shared IP proves no ownership.
		// Use the same connected-slot rule as the native name check, even
		// across changelevel, and only refresh a live player entity.
		const auto action = SV_CheckNameCollision(pBase->m_Name, pszWanted, pClient->IsActive(),
			SV_GetClientCount(), [](int i) -> const char* {
				IClient* const pOther = SV_GetClient(i);
				return pOther->IsConnected() ? pOther->GetClientName() : nullptr;
			});
		if (action == ENameCollisionAction::WaitForActivation)
			Mute_OnNameReleased();
		if (action != ENameCollisionAction::Restore)
			return;
	}

	// The engine's SetName ignores a new name for a player that has one while
	// the server is active (engine.dll+0x13D280); without one it takes it,
	// writes it to the userinfo "name" and sends the userinfo to everyone.
	// The settings update then renames the player entity.
	pBase->m_Name[0] = '\0';
	CBaseClient__SetName(pBase, pszWanted);
	Mute_OnNameReleased();

	s_bRefreshingName = true;
	v_CGameClient__UpdateUserSettings(pBase);
	s_bRefreshingName = false;
}

void Mute_OnPlatformUserIdRead(IClient* const pClient)
{
	if (s_bRefreshingName)
		return;

	// The client's name may have been set before its id was known, and a
	// slot keeps the id of its previous player until then.
	s_PendingRenames.push_back({ pClient, pClient->GetUserID() });
}

//-----------------------------------------------------------------------------
// Purpose: the player's own name, also while it is shown as "Pilot"
//-----------------------------------------------------------------------------
static const char* Mute_GetOwnName(IClient* const pClient)
{
	const int nSlot = CBaseClient::FromIClient(pClient)->m_nClientSlot;

	if (nSlot >= 0 && nSlot < MAX_CLIENTS_SDK && s_szOwnNames[nSlot][0])
		return s_szOwnNames[nSlot];

	return pClient->GetClientName();
}

//-----------------------------------------------------------------------------
// Purpose: what an online player is listed as
//-----------------------------------------------------------------------------
static void Mute_FormatOnlinePlayer(const uint64 nPlatformUserId, char* const pszOut, const size_t nOutSize)
{
	IClient* const pClient = SV_FindClientByPlatformUserId(nPlatformUserId);

	if (pClient)
		snprintf(pszOut, nOutSize, " (\"%s\", userid %d)", Mute_GetOwnName(pClient), pClient->GetUserID());
	else
		pszOut[0] = '\0';
}

//-----------------------------------------------------------------------------
// Purpose: writes the permanent mutes to cfg/muted_user.cfg
//-----------------------------------------------------------------------------
static bool Mute_WriteFile(const bool bAnnounce)
{
	string svContents = MUTELIST_FILE_HEADER;
	int nWritten = 0;

	for (const MuteEntry_t& entry : s_Mutes)
	{
		if (entry.m_flMuteTime != 0.0f)
			continue;

		svContents += "muteid 0 ";
		svContents += std::to_string(entry.m_nPlatformUserId);
		svContents += "\r\n";
		nWritten++;
	}

	svContents += MUTELIST_FILE_FOOTER;

	wstring svPath;
	const unsigned long nError = BanList_WriteCfgFileAtomic(MUTELIST_USER_FILE, svContents, svPath);

	if (nError != ERROR_SUCCESS)
	{
		Msg(eDLL_T::NONE, "writemuteid: failed to write cfg/%s (Win32 error %lu).\n", MUTELIST_USER_FILE, nError);
		return false;
	}

	if (bAnnounce)
	{
		Msg(eDLL_T::NONE, "writemuteid: wrote %d permanent mute%s to %s.\n",
			nWritten, nWritten == 1 ? "" : "s", BanList_PathToUTF8(svPath).c_str());
	}

	return true;
}

static void Mute_Autosave()
{
	if (sv_mutelist_autosave.GetBool())
		Mute_WriteFile(false);
}

//-----------------------------------------------------------------------------
// Purpose: adds a mute for the platform_user_id or updates its existing one,
//          and renames the player when online
//-----------------------------------------------------------------------------
static void Mute_Add(IClient* const pClient, const uint64 nPlatformUserId, const float flMinutes)
{
	int nIndex = Mute_Find(nPlatformUserId);
	const bool bExisted = nIndex != -1;

	if (!bExisted)
	{
		s_Mutes.push_back({ nPlatformUserId, 0.0f, 0.0f });
		nIndex = static_cast<int>(s_Mutes.size()) - 1;
	}

	MuteEntry_t& entry = s_Mutes[nIndex];
	entry.m_flMuteTime = flMinutes;
	entry.m_flMuteEndTime = flMinutes == 0.0f ? 0.0f : static_cast<float>(flMinutes * SECONDS_PER_MINUTE + *g_pRealTime);

	char szDuration[64];
	BanList_FormatDuration(flMinutes, szDuration, sizeof(szDuration));

	if (bExisted)
		Msg(eDLL_T::NONE, "User ID %llu mute updated: muted %s.\n", static_cast<unsigned long long>(nPlatformUserId), szDuration);
	else
		Msg(eDLL_T::NONE, "Added user ID %llu to the mute list %s.\n", static_cast<unsigned long long>(nPlatformUserId), szDuration);

	if (pClient)
	{
		Msg(eDLL_T::NONE, "Muted player %s (userid %d).\n", Mute_GetOwnName(pClient), pClient->GetUserID());
		pClient->ClientPrintf("You have been muted %s by the server.\n", szDuration);
		Mute_RefreshName(pClient);
	}

	Mute_Autosave();
}

//-----------------------------------------------------------------------------
// Purpose: removes a mute and gives an online player its name back
//-----------------------------------------------------------------------------
static void Mute_Remove(const int nIndex)
{
	const uint64 nPlatformUserId = s_Mutes[nIndex].m_nPlatformUserId;
	s_Mutes.erase(s_Mutes.begin() + nIndex);

	IClient* const pClient = SV_FindClientByPlatformUserId(nPlatformUserId);
	if (pClient)
	{
		Mute_RefreshName(pClient);
		pClient->ClientPrintf("You are no longer muted.\n");
	}
}

//-----------------------------------------------------------------------------
// Purpose: renames the players noted at connect and ends the timed mutes
//          that are over
//-----------------------------------------------------------------------------
static void SV_Mutes_Frame(const double flRealTime)
{
	NOTE_UNUSED(flRealTime);

	for (const PendingRename_t& pending : s_PendingRenames)
	{
		// The slot may have been freed or reused since.
		if (pending.m_pClient->IsConnected() && pending.m_pClient->GetUserID() == pending.m_nUserID)
			Mute_RefreshName(pending.m_pClient);
	}

	s_PendingRenames.clear();

	if (s_bRecheckNameCollisions)
	{
		s_bRecheckNameCollisions = false;
		for (int i = 0; i < SV_GetClientCount(); ++i)
		{
			IClient* const pClient = SV_GetClient(i);
			if (!pClient->IsConnected() || pClient->IsFakeClient())
				continue;

			const CBaseClient* const pBase = CBaseClient::FromIClient(pClient);
			if (strcmp(pBase->m_Name, pBase->m_NameBeforeCollisionCheck) != 0)
				Mute_RefreshName(pClient);
		}
	}

	for (int i = static_cast<int>(s_Mutes.size()) - 1; i >= 0; i--)
	{
		if (!Mute_HasEnded(s_Mutes[i]))
			continue;

		Msg(eDLL_T::NONE, "Mute of user ID %llu ended.\n", static_cast<unsigned long long>(s_Mutes[i].m_nPlatformUserId));
		Mute_Remove(i);
	}
}

//-----------------------------------------------------------------------------
// Purpose: the player a muteid target names: a session userid, or a unique id
//          (online or not)
// Output : false with the reason printed when there is none
//-----------------------------------------------------------------------------
static bool SV_ResolveMuteTarget(const char* const pszTarget, IClient*& pClient, uint64& nPlatformUserId)
{
	pClient = nullptr;
	nPlatformUserId = 0;

	if (BanList_IsDigits(pszTarget) && strlen(pszTarget) <= BAN_SHORT_NUMBER_MAX_DIGITS)
	{
		const int nUserID = atoi(pszTarget);
		pClient = SV_FindClientByUserID(nUserID);

		if (!pClient || pClient->IsFakeClient())
		{
			Msg(eDLL_T::NONE, "Error: Player with UserID %d not found.\n", nUserID);
			Msg(eDLL_T::NONE, "Note: To mute an offline player, use their UniqueID.\n");
			return false;
		}

		nPlatformUserId = CGameClient::FromIClient(pClient)->GetPlatformUserId();

		if (!nPlatformUserId)
		{
			Msg(eDLL_T::NONE, "Error: Could not retrieve UniqueID for player with UserID %d.\n", nUserID);
			return false;
		}

		return true;
	}

	if (BanList_ParseUniqueId(pszTarget, nPlatformUserId))
	{
		pClient = SV_FindClientByPlatformUserId(nPlatformUserId);
		return true;
	}

	Msg(eDLL_T::NONE, "Error: Invalid UserID or UniqueID format '%s'. Must be a positive integer.\n", pszTarget);
	return false;
}

//-----------------------------------------------------------------------------
// Purpose: mute <name>
//-----------------------------------------------------------------------------
static void SV_Mute_f(const CCommand& args)
{
	// The whole argument string is the name, as for kick.
	char szName[MUTE_NAME_ARG_MAX];
	SV_CopyTrimmed(args.ArgC() >= 2 ? args.ArgS() : "", szName, sizeof(szName));

	if (!szName[0])
	{
		Msg(eDLL_T::NONE, "Usage: mute <name>\n");
		return;
	}

	IClient* const pClient = SV_FindClientByNameArgument("mute", szName, "muteid 0");
	if (!pClient)
		return;

	const uint64 nPlatformUserId = Mute_GetPlatformUserId(pClient);

	if (!nPlatformUserId)
	{
		Msg(eDLL_T::NONE, "Error: \"%s\" has no UniqueID and cannot be muted.\n", pClient->GetClientName());
		return;
	}

	Mute_Add(pClient, nPlatformUserId, 0.0f);
}

//-----------------------------------------------------------------------------
// Purpose: muteid <minutes> <userid | uniqueid>
//-----------------------------------------------------------------------------
static void SV_MuteID_f(const CCommand& args)
{
	float flMinutes = 0.0f;

	if (args.ArgC() != MUTEID_ARGS || !BanList_ParseMinutes(args.Arg(1), flMinutes))
	{
		Msg(eDLL_T::NONE, "Usage: muteid <minutes> <userid | uniqueid>\n");
		return;
	}

	IClient* pClient = nullptr;
	uint64 nPlatformUserId = 0;

	if (SV_ResolveMuteTarget(args.Arg(2), pClient, nPlatformUserId))
		Mute_Add(pClient, nPlatformUserId, flMinutes);
}

//-----------------------------------------------------------------------------
// Purpose: unmuteid <slot | uniqueid>
//-----------------------------------------------------------------------------
static void SV_UnmuteID_f(const CCommand& args)
{
	if (args.ArgC() != UNMUTEID_ARGS)
	{
		Msg(eDLL_T::NONE, "Usage: unmuteid <slot | uniqueid>\n");
		return;
	}

	const char* const pszTarget = args.Arg(1);
	const int nCount = static_cast<int>(s_Mutes.size());
	int nIndex = -1;
	int nSlot = 0;

	if (BanList_IsDigits(pszTarget) && strlen(pszTarget) <= BAN_SHORT_NUMBER_MAX_DIGITS)
	{
		nSlot = atoi(pszTarget);

		if (nSlot < 1 || nSlot > nCount)
		{
			Msg(eDLL_T::NONE, "Error: Invalid slot number %d. Use 'listmuteid' to see valid slots.\n", nSlot);
			return;
		}

		nIndex = nSlot - 1;
	}
	else
	{
		uint64 nPlatformUserId = 0;

		if (BanList_ParseUniqueId(pszTarget, nPlatformUserId))
			nIndex = Mute_Find(nPlatformUserId);

		if (nIndex == -1)
		{
			Msg(eDLL_T::NONE, "Error: user ID %s not found in the mute list.\n", pszTarget);
			return;
		}
	}

	const unsigned long long nPlatformUserId = s_Mutes[nIndex].m_nPlatformUserId;
	Mute_Remove(nIndex);

	if (nSlot)
		Msg(eDLL_T::NONE, "Removed mute entry in slot %d (ID: %llu).\n", nSlot, nPlatformUserId);
	else
		Msg(eDLL_T::NONE, "Removed mute for %llu.\n", nPlatformUserId);

	Mute_Autosave();
}

//-----------------------------------------------------------------------------
// Purpose: listmuteid
//-----------------------------------------------------------------------------
static void SV_ListMuteID_f(const CCommand& args)
{
	NOTE_UNUSED(args);

	const int nCount = static_cast<int>(s_Mutes.size());

	if (!nCount)
	{
		Msg(eDLL_T::NONE, "Mute list is empty.\n");
		return;
	}

	Msg(eDLL_T::NONE, "Mute List: %d entr%s\n", nCount, nCount == 1 ? "y" : "ies");
	Msg(eDLL_T::NONE, "%s\n", BANLIST_LISTING_RULE);

	for (int i = 0; i < nCount; i++)
	{
		const MuteEntry_t& entry = s_Mutes[i];
		const unsigned long long nPlatformUserId = entry.m_nPlatformUserId;

		char szOnline[CBaseClient::NAME_CAPACITY + 32];
		Mute_FormatOnlinePlayer(entry.m_nPlatformUserId, szOnline, sizeof(szOnline));

		if (entry.m_flMuteTime == 0.0f)
			Msg(eDLL_T::NONE, "%d %llu : permanent%s\n", i + 1, nPlatformUserId, szOnline);
		else
			Msg(eDLL_T::NONE, "%d %llu : %.3f min remaining (%.3f total)%s\n", i + 1, nPlatformUserId,
				BanList_RemainingMinutes(entry.m_flMuteEndTime), entry.m_flMuteTime, szOnline);
	}

	Msg(eDLL_T::NONE, "%s\n", BANLIST_LISTING_RULE);
}

//-----------------------------------------------------------------------------
// Purpose: writemuteid
//-----------------------------------------------------------------------------
static void SV_WriteMuteID_f(const CCommand& args)
{
	NOTE_UNUSED(args);
	Mute_WriteFile(true);
}

//-----------------------------------------------------------------------------
// Purpose: removeallmuteids
//-----------------------------------------------------------------------------
static void SV_RemoveAllMuteIDs_f(const CCommand& args)
{
	NOTE_UNUSED(args);

	const int nCount = static_cast<int>(s_Mutes.size());

	while (!s_Mutes.empty())
		Mute_Remove(static_cast<int>(s_Mutes.size()) - 1);

	Msg(eDLL_T::NONE, "Removed all %d mute entries.\n", nCount);
	Mute_Autosave();
}

static ConCommand mute("mute", SV_Mute_f, "Mute a player by name: no chat, no voice, shown as \"Pilot\". Usage: mute <name>", FCVAR_NONE);
static ConCommand muteid("muteid", SV_MuteID_f, "Mute a player for a number of minutes (0 = permanent). Usage: muteid <minutes> <userid | uniqueid>", FCVAR_NONE);
static ConCommand unmuteid("unmuteid", SV_UnmuteID_f, "Remove a mute. Usage: unmuteid <slot | uniqueid>", FCVAR_NONE);
static ConCommand listmuteid("listmuteid", SV_ListMuteID_f, "Lists muted players.", FCVAR_NONE);
static ConCommand writemuteid("writemuteid", SV_WriteMuteID_f, "Writes a list of permanently-muted user IDs to muted_user.cfg.", FCVAR_NONE);
static ConCommand removeallmuteids("removeallmuteids", SV_RemoveAllMuteIDs_f, "Remove all user IDs from the mute list.", FCVAR_NONE);

///////////////////////////////////////////////////////////////////////////////

ON_DLL_LOAD("engine.dll", VSV_MutesBindings, [](CModule&)
{
	Module_CheckedRVA(g_EngineDll, 0x13C9D0, "48 85 D2 74 31 53 48 83 EC 20 49 8B D8 48 85 DB 74 1F 48 8B 89 10 04 00 00 41 B0 01").GetPtr(v_CBaseClient__SetUserCVar);
	Module_CheckedRVA(g_EngineDll, 0x143050, "40 53 48 83 EC 20 48 8B D9 48 8D 15 ?? ?? ?? ?? 48 8B 89 10 04 00 00 45 33 C0").GetPtr(v_CGameClient__UpdateUserSettings);

	LogFunAdr("CBaseClient::SetUserCVar", v_CBaseClient__SetUserCVar);
	LogFunAdr("CGameClient::UpdateUserSettings", v_CGameClient__UpdateUserSettings);
});

ON_DLL_LOAD_RELIESON("engine.dll", VSV_MutesPatches, VNetworkSystemPatches, [](CModule&)
{
	Host_AddFrameCallback(&SV_Mutes_Frame);
});
