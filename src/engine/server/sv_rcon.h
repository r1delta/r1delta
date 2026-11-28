//===== Copyright © 1996-2005, Valve Corporation, All rights reserved. ======//
//
// Purpose: 
//
//===========================================================================//
#ifndef SV_RCON_H
#define SV_RCON_H

#ifdef _WIN32
#pragma once
#endif

#include "tier0/platform.h"
#include "tier1/utlvector.h"
#include "tier1/utllinkedlist.h"
#include "tier1/utlstring.h"
#include "tier1/utlbuffer.h"
#include "tier1/netadr.h"
#include "engine/sv_remoteaccess.h"
#include "tier2/socketcreator.h"
#include "common/igameserverdata.h"

#define RCON_MAX_OUTSTANDING_SENDS 100 // max packets to queue before dropping connection
#define RCON_MAX_RCON_COMMAND_LEN 1024  // max size of an incoming command in bytes

//-----------------------------------------------------------------------------
// container class to handle network streams
//-----------------------------------------------------------------------------
class CRConServer : public ISocketCreatorListener
{
public:
	CRConServer() = delete;
	CRConServer(const CRConServer&) = delete;
	CRConServer& operator=(const CRConServer&) = delete;

	void SetAddress( const char *netAddress );
	void SetPassword( const char *pPassword );
	bool HasPassword() const;
	bool IsPassword( const char *pPassword ) const;
	bool CreateSocket();
	void RunFrame();
	bool IsConnected();
	void FinishRedirect( const char *msg, const netadr_t &adr );
	bool HandleFailedRconAuth( const netadr_t &adr );
	void SetRequestID( ra_listener_id listener, int iRequestID );
	bool BCloseAcceptedSocket( ra_listener_id nIndex );

	// Allows a server to request a listening client to connect to it
	bool ConnectToListeningClient( const netadr_t &adr, bool bSingleSocket );
	CSocketCreator* GetSocketCreator() { return &m_Socket; }
	const CSocketCreator* GetSocketCreator() const { return &m_Socket; }

	// Inherited from ISocketCreatorListener
	virtual bool ShouldAcceptSocket( SocketHandle_t hSocket, const netadr_t & netAdr ); 
	virtual void OnSocketAccepted( SocketHandle_t hSocket, const netadr_t & netAdr, void** ppData ); 
	virtual void OnSocketClosed( SocketHandle_t hSocket, const netadr_t & netAdr, void* pData );

private:
	struct ConnectedRConSocket_t
	{
		bool			authed;
		int				lastRequestID;
		ra_listener_id	listenerID;
		CUtlBuffer		packetbuffer; // data buffer containing pending incoming data for this connection
		CUtlLinkedList< CUtlBuffer > m_OutstandingSends; // packets pending to be send (queued because of WSAEWOULDBLOCK )
	};

public:
	struct FailedRCon_t
	{
		int								badPasswordCount;
		netadr_t						adr;
		CUtlLinkedList< float >			badPasswordTimes;
		bool operator==( const FailedRCon_t &rhs ) const { return ( adr.CompareAdr( rhs.adr) == 0 ); }
		bool operator<( const FailedRCon_t &rhs ) const;
	};
private:

	ConnectedRConSocket_t* GetSocketData( int nIndex );
	void ProcessAccept();

	// NOTE: This function can remove elements. If calling it from a loop,
	// always iterate over accepted sockets backwards to avoid problems.
	bool SendRCONResponse( int nIndex, const void *data, int len, bool fromQueue = false );	

public:
	CSocketCreator m_Socket;
	CUtlVector< FailedRCon_t >	m_failedRcons;
	CUtlString m_Password;
	netadr_t m_Address;
	bool m_bSocketDeleted;
	~CRConServer() = delete;
};


inline CRConServer::ConnectedRConSocket_t* CRConServer::GetSocketData( int nIndex )
{
	return (ConnectedRConSocket_t*)m_Socket.GetAcceptedSocketData( nIndex );
}

CRConServer & RCONServer();
#ifdef ENABLE_RPT
CRConServer & RPTServer();
#endif // ENABLE_RPT

static_assert(offsetof(CRConServer::FailedRCon_t, adr) == 4);
static_assert(offsetof(CRConServer::FailedRCon_t, badPasswordTimes) == 32);
static_assert(sizeof(CRConServer::FailedRCon_t) == 80);
static_assert(offsetof(CRConServer, m_Socket) == 8);
static_assert(offsetof(CRConServer, m_failedRcons) == 80);
static_assert(offsetof(CRConServer, m_Password) == 112);
static_assert(offsetof(CRConServer, m_Address) == 144);
static_assert(offsetof(CRConServer, m_bSocketDeleted) == 168);
static_assert(sizeof(CRConServer) == 176);



bool SV_RCon_EnsureListener(const int nPort, int& nWSAError);


inline CRConServer* g_pRConServer;
// bool CRConServer::HandleFailedRconAuth(CRConServer* this, const netadr_t* pAddress):
// counts a failure of the address and queues 'addip <sv_rcon_banpenalty> <ip>'
// past sv_rcon_maxfailures (or sv_rcon_minfailures within
// sv_rcon_minfailuretime); true when it banned.
inline bool(*CRConServer__HandleFailedRconAuth)(CRConServer* thisptr, const netadr_t* pAddress);
// netadr_t of the connection whose data CRConServer::RunFrame (0x158020)
// hands to WriteDataRequest; written right before the call.
inline const netadr_t* g_pRConRequestAddress;
#endif // SV_RCON_H
