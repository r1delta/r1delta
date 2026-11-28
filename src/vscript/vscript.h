#ifndef VSCRIPT_H
#define VSCRIPT_H
#include "vscript/languages/squirrel_re/include/squirrel.h"
#include "vscript/languages/squirrel_re/include/sqstate.h"
#include "vscript/languages/squirrel_re/include/sqvm.h"
#include "vscript/languages/squirrel/vsquirrel/vsquirrel.h"
#include "vscript/ivscript.h"

//-----------------------------------------------------------------------------
// VM access
//-----------------------------------------------------------------------------
// The VM of a context, or null while it does not exist. The SERVER and CLIENT
// VMs exist while a level is loaded, the UI VM from client start on.
CSquirrelVM* Script_GetScriptHandle(const SQCONTEXT context);

// True when the calling thread is the one that created (and runs) the VM.
bool Script_IsOnVMThread(const SQCONTEXT context);

//-----------------------------------------------------------------------------
// Running code
//-----------------------------------------------------------------------------
// Compiles and runs a chunk of code in a context with the root table as
// 'this'. Errors are reported but never fatal. Called from another thread,
// the code is queued and runs at the VM's next frame on its own thread.
void Script_Execute(const SQChar* const pszCode, const SQCONTEXT context);

// Calls a script function of the root table without arguments or with the
// given ones; must be called on the VM's thread. False when the VM or the
// function does not exist or the call failed.
bool Script_CallRootFunction(const SQCONTEXT context, const SQChar* const pszFunction,
	const ScriptVariant_t* const pArgs = nullptr, const int nArgs = 0);

//-----------------------------------------------------------------------------
// Native functions
//
// Natives are raw squirrel functions: they read their arguments from the
// stack (1 is 'this', 2 the first argument), push at most one result and
// return the number of results pushed, or an error through sq_throwerror.
// The VM checks the arguments against the type mask before the call
// (sq_setparamscheck); 'nParamsCheck' counts 'this', a negative value means
// "at least that many".
//
// Register them from a callback added with Script_AddRegisterCallback. The
// callbacks of a context run each time its VM is created, after the game
// registered its own natives and right before the context's root script
// (vscript_server.nut, vscript_client.nut, vscript_ui.nut) runs.
//-----------------------------------------------------------------------------
typedef void(*ScriptRegisterCallback_t)(CSquirrelVM* const s);
void Script_AddRegisterCallback(const SQCONTEXT context, const ScriptRegisterCallback_t pfnCallback);

// Runs on the owning VM thread before native shutdown destroys the VM. The
// context's live handle is already cleared; use the supplied VM for cleanup.
typedef void(*ScriptDestroyCallback_t)(CSquirrelVM* const s);
void Script_AddDestroyCallback(const SQCONTEXT context, const ScriptDestroyCallback_t pfnCallback);

// pszReturnType and pszParameters are documentation ("bool", "( string name )").
void Script_RegisterFunction(CSquirrelVM* const s, const SQChar* const pszScriptName, const SQChar* const pszNativeName,
	const SQChar* const pszHelpString, const SQChar* const pszReturnType, const SQChar* const pszParameters,
	const SQChar* const pszTypeMask, const int nParamsCheck, const SQFUNCTION pfnFunction);

void Script_RegisterConstant(CSquirrelVM* const s, const SQChar* const pszName, const SQInteger nValue);

// Registers 'Script_<functionName>' under the script name 'functionName'.
#define DEFINE_SCRIPTFUNC_NAMED(s, functionName, helpString, returnType, parameters, typeMask, paramsCheck) \
	Script_RegisterFunction(s, #functionName, "Script_" #functionName, helpString, returnType, parameters, typeMask, paramsCheck, Script_##functionName)

#define DEFINE_SERVER_SCRIPTFUNC_NAMED(s, functionName, helpString, returnType, parameters, typeMask, paramsCheck) \
	Script_RegisterFunction(s, #functionName, "ServerScript_" #functionName, helpString, returnType, parameters, typeMask, paramsCheck, ServerScript_##functionName)

#define DEFINE_CLIENT_SCRIPTFUNC_NAMED(s, functionName, helpString, returnType, parameters, typeMask, paramsCheck) \
	Script_RegisterFunction(s, #functionName, "ClientScript_" #functionName, helpString, returnType, parameters, typeMask, paramsCheck, ClientScript_##functionName)

#define DEFINE_UI_SCRIPTFUNC_NAMED(s, functionName, helpString, returnType, parameters, typeMask, paramsCheck) \
	Script_RegisterFunction(s, #functionName, "UIScript_" #functionName, helpString, returnType, parameters, typeMask, paramsCheck, UIScript_##functionName)

//-----------------------------------------------------------------------------
// VM lifecycle (called by scriptmanager.cpp, vsquirrel.cpp and native init hooks)
//-----------------------------------------------------------------------------
void Script_OnVMCreated(CSquirrelVM* const s);
void Script_OnVMDestroyed(CSquirrelVM* const s);
void Script_BeginRootScript(CSquirrelVM* const s);
void Script_EndRootScript(CSquirrelVM* const s, const ScriptStatus_t status);
void Script_OnFrame(CSquirrelVM* const s);

// Root script file name ("vscript_server.nut", ...) of a context.
const SQChar* Script_GetRootScriptName(const SQCONTEXT context);

// Called only after native context initialization has completed, including
// _mapspawn / _cl_mapspawn for level VMs. Runs once after a successful root.
void Script_OnVMInitialized(CSquirrelVM* const s);

// Runs scripts/vscripts/autorun/<sv_|cl_|ui_>*.nut in the VM (vscript_autorun.cpp).
void Script_RunAutorunScripts(CSquirrelVM* const s);

#endif // VSCRIPT_H
