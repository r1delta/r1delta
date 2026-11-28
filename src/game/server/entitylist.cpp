#include "core/stdafx.h"
#include "game/server/entitylist.h"

static void*(*CGlobalEntityList__NextEnt)(void* thisptr, void* pCurrentEnt);
void* CGlobalEntityList::NextEnt(void* pEntityList, void* pCurrentEnt)
{
	return CGlobalEntityList__NextEnt(pEntityList, pCurrentEnt);
}

ON_DLL_LOAD("server_local.dll", VServerEntityListBindings, [](CModule&)
{
		Module_CheckedRVA(g_ServerDll, 0x3D3EB0, "48 83 EC 28 48 85 D2 75 14 48 8B 05 ?? ?? ?? ?? 48 85 C0 74 58").GetPtr(CGlobalEntityList__NextEnt);
		LogFunAdr("CGlobalEntityList::NextEnt", CGlobalEntityList__NextEnt);
});
