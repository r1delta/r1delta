//===== Copyright © 1996-2005, Valve Corporation, All rights reserved. ======//
//
// Purpose: Handles all the functions for implementing remote access to the engine
//
//===========================================================================//
#ifndef SV_REMOTEACCESS_H
#define SV_REMOTEACCESS_H

#ifdef _WIN32
#pragma once
#endif

#include "common/igameserverdata.h"
#include "tier1/utlbuffer.h"
#include "tier1/utllinkedlist.h"
#include "tier1/netadr.h"

class CRConServer;


class CServerRemoteAccess : public IGameServerData
{
public:
	CServerRemoteAccess() = delete;
	CServerRemoteAccess(const CServerRemoteAccess&) = delete;
	CServerRemoteAccess& operator=(const CServerRemoteAccess&) = delete;

	// handles a request
	virtual void WriteDataRequest( ra_listener_id listener, const void *buffer, int bufferSize );
	void WriteDataRequest( CRConServer *pNetworkListener, int listener, const void *buffer, int bufferSize);

	// gets return value from the server
	// returns the number of bytes read
	virtual int ReadDataResponse( ra_listener_id listener, void *buffer, int bufferSize);
	int GetDataResponseSize( ra_listener_id listener );

	// sends a message to all the watching admin UI's
	void SendMessageToAdminUI( ra_listener_id listenerID, const char *message);

	void SendVProfData( ra_listener_id listenerID, bool bGroupData, void *data, int len );

	virtual ra_listener_id GetNextListenerID( bool authConnection, const netadr_t *adr = NULL );
	virtual void RegisterAdminUIID( ra_listener_id listener ) { m_iAdminUIID = listener; }

	ra_listener_id GetAdminUIID() { return m_iAdminUIID; }
	void GetStatsString(char *buf, int bufSize); // also used by the 'stats' command

	void UploadScreenshot( const char *pFileName );

	void RemoteBug( const char *pBugPath );

private:
	void RespondString( ra_listener_id listener, int requestID, const char *pString );
	void RequestValue( ra_listener_id listener, int requestID, const char *variable );
	void SetValue(const char *variable, const char *value);
	void ExecCommand(const char *cmdString);
	bool LookupValue(const char *variable, CUtlBuffer &value);
	bool IsAuthenticated( ra_listener_id listener );
	void CheckPassword( CRConServer *pNetworkListener, ra_listener_id listener, int requestID, const char *password );
	void BadPassword( CRConServer *pNetworkListener, ra_listener_id listener );
	void LogCommand(  ra_listener_id listener, const char *msg );
	void SendResponseToClient( ra_listener_id listenerID, ServerDataResponseType_t type, void *pData, int nDataLen );

	// specific value requests
	void GetPlayerList(CUtlBuffer &value);
	void GetMapList(CUtlBuffer &value);

public:
	bool LookupStringValue(const char *variable, CUtlBuffer *value);
	void GetUserBanList(CUtlBuffer *value);

	// list of responses waiting to be sent
	struct DataResponse_t
	{
		CUtlBuffer packet;
		int responderID;
	};
	using ResponseList_t = CUtlLinkedList<DataResponse_t, int>;
	ResponseList_t m_ResponsePackets;

	struct ListenerStore_t
	{
		int				listenerID;
		bool			authenticated;
		bool			hasAddress;
		netadr_t		address;
	};
	
	using ListenerList_t = CUtlLinkedList<ListenerStore_t, int>;
	ListenerList_t	m_ListenerIDs;
	int				m_iNextListenerID;

	int m_iScreenshot;
	int m_iBugReport;
	int m_iBytesSent;
	int m_iBytesReceived;
	int				m_iAdminUIID;

private:
	~CServerRemoteAccess() override;
};

// Preserve native response-buffer construction and engine list allocation.
template <>
int CUtlLinkedList<CServerRemoteAccess::DataResponse_t, int>::AddToTail();

static_assert(offsetof(CServerRemoteAccess::DataResponse_t, responderID) == 88);
static_assert(sizeof(CServerRemoteAccess::DataResponse_t) == 96);
static_assert(sizeof(UtlLinkedListElem_t<CServerRemoteAccess::DataResponse_t, int>) == 104);
static_assert(offsetof(CServerRemoteAccess::ListenerStore_t, authenticated) == 4);
static_assert(offsetof(CServerRemoteAccess::ListenerStore_t, hasAddress) == 5);
static_assert(offsetof(CServerRemoteAccess::ListenerStore_t, address) == 8);
static_assert(sizeof(CServerRemoteAccess::ListenerStore_t) == 32);
static_assert(sizeof(UtlLinkedListElem_t<CServerRemoteAccess::ListenerStore_t, int>) == 40);
static_assert(offsetof(CServerRemoteAccess, m_ResponsePackets) == 8);
static_assert(offsetof(CServerRemoteAccess, m_ListenerIDs) == 64);
static_assert(offsetof(CServerRemoteAccess, m_iNextListenerID) == 120);
static_assert(offsetof(CServerRemoteAccess, m_iScreenshot) == 124);
static_assert(offsetof(CServerRemoteAccess, m_iBugReport) == 128);
static_assert(offsetof(CServerRemoteAccess, m_iBytesSent) == 132);
static_assert(offsetof(CServerRemoteAccess, m_iBytesReceived) == 136);
static_assert(offsetof(CServerRemoteAccess, m_iAdminUIID) == 140);
static_assert(sizeof(CServerRemoteAccess) == 144);


inline void(*CServerRemoteAccess__WriteDataRequest)(CServerRemoteAccess*, CRConServer*, int nListener, const void* pData, int nDataLen);
inline bool(*CServerRemoteAccess__LookupStringValue)(CServerRemoteAccess*, const char* pszVariable, CUtlBuffer* pValue);
inline void(*CServerRemoteAccess__GetUserBanList)(CServerRemoteAccess*, CUtlBuffer* pValue);
// Native CUtlLinkedList<DataResponse_t>::AddToTail; explicit list subobject.
inline int(*CUtlLinkedList_DataResponse__AddToTail)(CServerRemoteAccess::ResponseList_t* pResponses);

extern CServerRemoteAccess g_ServerRemoteAccess;
extern "C" void NotifyDedicatedServerUI(const char *message);

#endif // SV_REMOTEACCESS_H

