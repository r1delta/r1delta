#ifndef VSCRIPT_UI_H
#define VSCRIPT_UI_H

/* ==== VSCRIPT_UI ====================================================================================================================================================== */
// 'jnz' in the UI script function 'ClientCommand' that skips the "not
// connected to a server" script error when the client is connected.
inline CMemory g_pScriptClientCommandConnectedCheck;

// Persistent player-profile training state shared by UI and CLIENT VMs.
bool Training_GetHasEverBeenStarted();
void Training_SetHasEverBeenStarted();
bool Training_GetHasEverFinished();
void Training_SetHasEverFinished();
int Training_GetResumeChoice();
void Training_SetResumeChoice(int nResumeChoice);


#endif // VSCRIPT_UI_H
