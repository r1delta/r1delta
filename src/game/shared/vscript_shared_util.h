//=============================================================================//
//
// Purpose: Script argument helpers shared by the server and client natives
//
//=============================================================================//
#ifndef VSCRIPT_SHARED_UTIL_H
#define VSCRIPT_SHARED_UTIL_H
#include "vscript/vscript.h"

//-----------------------------------------------------------------------------
// Purpose: returns the native object behind a script instance on the stack
// Input  : v - the VM
//          idx - stack index of the argument
//          pszBaseScriptName - script name of a class the instance's class
//          must be or derive from ("CBaseEntity", "C_BasePlayer", ...)
// Output : the native object, or null when the argument is not an instance of
//          that class or its native object is gone
//-----------------------------------------------------------------------------
void* Script_GetNativeInstance(HSQUIRRELVM v, const SQInteger idx, const char* const pszBaseScriptName);

//-----------------------------------------------------------------------------
// Purpose: adds a raw native as a method of a class of the root table
// Input  : v - the VM
//          pszClassName - root table name of the class ("C_BasePlayer")
//          pszMethodName - name of the method
//          pfnMethod - the native; stack index 1 is the instance
//          pszTypeMask, nParamsCheck - as for Script_RegisterFunction
// Output : false when the class does not exist
//-----------------------------------------------------------------------------
bool Script_AddClassMethod(HSQUIRRELVM v, const char* const pszClassName, const char* const pszMethodName,
	const SQFUNCTION pfnMethod, const char* const pszTypeMask, const int nParamsCheck);

#endif // VSCRIPT_SHARED_UTIL_H
