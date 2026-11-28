//========= Copyright © 1996-2005, Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//=============================================================================//
#ifndef NETWORKSTRINGTABLE_H
#define NETWORKSTRINGTABLE_H
#ifdef _WIN32
#pragma once
#endif

#include "networkstringtabledefs.h"
#include "networkstringtableitem.h"
#include "tier1/checksum_crc.h"
#include "common/netmessages.h"
#include "tier1/utldict.h"
#include "tier1/utlbuffer.h"
#include "tier1/bitbuf.h"
#include "tier0/platform.h"

class SVC_CreateStringTable;
class CBaseClient;
class CNetChan;

// SDK-only string-table guard reporting and processing-safe refusal policy.
void SecStringTable_Refuse(const char* pszGuard, CNetChan* pNetChannel, const char* pszReason, const char* pszTable);

abstract_class INetworkStringDict
{
public:
	virtual ~INetworkStringDict() {}

	virtual unsigned int Count() = 0;
	virtual void Purge() = 0;
	virtual const char *String( int index ) = 0;
	virtual bool IsValidIndex( int index ) = 0;
	virtual int Insert( const char *pString ) = 0;
	virtual int Find( const char *pString ) = 0;
	virtual void UpdateDictionary( int index ) = 0;
	virtual int DictionaryIndex( int index ) = 0;
	virtual CNetworkStringTableItem	&Element( int index ) = 0;
	virtual const CNetworkStringTableItem &Element( int index ) const = 0;
};

abstract_class INetworkStringTableDictionaryMananger
{
public:
	virtual bool OnLevelLoadStart( char const *pchMapName, CRC32_t *pStringTableCRC ) = 0;
	// Indicates .bsp file is fully unloaded, safe to overwrite.
	virtual void OnBSPFullyUnloaded() = 0;

	virtual CRC32_t GetCRC() = 0;
};

extern INetworkStringTableDictionaryMananger *g_pStringTableDictionary;

//-----------------------------------------------------------------------------
// Purpose: Client/Server shared string table definition
//-----------------------------------------------------------------------------
class CNetworkStringTable  : public INetworkStringTable
{
	enum ConstEnum_t {MIRROR_TABLE_MAX_COUNT = 1};

public:
	// Construction
					CNetworkStringTable() = delete;
	CNetworkStringTable& operator=(const CNetworkStringTable&) = delete;
protected:
	virtual			~CNetworkStringTable( void );

public:
	// INetworkStringTable interface:

	const char		*GetTableName( void ) const;
	TABLEID			GetTableId( void ) const;
	int				GetNumEntries( void ) const;
	int				GetMaxEntries( void ) const;
	int				GetEntryBits( void ) const;

	// Networking
	void			SetTick( int tick );
	bool			ChangedSinceTick( int tick ) const;

	int				AddString( bool bIsServer, const char *value, int length = -1, const void *userdata = NULL ); 
	const char		*GetString( int stringNumber );

	void			SetEntryUserData( int stringNumber, int length, const void *userdata );
	const void		*GetEntryUserData( int stringNumber, int *length );
	int				FindStringIndex( char const *string );

	void			SetEntryChangedCallback( void *object, pfnStringChanged changeFunc );

// other public apis
	bool			IsUserDataFixedSize() const { return m_bUserDataFixedSize; }
	int				GetUserDataSizeBits() const { return m_nUserDataSizeBits; }
	int				GetUserDataSize() const { return m_nUserDataSize; }
	bool			HasFixedUserData() const { return m_bUserDataFixedSize; }
	bool			IsLocked() const { return m_bLocked; }
	int				GetLastChangedTick() const { return m_nLastChangedTick; }

	bool			IsUsingDictionary() const;
	void			UpdateDictionaryString( int stringNumber );

public:
	
#ifndef SHARED_NET_STRING_TABLES
	int				WriteUpdate( CBaseClient *client, bf_write &buf, int tick_ack ) const;
	static void		ParseUpdate( CNetworkStringTable *pTable, bf_read *pBuffer, int entries );

	// HLTV change history & rollback
	void			EnableRollback();
	void			RestoreTick(int tick);
	
	// local backdoor tables
	void			SetMirrorTable( INetworkStringTable *table );
	void			UpdateMirrorTable( int tick_ack  );
	void			CopyStringTable(CNetworkStringTable * table);
	// buffer IO
	void			WriteStringTable( bf_write& buf );
	bool			ReadStringTable( bf_read& buf );

	bool			WriteBaselines( SVC_CreateStringTable &msg );

#endif

	void			TriggerCallbacks( int tick_ack  );
	
	CNetworkStringTableItem *GetItem( int i );
	
	// debug ouptput
	virtual void	Dump( void );
	virtual void	Lock( bool bLock );
	
	void SetAllowClientSideAddString( bool state );
	pfnStringChanged	GetCallback() const { return m_changeFunc; }

protected:
	void			DataChanged( int stringNumber, CNetworkStringTableItem *item );

	// Destroy string table
	void			DeleteAllStrings( void );
	void			CheckDictionary( int stringNumber );

	CNetworkStringTable( const CNetworkStringTable & ) = delete;

public:
	TABLEID					m_id;
	char					*m_pszTableName;
	// Must be a power of 2, so encoding can determine # of bits to use based on log2
	int						m_nMaxEntries;
	int						m_nEntryBits;
	int						m_nTickCount;
	int						m_nLastChangedTick;

	bool					m_bChangeHistoryEnabled : 1;
	bool					m_bLocked : 1;
	bool					m_bAllowClientSideAddString : 1;
	bool					m_bUserDataFixedSize : 1;

	int						m_nFlags; // NSF_*

	int						m_nUserDataSize;
	int						m_nUserDataSizeBits;

	// Change function callback
	pfnStringChanged		m_changeFunc;
	// Optional context/object
	void					*m_pObject;

	// pointer to local backdoor table 
	INetworkStringTable		*m_pMirrorTable;

	INetworkStringDict		*m_pItems;
	INetworkStringDict		*m_pItemsClientSide;	 // For m_bAllowClientSideAddString, these items are non-networked and are referenced by a negative string index!!!
};
static_assert(offsetof(CNetworkStringTable, m_pszTableName) == 0x10);
static_assert(offsetof(CNetworkStringTable, m_nMaxEntries) == 0x18);
static_assert(offsetof(CNetworkStringTable, m_nEntryBits) == 0x1C);
static_assert(offsetof(CNetworkStringTable, m_nFlags) == 0x2C);
static_assert(offsetof(CNetworkStringTable, m_nUserDataSizeBits) == 0x34);
static_assert(offsetof(CNetworkStringTable, m_pItems) == 0x50);
static_assert(offsetof(CNetworkStringTable, m_changeFunc) == 0x38);
static_assert(offsetof(CNetworkStringTable, m_pMirrorTable) == 0x48);
static_assert(offsetof(CNetworkStringTable, m_pItemsClientSide) == 0x58);
static_assert(sizeof(CNetworkStringTable) == 0x60);

//-----------------------------------------------------------------------------
// Purpose: Implements game .dll string table interface
//-----------------------------------------------------------------------------
class CNetworkStringTableContainer : public INetworkStringTableContainer
{
public:
	// Construction
							CNetworkStringTableContainer( void ) = delete;
							CNetworkStringTableContainer(const CNetworkStringTableContainer&) = delete;
	CNetworkStringTableContainer& operator=(const CNetworkStringTableContainer&) = delete;
protected:
							~CNetworkStringTableContainer( void );

public:

	// Implement INetworkStringTableContainer
	INetworkStringTable	*CreateStringTable( const char *tableName, int maxentries, int userdatafixedsize = 0, int userdatanetworkbits = 0, int flags = 0 );
	void				RemoveAllTables( void );
	
	// table infos
	INetworkStringTable	*FindTable( const char *tableName ) const ;
	INetworkStringTable	*GetTable( TABLEID stringTable ) const;
	int					GetNumTables( void ) const;

	virtual void				SetAllowClientSideAddString( INetworkStringTable *table, bool bAllowClientSideAddString );
	virtual void				CreateDictionary( char const *pchMapName );
	void						UpdateDictionaryStrings();

public:

	// Update a client (called once during packet sending per client)
	void		SetTick( int tick_count);

#ifndef SHARED_NET_STRING_TABLES
	// rollback feature
	void		EnableRollback( bool bState );
	void		RestoreTick( int tick );

	// Buffer I/O
	void		WriteStringTables( bf_write& buf );
	bool		ReadStringTables( bf_read& buf );

	void		WriteUpdateMessage( CBaseClient *client, int tick_ack, bf_write &buf );
	void		WriteBaselines( char const *pchMapName, bf_write &buf );
	void		DirectUpdate( int tick_ack );	// fill mirror table directly with updates
#endif

	void		TriggerCallbacks( int tick_ack ); // fire callback functions 

	
		
	// Guards so game .dll can't create tables at the wrong time
	void		AllowCreation( bool state ) override;

	
	
	// Print table data to console
	void		Dump( void );
	// Sets the lock and returns the previous lock state
	bool		Lock( bool bLock );

	void		SetAllowClientSideAddString( bool state );

public:
	CNetworkStringTable* const* GetTables() const { return m_Tables.Base(); }
	bool		m_bAllowCreation;	// creat guard Guard
	int			m_nTickCount;		// current tick
	bool		m_bLocked;			// currently locked?
	bool		m_bEnableRollback;	// enables rollback feature

	CUtlVector < CNetworkStringTable* > m_Tables;	// the string tables
};
static_assert(offsetof(CNetworkStringTableContainer, m_bAllowCreation) == 0x8);
static_assert(offsetof(CNetworkStringTableContainer, m_nTickCount) == 0xC);
static_assert(offsetof(CNetworkStringTableContainer, m_bLocked) == 0x10);
static_assert(offsetof(CNetworkStringTableContainer, m_bEnableRollback) == 0x11);
static_assert(offsetof(CNetworkStringTableContainer, m_Tables) == 0x18);
static_assert(sizeof(CNetworkStringTableContainer) == 0x38);

inline void(*CNetworkStringTable__ParseUpdate)(CNetworkStringTable*, bf_read*, int);
inline const int* g_pnStringTableDictionaryBits;

#endif // NETWORKSTRINGTABLE_H
