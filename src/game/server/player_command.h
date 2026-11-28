//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//=============================================================================//

#ifndef PLAYER_COMMAND_H
#define PLAYER_COMMAND_H
#pragma once


#include "tier0/platform.h"


class IMoveHelper;
class CMoveData;
class CBasePlayer;
class CBaseEntity;

//-----------------------------------------------------------------------------
// Purpose: Server side player movement
//-----------------------------------------------------------------------------
class CPlayerMove
{
public:
	
	// Construction/destruction
	CPlayerMove() = delete;
	CPlayerMove(const CPlayerMove&) = delete;
	CPlayerMove& operator=(const CPlayerMove&) = delete;

	// Public interfaces:
	// Run a movement command from the player
	int64			RunCommand( CBaseEntity *player, void *ucmd, void *moveHelper );

protected:
	void			FinishCommand( CBasePlayer *player );

	// Helper to determine if the user is standing on ground
	void			CheckMovingGround( CBasePlayer *player, double frametime );

	// Helpers to call pre and post think for player, and to call think if a think function is set
	void			RunPreThink( CBasePlayer *player );
	void			RunThink (CBasePlayer *ent, double frametime );
	void			RunPostThink( CBasePlayer *player );
	~CPlayerMove() = default;
};


//-----------------------------------------------------------------------------
// Singleton accessor
//-----------------------------------------------------------------------------
CPlayerMove *PlayerMove();


#endif // PLAYER_COMMAND_H
