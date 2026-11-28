//=============================================================================//
//
// Purpose: Player limit of the SDK's 64-player patches, shared by the
//          engine.dll, server_local.dll and client.dll patch sets
//          (docs/re/limits.md, docs/re/limits_impl.md).
//
// Every patched count, array size, bound and object size is derived from
// MAX_PLAYERS_SDK. Everything is patched in every process (client, listen
// server, dedicated server), so a client and a server always agree; kill
// replay works with the enlarged slots (its proxy client uses the last slot,
// docs/REPLAY64.md). '-noreplay' keeps its stock meaning (no replay server).
//
//=============================================================================//
#ifndef PUBLIC_ENGINE_MAXPLAYERS_H
#define PUBLIC_ENGINE_MAXPLAYERS_H
#include "tier0/platform.h"
#include <minwindef.h>

// Players a server holds with the SDK patches.
constexpr int MAX_PLAYERS_SDK = 64;

// Engine client slots: every player plus the last slot, which the engine
// reserves for the replay proxy client.
constexpr int MAX_CLIENTS_SDK = MAX_PLAYERS_SDK + 1;

// Per-player arrays of the game DLLs are indexed by entity index, 0 unused.
constexpr int MAX_PLAYER_ARRAY_SDK = MAX_PLAYERS_SDK + 1;

// Stock values of the TFO 2017 build.
constexpr int MAX_PLAYERS_STOCK = 16;                         // IServerGameClients::GetPlayerLimits max.
constexpr int MAX_PLAYER_ARRAY_STOCK = MAX_PLAYERS_STOCK + 1; // CPlayerResource / C_PlayerResource arrays.
constexpr int MAX_CLIENTS_STOCK = 19;                         // sv.m_Clients.

// Most patched immediates are sign-extended 8-bit fields.
static_assert(MAX_CLIENTS_SDK + 1 <= 127, "slot counts must fit an imm8");
static_assert(MAX_PLAYERS_SDK >= MAX_CLIENTS_STOCK, "the SDK limit must not lower the stock slot count");

// sizeof(CGameClient) in sv.m_Clients; the IClient sub-object is at +8.
constexpr size_t GAMECLIENT_SIZE = 0x2BB98;
constexpr ptrdiff_t GAMECLIENT_ICLIENT_SUBOBJECT = 8;

// Old-array guard: '-maxplayersguard' (always on in Debug builds). The pages
// wholly inside the stock client array become inaccessible and the stock
// replay server members that moved are filled and checked, so a reference the
// relocation missed faults or stops the process at once. Test-only.
bool MaxPlayers_GuardEnabled();

// Number of CGameClient objects in the server's slot array (MAX_CLIENTS_SDK).
int MaxPlayers_GetServerSlotCount();

// Players the game DLL accepts (IServerGameClients::GetPlayerLimits max,
// MAX_PLAYERS_SDK).
int MaxPlayers_GetGameMaxPlayers();


class CModule;

// Fatal error naming the module, RVA and site unless the 'nLen' bytes at
// 'nRVA' equal 'pExpected'. Used for every 64-player patch site; call it
// for each site whether or not the patch is applied, so a wrong build fails
// the same way in every mode.
void MaxPlayers_CheckBytes(const CModule& module, const uint64 nRVA, const uint8* const pExpected, const size_t nLen, const char* const pszSite);

// Writes 'nLen' bytes over the code or data at 'nRVA' (after the caller
// checked the original bytes).
void MaxPlayers_WriteBytes(const CModule& module, const uint64 nRVA, const uint8* const pBytes, const size_t nLen);

// Reserves and commits 'nSize' zeroed bytes with protection 'nProtect'
// within a 32-bit displacement of every instruction of 'module' (for data the
// module's code addresses RIP-relatively after a patch); null when no region
// is free.
uint8* MaxPlayers_AllocNearModule(const CModule& module, const size_t nSize, const DWORD nProtect);

// Both of the above.
void MaxPlayers_Patch(const CModule& module, const uint64 nRVA, const uint8* const pOld, const uint8* const pNew, const size_t nLen, const char* const pszSite);

#endif // PUBLIC_ENGINE_MAXPLAYERS_H
