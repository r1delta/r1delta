#include "core/stdafx.h"
#include "game/server/cbase.h"

static void(*CEventQueue__AddEvent)(void* thisptr, const char* pszTarget, const char* pszAction,
	const ServerVariant_t* pValue, const ServerVariant_t* pSecondaryValue, float flDelay,
	void* pActivator, void* pCaller, int nOutputID);
void CEventQueue::AddEvent(void* pQueue, const char* pszTarget, const char* pszAction,
	const ServerVariant_t* pValue, const ServerVariant_t* pSecondaryValue, float flDelay,
	void* pActivator, void* pCaller, int nOutputID)
{
	CEventQueue__AddEvent(pQueue, pszTarget, pszAction, pValue, pSecondaryValue, flDelay, pActivator, pCaller, nOutputID);
}

ON_DLL_LOAD("server_local.dll", VServerEventQueueBindings, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x0D5B90, "48 89 5C 24 10 48 89 6C 24 18 56 57 41 56 48 83 EC 20 4D 8B").GetPtr(CEventQueue__AddEvent);
	g_pServerEventQueue = g_ServerDll.Offset(0xB2D9F0).RCast<void*>();
	LogFunAdr("CEventQueue::AddEvent", CEventQueue__AddEvent);
	LogVarAdr("g_pServerEventQueue", g_pServerEventQueue);
});
