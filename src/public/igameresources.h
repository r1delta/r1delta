//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: IGameResources interface
//
// $NoKeywords: $
//=============================================================================//

#ifndef IGAMERESOURCES_H
#define IGAMERESOURCES_H

#include "tier0/platform.h"
class Color;
class Vector;


abstract_class IGameResources
{
protected:
	virtual ~IGameResources();
public:

	// Team data access 
	virtual const char		*GetTeamName( int index ) = 0;
	virtual int				GetTeamScore( int index ) = 0;
	virtual const Color&	GetTeamColor( int index ) = 0;

	// Player data access
	virtual bool	IsConnected( int index ) = 0;
	virtual bool	IsAlive( int index ) = 0;
	virtual bool	IsFakePlayer( int index ) = 0;
	virtual bool	IsLocalPlayer( int index ) = 0;

	virtual const char *GetPlayerName( int index ) = 0;
	virtual int		GetPlayerScore( int index ) = 0;
	virtual int		GetPing( int index ) = 0;
//	virtual int		GetPacketloss( int index ) = 0;
	virtual int		GetKills( int index ) = 0;
	virtual int		GetDeaths( int index ) = 0;
	virtual int		GetTeam( int index ) = 0;
	virtual int		GetHealth( int index ) = 0;
	virtual int		GetTitanKills( int index ) = 0;
	virtual int		GetNPCKills( int index ) = 0;
	virtual int		GetAssists( int index ) = 0;
	virtual int		GetAssaultScore( int index ) = 0;
	virtual int		GetDefenseScore( int index ) = 0;

protected:
	IGameResources() = delete;
	IGameResources(const IGameResources&) = delete;
	IGameResources& operator=(const IGameResources&) = delete;
};
static_assert(sizeof(IGameResources) == sizeof(void*));

extern IGameResources *GameResources( void ); // singelton accessor

#endif

