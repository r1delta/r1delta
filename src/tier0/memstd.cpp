//=============================================================================//
//
// Purpose: Native TFO memory allocation bindings.
//
// Each module's static UCRT uses GetProcessHeap, not r5sdk's exported allocator
// singleton. Keep its original CRT entries so malloc, operator new and _msize
// retain their module-local failure behavior. SDK/game shared-heap helpers live
// in tier0/memstd.h; the SDK's own CRT and global new/delete are not overridden.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/memstd.h"

void*(*v_EngineMalloc)(size_t nSize);
void(*v_EngineFree)(void* pBlock);
void*(*v_EngineOperatorNew)(size_t nSize);
void*(*v_ServerOperatorNew)(size_t nSize);
void(*v_ServerFree)(void* pBlock);
size_t(*v_Server_msize)(void* pBlock);
void*(*v_MaterialSystem_OperatorNew)(size_t nSize);

ON_DLL_LOAD("engine.dll", VEngineMemoryBindings, [](CModule& module)
{
	// 'jmp _malloc_base' / 'jmp _free_base' thunks.
	Module_CheckedRVA(module, 0x46A548, "E9 4F AB 01 00 CC CC CC 48 89 5C 24 08").GetPtr(v_EngineMalloc);
	Module_CheckedRVA(module, 0x46A540, "E9 33 05 02 00 CC CC CC E9 4F AB 01 00").GetPtr(v_EngineFree);
	Module_CheckedRVA(module, 0x34B150, "40 53 48 83 EC 20 48 8B D9 EB 21").GetPtr(v_EngineOperatorNew);

	LogFunAdr("malloc (engine)", v_EngineMalloc);
	LogFunAdr("free (engine)", v_EngineFree);
	LogFunAdr("operator new (engine)", v_EngineOperatorNew);
});

ON_DLL_LOAD("server_local.dll", VServerMemoryBindings, [](CModule& module)
{
	Module_CheckedRVA(module, 0x7068F8, "40 53 48 83 EC 20 48 8B D9 EB 21 48 8B CB E8").GetPtr(v_ServerOperatorNew);
	Module_CheckedRVA(module, 0x706A14, "E9 1B FF FF FF CC CC CC").GetPtr(v_ServerFree);
	Module_CheckedRVA(module, 0x724A6C, "48 83 EC 28 48 85 C9 75 19 E8 ?? ?? ?? ?? C7 00 16 00 00 00").GetPtr(v_Server_msize);

	LogFunAdr("operator new (server)", v_ServerOperatorNew);
	LogFunAdr("free (server)", v_ServerFree);
	LogFunAdr("_msize (server)", v_Server_msize);
});

ON_DLL_LOAD("materialsystem_dx11.dll", VMaterialSystemMemoryBindings, [](CModule& module)
{
	Module_CheckedRVA(module, 0x113A8C, "40 53 48 83 EC 20 48 8B D9 EB 21 48 8B CB E8").GetPtr(v_MaterialSystem_OperatorNew);

	LogFunAdr("operator new (materialsystem)", v_MaterialSystem_OperatorNew);
});
