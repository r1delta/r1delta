#ifndef PLAYLISTS_H
#define PLAYLISTS_H
#include "tier0/memaddr.h"

/* ==== PLAYLISTS ======================================================================================================================================================= */
// Name of the playlist var the engine sizes the server from.
inline CMemory g_pszPlaylistMaxPlayersKey;
int Playlist_GetMaxPlayers();
inline const char* g_pszCurrentPlaylist;
inline void** g_ppCurrentPlaylist;

// Called after a server SVC_PlaylistOverrides payload has been applied to the
// local override table (client side), so script-level caches can be refreshed.
void Playlist_OnOverridesApplied();


///////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////

#endif // PLAYLISTS_H
