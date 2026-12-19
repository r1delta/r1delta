//=============================================================================//
//
// Purpose: Composable Squirrel mod hooks/extensions: pre/post hooks on root
//          script functions (including CodeCallback_* events) by name, in
//          deterministic priority/mod-id order, without replacing base files.
//
//=============================================================================//
#ifndef VSCRIPT_HOOKS_H
#define VSCRIPT_HOOKS_H

#include "vscript/languages/squirrel/vsquirrel/vsquirrel.h"

// Lifecycle called by vscript.cpp (per context VM create/destroy/frame).
void ScriptHooks_OnVMCreated(CSquirrelVM* s);
void ScriptHooks_OnVMDestroyed(CSquirrelVM* s);
void ScriptHooks_OnFrame(CSquirrelVM* s);

#endif // VSCRIPT_HOOKS_H
