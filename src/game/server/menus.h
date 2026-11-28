//=============================================================================//
//
// Purpose: Server menus: the ShowMenu user message (HUD menu) and engine
//          plugin dialogs (svc_Menu), sent from script
//
//=============================================================================//
#ifndef SERVER_MENUS_H
#define SERVER_MENUS_H

struct edict_t;
class KeyValues;
class CRecipientFilter;

void Menu_SendShowMenu(CRecipientFilter& filter, unsigned int nKeys, int nSeconds, const char* pszText);
void Menu_SetInt(KeyValues* pKey, int nValue);
void Menu_SetFloat(KeyValues* pKey, float flValue);
void Menu_SendDialog(edict_t* pEdict, int nType, KeyValues* pData);




#endif // SERVER_MENUS_H
