//=============================================================================//
//
// Purpose: Playlist vars the engine reads.
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/playlists.h"

static int(*v_Playlist_GetMaxPlayers)();

int Playlist_GetMaxPlayers()
{
	return v_Playlist_GetMaxPlayers();
}


ON_DLL_LOAD("engine.dll", VPlaylistsBindings, [](CModule&)
{
	// "max_players\0"
	g_pszPlaylistMaxPlayersKey = Module_CheckedRVA(g_EngineDll, 0x569860, "6D 61 78 5F 70 6C 61 79 65 72 73 00");
	Module_CheckedRVA(g_EngineDll, 0x1A2900, "48 83 EC 28 48 8B 0D ?? ?? ?? ?? 48 85 C9 74 4D 45 33 C0").GetPtr(v_Playlist_GetMaxPlayers);
	g_pszCurrentPlaylist = g_EngineDll.Offset(0x2CC4A00).RCast<const char*>();
	g_ppCurrentPlaylist = g_EngineDll.Offset(0x2CC48F0).RCast<void**>();
	LogFunAdr("Playlist_GetMaxPlayers", v_Playlist_GetMaxPlayers);
	LogVarAdr("g_pszCurrentPlaylist", g_pszCurrentPlaylist);
	LogVarAdr("g_ppCurrentPlaylist", g_ppCurrentPlaylist);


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

