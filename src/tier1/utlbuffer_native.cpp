#include "core/stdafx.h"
#include "tier1/utlbuffer.h"

// Keep native module registrations out of the portable buffer object.
ON_DLL_LOAD("engine.dll", VUtlBufferBindings, [](CModule& module)
{
	Module_CheckedRVA(module, 0x0D00A0, "48 89 5C 24 18 89 54 24 10 57 48 83 EC 20 F6 41 28 01").GetPtr(CUtlBuffer__PutInt);
	Module_CheckedRVA(module, 0x27AFF0, "48 89 54 24 10 4C 89 44 24 18 4C 89 4C 24 20 48 83 EC 28").GetPtr(CUtlBuffer__Printf);
	Module_CheckedRVA(module, 0x27AD00, "48 89 5C 24 10 57 48 83 EC 20 0F B6 41 29 48 8B DA 48 8B F9").GetPtr(CUtlBuffer__PutString);
	Module_CheckedRVA(module, 0x095DA0, "48 89 5C 24 08 57 48 83 EC 20 F6 41 29 01 0F B6 FA 48 8B D9").GetPtr(CUtlBuffer__PutChar);
	LogFunAdr("CUtlBuffer::PutInt", CUtlBuffer__PutInt);
	LogFunAdr("CUtlBuffer::Printf", CUtlBuffer__Printf);
	LogFunAdr("CUtlBuffer::PutString", CUtlBuffer__PutString);
	LogFunAdr("CUtlBuffer::PutChar", CUtlBuffer__PutChar);
});

void CUtlBuffer::SetExternalBuffer(CUtlBuffer* pBuffer, void* pMemory, int64 nSize, int64 nInitialPut, int nFlags)
{
	CUtlBuffer__SetExternalBuffer(pBuffer, pMemory, nSize, nInitialPut, nFlags);
}

ON_DLL_LOAD("materialsystem_dx11.dll", UtlBufferMaterialBindings, [](CModule& module)
{
	Module_CheckedRVA(module, 0x100E30, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20").GetPtr(CUtlBuffer__SetExternalBuffer);
	LogFunAdr("CUtlBuffer::SetExternalBuffer", CUtlBuffer__SetExternalBuffer);
});
