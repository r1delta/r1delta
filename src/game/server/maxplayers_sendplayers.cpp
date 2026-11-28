//=============================================================================//
//
// Purpose: SendAllPlayersToPrivateMatch (0x5AA130), SendAllPlayersToCoopMatch
//          (0x5AA300) and SendAllPlayersToMatchmaking (0x5AA460) for
//          MAX_PLAYERS_SDK players. Reimplemented from their disassembly; the
//          only change is the size of the edict list.
//
//=============================================================================//
#include "core/stdafx.h"
#include <algorithm>
#include "game/server/maxplayers_server.h"

// CBasePlayer: the replay proxy (script method IsReplay, 0xC1740).
constexpr ptrdiff_t SENDPLAYERS_PLAYER_IS_REPLAY_OFFSET = 0x13AD;

// One edict per client slot at most (entity indices 1..maxClients).
struct SendPlayersList_t
{
	edict_t* edicts[MAX_CLIENTS_SDK];
	int nCount;
};

//-----------------------------------------------------------------------------
// Purpose: the natives' common loop: the edicts of the players on entity
//          indices 1..maxClients that are not the replay proxy
//-----------------------------------------------------------------------------
static void SendPlayers_Collect(SendPlayersList_t& list)
{
	list.nCount = 0;

	for (int i = 1; i <= std::min((*g_ppServerGameGlobals)->maxClients, MAX_CLIENTS_SDK); i++)
	{
		CBaseEntity* const pEntity = SvMaxPlayers_PlayerByIndex(i);

		if (!pEntity || !pEntity->IsPlayer())
			continue;

		// ToBasePlayer: the game asks IsPlayer a second time.
		if (!pEntity->IsPlayer())
			continue;

		if (*(reinterpret_cast<const uint8*>(pEntity) + SENDPLAYERS_PLAYER_IS_REPLAY_OFFSET) != 0)
			continue;

		list.edicts[list.nCount++] = SvMaxPlayers_EntityEdict(pEntity);
	}
}

// Unconditional: the list covers every client slot in either mode.
DECLARE_HOOK(SendAllPlayersToPrivateMatch, "server_local.dll + 0x5AA130 : 4C 8B DC 55 57 48 81 EC C8 00 00 00 48 8B 05 7D 6F 68 00 33 ED",
	[](auto&) -> void
{
	SendPlayersList_t list;
	SendPlayers_Collect(list);

	if (list.nCount > 0)
	{
		UTIL_GetServerEngine()->SendPlayersToPrivateMatch(list.nCount, list.edicts);
	}
});

DECLARE_HOOK(SendAllPlayersToCoopMatch, "server_local.dll + 0x5AA300 : 88 54 24 10 4C 8B DC 55 57 41 54 41 55 48 81 EC D8 00 00 00",
	[](auto&, const char* pszArg, bool bArg) -> void
{
	SendPlayersList_t list;
	SendPlayers_Collect(list);

	if (list.nCount > 0)
	{
		UTIL_GetServerEngine()->SendPlayersToCoopMatch(list.nCount, list.edicts, pszArg, bArg);
	}
});

DECLARE_HOOK(SendAllPlayersToMatchmaking, "server_local.dll + 0x5AA460 : 4C 8B DC 55 57 48 81 EC C8 00 00 00 48 8B 05 4D 6C 68 00 33 ED",
	[](auto&) -> void
{
	SendPlayersList_t list;
	SendPlayers_Collect(list);

	if (list.nCount > 0)
	{
		UTIL_GetServerEngine()->SendPlayersToMatchmaking(list.nCount, list.edicts);
	}
});
