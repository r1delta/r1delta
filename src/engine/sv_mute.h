//=============================================================================//
//
// Purpose: Server chat mutes: a list of platform user ids, kept and written
//          like the user ban list, whose players cannot chat or talk and are
//          shown as "Pilot".
//
//=============================================================================//
#ifndef SV_MUTE_H
#define SV_MUTE_H

class IClient;
class CBaseClient;

// True when the client is a human player with a mute that has not ended.
bool Mute_IsClientMuted(IClient* pClient);

// True when the player with this entity index (1-based, the client slot plus
// one) is muted.
bool Mute_IsPlayerMuted(int nEntityIndex);

// Stores 'pszName' (already sanitized) with the engine's CBaseClient::SetName,
// the mute name instead while the client is muted; the name the engine takes
// for the player is kept for when the mute ends.
void Mute_SetName(CBaseClient* pClient, const char* pszName);

// Notes a connecting client whose platform_user_id was just read; a muted
// one is renamed on the next frame.
void Mute_OnPlatformUserIdRead(IClient* pClient);

#endif // SV_MUTE_H
