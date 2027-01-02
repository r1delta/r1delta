//=============================================================================//
//
// Purpose: Playlist vars the engine reads, and the playlist_setVar
//          administration command with tab completion and live apply.
//
// Engine RE (engine.dll):
//   0x1A2900  Playlist_GetMaxPlayers: active playlist -> vars -> max_players
//   0x1A1160  SetPlaylistVarOverride (vtable +0x260 wrapper at 0x15EEA0)
//   0x15EEB0  ClearPlaylistVarOverrides (vtable +0x268)
//   0x1A1050  FindOverride(name) over the override array, case-insensitive
//   0x1A1240  WriteOverridesToBuffer (SVC_PlaylistOverrides payload writer)
//   0x1A16F0  Broadcast pending overrides: clears the changed flag and sends
//             SVC_PlaylistOverrides to all clients when server state >= active
//   0x1A1350  Client apply of SVC_PlaylistOverrides (playlists_parse.cpp)
//   0x15EDC0  GetCurrentPlaylistVar: override table first, then active vars
//   0x6B9E0   CEngineClient::GetCurrentPlaylistVar: same override-first lookup
// Global state:
//   0x2CC48F0 active playlist KeyValues* (g_ppCurrentPlaylist)
//   0x2CC4A00 active playlist name (char[256])
//   0x22EFDD8 override count (uint64), entries at 0x22EFDE0, stride 0xC0:
//             char name[128] at +0x00, char value[64] at +0x80
//   0x22EFDC7 override-changed flag consumed by 0x1A16F0
//   0x2659558 server state (CBaseServer::m_State; >= 2 is ss_active)
//   0x2714F0 KeyValues::FindKey, 0x271AD0 KeyValues::GetString
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/playlists.h"
#include "engine/playlists_command_logic.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "tier1/cvar.h"
#include "vstdlib/ikeyvaluessystem.h"
#include "security/message_policy.h"
#include "vscript/vscript.h"

#include <algorithm>
#include <string>
#include <vector>

static int(*v_Playlist_GetMaxPlayers)();

struct PlaylistOverrideRecord_t
{
	char m_szName[SEC_PLAYLIST_OVERRIDE_NAME_LIMIT];
	char m_szValue[SEC_PLAYLIST_OVERRIDE_VALUE_LIMIT];
};
static_assert(sizeof(PlaylistOverrideRecord_t) == 0xC0, "SVC_PlaylistOverrides record layout");
static_assert(PlaylistCmd::MAX_OVERRIDES == SEC_PLAYLIST_OVERRIDE_MAX_COUNT, "override count limit");
static_assert(PlaylistCmd::NAME_LIMIT == SEC_PLAYLIST_OVERRIDE_NAME_LIMIT, "override name limit");
static_assert(PlaylistCmd::VALUE_LIMIT == SEC_PLAYLIST_OVERRIDE_VALUE_LIMIT, "override value limit");

static void(*v_Playlist_SetOverride)(void*, const char*, const char*);
static void(*v_Playlist_BroadcastOverrides)();
static void*(*v_KeyValues_FindKey)(void*, const char*, bool);
static const char*(*v_KeyValues_GetString)(void*, const char*, const char*);
static IKeyValuesSystem*(*s_pfnKeyValuesSystem)();

static uint64* s_pPlaylistOverrideCount;
static PlaylistOverrideRecord_t* s_pPlaylistOverrides;
static uint8* s_pPlaylistOverridesDirty;
static int* s_pServerState;

int Playlist_GetMaxPlayers()
{
	return v_Playlist_GetMaxPlayers();
}

//-----------------------------------------------------------------------------
// Purpose: active playlist root (KeyValues*) and its "vars" subtable
//-----------------------------------------------------------------------------
static void* Playlist_GetActiveRoot()
{
	return g_ppCurrentPlaylist ? *g_ppCurrentPlaylist : nullptr;
}

static void* Playlist_GetActiveVars()
{
	void* const pRoot = Playlist_GetActiveRoot();

	if (!pRoot || !v_KeyValues_FindKey)
		return nullptr;

	return v_KeyValues_FindKey(pRoot, "vars", false);
}

// TFO's KeyValues stores the key symbol split: low 8 bits at +0x03 and the
// rest at +0x2A (KeyValues constructor engine.dll+0x26FD30; GetName uses the
// same reconstruction at engine.dll+0x15ECE0 / 0x15EF00).
static const char* Playlist_KVKeyName(const void* const pNode)
{
	if (!pNode || !s_pfnKeyValuesSystem)
		return nullptr;

	IKeyValuesSystem* const pSystem = s_pfnKeyValuesSystem();

	if (!pSystem)
		return nullptr;

	const uint8* const pBytes = static_cast<const uint8*>(pNode);
	const uint16 nHigh = *reinterpret_cast<const uint16*>(pBytes + 0x2A);
	const uint8 nLow = pBytes[3];
	const int nSymbol = (static_cast<int>(nHigh) << 8) | nLow;

	return pSystem->GetStringForSymbol(nSymbol);
}

static const char* Playlist_KVValue(const void* const pNode)
{
	if (!pNode || !v_KeyValues_GetString)
		return "";

	return v_KeyValues_GetString(const_cast<void*>(pNode), nullptr, "");
}

static PlaylistOverrideRecord_t* Playlist_FindOverride(const char* const pszName)
{
	if (!pszName || !s_pPlaylistOverrideCount || !s_pPlaylistOverrides)
		return nullptr;

	uint64 nCount = *s_pPlaylistOverrideCount;

	if (nCount > SEC_PLAYLIST_OVERRIDE_MAX_COUNT)
		nCount = SEC_PLAYLIST_OVERRIDE_MAX_COUNT;

	for (uint64 i = 0; i < nCount; i++)
	{
		PlaylistOverrideRecord_t& record = s_pPlaylistOverrides[i];

		if (PlaylistCmd::EqualsNoCase(record.m_szName, pszName))
			return &record;
	}

	return nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: true when the active playlist's "vars" table has the key
//-----------------------------------------------------------------------------
static bool Playlist_ActiveVarsContain(const char* const pszName)
{
	void* const pVars = Playlist_GetActiveVars();

	if (!pVars || !pszName)
		return false;

	for (void* pKey = *reinterpret_cast<void**>(static_cast<uint8*>(pVars) + 0x38);
		pKey;
		pKey = *reinterpret_cast<void**>(static_cast<uint8*>(pKey) + 0x30))
	{
		const char* const pszKey = Playlist_KVKeyName(pKey);

		if (pszKey && PlaylistCmd::EqualsNoCase(pszKey, pszName))
			return true;
	}

	return false;
}

static bool Playlist_IsKnownVar(const char* const pszName)
{
	return Playlist_FindOverride(pszName) != nullptr || Playlist_ActiveVarsContain(pszName);
}

//-----------------------------------------------------------------------------
// Purpose: effective playlist variable names: active playlist "vars" keys,
//          then override-only names, sorted deterministically
//-----------------------------------------------------------------------------
static void Playlist_AddKeyUnique(std::vector<std::string>& keys, const char* const pszKey)
{
	if (!pszKey || !*pszKey)
		return;

	for (const std::string& existing : keys)
	{
		if (PlaylistCmd::EqualsNoCase(existing.c_str(), pszKey))
			return;
	}

	keys.emplace_back(pszKey);
}

static void Playlist_CollectEffectiveKeys(std::vector<std::string>& keys)
{
	keys.clear();

	void* const pVars = Playlist_GetActiveVars();

	if (pVars)
	{
		for (void* pKey = *reinterpret_cast<void**>(static_cast<uint8*>(pVars) + 0x38);
			pKey;
			pKey = *reinterpret_cast<void**>(static_cast<uint8*>(pKey) + 0x30))
		{
			// Section nodes have type 0; playlist vars are strings.
			if (static_cast<const uint8*>(pKey)[0x28] == 0)
				continue;

			Playlist_AddKeyUnique(keys, Playlist_KVKeyName(pKey));
		}
	}

	if (s_pPlaylistOverrideCount && s_pPlaylistOverrides)
	{
		uint64 nCount = *s_pPlaylistOverrideCount;

		if (nCount > SEC_PLAYLIST_OVERRIDE_MAX_COUNT)
			nCount = SEC_PLAYLIST_OVERRIDE_MAX_COUNT;

		for (uint64 i = 0; i < nCount; i++)
			Playlist_AddKeyUnique(keys, s_pPlaylistOverrides[i].m_szName);
	}

	std::sort(keys.begin(), keys.end(), [](const std::string& a, const std::string& b)
		{
			return PlaylistCmd::KeyLess(a.c_str(), b.c_str());
		});
}

//-----------------------------------------------------------------------------
// Purpose: refreshes the CORE script level caches that read a playlist var
//          once at map spawn, so an applied override is visible live.
//          Guards every global so the script is a no-op before map scripts
//          (or in a VM without level) load.
//-----------------------------------------------------------------------------
static void Playlist_RefreshScriptCaches(const SQCONTEXT context)
{
	if (!Script_GetScriptHandle(context))
		return;

	static const char* const s_pszRefreshServer =
		"if ( \"level\" in getroottable() && level != null )\n"
		"{\n"
		"    if ( \"GetCurrentPlaylistVarInt\" in getroottable() )\n"
		"    {\n"
		"        if ( \"newTitanCombat\" in level )\n"
		"            level.newTitanCombat = GetCurrentPlaylistVarInt( \"titan_new_health\", 0 )\n"
		"        if ( \"titanFlagInteraction\" in level )\n"
		"            level.titanFlagInteraction = GetCurrentPlaylistVarInt( \"ctf_titan_flag_interation\", 0 ) ? true : false\n"
		"        if ( \"altTitanBuildTimer\" in level )\n"
		"            level.altTitanBuildTimer = GetCurrentPlaylistVarInt( \"alt_titan_build_timer\", 0 ) ? true : false\n"
		"        if ( \"minTeamSize\" in level && \"IsMultiplayer\" in getroottable() && IsMultiplayer() &&\n"
		"             \"GAMETYPE\" in getroottable() && \"COOPERATIVE\" in getconsttable() && \"GetCurrentPlaylistName\" in getroottable() )\n"
		"        {\n"
		"            local nMinPlayers = GetCurrentPlaylistVarInt( \"min_players\", 2 )\n"
		"            if ( GAMETYPE == COOPERATIVE && GetCurrentPlaylistName() == COOPERATIVE )\n"
		"                level.minTeamSize = nMinPlayers\n"
		"            else\n"
		"                level.minTeamSize = nMinPlayers / 2\n"
		"        }\n"
		"    }\n"
		"    if ( \"GetCurrentPlaylistVarFloat\" in getroottable() )\n"
		"    {\n"
		"        if ( \"damagePushScale\" in level )\n"
		"            level.damagePushScale = GetCurrentPlaylistVarFloat( \"damage_push\", 0.0 )\n"
		"        if ( \"vortexPushScale\" in level )\n"
		"            level.vortexPushScale = GetCurrentPlaylistVarFloat( \"vortex_push\", 0.0 )\n"
		"    }\n"
		"    if ( \"nv\" in level && level.nv != null && \"GetGameState\" in getroottable() && \"eGameState\" in getconsttable() &&\n"
		"         GetGameState() == eGameState.Playing )\n"
		"    {\n"
		"        try\n"
		"        {\n"
		"            if ( \"IsRoundBased\" in getroottable() && IsRoundBased() && \"GetRoundTimeLimit_ForGameMode\" in getroottable() )\n"
		"            {\n"
		"                local flLimit = (GetRoundTimeLimit_ForGameMode() * 60.0).tointeger()\n"
		"                if ( flLimit > 0 && level.nv.roundStartTime != null )\n"
		"                    level.nv.roundEndTime = level.nv.roundStartTime + flLimit\n"
		"            }\n"
		"            else if ( \"GetTimeLimit_ForGameMode\" in getroottable() && \"GameTime\" in getroottable() )\n"
		"            {\n"
		"                local flLimit = (GetTimeLimit_ForGameMode() * 60.0).tointeger()\n"
		"                if ( flLimit > 0 )\n"
		"                {\n"
		"                    local flStart = Time() - GameTime.TimeSpentInCurrentState()\n"
		"                    level.nv.gameEndTime = flStart + flLimit\n"
		"                }\n"
		"            }\n"
		"        }\n"
		"        catch ( _e ) {}\n"
		"    }\n"
		"}\n";

	static const char* const s_pszRefreshClient =
		"if ( \"level\" in getroottable() && level != null )\n"
		"{\n"
		"    if ( \"GetCurrentPlaylistVarInt\" in getroottable() )\n"
		"    {\n"
		"        if ( \"newTitanCombat\" in level )\n"
		"            level.newTitanCombat = GetCurrentPlaylistVarInt( \"titan_new_health\", 0 )\n"
		"        if ( \"titanFlagInteraction\" in level )\n"
		"            level.titanFlagInteraction = GetCurrentPlaylistVarInt( \"ctf_titan_flag_interation\", 0 ) ? true : false\n"
		"        if ( \"altTitanBuildTimer\" in level )\n"
		"            level.altTitanBuildTimer = GetCurrentPlaylistVarInt( \"alt_titan_build_timer\", 0 ) ? true : false\n"
		"    }\n"
		"    if ( \"GetCurrentPlaylistVarFloat\" in getroottable() )\n"
		"    {\n"
		"        if ( \"damagePushScale\" in level )\n"
		"            level.damagePushScale = GetCurrentPlaylistVarFloat( \"damage_push\", 0.0 )\n"
		"        if ( \"vortexPushScale\" in level )\n"
		"            level.vortexPushScale = GetCurrentPlaylistVarFloat( \"vortex_push\", 0.0 )\n"
		"    }\n"
		"    if ( \"UpdateScoreInfo\" in getroottable() )\n"
		"    {\n"
		"        try { UpdateScoreInfo() } catch ( _e ) {}\n"
		"    }\n"
		"}\n";

	Script_Execute(context == SQCONTEXT::SERVER ? s_pszRefreshServer : s_pszRefreshClient, context);
}

void Playlist_OnOverridesApplied()
{
	Playlist_RefreshScriptCaches(SQCONTEXT::CLIENT);
}

//-----------------------------------------------------------------------------
// Purpose: parses playlist_setVar arguments. Names may contain spaces
//          (e.g. "max players"): quoted names arrive as one token, or an
//          unquoted existing key spanning tokens is recognized before a
//          trailing value token.
//-----------------------------------------------------------------------------
static void Playlist_JoinArgs(const CCommand& args, const int nFirst, std::string& svOut)
{
	svOut.clear();

	for (int i = nFirst; i < args.ArgC(); i++)
	{
		if (i > nFirst)
			svOut += ' ';

		svOut += args.Arg(i);
	}
}

static bool Playlist_ParseCommandArgs(const CCommand& args, std::string& svName, std::string& svValue)
{
	if (args.ArgC() < 3)
		return false;

	if (args.ArgC() == 3)
	{
		svName = args.Arg(1);
		svValue = args.Arg(2);
		return true;
	}

	// If the first argument was explicitly quoted, treat it as the complete key
	// and join the remaining tokens into the value.
	const char* pszRaw = args.ArgS();
	while (pszRaw && PlaylistCmd::IsSpace(*pszRaw))
		++pszRaw;
	if (pszRaw && *pszRaw == '"')
	{
		svName = args.Arg(1);
		Playlist_JoinArgs(args, 2, svValue);
		return true;
	}

	// Otherwise try the longest prefix of tokens that names a known or
	// map-init-only playlist variable, so both multi-word keys and multi-word
	// values work cleanly.
	for (int nSplit = args.ArgC() - 1; nSplit >= 2; --nSplit)
	{
		std::string svCandidate;
		for (int i = 1; i < nSplit; ++i)
		{
			if (i > 1)
				svCandidate += ' ';
			svCandidate += args.Arg(i);
		}
		if (Playlist_IsKnownVar(svCandidate.c_str()) || PlaylistCmd::MapInitOnlyReason(svCandidate.c_str()))
		{
			svName = std::move(svCandidate);
			Playlist_JoinArgs(args, nSplit, svValue);
			return true;
		}
	}

	svName = args.Arg(1);
	Playlist_JoinArgs(args, 2, svValue);
	return true;
}

static bool Playlist_CanMutateOnThisHost(const char* const pszCmd)
{
	if (IsDedicated())
		return true;

	// Allow listen-server hosts (server state >= ss_loading) and local menu/setup
	// before connecting, but block clients that are connected to a remote server
	// from desyncing their own local playlist state.
	if (s_pServerState && *s_pServerState >= 1)
		return true;

	Msg(eDLL_T::ENGINE, "%s: can only be run on the server (or via rcon) while hosting a match\n", pszCmd);
	return false;
}

//-----------------------------------------------------------------------------
// Purpose: console command handler
//-----------------------------------------------------------------------------
static void PlaylistSetVar_f(const CCommand& args)
{
	if (!Playlist_CanMutateOnThisHost(PlaylistCmd::COMMAND_NAME))
		return;

	if (args.ArgC() < 3)
	{
		Msg(eDLL_T::ENGINE, "Usage: %s <name> <value>\n", PlaylistCmd::COMMAND_NAME);
		return;
	}

	if (!Playlist_GetActiveRoot())
	{
		Msg(eDLL_T::ENGINE, "%s: no active playlist is loaded\n", PlaylistCmd::COMMAND_NAME);
		return;
	}

	if (!v_Playlist_SetOverride)
	{
		Msg(eDLL_T::ENGINE, "%s: playlist override support is unavailable\n", PlaylistCmd::COMMAND_NAME);
		return;
	}

	std::string svName;
	std::string svValue;

	if (!Playlist_ParseCommandArgs(args, svName, svValue))
	{
		Msg(eDLL_T::ENGINE, "Usage: %s <name> <value>\n", PlaylistCmd::COMMAND_NAME);
		return;
	}

	const char* pszError = nullptr;

	if (!PlaylistCmd::ValidateName(svName.c_str(), &pszError))
	{
		Msg(eDLL_T::ENGINE, "%s: invalid variable name: %s\n", PlaylistCmd::COMMAND_NAME, pszError);
		return;
	}

	if (!PlaylistCmd::ValidateValue(svValue.c_str(), &pszError))
	{
		Msg(eDLL_T::ENGINE, "%s: invalid value: %s\n", PlaylistCmd::COMMAND_NAME, pszError);
		return;
	}

	if (const char* const pszReason = PlaylistCmd::MapInitOnlyReason(svName.c_str()))
	{
		Msg(eDLL_T::ENGINE, "%s: '%s' cannot be changed live: %s; change it in the playlist and reload the map\n",
			PlaylistCmd::COMMAND_NAME, svName.c_str(), pszReason);
		return;
	}

	const PlaylistOverrideRecord_t* const pExisting = Playlist_FindOverride(svName.c_str());

	if (!pExisting && s_pPlaylistOverrideCount && *s_pPlaylistOverrideCount >= SEC_PLAYLIST_OVERRIDE_MAX_COUNT)
	{
		Msg(eDLL_T::ENGINE, "%s: already at the limit of %u playlist overrides; update an existing variable instead\n",
			PlaylistCmd::COMMAND_NAME, static_cast<unsigned>(SEC_PLAYLIST_OVERRIDE_MAX_COUNT));
		return;
	}

	v_Playlist_SetOverride(nullptr, svName.c_str(), svValue.c_str());

	// Broadcast SVC_PlaylistOverrides now so remote clients see the change
	// without waiting for the next server frame. Before ss_active the changed
	// flag stays set for the engine's own signon/frame sender.
	if (v_Playlist_BroadcastOverrides && s_pServerState && *s_pServerState >= 2)
		v_Playlist_BroadcastOverrides();

	Playlist_RefreshScriptCaches(SQCONTEXT::SERVER);
	Playlist_RefreshScriptCaches(SQCONTEXT::CLIENT);

	Msg(eDLL_T::ENGINE, "%s: %s = \"%s\"%s\n", PlaylistCmd::COMMAND_NAME, svName.c_str(), svValue.c_str(),
		pExisting ? " (updated override)" : " (override applied live)");
}

static void PlaylistResetVar_f(const CCommand& args)
{
	if (!Playlist_CanMutateOnThisHost("playlist_resetVar"))
		return;

	if (args.ArgC() < 2)
	{
		Msg(eDLL_T::ENGINE, "Usage: playlist_resetVar <name>\n");
		return;
	}

	if (!s_pPlaylistOverrideCount || !s_pPlaylistOverrides || !s_pPlaylistOverridesDirty)
	{
		Msg(eDLL_T::ENGINE, "playlist_resetVar: playlist override support is unavailable\n");
		return;
	}

	std::string svName;
	Playlist_JoinArgs(args, 1, svName);

	uint64 nCount = *s_pPlaylistOverrideCount;
	if (nCount > SEC_PLAYLIST_OVERRIDE_MAX_COUNT)
		nCount = SEC_PLAYLIST_OVERRIDE_MAX_COUNT;

	uint64 nFound = nCount;
	for (uint64 i = 0; i < nCount; ++i)
	{
		if (PlaylistCmd::EqualsNoCase(s_pPlaylistOverrides[i].m_szName, svName.c_str()))
		{
			nFound = i;
			break;
		}
	}

	if (nFound >= nCount)
	{
		Msg(eDLL_T::ENGINE, "playlist_resetVar: '%s' has no active override\n", svName.c_str());
		return;
	}

	for (uint64 i = nFound; i + 1 < nCount; ++i)
		s_pPlaylistOverrides[i] = s_pPlaylistOverrides[i + 1];

	*s_pPlaylistOverrideCount = nCount - 1;
	*s_pPlaylistOverridesDirty = 1;

	if (v_Playlist_BroadcastOverrides && s_pServerState && *s_pServerState >= 2)
		v_Playlist_BroadcastOverrides();

	Playlist_RefreshScriptCaches(SQCONTEXT::SERVER);
	Playlist_RefreshScriptCaches(SQCONTEXT::CLIENT);

	Msg(eDLL_T::ENGINE, "playlist_resetVar: removed override for '%s'\n", svName.c_str());
}

static void PlaylistClearVars_f(const CCommand& /*args*/)
{
	if (!Playlist_CanMutateOnThisHost("playlist_clearVars"))
		return;

	if (!s_pPlaylistOverrideCount || !s_pPlaylistOverridesDirty)
	{
		Msg(eDLL_T::ENGINE, "playlist_clearVars: playlist override support is unavailable\n");
		return;
	}

	const uint64 nPrev = *s_pPlaylistOverrideCount;
	if (nPrev == 0)
	{
		Msg(eDLL_T::ENGINE, "playlist_clearVars: no active overrides\n");
		return;
	}

	*s_pPlaylistOverrideCount = 0;
	*s_pPlaylistOverridesDirty = 1;

	if (v_Playlist_BroadcastOverrides && s_pServerState && *s_pServerState >= 2)
		v_Playlist_BroadcastOverrides();

	Playlist_RefreshScriptCaches(SQCONTEXT::SERVER);
	Playlist_RefreshScriptCaches(SQCONTEXT::CLIENT);

	Msg(eDLL_T::ENGINE, "playlist_clearVars: cleared %llu playlist override(s)\n", static_cast<unsigned long long>(nPrev));
}

//-----------------------------------------------------------------------------
// Purpose: tab completion for playlist variable names
//-----------------------------------------------------------------------------
static int PlaylistVarCompletion(const char* const partial,
	char commands[COMMAND_COMPLETION_MAXITEMS][COMMAND_COMPLETION_ITEM_LENGTH])
{
	if (!commands)
		return 0;

	const char* pszArgs = partial ? partial : "";

	while (PlaylistCmd::IsSpace(*pszArgs))
		++pszArgs;

	const size_t nCommandLength = std::strlen(PlaylistCmd::COMMAND_NAME);

	if (PlaylistCmd::StartsWithNoCase(pszArgs, PlaylistCmd::COMMAND_NAME)
		&& (pszArgs[nCommandLength] == '\0' || PlaylistCmd::IsSpace(pszArgs[nCommandLength])))
	{
		pszArgs += nCommandLength;

		while (PlaylistCmd::IsSpace(*pszArgs))
			++pszArgs;
	}

	bool bQuoted = false;

	if (*pszArgs == '"')
	{
		bQuoted = true;
		++pszArgs;
	}

	for (const char* p = pszArgs; *p; ++p)
	{
		if (*p == '"')
			return 0; // Closed quote: the name is complete, nothing to suggest for the value.

		if (!bQuoted && PlaylistCmd::IsSpace(*p))
			return 0; // Second argument already started.
	}

	std::vector<std::string> keys;
	Playlist_CollectEffectiveKeys(keys);

	int nCount = 0;

	for (const std::string& key : keys)
	{
		if (PlaylistCmd::MapInitOnlyReason(key.c_str()) != nullptr)
			continue;

		if (!PlaylistCmd::MatchesPrefix(key.c_str(), pszArgs))
			continue;

		char szItem[COMMAND_COMPLETION_ITEM_LENGTH];

		if (!PlaylistCmd::FormatCompletion(key.c_str(), szItem, sizeof(szItem)))
			continue;

		strncpy(commands[nCount], szItem, COMMAND_COMPLETION_ITEM_LENGTH - 1);
		commands[nCount][COMMAND_COMPLETION_ITEM_LENGTH - 1] = '\0';
		++nCount;

		if (nCount >= COMMAND_COMPLETION_MAXITEMS)
			break;
	}

	return nCount;
}

static ConCommand playlist_setVar("playlist_setVar", PlaylistSetVar_f,
	"Set a playlist variable override on the running match: playlist_setVar <name> <value>",
	FCVAR_NONE, PlaylistVarCompletion);
static ConCommand playlist_resetVar("playlist_resetVar", PlaylistResetVar_f,
	"Remove a live playlist variable override: playlist_resetVar <name>",
	FCVAR_NONE);
static ConCommand playlist_clearVars("playlist_clearVars", PlaylistClearVars_f,
	"Clear all live playlist variable overrides",
	FCVAR_NONE);


ON_DLL_LOAD("engine.dll", VPlaylistsBindings, [](CModule&)
{
	// "max_players\0"
	g_pszPlaylistMaxPlayersKey = Module_CheckedRVA(g_EngineDll, 0x569860, "6D 61 78 5F 70 6C 61 79 65 72 73 00");
	Module_CheckedRVA(g_EngineDll, 0x1A2900, "48 83 EC 28 48 8B 0D ?? ?? ?? ?? 48 85 C9 74 4D 45 33 C0").GetPtr(v_Playlist_GetMaxPlayers);
	Module_CheckedRVA(g_EngineDll, 0x15EEA0, "48 8B CA 49 8B D0 E9").GetPtr(v_Playlist_SetOverride);
	Module_CheckedRVA(g_EngineDll, 0x1A16F0, "40 55 48 8D AC 24 10 F8 FF FF 48 81 EC F0 08 00 00 48 C7 44 24 50").GetPtr(v_Playlist_BroadcastOverrides);
	Module_CheckedRVA(g_EngineDll, 0x2714F0, "44 88 44 24 18 55 56 57 48 81 EC 30 01 00 00 48 C7 44 24 20 FE FF FF FF").GetPtr(v_KeyValues_FindKey);
	Module_CheckedRVA(g_EngineDll, 0x271AD0, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 81 EC 60 02 00 00 49 8B D8 48 8B FA 45 33 C0").GetPtr(v_KeyValues_GetString);

	s_pfnKeyValuesSystem = g_VstdlibDll.GetExportedSymbol("KeyValuesSystem").RCast<IKeyValuesSystem*(*)()>();
	s_pPlaylistOverrideCount = g_EngineDll.Offset(0x22EFDD8).RCast<uint64*>();
	s_pPlaylistOverrides = g_EngineDll.Offset(0x22EFDE0).RCast<PlaylistOverrideRecord_t*>();
	s_pPlaylistOverridesDirty = g_EngineDll.Offset(0x22EFDC7).RCast<uint8*>();
	s_pServerState = g_EngineDll.Offset(0x2659558).RCast<int*>();

	g_pszCurrentPlaylist = g_EngineDll.Offset(0x2CC4A00).RCast<const char*>();
	g_ppCurrentPlaylist = g_EngineDll.Offset(0x2CC48F0).RCast<void**>();
	LogFunAdr("Playlist_GetMaxPlayers", v_Playlist_GetMaxPlayers);
	LogFunAdr("Playlist_SetOverride", v_Playlist_SetOverride);
	LogFunAdr("Playlist_BroadcastOverrides", v_Playlist_BroadcastOverrides);
	LogVarAdr("g_pszCurrentPlaylist", g_pszCurrentPlaylist);
	LogVarAdr("g_ppCurrentPlaylist", g_ppCurrentPlaylist);
	LogVarAdr("g_PlaylistOverrideCount", s_pPlaylistOverrideCount);
	LogVarAdr("g_PlaylistOverrideRecords", s_pPlaylistOverrides);


	LogConAdr("g_pszPlaylistMaxPlayersKey", g_pszPlaylistMaxPlayersKey);
});

ON_DLL_LOAD_RELIESON("engine.dll", VPlaylistsPatches, VPlaylistsBindings, [](CModule&)
{
	{
		// The engine sizes the server from the current playlist's var
		// "max_players". The game's playlists spell the key "max players", so
		// with the original key every playlist reads as one player and the
		// listen server runs as single player (menus and focus loss pause it,
		// local string tables are mirrored). The engine's only uses of the
		// key are this lookup and the team balance limit, which reads the
		// same var. Both spellings have the same length.
		g_pszPlaylistMaxPlayersKey.PatchString("max players");
	}
});
