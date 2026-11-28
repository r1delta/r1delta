//=============================================================================//
//
// Purpose: Player and entity helpers for the SDK's server script natives
//
//=============================================================================//
#ifndef VSCRIPT_SERVER_UTIL_H
#define VSCRIPT_SERVER_UTIL_H
#include "game/server/util_server.h"
#include "game/shared/vscript_shared_util.h"

class CRecipientFilter;

// Script class name of every server entity class.
constexpr const char* SERVER_ENTITY_SCRIPT_CLASS = "CBaseEntity";

//-----------------------------------------------------------------------------
// Purpose: returns the server entity of a script instance argument, or null
//          when the argument is not a live entity
//-----------------------------------------------------------------------------
inline CBaseEntity* Script_GetServerEntity(HSQUIRRELVM v, const SQInteger idx)
{
	return static_cast<CBaseEntity*>(Script_GetNativeInstance(v, idx, SERVER_ENTITY_SCRIPT_CLASS));
}


//-----------------------------------------------------------------------------
// Purpose: adds the recipients a script argument names to a filter: true for
//          every player, a player entity, or an array of player entities
// Output : false after raising a script error for an invalid argument
//-----------------------------------------------------------------------------
bool Script_AddRecipients(HSQUIRRELVM v, const SQInteger idx, CRecipientFilter& filter);

#endif // VSCRIPT_SERVER_UTIL_H
