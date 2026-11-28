//=============================================================================//
//
// Purpose: Native TFO CSquirrelVM call paths and lifecycle hooks
//
//=============================================================================//
#include "core/stdafx.h"
#include "vscript/vscript.h"
#include "vscript/languages/squirrel/vsquirrel/vsquirrel.h"

namespace
{
	void (*s_RunScriptFileOrDie)(CSquirrelVM*, const char*, const char*);
	bool (*s_LoadThreadScript)(CSquirrelVM*);
	bool (*s_CompileScriptFileToStack)(CSquirrelVM*, const char*, const char*);
	bool (*s_TranslatePendingException)(CSquirrelVM*, HSQUIRRELVM);
	bool (*s_CreateInstanceOnStack)(CSquirrelVM*, ScriptClassDesc_t*, ScriptInstanceContext_t*);
	bool (*s_PushScope)(CSquirrelVM*, HSCRIPT);
	void (*s_CreateArrayInternal)(CSquirrelVM*, ScriptVariant_t&, bool);
	void (*s_CreateTableInternal)(CSquirrelVM*, ScriptVariant_t&, bool);
	SQObject* (*s_CreateClassObject)(CSquirrelVM*, SQObject*, ScriptClassDesc_t*);
	void (*s_RegisterFunctionToStack)(CSquirrelVM*, ScriptFunctionBinding_t*, ScriptClassDesc_t*);
	void (*s_OnRegisteredClass)(CSquirrelVM*, ScriptClassDesc_t*);
	void (*s_PushVariant)(CSquirrelVM*, const ScriptVariant_t&);
	bool (*s_ObjectToVariant)(CSquirrelVM*, const SQObject&, ScriptVariant_t&);
	SQInteger (*s_WriteStateBuffer)(CSquirrelVM*, const void*, SQInteger);
	SQInteger (*s_ReadStateBuffer)(CSquirrelVM*, void*, SQInteger);
}

bool CSquirrelVM::Run(const SQChar* pszCode, const SQChar* pszSourceName)
{
	return Run(pszCode, pszSourceName, true) == SCRIPT_DONE;
}

bool CSquirrelVM::RunFile(const SQChar* pszPath, const SQChar* pszSourceName)
{
	return RunFile(pszPath, pszSourceName, true) == SCRIPT_DONE;
}

ScriptStatus_t CSquirrelVM::ExecuteFunction(HSCRIPT hFunction, const ScriptVariant_t* pArgs, int nArgs,
	ScriptVariant_t* pReturn, HSCRIPT hScope)
{
	return ExecuteFunction(hFunction, pArgs, nArgs, pReturn, hScope, true);
}

void CSquirrelVM::RunScriptFileOrDie(const char* pszPath, const char* pszSourceName)
{
	s_RunScriptFileOrDie(this, pszPath, pszSourceName);
}

bool CSquirrelVM::LoadThreadScript()
{
	return s_LoadThreadScript(this);
}

bool CSquirrelVM::CompileScriptFileToStack(const char* pszPath, const char* pszSourceName)
{
	return s_CompileScriptFileToStack(this, pszPath, pszSourceName);
}

bool CSquirrelVM::TranslatePendingException(HSQUIRRELVM vm)
{
	return s_TranslatePendingException(this, vm);
}

bool CSquirrelVM::CreateInstanceOnStack(ScriptClassDesc_t* pDesc, ScriptInstanceContext_t* pContext)
{
	return s_CreateInstanceOnStack(this, pDesc, pContext);
}

bool CSquirrelVM::PushScope(HSCRIPT hScope)
{
	return s_PushScope(this, hScope);
}

void CSquirrelVM::CreateArrayInternal(ScriptVariant_t& value, bool bPersistent)
{
	s_CreateArrayInternal(this, value, bPersistent);
}

void CSquirrelVM::CreateTableInternal(ScriptVariant_t& value, bool bPersistent)
{
	s_CreateTableInternal(this, value, bPersistent);
}

SQObject* CSquirrelVM::CreateClassObject(SQObject* pResult, ScriptClassDesc_t* pDesc)
{
	return s_CreateClassObject(this, pResult, pDesc);
}

void CSquirrelVM::RegisterFunctionToStack(ScriptFunctionBinding_t* pBinding, ScriptClassDesc_t* pClass)
{
	s_RegisterFunctionToStack(this, pBinding, pClass);
}

void CSquirrelVM::OnRegisteredClass(ScriptClassDesc_t* pDesc)
{
	s_OnRegisteredClass(this, pDesc);
}

void CSquirrelVM::PushVariant(const ScriptVariant_t& value)
{
	s_PushVariant(this, value);
}

bool CSquirrelVM::ObjectToVariant(const SQObject& object, ScriptVariant_t& value)
{
	return s_ObjectToVariant(this, object, value);
}

SQInteger CSquirrelVM::WriteStateBuffer(CSquirrelVM* pVM, const void* pData, SQInteger nBytes)
{
	return s_WriteStateBuffer(pVM, pData, nBytes);
}

SQInteger CSquirrelVM::ReadStateBuffer(CSquirrelVM* pVM, void* pData, SQInteger nBytes)
{
	return s_ReadStateBuffer(pVM, pData, nBytes);
}

// Native virtual replacement body, not a pointer to its virtual dispatch thunk.
ScriptStatus_t CSquirrelVM::RunFile(CSquirrelVM* thisp, const SQChar* pszPath, const SQChar* pszSourceName, bool bWait)
{
	const bool bRootScript = pszSourceName &&
		_stricmp(pszSourceName, Script_GetRootScriptName(thisp->GetContext())) == 0;

	if (bRootScript)
	{
		Script_BeginRootScript(thisp);
	}

	const ScriptStatus_t status = CSquirrelVM__RunFile(thisp, pszPath, pszSourceName, bWait);

	if (bRootScript)
	{
		if (status != SCRIPT_DONE)
		{
			Warning(thisp->GetNativeContext(), "Root script '%s' failed to run\n", pszPath);
		}

		Script_EndRootScript(thisp, status);
	}

	return status;
}

bool CSquirrelVM::Frame(CSquirrelVM* thisp, float flSimTime, float flThreadTime, int nTick)
{
	Script_OnFrame(thisp);
	return CSquirrelVM__Frame(thisp, flSimTime, flThreadTime, nTick);
}

ON_DLL_LOAD("launcher.dll", SquirrelBindings, [](CModule&)
{
	// Private helper names below are semantic recoveries from their callers and
	// Source counterparts; docs/re/squirrel.md records behavior and ownership.
	Module_CheckedRVA(g_LauncherDll, 0x1FD30, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20").GetPtr(s_RunScriptFileOrDie);
	Module_CheckedRVA(g_LauncherDll, 0x20730, "48 89 5C 24 10 57 48 83 EC 40 48 8B 01").GetPtr(s_LoadThreadScript);
	Module_CheckedRVA(g_LauncherDll, 0x20E40, "48 8B C4 55 41 54 41 55 41 56 41 57 48 8D 68 A1").GetPtr(s_CompileScriptFileToStack);
	Module_CheckedRVA(g_LauncherDll, 0x224E0, "40 53 48 83 EC 20 8B 41 58 4C 8B C2 48 8B D9").GetPtr(s_TranslatePendingException);
	Module_CheckedRVA(g_LauncherDll, 0x22DE0, "40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF").GetPtr(s_CreateInstanceOnStack);
	Module_CheckedRVA(g_LauncherDll, 0x23640, "48 83 EC 38 48 85 D2 75 57 48 8B 51 08 8B 4A 50").GetPtr(s_PushScope);
	Module_CheckedRVA(g_LauncherDll, 0x24000, "48 8B C4 44 88 40 18 48 83 EC 68 48 89 68 10 48 89 70 20").GetPtr(s_CreateArrayInternal);
	Module_CheckedRVA(g_LauncherDll, 0x24270, "48 8B C4 44 88 40 18 48 83 EC 68 48 89 68 10 48 89 70 20").GetPtr(s_CreateTableInternal);
	Module_CheckedRVA(g_LauncherDll, 0x269E0, "40 53 41 54 41 55 41 56 48 83 EC 48").GetPtr(s_CreateClassObject);
	Module_CheckedRVA(g_LauncherDll, 0x26D20, "48 8B C4 4C 89 40 18 55 41 54 41 55 41 56 41 57").GetPtr(s_RegisterFunctionToStack);
	Module_CheckedRVA(g_LauncherDll, 0x27550, "48 8B C4 57 48 83 EC 60 48 C7 40 C8 FE FF FF FF").GetPtr(s_OnRegisteredClass);
	Module_CheckedRVA(g_LauncherDll, 0x27940, "44 88 44 24 18 48 83 EC 38 48 0F BF 42 08 83 F8 22").GetPtr(s_PushVariant);
	Module_CheckedRVA(g_LauncherDll, 0x27AA0, "48 89 5C 24 08 48 89 6C 24 18 56 57 41 56 48 83 EC 30").GetPtr(s_ObjectToVariant);
	Module_CheckedRVA(g_LauncherDll, 0x29120, "40 53 48 83 EC 20 48 8B 89 40 03 00 00 49 63 D8").GetPtr(s_WriteStateBuffer);
	Module_CheckedRVA(g_LauncherDll, 0x29140, "40 53 48 83 EC 20 48 8B 89 40 03 00 00 49 63 D8").GetPtr(s_ReadStateBuffer);
});

DECLARE_HOOK(Squirrel_CSquirrelVM_RunFile, "launcher.dll + 0x21050 : 41 54 41 55 48 83 EC 68 45 0F B6 E1 4C 8B E9", &CSquirrelVM__RunFile,
	static_cast<ScriptStatus_t (*)(CSquirrelVM*, const SQChar*, const SQChar*, bool)>(&CSquirrelVM::RunFile));
DECLARE_HOOK(Squirrel_CSquirrelVM_Frame, "launcher.dll + 0x207E0 : 40 53 48 83 EC 30 44 89 89 CC 00 00 00 48 8B D9", &CSquirrelVM__Frame,
	static_cast<bool (*)(CSquirrelVM*, float, float, int)>(&CSquirrelVM::Frame));
