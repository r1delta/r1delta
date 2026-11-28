//=============================================================================//
//
// Purpose: Server menus: the ShowMenu user message (HUD menu) and engine
//          plugin dialogs (svc_Menu), sent from script
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/menus.h"
#include "game/server/usermessages.h"
#include "game/server/recipientfilter.h"
#include "engine/sv_plugin.h"

// ShowMenu: short valid slots, char seconds to stay open, byte more text
// follows, string text. The client buffers chunks until 'more' is 0.
constexpr int SHOWMENU_KEYS_BITS = 16;
constexpr int SHOWMENU_TIME_BITS = 8;
constexpr int SHOWMENU_MORE_BITS = 8;
constexpr unsigned int SHOWMENU_KEYS_MASK = 0xFFFF;
constexpr unsigned int SHOWMENU_TIME_MASK = 0xFF;
constexpr size_t SHOWMENU_MAX_CHUNK = 190;

constexpr ptrdiff_t KEYVALUES_VALUE_OFFSET = 24; // int or float
constexpr ptrdiff_t KEYVALUES_TYPE_OFFSET = 40;  // byte
constexpr uint8 KEYVALUES_TYPE_INT = 2;
constexpr uint8 KEYVALUES_TYPE_FLOAT = 3;


// CServerPlugin::CreateMessage only reads its 'this' at +40 (an optional
// plugin message filter); a zeroed object means no filter, and the plugin
// argument is then only checked for null.
constexpr size_t SERVERPLUGIN_HELPERS_SIZE = 64;

//-----------------------------------------------------------------------------
// Purpose: sends one ShowMenu chunk
//-----------------------------------------------------------------------------
static bool Menu_SendShowMenuChunk(CRecipientFilter& filter, const unsigned int nKeys, const int nSeconds,
	const bool bMore, const string& svText)
{
	if (!UserMessage_Begin(filter, "ShowMenu"))
		return false;

	UserMessage_WriteBits(nKeys & SHOWMENU_KEYS_MASK, SHOWMENU_KEYS_BITS);
	UserMessage_WriteBits(static_cast<unsigned int>(nSeconds) & SHOWMENU_TIME_MASK, SHOWMENU_TIME_BITS);
	UserMessage_WriteBits(bMore ? 1 : 0, SHOWMENU_MORE_BITS);
	UserMessage_WriteString(svText.c_str());
	UserMessage_End();

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: sends menu text in chunks the client accepts, splitting after a
//          newline where possible
//-----------------------------------------------------------------------------
void Menu_SendShowMenu(CRecipientFilter& filter, const unsigned int nKeys, const int nSeconds, const char* const pszText)
{
	const size_t nLength = strlen(pszText);

	if (!nLength)
	{
		Menu_SendShowMenuChunk(filter, nKeys, nSeconds, false, "");
		return;
	}

	size_t nStart = 0;

	while (nStart < nLength)
	{
		size_t nEnd = std::min(nStart + SHOWMENU_MAX_CHUNK, nLength);

		if (nEnd < nLength)
		{
			// Break after the last newline of the chunk, if it has one.
			for (size_t i = nEnd; i > nStart; --i)
			{
				if (pszText[i - 1] == '\n')
				{
					nEnd = i;
					break;
				}
			}
		}

		if (!Menu_SendShowMenuChunk(filter, nKeys, nSeconds, nEnd < nLength, string(pszText + nStart, nEnd - nStart)))
			return;

		nStart = nEnd;
	}
}



static void Menu_SetNumber(KeyValues* const pKey, const uint8 nType, const void* const pValue)
{
	uint8* const pBytes = reinterpret_cast<uint8*>(pKey);

	memcpy(pBytes + KEYVALUES_VALUE_OFFSET, pValue, sizeof(int));
	pBytes[KEYVALUES_TYPE_OFFSET] = nType;
}

void Menu_SetInt(KeyValues* const pKey, const int nValue)
{
	Menu_SetNumber(pKey, KEYVALUES_TYPE_INT, &nValue);
}

void Menu_SetFloat(KeyValues* const pKey, const float flValue)
{
	Menu_SetNumber(pKey, KEYVALUES_TYPE_FLOAT, &flValue);
}

//-----------------------------------------------------------------------------
// Purpose: sends an engine plugin dialog using its native helper object
//-----------------------------------------------------------------------------
void Menu_SendDialog(edict_t* const pEdict, const int nType, KeyValues* const pData)
{
	uint8 helpers[SERVERPLUGIN_HELPERS_SIZE] = {};
	CServerPlugin::CreateMessage(helpers, pEdict, nType, pData, helpers);
}




