//=============================================================================//
//
// Purpose: Usercmd processing budget (anti speedhack): every player earns one
//          tick of command time per server tick, up to a cap; commands past
//          the budget are dropped. Batched commands advance the tick base by
//          their declared sub-tick frame times.
//
//=============================================================================//
#ifndef SERVER_USERCMD_H
#define SERVER_USERCMD_H
#include "tier0/platform.h"
#include "game/server/player.h"

class CBaseEntity;
class ConVar;
class IVEngineServer;

// Native CUserCmd command-time field (308-byte command).
constexpr ptrdiff_t USERCMD_FRAMETIME_OFFSET = 160;

// Shared command-time budget used by player simulation and command execution.
void UserCmd_GrantForPlayerTick(CBasePlayer* pPlayer);
bool UserCmd_ShouldRunCommand(CBaseEntity* pPlayer, void* pUserCmd);

// The server's engine interface; IVEngineServer::IsOneCmdPerClientFrame (slot 198).
inline IVEngineServer** g_ppUserCmdEngineServer;

// Game convars the movement frame time depends on.
inline ConVar** g_ppSvCheats;
inline ConVar* g_pSvNoclipDuringPause;
inline ConVar* g_pClampPlayerFrameTime;
// Frame time clamp state of the game (base time, allowance).
inline float* g_pClampFrameTimeBase;
inline float* g_pClampFrameTimeOffset;


#endif // SERVER_USERCMD_H
