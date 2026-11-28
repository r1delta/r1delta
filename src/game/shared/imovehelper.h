//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//=============================================================================//

#ifndef IMOVEHELPER_H
#define IMOVEHELPER_H

#ifdef _WIN32
#pragma once
#endif


//-----------------------------------------------------------------------------
// Forward declarations
//-----------------------------------------------------------------------------

class CBaseEntity;
class CBasePlayer;
class CBaseHandle;
class IPhysicsSurfaceProps;
class Vector;
struct model_t;
struct cmodel_t;
struct vcollide_t;
class CGameTrace;

//-----------------------------------------------------------------------------
// Purpose: Identifies how submerged in water a player is.
//-----------------------------------------------------------------------------

enum
{
	WL_NotInWater=0,
	WL_Feet,
	WL_Waist,
	WL_Eyes
};


//-----------------------------------------------------------------------------
// An entity identifier that works in both game + client dlls
//-----------------------------------------------------------------------------

typedef CBaseHandle EntityHandle_t;


#define INVALID_ENTITY_HANDLE INVALID_EHANDLE

//-----------------------------------------------------------------------------
// Functions the engine provides to IGameMovement to assist in its movement.
//-----------------------------------------------------------------------------

class IMoveHelper
{
public:
	// Methods associated with a particular entity
	virtual	char const*		GetName( const EntityHandle_t& handle ) const = 0;

	// sets the entity being moved
	virtual void	SetHost( CBasePlayer *host ) = 0;

	// Adds the trace result to touch list, if contact is not already in list.
	virtual void	ResetTouchList( void ) = 0;
	virtual bool	AddToTouched( const CGameTrace& tr, const Vector& impactvelocity ) = 0;
	virtual void	ProcessImpacts( void ) = 0;
	
	// Numbered line printf
	virtual void	Con_NPrintf( int idx, char const* fmt, ... ) = 0;


	// Apply falling damage to m_pHostPlayer based on m_pHostPlayer->m_flFallVelocity.
	virtual void	PlayerFallingDamage( void ) = 0;

	// Apply falling damage to m_pHostPlayer based on m_pHostPlayer->m_flFallVelocity.
	virtual void	PlayerSetAnimation( int playerAnim ) = 0;

	virtual IPhysicsSurfaceProps *GetSurfaceProps( void ) = 0;

	virtual bool IsWorldEntity( const CBaseHandle &handle ) = 0;


protected:
	IMoveHelper() = delete;
	IMoveHelper(const IMoveHelper&) = delete;
	IMoveHelper& operator=(const IMoveHelper&) = delete;

	// Clients shouldn't call delete directly
	virtual			~IMoveHelper() {}

};

// Native server extension; these follow the shared helper slots.
class CMoveHelperServer : public IMoveHelper
{
public:
	virtual void SetImpactVelocity(const Vector& velocity) = 0;
	virtual void PlayerFallingDamageWithInfo(int damageType, const void* damageInfo) = 0;

protected:
	CMoveHelperServer() = delete;
	~CMoveHelperServer() override = default;
};


#endif // IMOVEHELPER_H
