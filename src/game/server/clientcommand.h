//=============================================================================//
//
// Purpose: Server client command fallback chain. The SDK's wpatch makes the
//          server's client command dispatch (server_local.dll+0xDAE10) skip
//          its built-in command compares and the game rules handler once the
//          script handler declined, so only script-registered commands ran.
//          The chain below gives back the commands the game needs: player
//          commands, the voice manager's and 'resetidletimer'.
//          Addresses: docs/re/server_gaps.md.
//
//=============================================================================//
#ifndef CLIENTCOMMAND_H
#define CLIENTCOMMAND_H

class CBaseEntity;
class CCommand;
class CVoiceGameMgr;

// Callback of the 'resetidletimer' ConCommand; uses the command client the engine set.
inline void(*v_CC_ResetIdleTimer)(void);


#endif // CLIENTCOMMAND_H
