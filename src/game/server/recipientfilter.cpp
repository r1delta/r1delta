//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/util_server.h"
#include "game/server/recipientfilter.h"
#include "tier0/memstd.h"
#include "tier1/bitbuf.h"

static void(*CRecipientFilter__AddAllPlayers)(CRecipientFilter* thisptr);
static void(*CRecipientFilter__AddRecipient)(CRecipientFilter* thisptr, CBaseEntity* pPlayer);

namespace
{
	// Keep the target's entity lookup, virtual EyePosition calls and exact
	// distance saturation/conversion policy in its native implementation.
	int (*CRecipientFilter__GetRecipientDistance)(const CRecipientFilter* filter, int slot, const Vector& origin);
}

//-----------------------------------------------------------------------------
// Purpose: constructs an empty filter the way the game's constructor does
//-----------------------------------------------------------------------------
CRecipientFilter::CRecipientFilter()
	: m_bReliable(false)
	, m_bInitMessage(false)
	, m_Unknown0A{}
	, m_pRecipients(nullptr)
	, m_nAllocationCount(0)
	, m_nGrowSize(0)
	, m_nRecipientCount(0)
	, m_Unknown2C{}
	, m_bUsingPredictionRules(false)
	, m_bIgnorePredictionCull(false)
	, m_Unknown32{}
{
}

//-----------------------------------------------------------------------------
// Purpose: purges the native-owned recipient buffer without replacing our vptr
//-----------------------------------------------------------------------------
CRecipientFilter::~CRecipientFilter()
{
	m_nRecipientCount = 0;
	// A negative grow size marks externally supplied memory in the native
	// CUtlMemory. Its destructor leaves the buffer and capacity untouched.
	if (m_nGrowSize >= 0)
	{
		if (m_pRecipients)
		{
			v_ServerFree(m_pRecipients);
			m_pRecipients = nullptr;
		}
		m_nAllocationCount = 0;
	}
}

void CRecipientFilter::AddAllPlayers()
{
	CRecipientFilter__AddAllPlayers(this);
}

void CRecipientFilter::AddRecipient(CBaseEntity* const pPlayer)
{
	CRecipientFilter__AddRecipient(this, pPlayer);
}

void CRecipientFilter::MakeReliable( void )
{
	m_bReliable = true;
}

bool CRecipientFilter::IsReliable( void ) const
{
	return m_bReliable;
}

int CRecipientFilter::GetRecipientCount( void ) const
{
	return m_nRecipientCount;
}

int	CRecipientFilter::GetRecipientIndex( int slot ) const
{
	if ( slot < 0 || slot >= GetRecipientCount() )
		return -1;

	return m_pRecipients[slot].m_nIndex;
}

bool CRecipientFilter::IsRecipientSuppressed(int slot) const
{
	// Like the native slot, this requires a valid recipient slot.
	return m_pRecipients[slot].m_bSuppressed;
}

int CRecipientFilter::GetRecipientDistance(int slot, const Vector& origin) const
{
	return CRecipientFilter__GetRecipientDistance(this, slot, origin);
}


bool CRecipientFilter::IsInitMessage( void ) const
{
	return m_bInitMessage;
}

void CRecipientFilter::MakeInitMessage( void )
{
	m_bInitMessage = true;
}



ON_DLL_LOAD("server_local.dll", VRecipientFilterBindings, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x1E7BA0, "48 89 6C 24 20 41 56 48 83 EC 20 4C 8B 05").GetPtr(CRecipientFilter__AddAllPlayers);
	Module_CheckedRVA(g_ServerDll, 0x1E7CB0, "40 53 48 83 EC 20 48 8B D9 45 33 C0 48 8B 4A 40").GetPtr(CRecipientFilter__AddRecipient);
	Module_CheckedRVA(g_ServerDll, 0x1E79D0, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 40 48 8B 41 10").GetPtr(CRecipientFilter__GetRecipientDistance);
	LogFunAdr("CRecipientFilter::AddAllPlayers", CRecipientFilter__AddAllPlayers);
	LogFunAdr("CRecipientFilter::AddRecipient", CRecipientFilter__AddRecipient);
	LogFunAdr("CRecipientFilter::GetRecipientDistance", CRecipientFilter__GetRecipientDistance);
});
