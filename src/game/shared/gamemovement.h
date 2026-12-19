//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $Workfile:     $
// $Date:         $
// $NoKeywords: $
//=============================================================================//
#if !defined( GAMEMOVEMENT_H )
#define GAMEMOVEMENT_H
#ifdef _WIN32
#pragma once
#endif

#include "game/shared/igamemovement.h"
#include "tier0/platform.h"
#include "game/shared/entitylist_base.h"
#include "game/shared/util_shared.h"
#include "public/basehandle.h"
#include "public/gametrace.h"
class C_BasePlayer;

enum
{
	SPEED_CROPPED_RESET = 0,
	SPEED_CROPPED_DUCK = 1,
	SPEED_CROPPED_WEAPON = 2,
};


class CGameMovement : public IGameMovement
{
public:
	CGameMovement() = delete;
	CGameMovement(const CGameMovement&) = delete;
	CGameMovement& operator=(const CGameMovement&) = delete;

	virtual void ProcessMovement( CBasePlayer *pPlayer, CMoveData *pMove ) override = 0;
	virtual void StartTrackPredictionErrors( CBasePlayer *pPlayer ) override = 0;
	virtual void FinishTrackPredictionErrors( CBasePlayer *pPlayer ) override = 0;
	virtual void DiffPrint( char const *fmt, ... ) override = 0;
	virtual const Vector& GetPlayerMins( bool ducked ) const override = 0;
	virtual const Vector& GetPlayerMaxs( bool ducked ) const override = 0;
	virtual const Vector& GetPlayerViewOffset( bool ducked ) const override = 0;

	// Distinct names prevent MSVC grouping these with the inherited bool overloads.
	virtual const Vector& GetPlayerMinsCurrent() const = 0; // uses local player
	virtual const Vector& GetPlayerMaxsCurrent() const = 0; // uses local player
	virtual void TracePlayerBBox(const Vector& start, const Vector& end, CGameTrace& trace) = 0;
	virtual void DecayPunchAngles() = 0;


	// Does most of the player movement logic.
	// Returns with origin, angles, and velocity modified in place.
	// were contacted during the move.
	virtual void	PlayerMove(	void );


	virtual void	CheckWaterJump(void );

	virtual void	WaterMove( void );

	virtual void	WaterJump( void );

	// Handles both ground friction and water friction
	virtual void	Friction( void );

	virtual void	AirAccelerate( Vector& wishdir, float wishspeed, float accel );

	virtual void	AirMove( void );
	
	virtual bool	CanAccelerate();
	virtual void	Accelerate( Vector& wishdir, float wishspeed, float accel);

	// Only used by players.  Moves along the ground when player is a MOVETYPE_WALK.
	virtual void	WalkMove( void );

	// Try to keep a walking player on the ground when running down slopes etc
	virtual void	StayOnGround( void );

	// Handle MOVETYPE_WALK.
	virtual void	FullWalkMove();

	// allow overridden versions to respond to jumping
	virtual void	OnJump( float fImpulse ) = 0;

	typedef enum
	{
		GROUND = 0,
		STUCK,
		LADDER
	} IntervalType_t;

	virtual int		GetCheckInterval( int type ) = 0;


	// Decompoosed gravity
	virtual void	StartGravity( void );
	virtual void	FinishGravity( void );

	// Apply normal ( undecomposed ) gravity
	virtual void	AddGravity( void );


	// Returns true if he started a jump (ie: should he play the jump animation)?
	virtual bool	CheckJumpButton( void );	// Overridden by each game.

	// Dead player flying through air., e.g.
	virtual void    FullTossMove( void );
	

	// Handle movement when in MOVETYPE_LADDER mode.
	virtual void	FullLadderMove();

	// The basic solid body movement clip that slides along multiple planes
	virtual int PlayerMoveTrace(Vector& position, Vector& velocity, float duration,
		const Vector* firstDestination, CGameTrace* firstTrace) = 0;
	virtual int TryPlayerMove(const Vector* firstDestination, CGameTrace* firstTrace) = 0;

	virtual bool	LadderMove( void );
	virtual bool	OnLadder( CGameTrace &trace ) = 0;
	virtual float	LadderDistance( void ) const = 0;
	virtual unsigned int LadderMask( void ) const = 0;
	virtual float	ClimbSpeed( void ) const = 0;
	virtual float	LadderLateralMultiplier( void ) const = 0;


	// If pmove.origin is in a solid position,
	// try nudging slightly on all axis to
	// allow for the cut precision of the net coordinates
	virtual int		CheckStuck( void );
	
	virtual void GetWaterCheckPosition(int waterLevel, Vector* position) = 0;
	
	// Determine if player is in water, on ground, etc.
	virtual void CategorizePosition( void );

	virtual void	CheckParameters( void );

	virtual	void	ReduceTimers( void );

	virtual void	CheckFalling( void );


	// Ducking
	virtual void	Duck( void );
	virtual void	HandleDuckingSpeedCrop();
	virtual void	FinishUnDuck( void );
	virtual void	FinishDuck( void );
	virtual bool	CanUnduck();
	virtual void	UpdateDuckJumpEyeOffset( void );
	virtual bool	CanUnDuckJump( CGameTrace &trace );
	virtual void	StartUnDuckJump( void );
	virtual void	FinishUnDuckJump( CGameTrace &trace );
	virtual void	SetDuckedEyeOffset( float duckFraction );
	virtual void	FixPlayerCrouchStuck( bool moveup );

	virtual void	CategorizeGroundSurface( CGameTrace &pm );

	virtual bool	InWater( void );


	// Traces the player bbox as it is swept from start to end
	virtual CBaseHandle		TestPlayerPosition( const Vector& pos, CGameTrace& pm );


	virtual void	SetGroundEntity( CGameTrace *pm );

	virtual void	StepMove( Vector &vecDestination, CGameTrace &trace );

	virtual ITraceFilter* LockTraceFilter(int collisionGroup) = 0;
	virtual void UnlockTraceFilter(ITraceFilter*& filter) = 0;

	virtual bool	GameHasLadders() const;

	static int CheckStuck(CGameMovement* movement);
	static int GetPointContentsCached(CGameMovement* movement, const Vector* point, int slot);
	static void ProcessMovement(CGameMovement* movement, CBasePlayer* player, CMoveData* move);
	static int GetPointContentsCachedClient(CGameMovement* movement, const Vector* point, int slot);
	static void ProcessMovementClient(CGameMovement* movement, C_BasePlayer* player, CMoveData* move);
	static void PlayerMoveAuthority(CGameMovement* movement);
	static void PlayerMoveClient(CGameMovement* movement);
	static void PrepareMoveAuthority(CGameMovement* movement);
	static void PrepareMoveClient(CGameMovement* movement);

	CBasePlayer		*player;
	CMoveData *GetMoveData() { return mv; }
	// Input/Output for this movement
	CMoveData		*mv;
	int m_nWaterLevel;

protected:
	~CGameMovement() override = default;
};
static_assert(offsetof(CGameMovement, player) == 8);
static_assert(offsetof(CGameMovement, mv) == 16);
static_assert(offsetof(CGameMovement, m_nWaterLevel) == 0x18);

struct R2WallrunModule_t
{
	const char* pszModule;
	uintp nSite1Return;
	uintp nSite2Return;
	IEngineTrace** ppEngineTrace;
	const CEntInfo* pEntityList;
	size_t nEntityEntrySize;
	unsigned int(*pfnPhysicsSolidMaskForEntity)(const void* pPlayer);
	bool(*pfnIsPlayer)(const void* pEntity);
	bool(*pfnIsNPC)(const void* pEntity);
};

bool R2Wallrun_IsOptedOut(void);

// The native same-wall gate in WallrunMove compares the candidate wall normal
// with the stored last-wall normal and then checks the player position against
// the previous wallrun start. On a parallel wall in another place that normal
// match alone triggers the cooldown, so keep it only when the candidate trace
// plane actually contains the previous wallrun start point (the same wall).
struct R2WallrunWallHistory_t
{
	ptrdiff_t lastNormalOffset;     // stored wall normal (Vector)
	ptrdiff_t normalCountOffset;    // int count of stored normals
	ptrdiff_t lastStartPosOffset;   // Vector previous wallrun start origin
	const void* pSameWallDot;       // ConVar object; value float at +0x60
};

// Returns the saved stored-normal count (0 when the native gate must stay as
// is) after hiding the stored wall from the native same-wall gate when the
// candidate trace is a different wall.
int R2Wallrun_SuppressSameWallForOtherWall(const R2WallrunWallHistory_t& history, void* pMovement, const void* pTrace);
void R2Wallrun_RestoreWallHistory(const R2WallrunWallHistory_t& history, void* pMovement, int nSavedCount);

const R2WallrunWallHistory_t& R2Wallrun_ClientWallHistory();
const R2WallrunWallHistory_t& R2Wallrun_ServerWallHistory();



#endif // GAMEMOVEMENT_H
