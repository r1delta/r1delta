//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// $NoKeywords: $
//=============================================================================//

#ifndef VCOLLIDE_H
#define VCOLLIDE_H
#ifdef _WIN32
#pragma once
#endif

#include "tier0/platform.h"

class CPhysCollide;

struct vcollide_t
{
	unsigned short solidCount : 15;
	unsigned short isPacked : 1;
	unsigned short descSize;
	// VPhysicsSolids
	CPhysCollide	**solids;
	char			*pKeyValues;
	// TFO retains the Portal 2 per-vcollide user-data allocation at +0x18.
	void			*pUserData;
};

static_assert(offsetof(vcollide_t, solids) == 0x08);
static_assert(offsetof(vcollide_t, pKeyValues) == 0x10);
static_assert(offsetof(vcollide_t, pUserData) == 0x18);
static_assert(sizeof(vcollide_t) == 0x20);

#endif // VCOLLIDE_H
