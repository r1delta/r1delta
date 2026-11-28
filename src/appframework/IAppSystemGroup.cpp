//=============================================================================//
//
// Purpose: Native app-system group methods used by the launcher.
//
//=============================================================================//
#include "core/stdafx.h"
#include "appframework/IAppSystemGroup.h"

static int(*CAppSystemGroup__LoadModule)(CAppSystemGroup* thisptr, const char* pszDllName);
static void*(*CAppSystemGroup__AddSystem)(CAppSystemGroup* thisptr, int nModuleIndex, const char* pszInterfaceName);
static void(*CAppSystemGroup__AddScriptManager)(CAppSystemGroup* thisptr);
static void*(*CAppSystemGroup__FindSystem)(CAppSystemGroup* thisptr, const char* pszInterfaceName);

int CAppSystemGroup::LoadModule(const char* pszDllName)
{
	return CAppSystemGroup__LoadModule(this, pszDllName);
}

void* CAppSystemGroup::AddSystem(int nModuleIndex, const char* pszInterfaceName)
{
	return CAppSystemGroup__AddSystem(this, nModuleIndex, pszInterfaceName);
}

void CAppSystemGroup::AddScriptManager()
{
	CAppSystemGroup__AddScriptManager(this);
}

void* CAppSystemGroup::FindSystem(const char* pszInterfaceName)
{
	return CAppSystemGroup__FindSystem(this, pszInterfaceName);
}

ON_DLL_LOAD("launcher.dll", AppSystemGroupBindings, [](CModule&)
{
	Module_CheckedRVA(g_LauncherDll, 0x11070, "40 55 41 54 41 55 41 56 41 57 48 83 EC 20 48 8D").GetPtr(CAppSystemGroup__LoadModule);
	Module_CheckedRVA(g_LauncherDll, 0x11350, "40 53 56 57 48 83 EC 30 48 63 FA 49 8B F0 48 8B").GetPtr(CAppSystemGroup__AddSystem);
	// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
	Module_CheckedRVA(g_LauncherDll, 0x11530, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 30 48").GetPtr(CAppSystemGroup__AddScriptManager);
	Module_CheckedRVA(g_LauncherDll, 0x115B0, "48 89 6C 24 20 57 48 83 EC 20 48 89 54 24 38 48").GetPtr(CAppSystemGroup__FindSystem);
	LogFunAdr("CAppSystemGroup::LoadModule", CAppSystemGroup__LoadModule);
	LogFunAdr("CAppSystemGroup::AddSystem", CAppSystemGroup__AddSystem);
	LogFunAdr("CAppSystemGroup::AddScriptManager", CAppSystemGroup__AddScriptManager);
	LogFunAdr("CAppSystemGroup::FindSystem", CAppSystemGroup__FindSystem);
});
