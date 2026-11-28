//=============================================================================//
//
// Purpose: FFA (free for all) targeting state and the ownership resolution
//          used by the server and client bridges. Engine free: the module
//          specific entity accessors come in through FfaEntityApi_t.
//
//=============================================================================//
#ifndef FFA_TARGETING_H
#define FFA_TARGETING_H
#include "tier0/platform.h"
#include "game/shared/ffa_targeting_logic.h"

//-----------------------------------------------------------------------------
// FFA state, set by the script native R1Delta_SetFFABased of each VM and
// reset when that VM is created.
//-----------------------------------------------------------------------------
void FFA_SetServerFfaBased(const bool bEnabled);
void FFA_SetClientFfaBased(const bool bEnabled);
bool FFA_IsServerFfaBased();
bool FFA_IsClientFfaBased();

//-----------------------------------------------------------------------------
// Entity accessors of one game module.
//-----------------------------------------------------------------------------
struct FfaEntityApi_t
{
	bool (*pfnIsPlayer)(void* pEntity);
	void* (*pfnGetBossPlayer)(void* pEntity);
	void* (*pfnGetOwner)(void* pEntity);
	bool (*pfnIsAlive)(void* pEntity);
};

// Server observer target fields (CBasePlayer).
constexpr ptrdiff_t FFA_PLAYER_OBSERVER_MODE_OFFSET = 0x161C; // int, 0 when not observing
constexpr ptrdiff_t FFA_PLAYER_ACTIVE_OFFSET = 0x1640;        // bool

// True when the entity's vtable says it is a player.
bool FFA_IsPlayer(const FfaEntityApi_t& api, void* const pEntity);

// The player that owns an entity (itself, its boss player or up its owner
// chain), or null.
void* FFA_ResolveOwningPlayer(const FfaEntityApi_t& api, void* const pEntity);

//-----------------------------------------------------------------------------
// Purpose: relation of two entities by their owning players
// Input  : bFfaBased - FFA state of the calling module
//          bRequireLiveOwners - distinct owners only count as hostile while
//          both are alive
//-----------------------------------------------------------------------------
FfaOwnerRelation FFA_ResolveRelation(const FfaEntityApi_t& api, const bool bFfaBased,
	void* const pFirst, void* const pSecond, const bool bRequireLiveOwners);

//-----------------------------------------------------------------------------
// Purpose: whether a same-faction rule would wrongly hide a player from an
//          observer in FFA modes: both players, distinct, and the candidate
//          active and not observing itself
//-----------------------------------------------------------------------------
bool FFA_IsValidObserverTarget(const FfaEntityApi_t& api, const bool bFfaBased,
	void* const pObserver, void* const pCandidate);

#endif // FFA_TARGETING_H
