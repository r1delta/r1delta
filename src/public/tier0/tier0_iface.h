//===========================================================================//
//
// Purpose: Low-level tier0 interface.
//
//===========================================================================//
#ifndef TIER0_IFACE_H
#define TIER0_IFACE_H
#include "tier0/platform.h"

// Handle of the SDK module itself.
extern CModule g_SDKDll;

// Handles of the game's modules. Each one is initialized by the core when the
// Windows loader reports that the module got mapped, which is also the moment
// the hooks registered for it are resolved and attached.
extern CModule g_Tier0Dll;
extern CModule g_VstdlibDll;
extern CModule g_LauncherDll;
extern CModule g_EngineDll;
extern CModule g_ClientDll;
extern CModule g_ServerDll;
extern CModule g_FileSystemDll;
extern CModule g_MaterialSystemDll;
extern CModule g_DataCacheDll;
extern CModule g_StudioRenderDll;
extern CModule g_VPhysicsDll;
extern CModule g_VGuiDll;
extern CModule g_VGuiMatSurfaceDll;
extern CModule g_InputSystemDll;
extern CModule g_LocalizeDll;
extern CModule g_AdminServerDll;

// Returns the handle that belongs to a game module file name ("engine.dll"),
// or null when the SDK does not track that module.
CModule* GameModule_FindByName(const wchar_t* const pwszFileName, const size_t nNameLen);

#define VAR_NAME(varName)  #varName

#define MEMBER_AT_OFFSET(varType, varName, offset)             \
	varType& varName()                                         \
	{                                                          \
		static int _##varName = offset;                        \
		return *(varType*)((uintp)this + _##varName); \
	}


void LogFunAdr(const char* szFun, const void* const pAdr); // Logging function addresses.
void LogVarAdr(const char* szVar, const void* const pAdr); // Logging variable addresses.
void LogConAdr(const char* szCon, const void* const pAdr); // Logging constant addresses.

#endif // TIER0_IFACE_H
