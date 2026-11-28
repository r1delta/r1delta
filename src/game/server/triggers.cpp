#include "core/stdafx.h"
#include "game/server/triggers.h"
#include "game/server/ai_node.h"

static bool(*CBaseTrigger__PointIsWithin)(void* thisptr, const AIVector_t* pPoint);
bool CBaseTrigger::PointIsWithin(void* pTrigger, const AIVector_t* pPoint)
{
	return CBaseTrigger__PointIsWithin(pTrigger, pPoint);
}

ON_DLL_LOAD("server_local.dll", VServerTriggerBindings, [](CModule&)
{
		Module_CheckedRVA(g_ServerDll, 0x242290, "48 89 5C 24 08 55 48 8D 6C 24 F0 48 81 EC 10 01 00 00 0F B6 81 00 02").GetPtr(CBaseTrigger__PointIsWithin);
		LogFunAdr("CBaseTrigger::PointIsWithin", CBaseTrigger__PointIsWithin);
});
