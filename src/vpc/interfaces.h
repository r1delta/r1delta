#pragma once

/*-----------------------------------------------------------------------------
 * _interfaces.h
 *-----------------------------------------------------------------------------*/

#define VENGINE_LAUNCHER_API_VERSION              "VENGINE_LAUNCHER_API_VERSION004"
#define VENGINE_CVAR_INTERFACE_VERSION            "VEngineCvar007"
#define VENGINE_SERVER_INTERFACE_VERSION          "VEngineServer022"
#define VENGINE_CLIENT_INTERFACE_VERSION          "VEngineClient013"
#define CLIENT_DLL_INTERFACE_VERSION              "VClient018"
#define SERVER_GAMEDLL_INTERFACE_VERSION          "ServerGameDLL005"
#define SERVER_GAMECLIENTS_INTERFACE_VERSION      "ServerGameClients003"
#define FILESYSTEM_INTERFACE_VERSION              "VFileSystem017"
#define BASEFILESYSTEM_INTERFACE_VERSION          "VBaseFileSystem012"

typedef void* (*CreateInterfaceFn)(const char* pName, int* pReturnCode);

class CModule;

// Returns the interface factory a game module exports as 'CreateInterface'.
CreateInterfaceFn Sys_GetFactory(const CModule& module);

// Fetches one interface from a game module; fatal when the module does not
// provide it, since every caller depends on a fixed build of that module.
void* Sys_GetInterface(const CModule& module, const char* const pName);
