//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//=============================================================================//

#ifndef VOICE_GAMEMGR_H
#define VOICE_GAMEMGR_H
#pragma once




class CGameRules;
class CBasePlayer;
class CBaseEntity;
class CCommand;

class IVoiceGameMgrHelper
{
public:
	virtual				~IVoiceGameMgrHelper() {}

	// Called each frame to determine which players are allowed to hear each other.	This overrides
	// whatever squelch settings players have.
	virtual bool		CanPlayerHearPlayer(CBasePlayer *pListener, CBasePlayer *pTalker, bool &bProximity ) = 0;
};


// CVoiceGameMgr manages which clients can hear which other clients.
class CVoiceGameMgr
{
public:
	CVoiceGameMgr() = delete;
	CVoiceGameMgr(const CVoiceGameMgr&) = delete;
	CVoiceGameMgr& operator=(const CVoiceGameMgr&) = delete;
	~CVoiceGameMgr() = delete;

	// Updates which players can hear which other players.
	// If gameplay mode is DM, then only players within the PVS can hear each other.
	// If gameplay mode is teamplay, then only players on the same team can hear each other.
	// Player masks are always applied.
	void				Update();


	// Called on ClientCommand. Checks for the squelch and unsquelch commands.
	// Returns true if it handled the command.
	bool				ClientCommand(CBaseEntity *pPlayer, const CCommand *args );

};

class CVoiceGameMgrHelper
{
public:
	CVoiceGameMgrHelper() = delete;
	static bool CanPlayerHearPlayer(CBaseEntity* pListener, CBaseEntity* pTalker);
};

inline CVoiceGameMgr* g_pVoiceGameMgr;

struct edict_t;
void Voice_ResetClientState(edict_t* pEntity);
void VoiceGameMgr_OnListenMaskCleared(int nSlot);





#endif // VOICE_GAMEMGR_H
