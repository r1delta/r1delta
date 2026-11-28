/*
	see copyright notice in squirrel.h
*/
#include "core/stdafx.h"
#include "sqstate.h"

static SQBool(*v_RefTable__Release)(void* thisp, SQObject* obj);


SQBool RefTable::Release(SQObject& obj)
{
	return v_RefTable__Release(this, &obj);
}

ON_DLL_LOAD("launcher.dll", SquirrelStateBindings, [](CModule&)
{
	Module_CheckedRVA(g_LauncherDll, 0x51BD0, "40 57 48 83 EC 40 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 50").GetPtr(v_RefTable__Release);
	LogFunAdr("RefTable::Release", v_RefTable__Release);
});

