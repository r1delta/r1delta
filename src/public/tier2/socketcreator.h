//===== Copyright © 1996-2005, Valve Corporation, All rights reserved. ======//
//
// Purpose: 
//
//===========================================================================//
#ifndef SOCKET_CREATOR_H
#define SOCKET_CREATOR_H

#ifdef _WIN32
#pragma once
#endif

#include "tier1/utlvector.h"
#include "tier0/platform.h"
#include <winsock2.h>
#include "tier1/netadr.h"

typedef SOCKET SocketHandle_t;


struct ISocketCreatorListener
{
public:
	// Methods to allow other classes to allocate data associated w/ sockets
	// Return false to disallow socket acceptance
	virtual bool ShouldAcceptSocket( SocketHandle_t hSocket, const netadr_t &netAdr ) = 0; 
	virtual void OnSocketAccepted( SocketHandle_t hSocket, const netadr_t &netAdr, void** ppData ) = 0; 
	virtual void OnSocketClosed( SocketHandle_t hSocket, const netadr_t &netAdr, void* pData ) = 0;
};


//-----------------------------------------------------------------------------
// container class to handle network streams
//-----------------------------------------------------------------------------
class CSocketCreator 
{
public:
	struct AcceptedSocket_t;
	CSocketCreator() = delete;
	CSocketCreator(const CSocketCreator&) = delete;
	CSocketCreator& operator=(const CSocketCreator&) = delete;

	// Call this once per frame
	void RunFrame();

	// This method is used to put the socket in a mode where it's listening
	// for connections and a connection is made once the request is received
	bool CreateListenSocket( const netadr_t *pAddress );
	void CloseListenSocket();
	bool IsListening() const;
	SOCKET& ListenSocket() { return m_hListenSocket; }
	const SOCKET& ListenSocket() const { return m_hListenSocket; }
	netadr_t& ListenAddress() { return m_ListenAddress; }
	const netadr_t& ListenAddress() const { return m_ListenAddress; }

	// This method is used to connect to/disconnect from an external listening socket creator
	// Returns accepted socket index, or -1 if it failed.
	// Use GetAcceptedSocket* methods to access this socket's data
	// if bSingleSocket == true, all accepted sockets are closed before the new one is opened
	// NOTE: Closing an accepted socket will re-index all the sockets with higher indices
	int ConnectSocket( const netadr_t &netAdr, bool bSingleSocket );
	void CloseAcceptedSocket( int nIndex );
	void CloseAllAcceptedSockets();
	int GetAcceptedSocketCount() const;
	SocketHandle_t GetAcceptedSocketHandle( int nIndex ) const;
	const netadr_t& GetAcceptedSocketAddress( int nIndex ) const;
	void* GetAcceptedSocketData( int nIndex );
	const AcceptedSocket_t& GetAcceptedSocket( int nIndex ) const { return m_hAcceptedSockets[nIndex]; }

	// Closes all open sockets (listen + accepted)
	void Disconnect();

private:
	enum
	{
		SOCKET_TCP_MAX_ACCEPTS = 2
	};

	void ProcessAccept();
	bool ConfigureSocket( SocketHandle_t sock );

public:
	struct AcceptedSocket_t
	{
		SocketHandle_t	m_hSocket;
		netadr_t		m_Address;
		void			*m_pData;

		bool operator==( const AcceptedSocket_t &rhs ) const { return ( m_Address.CompareAdr( rhs.m_Address ) == 0 ); }
	};

	ISocketCreatorListener *m_pListener;
	CUtlVector< AcceptedSocket_t > m_hAcceptedSockets;
	SocketHandle_t	m_hListenSocket;	// Used to accept connections
	netadr_t		m_ListenAddress;	// Address used to listen on
private:
	~CSocketCreator() = delete;
};
static_assert(offsetof(CSocketCreator::AcceptedSocket_t, m_Address) == 8);
static_assert(offsetof(CSocketCreator::AcceptedSocket_t, m_pData) == 32);
static_assert(sizeof(CSocketCreator::AcceptedSocket_t) == 40);
static_assert(offsetof(CSocketCreator, m_hAcceptedSockets) == 8);
static_assert(offsetof(CSocketCreator, m_hListenSocket) == 40);
static_assert(offsetof(CSocketCreator, m_ListenAddress) == 48);
static_assert(sizeof(CSocketCreator) == 72);


//-----------------------------------------------------------------------------
// Returns true if the socket would block because of the last socket command
//-----------------------------------------------------------------------------
bool SocketWouldBlock();

#endif // SOCKET_CREATOR_H
