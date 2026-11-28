//========= Copyright © 1996-2005, Valve Corporation, All rights reserved. ============//
//
// Purpose: Entity that propagates general data needed by clients for every player.
//
// $NoKeywords: $
//=============================================================================//

#ifndef C_PLAYERRESOURCE_H
#define C_PLAYERRESOURCE_H
#ifdef _WIN32
#pragma once
#endif

#include "tier0/platform.h"
#include "color.h"
#include "engine/maxplayers.h"
#include "maxplayers_playerresource_layout.h"
#include "c_baseentity.h"
#include <igameresources.h>

#define PLAYER_UNCONNECTED_NAME	"unconnected"
#define PLAYER_ERROR_NAME		"ERRORNAME"

// Data for each player that's propagated to all clients
// Stored in individual arrays so they can be sent down via datatables
struct C_PlayerResourceRawData
{
	const char* m_szName[MAX_PLAYER_ARRAY_STOCK];
	int32 m_iPing[MAX_PLAYER_ARRAY_STOCK];
	int32 m_score[MAX_PLAYER_ARRAY_STOCK];
	int32 m_kills[MAX_PLAYER_ARRAY_STOCK];
	int32 m_deaths[MAX_PLAYER_ARRAY_STOCK];
	int32 m_bConnected[MAX_PLAYER_ARRAY_STOCK];
	int32 m_iTeam[MAX_PLAYER_ARRAY_STOCK];
	int32 m_bAlive[MAX_PLAYER_ARRAY_STOCK];
	int32 m_iPRHealth[MAX_PLAYER_ARRAY_STOCK];
	Color m_Colors[PR_TEAM_COLOR_COUNT]; // Stock size; the SDK grows it in place to TEAM_COUNT_SDK (maxteams_client.cpp).
	int32 m_titanKills[MAX_PLAYER_ARRAY_STOCK];
	int32 m_npcKills[MAX_PLAYER_ARRAY_STOCK];
	int32 m_assists[MAX_PLAYER_ARRAY_STOCK];
	int32 m_assaultScore[MAX_PLAYER_ARRAY_STOCK];
	int32 m_defenseScore[MAX_PLAYER_ARRAY_STOCK];
};
static_assert(sizeof(C_PlayerResourceRawData) == 0x440);
static_assert(offsetof(C_PlayerResourceRawData, m_szName) == 0);
static_assert(offsetof(C_PlayerResourceRawData, m_iPing) == 0x88);
static_assert(offsetof(C_PlayerResourceRawData, m_bConnected) == 0x198);
static_assert(offsetof(C_PlayerResourceRawData, m_Colors) == 0x2A8);
static_assert(offsetof(C_PlayerResourceRawData, m_defenseScore) == 0x3F8);

class C_PlayerResource : public C_BaseEntity, public IGameResources, public C_PlayerResourceRawData
{
public:
	C_PlayerResource() = delete;
	C_PlayerResource(const C_PlayerResource&) = delete;
	C_PlayerResource& operator=(const C_PlayerResource&) = delete;

public : // IGameResources intreface

	// Team data access 
	virtual int		GetTeamScore( int index );
	virtual const char *GetTeamName( int index );
	virtual const Color&GetTeamColor( int index );

	// Player data access
	virtual bool	IsConnected( int index );
	virtual bool	IsAlive( int index );
	virtual bool	IsFakePlayer( int index );
	virtual bool	IsLocalPlayer( int index  );
	virtual bool	IsReplay(int index);
	virtual bool	IsHLTV(int index);

	virtual const char *GetPlayerName( int index );
	virtual int		GetPlayerScore( int index );
	virtual int		GetPing( int index );
//	virtual int		GetPacketloss( int index );
	virtual int		GetKills( int index );
	virtual int		GetAssists( int index );
	virtual int		GetDeaths( int index );
	virtual int		GetTeam( int index );
	virtual int		GetHealth( int index );

	virtual int		GetTitanKills( int index );
	virtual int		GetNPCKills( int index );
	virtual int		GetAssaultScore( int index );
	virtual int		GetDefenseScore( int index );
	virtual void	OnPlayerResourceUpdate();

protected:
	~C_PlayerResource() override;
};

static_assert(sizeof(C_PlayerResource) == 0x1F68);
static_assert(sizeof(C_BaseEntity) == PR_GAMERESOURCES_OFFSET);
static_assert(sizeof(C_BaseEntity) + sizeof(IGameResources) == PR_NAME_OFFSET);
static_assert(sizeof(C_PlayerResource) == PR_STOCK_OBJECT_SIZE);
static_assert(offsetof(C_PlayerResource, m_szName) == PR_NAME_OFFSET);
static_assert(offsetof(C_PlayerResource, m_Colors) == PR_COLORS_OFFSET);

#endif // C_PLAYERRESOURCE_H
