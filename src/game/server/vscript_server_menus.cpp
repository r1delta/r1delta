//=============================================================================//
//
// Purpose: Expose native server menus to the VScript API
//
//=============================================================================//
#include "core/stdafx.h"
#include <charconv>
#include "vscript/vscript.h"
#include "game/server/menus.h"
#include "game/server/usermessages.h"
#include "game/server/recipientfilter.h"
#include "game/server/vscript_server_util.h"
#include "tier1/KeyValues.h"

// Plugin dialog types (DIALOG_MSG, DIALOG_MENU, DIALOG_TEXT, DIALOG_ENTRY).
constexpr SQInteger MENU_TYPE_MIN = 0;
constexpr SQInteger MENU_TYPE_MAX = 3;
constexpr int MENU_KV_MAX_DEPTH = 32;

//-----------------------------------------------------------------------------
// Purpose: shows a HUD menu
// Input  : recipients (entity, array of entities or true for all), text,
//          keysMask (valid number keys), secondsToStayOpen
//-----------------------------------------------------------------------------
static SQInteger ServerScript_SendShowMenu(HSQUIRRELVM v)
{
	const SQChar* pszText = nullptr;
	SQInteger nKeys = 0;
	SQInteger nSeconds = 0;

	if (SQ_FAILED(sq_getstring(v, 3, &pszText)))
		return sq_throwerror(v, "text required");
	if (SQ_FAILED(sq_getinteger(v, 4, &nKeys)))
		return sq_throwerror(v, "keysMask required");
	if (SQ_FAILED(sq_getinteger(v, 5, &nSeconds)))
		return sq_throwerror(v, "secondsToStayOpen required");

	CRecipientFilter filter;
	filter.MakeReliable();

	if (!Script_AddRecipients(v, 2, filter))
		return SQ_ERROR;

	Menu_SendShowMenu(filter, static_cast<unsigned int>(nKeys), nSeconds, pszText);
	return 0;
}

//-----------------------------------------------------------------------------
// Purpose: copies a script table (string keys; bool, int, float, string or
//          table values) into a KeyValues
// Output : false after raising a script error
//-----------------------------------------------------------------------------
static bool Menu_TableToKeyValues(HSQUIRRELVM v, const SQInteger idx, KeyValues* const pKeyValues, const int nDepth = 0)
{
	if (nDepth >= MENU_KV_MAX_DEPTH)
	{
		sq_throwerror(v, "Menu table nesting too deep");
		return false;
	}

	sq_push(v, idx);
	sq_pushnull(v);

	// Stack: table, iterator, key, value.
	while (SQ_SUCCEEDED(sq_next(v, -2)))
	{
		const SQChar* pszKey = nullptr;

		if (sq_gettype(v, -2) != OT_STRING || SQ_FAILED(sq_getstring(v, -2, &pszKey)))
		{
			sq_pop(v, 4);
			sq_throwerror(v, "Table keys must be strings");
			return false;
		}

		KeyValues* const pKey = pKeyValues->FindKey(pszKey, true);

		switch (sq_gettype(v, -1))
		{
		case OT_BOOL:
		{
			SQBool bValue = SQFalse;
			sq_getbool(v, -1, &bValue);
			const int nValue = bValue ? 1 : 0;
			Menu_SetInt(pKey, nValue);
			break;
		}
		case OT_INTEGER:
		{
			SQInteger nValue = 0;
			sq_getinteger(v, -1, &nValue);
			const int nInt = static_cast<int>(nValue);
			Menu_SetInt(pKey, nInt);
			break;
		}
		case OT_FLOAT:
		{
			SQFloat flValue = 0.0f;
			sq_getfloat(v, -1, &flValue);
			const float flFloat = static_cast<float>(flValue);
			Menu_SetFloat(pKey, flFloat);
			break;
		}
		case OT_STRING:
		{
			const SQChar* pszValue = nullptr;
			sq_getstring(v, -1, &pszValue);
			pKey->SetStringValue(pszValue);
			break;
		}
		case OT_TABLE:
		{
			if (!Menu_TableToKeyValues(v, sq_gettop(v), pKey, nDepth + 1))
			{
				sq_pop(v, 4);
				return false;
			}
			break;
		}
		default:
			sq_pop(v, 4);
			sq_throwerror(v, "Unknown value type in table");
			return false;
		}

		sq_pop(v, 2);
	}

	sq_pop(v, 2);
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: shows an engine plugin dialog to a player
// Input  : player, type (0 message, 1 menu, 2 text, 3 entry), data table
//-----------------------------------------------------------------------------
static SQInteger ServerScript_SendMenu(HSQUIRRELVM v)
{
	CBaseEntity* const pPlayer = Script_GetServerEntity(v, 2);

	if (!pPlayer)
		return sq_throwerror(v, "Passed instance is not a valid entity");

	// The type mask declares the type a string ("0" to "3"); integers are
	// read as well for callers that bypass the check.
	SQInteger nType = -1;

	if (sq_gettype(v, 3) == OT_STRING)
	{
		const SQChar* pszType = nullptr;
		sq_getstring(v, 3, &pszType);

		const char* const pszEnd = pszType + strlen(pszType);
		const std::from_chars_result result = std::from_chars(pszType, pszEnd, nType);

		if (result.ec != std::errc() || result.ptr != pszEnd)
			nType = -1;
	}
	else
	{
		sq_getinteger(v, 3, &nType);
	}

	if (nType < MENU_TYPE_MIN || nType > MENU_TYPE_MAX)
		return sq_throwerror(v, "Invalid menu type [0-3]");

	if (sq_gettype(v, 4) != OT_TABLE)
		return sq_throwerror(v, "Invalid data type, need table for KV data");

	const int nSlot = UTIL_GetPlayerSlot(pPlayer);
	edict_t* const pEdict = UTIL_EdictOfIndex(nSlot + 1);

	if (nSlot < 0 || !pEdict)
		return sq_throwerror(v, "Passed entity is not a player");

	KeyValues* const pData = KeyValues::Create("menu");

	if (!Menu_TableToKeyValues(v, 4, pData))
	{
		KeyValues::deleteThis(pData);
		return SQ_ERROR;
	}

	Menu_SendDialog(pEdict, static_cast<int>(nType), pData);

	KeyValues::deleteThis(pData);
	return 0;
}

//-----------------------------------------------------------------------------
// Purpose: registers the menu natives in the server VM
//-----------------------------------------------------------------------------
static void Menus_RegisterServerFunctions(CSquirrelVM* const s)
{
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, SendShowMenu, "Shows a HUD menu to an entity, an array of entities or every player (true)",
		"void", "var recipients, string text, int keysMask, int secondsToStayOpen", ".Isii", 5);
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, SendMenu, "Shows an engine dialog (0 message, 1 menu, 2 text, 3 entry) built from a table",
		"void", "entity player, int type, table data", ".Ist", 4);
}
ON_DLL_LOAD("engine.dll", VServerMenusCallbacks, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::SERVER, &Menus_RegisterServerFunctions);
});
