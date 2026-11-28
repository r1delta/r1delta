//=============================================================================//
//
// Purpose: Player and entity helpers for the SDK's server script natives
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/vscript_server_util.h"
#include "game/server/usermessages.h"
#include "game/server/recipientfilter.h"
#include "edict.h"


//-----------------------------------------------------------------------------
// Purpose: adds the recipients a script argument names to a filter
//-----------------------------------------------------------------------------
bool Script_AddRecipients(HSQUIRRELVM v, const SQInteger idx, CRecipientFilter& filter)
{
	switch (sq_gettype(v, idx))
	{
	case OT_BOOL:
	{
		SQBool bAll = SQFalse;
		sq_getbool(v, idx, &bAll);

		if (bAll)
			filter.AddAllPlayers();

		return true;
	}
	case OT_INSTANCE:
	{
		CBaseEntity* const pEntity = Script_GetServerEntity(v, idx);

		if (!pEntity)
		{
			sq_throwerror(v, "Passed instance is not a valid entity");
			return false;
		}

		filter.AddRecipient(pEntity);
		return true;
	}
	case OT_ARRAY:
	{
		sq_push(v, idx);
		sq_pushnull(v);

		// Stack: array, iterator, key, value.
		while (SQ_SUCCEEDED(sq_next(v, -2)))
		{
			CBaseEntity* const pEntity = sq_gettype(v, -1) == OT_INSTANCE ? Script_GetServerEntity(v, -1) : nullptr;

			if (!pEntity)
			{
				sq_pop(v, 4);
				sq_throwerror(v, "Array element is not a valid entity");
				return false;
			}

			filter.AddRecipient(pEntity);
			sq_pop(v, 2);
		}

		sq_pop(v, 2);
		return true;
	}
	default:
		sq_throwerror(v, "Recipients must be an entity, an array of entities, or true for all players");
		return false;
	}
}
