//=============================================================================//
//
// Purpose: Server chat mutes: a list of platform user ids, kept and written
//          like the user ban list, whose players cannot chat or talk and are
//          shown as "Pilot".
//
//=============================================================================//
#ifndef SV_MUTE_H
#define SV_MUTE_H

#include <cstring>

class IClient;
class CBaseClient;

// True when the client is a human player with a mute that has not ended.
bool Mute_IsClientMuted(IClient* pClient);

// True when the player with this entity index (1-based, the client slot plus
// one) is muted.
bool Mute_IsPlayerMuted(int nEntityIndex);

// Stores 'pszName' (already sanitized) with the engine's CBaseClient::SetName,
// the mute name instead while the client is muted. Keep the name before
// native collision numbering so it can be restored when free.
void Mute_SetName(CBaseClient* pClient, const char* pszName);

// Notes a connecting client whose platform_user_id was just read; a muted
// one is renamed on the next frame.
void Mute_OnPlatformUserIdRead(IClient* pClient);

// Reconsider collisions after the disconnect has finished, not from Clear.
void Mute_OnNameReleased();

enum class ENameCollisionAction { Keep, WaitForActivation, Restore };

// Only a difference between the engine's pre- and post-collision names
// identifies a generated prefix. Literal "(1)" names are valid requests.
template <typename ConnectedNameAt>
ENameCollisionAction SV_CheckNameCollision(const char* pszShown, const char* pszRequested,
	bool bActive, int nClients, ConnectedNameAt connectedNameAt)
{
	if (!*pszRequested || strcmp(pszShown, pszRequested) == 0)
		return ENameCollisionAction::Keep;

	for (int i = 0; i < nClients; ++i)
	{
		const char* const pszOwner = connectedNameAt(i);
		if (pszOwner && _stricmp(pszOwner, pszRequested) == 0)
			return ENameCollisionAction::Keep;
	}

	return bActive ? ENameCollisionAction::Restore : ENameCollisionAction::WaitForActivation;
}

#endif // SV_MUTE_H
