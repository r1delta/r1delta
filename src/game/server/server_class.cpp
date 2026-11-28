//=============================================================================//
// Purpose: Native ServerClass construction and sorted registration.
//=============================================================================//
#include "core/stdafx.h"
#include "server_class.h"

static ServerClass*(*ServerClass__Construct)(ServerClass*, const char*, SendTable*);

ServerClass::ServerClass(const char* pNetworkName, SendTable* pTable)
{
	ServerClass__Construct(this, pNetworkName, pTable);
}

ON_DLL_LOAD("server_local.dll", ServerClassBindings, [](CModule& module)
{
	Module_CheckedRVA(module, 0x7F7E0, "48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20").GetPtr(ServerClass__Construct);
});
