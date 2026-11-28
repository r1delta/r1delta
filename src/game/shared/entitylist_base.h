//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
//=============================================================================//

#ifndef ENTITYLIST_BASE_H
#define ENTITYLIST_BASE_H
#ifdef _WIN32
#pragma once
#endif


#include "tier0/platform.h"

class IHandleEntity;


class CEntInfo
{
public:
	IHandleEntity	*m_pEntity;
	uint32			m_SerialNumber;
	CEntInfo		*m_pPrev;
	CEntInfo		*m_pNext;

	void			ClearLinks();

};

inline void CEntInfo::ClearLinks()
{
	m_pPrev = m_pNext = this;
}


// The server stores a larger entry; this is its shared prefix, not its stride.
static_assert(offsetof(CEntInfo, m_SerialNumber) == 8);
static_assert(offsetof(CEntInfo, m_pPrev) == 16);
static_assert(offsetof(CEntInfo, m_pNext) == 24);
static_assert(sizeof(CEntInfo) == 32);


#endif // ENTITYLIST_BASE_H
