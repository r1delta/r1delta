//=============================================================================//
//
// Purpose: Server commands: noclip, and key/value pairs for ent_create.
//          (ent_fire from the dedicated console is engine/host_cmd.cpp.)
//
//=============================================================================//
#ifndef SERVER_COMMANDS_H
#define SERVER_COMMANDS_H

class CBaseEntity;
class CCommand;

/* ==== COMMANDS ======================================================================================================================================================== */
inline void(*v_EnableNoClip)(CBaseEntity* thisptr);
inline void(*v_ClientPrint)(CBaseEntity* pPlayer, int nDest, const char* pszMessage);

// Apply the active ent_create command's key/value pairs before DispatchSpawn.
void EntCreate_ApplyKeyValues(CBaseEntity* pEntity, const void* pReturnAddress);


#endif // SERVER_COMMANDS_H
