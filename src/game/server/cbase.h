//=============================================================================//
// Purpose: Native server entity event queue entrypoints.
//=============================================================================//
#ifndef SERVER_CBASE_H
#define SERVER_CBASE_H
#include "game/server/variant_t.h"

// Opaque native services: these entrypoints do not expose SDK construction or layout.
class CEventQueue
{
public:
	CEventQueue() = delete;
	static void AddEvent(void* pQueue, const char* pszTarget, const char* pszAction,
		const ServerVariant_t* pValue, const ServerVariant_t* pSecondaryValue, float flDelay,
		void* pActivator, void* pCaller, int nOutputID);
};

inline void* g_pServerEventQueue = nullptr;

#endif // SERVER_CBASE_H
