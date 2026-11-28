//===========================================================================//
//
// Purpose: Low-level tier0 interface.
//
//===========================================================================//
#include "tier0/module.h"
#include "tier0/tier0_iface.h"
#include "tier0/dbg.h"
#include "tier0/threadtools.h"

CModule g_SDKDll;

CModule g_Tier0Dll;
CModule g_VstdlibDll;
CModule g_LauncherDll;
CModule g_EngineDll;
CModule g_ClientDll;
CModule g_ServerDll;
CModule g_FileSystemDll;
CModule g_MaterialSystemDll;
CModule g_DataCacheDll;
CModule g_StudioRenderDll;
CModule g_VPhysicsDll;
CModule g_VGuiDll;
CModule g_VGuiMatSurfaceDll;
CModule g_InputSystemDll;
CModule g_LocalizeDll;
CModule g_AdminServerDll;

struct GameModule_t
{
	const wchar_t* m_pwszFileName;
	CModule* m_pModule;
};

static const GameModule_t s_GameModules[] =
{
	{ L"tier0.dll", &g_Tier0Dll },
	{ L"vstdlib.dll", &g_VstdlibDll },
	{ L"launcher.dll", &g_LauncherDll },
	{ L"engine.dll", &g_EngineDll },
	{ L"client.dll", &g_ClientDll },
	{ L"server_local.dll", &g_ServerDll },
	{ L"filesystem_stdio.dll", &g_FileSystemDll },
	{ L"materialsystem_dx11.dll", &g_MaterialSystemDll },
	{ L"datacache.dll", &g_DataCacheDll },
	{ L"studiorender.dll", &g_StudioRenderDll },
	{ L"vphysics.dll", &g_VPhysicsDll },
	{ L"vgui2.dll", &g_VGuiDll },
	{ L"vguimatsurface.dll", &g_VGuiMatSurfaceDll },
	{ L"inputsystem.dll", &g_InputSystemDll },
	{ L"localize.dll", &g_LocalizeDll },
	{ L"adminserver.dll", &g_AdminServerDll },
};

//-----------------------------------------------------------------------------
// Purpose: maps a module file name to the SDK's handle for it
// Input  : *pwszFileName - base file name, not null terminated
//          nNameLen      - length in characters
// Output : module handle, null if the SDK does not track the module
//-----------------------------------------------------------------------------
CModule* GameModule_FindByName(const wchar_t* const pwszFileName, const size_t nNameLen)
{
	for (const GameModule_t& gameModule : s_GameModules)
	{
		if (wcslen(gameModule.m_pwszFileName) == nNameLen &&
			_wcsnicmp(gameModule.m_pwszFileName, pwszFileName, nNameLen) == 0)
		{
			return gameModule.m_pModule;
		}
	}

	return nullptr;
}

static const char* const s_AdrFmt = "| %s: %-42s: %#18llx |\n";

void LogFunAdr(const char* const szFun, const void* const pAdr) // Logging function addresses.
{
	DevMsg(eDLL_T::NONE, s_AdrFmt, "FUN", szFun, static_cast<unsigned long long>(uintp(pAdr)));
}
void LogVarAdr(const char* const szVar, const void* const pAdr) // Logging variable addresses.
{
	DevMsg(eDLL_T::NONE, s_AdrFmt, "VAR", szVar, static_cast<unsigned long long>(uintp(pAdr)));
}
void LogConAdr(const char* const szCon, const void* const pAdr) // Logging constant addresses.
{
	DevMsg(eDLL_T::NONE, s_AdrFmt, "CON", szCon, static_cast<unsigned long long>(uintp(pAdr)));
}

double Plat_FloatTime()
{
	static double (*const s_pPlatFloatTime)() =
		g_Tier0Dll.GetExportedSymbol("Plat_FloatTime").RCast<double(*)()>();

	if (!s_pPlatFloatTime)
	{
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "tier0 does not export Plat_FloatTime\n");
	}

	return s_pPlatFloatTime();
}

static void(*CThreadMutex__Lock)(CThreadMutex*);
static void(*CThreadMutex__Unlock)(CThreadMutex*);

static void ThreadMutex_BindExports()
{
	static const bool bBound = []()
	{
		CThreadMutex__Lock = g_Tier0Dll.GetExportedSymbol("?Lock@CThreadMutex@@QEAAXXZ").RCast<decltype(CThreadMutex__Lock)>();
		CThreadMutex__Unlock = g_Tier0Dll.GetExportedSymbol("?Unlock@CThreadMutex@@QEAAXXZ").RCast<decltype(CThreadMutex__Unlock)>();
		if (!CThreadMutex__Lock || !CThreadMutex__Unlock)
			Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "tier0 does not export CThreadMutex::Lock/Unlock\n");
		return true;
	}();
	NOTE_UNUSED(bBound);
}

void CThreadMutex::Lock(CThreadMutex* const pMutex)
{
	ThreadMutex_BindExports();
	CThreadMutex__Lock(pMutex);
}

void CThreadMutex::Unlock(CThreadMutex* const pMutex)
{
	ThreadMutex_BindExports();
	CThreadMutex__Unlock(pMutex);
}

bool Plat_IsInDebugSession()
{
	return IsDebuggerPresent() != 0;
}

void Plat_DebugString(const char* psz)
{
	OutputDebugStringA(psz);
}

void Plat_MessageBox(const char* pTitle, const char* pMessage)
{
	MessageBoxA(NULL, pMessage, pTitle, MB_OK);
}

const tchar* Plat_GetCommandLine()
{
#ifdef TCHAR_IS_WCHAR
	return GetCommandLineW();
#else
	return GetCommandLineA();
#endif
}

const char* Plat_GetCommandLineA()
{
	return GetCommandLineA();
}

bool ThreadInMainThread()
{
	static bool (*const s_pThreadInMainThread)() =
		g_Tier0Dll.GetExportedSymbol("ThreadInMainThread").RCast<bool(*)()>();

	if (!s_pThreadInMainThread)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "tier0 does not export ThreadInMainThread\n");
	}

	return s_pThreadInMainThread();
}

// Wraps the thread-safe versions of localtime
struct tm *Plat_localtime( const time_t *timep, struct tm *result )
{
#ifdef _PS3
	*result = *localtime( timep );
	return result;
#else
	if ( EINVAL == localtime_s( result, timep ) )
		return NULL;
	else
		return result;
#endif
}
