//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
//=============================================================================//

#ifndef ICLIENT_H
#define ICLIENT_H
#ifdef _WIN32
#pragma once
#endif

#include <inetmsghandler.h>
#include "tier0/platform.h"
#include "common/userid.h"
#include "common/netmessages.h"

class IServer;
class INetMessage;

abstract_class IClient : public INetChannelHandler
{
public:
	virtual	~IClient() = 0;

	// connect client
	virtual bool	Connect(const char * szName, int nUserID, void *pIdentity, INetChannel *pNetChannel, bool bFakePlayer, int clientChallenge,
		CUtlVector<NET_SetConVar::cvar_t> *pConVars, char *pszRejectReason, int nRejectReasonLength) = 0;

	// set the client in a pending state waiting for a new game
	virtual void	Inactivate( void ) = 0;
	
	// Reconnect without dropiing the netchannel
	virtual	void	Reconnect( void ) = 0;				// froce reconnect

	// disconnects a client with a given reason
	virtual void	Disconnect( uint8 nReason, PRINTF_FORMAT_STRING const char *reason, ... ) = 0;

	virtual int				GetPlayerSlot() const = 0; // returns client slot (usually entity number-1)
	virtual int				GetUserID() const = 0; // unique ID on this server 
	virtual const USERID_t	GetNetworkID() const = 0; // network wide ID
	virtual const char		*GetClientName() const = 0;	// returns client name
	virtual INetChannel		*GetNetChannel() = 0; // returns client netchannel
	virtual IServer			*GetServer() = 0; // returns the object server the client belongs to
	virtual const char		*GetUserSetting(const char *cvar) const = 0; // returns a clients FCVAR_USERINFO setting
	virtual const char		*GetNetworkIDString() const = 0; // returns a human readable representation of the network id

	// set/get client data rate in bytes/second
	virtual void	SetRate( int nRate, bool bForce ) = 0;
	virtual int		GetRate( void ) const = 0;
	
	// set/get updates/second rate
	virtual void	SetUpdateRate( int nUpdateRate, bool bForce ) = 0;

	// clear complete object & free all memory 
	virtual void	Clear( void ) = 0;

	// returns the highest world tick number acknowledge by client
	virtual int		GetMaxAckTickCount() const = 0;
	
	// execute a client command
	virtual bool	ExecuteStringCommand( const char *s ) = 0;
	// send client a network message
	virtual bool	SendNetMsg(INetMessage &msg, bool bSuppressReplay = false, bool bForceReliable = false, bool bVoice = false) = 0;
	// send client a text message
	virtual void	ClientPrintf (PRINTF_FORMAT_STRING const char *fmt, ...) = 0;

		// client has established network channels, nothing else
	virtual bool	IsConnected( void ) const = 0;
	// client is downloading signon data
	virtual bool	IsSpawned( void ) const = 0;
	// client active is ingame, receiving snapshots
	virtual bool	IsActive( void ) const = 0;
	// returns true, if client is not a real player
	virtual bool	IsFakeClient( void ) const = 0;
	// returns true, if client is a HLTV proxy
	virtual bool	IsHLTV( void ) const = 0;
	// returns true, if client is a Replay proxy
	virtual bool	IsReplay( void ) const = 0;
	// returns true, if client hears this player
	virtual bool	IsHearingClient(int index) const = 0;

	virtual void	SetMaxRoutablePayloadSize( int nMaxRoutablePayloadSize ) = 0;
	virtual bool	IsSplitScreenUser() const = 0;
	virtual bool	CheckConnect() = 0;
	virtual bool	IsLowViolenceClient() const = 0;
	virtual IClient *GetSplitScreenOwner() = 0;
	virtual int		GetNumPlayers() = 0;
	virtual bool	IsHumanPlayer() const = 0;
	virtual float	GetSkillFirstParameter() const = 0;
	virtual float	GetSkill() const = 0;
	virtual void	SetSkill(float flFirstParameter, float flSkill, int nParameter) = 0;
	virtual int		GetClientPlatform() const = 0;
};
static_assert(sizeof(IClient) == sizeof(void*));

#endif // ICLIENT_H
