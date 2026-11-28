//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $Workfile:     $
// $Date:         $
// $NoKeywords: $
//=============================================================================//

#if !defined( IGAMEMOVEMENT_H )
#define IGAMEMOVEMENT_H

#ifdef _WIN32
#pragma once
#endif

#include "tier0/platform.h"
#include "mathlib/vector.h"

class Vector;
class CBasePlayer;
class CBaseEntity;

//-----------------------------------------------------------------------------
// Name of the class implementing the game movement.
//-----------------------------------------------------------------------------

#define INTERFACENAME_GAMEMOVEMENT	"GameMovement001"

//-----------------------------------------------------------------------------
// Forward declarations.
//-----------------------------------------------------------------------------

class IMoveHelper;

//-----------------------------------------------------------------------------
// Purpose: Encapsulated input parameters to player movement.
//-----------------------------------------------------------------------------

class CMoveData
{
public:
	CMoveData() = delete;
	CMoveData(const CMoveData&) = delete;
	CMoveData& operator=(const CMoveData&) = delete;
	~CMoveData() = delete;

	bool			m_bFirstRunOfFunctions : 1;
	bool			m_bGameCodeMovedPlayer : 1;

	// TFO expands input debounce into a separate word before the handle.
	int				m_respawnInputDebounce;
	uint32			m_nPlayerHandle;	// edict index on server, client entity handle on client
	byte m_Unknown000C[4];
	QAngle m_vecViewAngles;
	uint32 m_nButtons;
	uint32 m_nOldButtons;
	float m_flForwardMove;
	float m_flSideMove;
	float m_flUpMove;
	byte m_Unknown0030[0x24];
	Vector m_vecViewForward;
	Vector m_vecViewRight;
	Vector m_vecWishDirection;
	float m_flMaxSpeed;
	float m_flClientMaxSpeed;
	Vector m_vecVelocity;
	byte m_Unknown008C[0xC];
	Vector m_outWishVel;
	byte m_Unknown00A4[0x1C];
	Vector m_vecAbsOrigin;
};
static_assert(offsetof(CMoveData, m_respawnInputDebounce) == 4);
static_assert(offsetof(CMoveData, m_nPlayerHandle) == 8);
static_assert(offsetof(CMoveData, m_vecViewAngles) == 0x10);
static_assert(offsetof(CMoveData, m_nButtons) == 0x1C);
static_assert(offsetof(CMoveData, m_nOldButtons) == 0x20);
static_assert(offsetof(CMoveData, m_flForwardMove) == 0x24);
static_assert(offsetof(CMoveData, m_flSideMove) == 0x28);
static_assert(offsetof(CMoveData, m_flUpMove) == 0x2C);
static_assert(offsetof(CMoveData, m_vecViewForward) == 0x54);
static_assert(offsetof(CMoveData, m_vecViewRight) == 0x60);
static_assert(offsetof(CMoveData, m_vecWishDirection) == 0x6C);
static_assert(offsetof(CMoveData, m_flMaxSpeed) == 0x78);
static_assert(offsetof(CMoveData, m_flClientMaxSpeed) == 0x7C);
static_assert(offsetof(CMoveData, m_vecVelocity) == 0x80);
static_assert(offsetof(CMoveData, m_outWishVel) == 0x98);
static_assert(offsetof(CMoveData, m_vecAbsOrigin) == 0xC0);



//-----------------------------------------------------------------------------
// Purpose: The basic player movement interface
//-----------------------------------------------------------------------------

class IGameMovement
{
public:
	virtual			~IGameMovement( void ) {}
	
	// Process the current movement command
	virtual void	ProcessMovement( CBasePlayer *pPlayer, CMoveData *pMove ) = 0;		
	virtual void	Reset() = 0;
	virtual void	StartTrackPredictionErrors( CBasePlayer *pPlayer ) = 0;
	virtual void	FinishTrackPredictionErrors( CBasePlayer *pPlayer ) = 0;
	virtual void	DiffPrint( char const *fmt, ... ) = 0;

	virtual void MoveEntity(CBaseEntity* entity, const Vector& position, float frameTime,
		const Vector& planeNormal, bool processImpacts) = 0;

	// Allows other parts of the engine to find out the normal and ducked player bbox sizes
	virtual const Vector&	GetPlayerMins( bool ducked ) const = 0;
	virtual const Vector&	GetPlayerMaxs( bool ducked ) const = 0;
	virtual const Vector&	GetPlayerViewOffset( bool ducked ) const = 0;

	virtual bool IsMovingPlayerStuck() const = 0;
	virtual CBasePlayer* GetMovingPlayer() const = 0;
	virtual void UnblockPusher(CBasePlayer* player, CBaseEntity* pusher) = 0;
	virtual void SetupMovementBounds(CMoveData* move) = 0;
	virtual void SetupPlayer(CBasePlayer* player, CMoveData* move) = 0;
	virtual void CategorizePosition_External() = 0;

protected:
	IGameMovement() = delete;
	IGameMovement(const IGameMovement&) = delete;
	IGameMovement& operator=(const IGameMovement&) = delete;

};


#endif // IGAMEMOVEMENT_H
