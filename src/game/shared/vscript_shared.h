//=============================================================================//
//
// Purpose: Registration of game script natives shared across VM contexts.
//
//=============================================================================//
#ifndef VSCRIPT_SHARED_H
#define VSCRIPT_SHARED_H

class CSquirrelVM;

// Invoked by persistent-data initialization before the VMs run their roots.
void PData_RegisterServerNatives(CSquirrelVM* const s);
void PData_RegisterClientNatives(CSquirrelVM* const s);
void ScriptSyncParity_RegisterServerNatives(CSquirrelVM* const s);
void ScriptSyncParity_RegisterClientNatives(CSquirrelVM* const s);

#endif // VSCRIPT_SHARED_H
