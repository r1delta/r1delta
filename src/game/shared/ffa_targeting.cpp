//=============================================================================//
//
// Purpose: FFA (free for all) targeting state and the ownership resolution
//          used by the server and client bridges
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/shared/ffa_targeting.h"

#include <atomic>

static std::atomic<bool> s_bServerFfaBased = false;
static std::atomic<bool> s_bClientFfaBased = false;

void FFA_SetServerFfaBased(const bool bEnabled)
{
	s_bServerFfaBased = bEnabled;
}

void FFA_SetClientFfaBased(const bool bEnabled)
{
	s_bClientFfaBased = bEnabled;
}

bool FFA_IsServerFfaBased()
{
	return s_bServerFfaBased;
}

bool FFA_IsClientFfaBased()
{
	return s_bClientFfaBased;
}

//-----------------------------------------------------------------------------
// Purpose: true when the entity's vtable says it is a player
//-----------------------------------------------------------------------------
bool FFA_IsPlayer(const FfaEntityApi_t& api, void* const pEntity)
{
	if (!pEntity)
		return false;

	return api.pfnIsPlayer(pEntity);
}

//-----------------------------------------------------------------------------
// Purpose: the player that owns an entity, or null
//-----------------------------------------------------------------------------
void* FFA_ResolveOwningPlayer(const FfaEntityApi_t& api, void* const pEntity)
{
	return ResolveOwningPlayer(pEntity,
		[&api](void* pCurrent) { return FFA_IsPlayer(api, pCurrent); },
		[&api](void* pCurrent) { return api.pfnGetBossPlayer(pCurrent); },
		[&api](void* pCurrent) { return api.pfnGetOwner(pCurrent); });
}

//-----------------------------------------------------------------------------
// Purpose: relation of two entities by their owning players
//-----------------------------------------------------------------------------
FfaOwnerRelation FFA_ResolveRelation(const FfaEntityApi_t& api, const bool bFfaBased,
	void* const pFirst, void* const pSecond, const bool bRequireLiveOwners)
{
	if (!bFfaBased || !pFirst || !pSecond)
		return FfaOwnerRelation::Native;

	void* const pFirstOwner = FFA_ResolveOwningPlayer(api, pFirst);
	void* const pSecondOwner = FFA_ResolveOwningPlayer(api, pSecond);

	const bool bFirstAlive = !bRequireLiveOwners || (pFirstOwner && api.pfnIsAlive(pFirstOwner));
	const bool bSecondAlive = !bRequireLiveOwners || (pSecondOwner && api.pfnIsAlive(pSecondOwner));

	return ResolveFfaOwnerRelation(
		bFfaBased,
		pFirstOwner != nullptr,
		bFirstAlive,
		pSecondOwner != nullptr,
		bSecondAlive,
		pFirstOwner == pSecondOwner,
		bRequireLiveOwners);
}

//-----------------------------------------------------------------------------
// Purpose: whether FFA lets an observer watch a player of its own faction
//-----------------------------------------------------------------------------
bool FFA_IsValidObserverTarget(const FfaEntityApi_t& api, const bool bFfaBased,
	void* const pObserver, void* const pCandidate)
{
	if (!bFfaBased || !pObserver || !pCandidate || pObserver == pCandidate)
		return false;

	const bool bObserverIsPlayer = FFA_IsPlayer(api, pObserver);
	const bool bCandidateIsPlayer = FFA_IsPlayer(api, pCandidate);

	if (!bObserverIsPlayer || !bCandidateIsPlayer)
		return false;

	const uint8* const pCandidateBytes = static_cast<const uint8*>(pCandidate);
	const bool bObserverModeZero = *reinterpret_cast<const int*>(pCandidateBytes + FFA_PLAYER_OBSERVER_MODE_OFFSET) == 0;
	const bool bActive = pCandidateBytes[FFA_PLAYER_ACTIVE_OFFSET] != 0;

	return ShouldAcceptObserverTarget(false, bFfaBased, bObserverIsPlayer, bCandidateIsPlayer,
		false, bObserverModeZero, bActive);
}
