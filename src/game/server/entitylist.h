//=============================================================================//
// Purpose: Native server global entity list entrypoints.
//=============================================================================//
#ifndef SERVER_ENTITYLIST_H
#define SERVER_ENTITYLIST_H
#include "game/shared/entitylist_base.h"

class CGlobalEntityList
{
public:
	CGlobalEntityList() = delete;
	// The target reads the global entity list; its explicit receiver may be null.
	static void* NextEnt(void* pEntityList, void* pCurrentEnt);
};

#endif // SERVER_ENTITYLIST_H
