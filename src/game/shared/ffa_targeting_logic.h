//=============================================================================//
//
// Purpose: Decisions of the FFA (free for all) targeting rules. In FFA modes
//          every player is on their own even though the engine puts them in
//          the two factions; these rules say when ownership overrides the
//          engine's team comparison. Engine free, unit tested.
//
//=============================================================================//
#ifndef FFA_TARGETING_LOGIC_H
#define FFA_TARGETING_LOGIC_H

constexpr int FFA_FRIENDLY_MINIMAP_CLASSIFICATION = 0;
constexpr int FFA_ENEMY_MINIMAP_CLASSIFICATION = 1;

// Gameplay factions of the engine (TEAM_IMC, TEAM_MILITIA).
constexpr int FFA_FIRST_GAMEPLAY_TEAM = 2;
constexpr int FFA_SECOND_GAMEPLAY_TEAM = 3;

// Entities whose owner chain is longer are left to the engine.
constexpr int FFA_MAX_OWNER_DEPTH = 4;

constexpr bool AreOpposingFfaPlayers(
	const bool bFfaBased,
	const bool bFirstIsPlayer,
	const bool bSecondIsPlayer,
	const bool bSameEntity) noexcept
{
	return bFfaBased && bFirstIsPlayer && bSecondIsPlayer && !bSameEntity;
}

enum class FfaOwnerRelation : unsigned char
{
	Native,   // Keep the engine's team comparison.
	Friendly, // Same owning player.
	Hostile   // Different owning players.
};

constexpr FfaOwnerRelation ResolveFfaOwnerRelation(
	const bool bFfaBased,
	const bool bFirstHasPlayerOwner,
	const bool bFirstOwnerIsAlive,
	const bool bSecondHasPlayerOwner,
	const bool bSecondOwnerIsAlive,
	const bool bSamePlayerOwner,
	const bool bRequireLiveOwners) noexcept
{
	if (!bFfaBased || !bFirstHasPlayerOwner || !bSecondHasPlayerOwner)
		return FfaOwnerRelation::Native;
	if (bSamePlayerOwner)
		return FfaOwnerRelation::Friendly;
	if (bRequireLiveOwners && (!bFirstOwnerIsAlive || !bSecondOwnerIsAlive))
		return FfaOwnerRelation::Native;

	return FfaOwnerRelation::Hostile;
}

//-----------------------------------------------------------------------------
// Purpose: walks from an entity to the player that owns it: the entity
//          itself, its boss player, or the first player up its owner chain
//-----------------------------------------------------------------------------
template <typename IsPlayer, typename GetBossPlayer, typename GetOwner>
void* ResolveOwningPlayer(
	void* pEntity,
	IsPlayer&& isPlayer,
	GetBossPlayer&& getBossPlayer,
	GetOwner&& getOwner)
{
	void* pCurrent = pEntity;

	for (int nDepth = 0; nDepth < FFA_MAX_OWNER_DEPTH && pCurrent; ++nDepth)
	{
		if (isPlayer(pCurrent))
			return pCurrent;

		void* const pBossPlayer = getBossPlayer(pCurrent);

		if (pBossPlayer && isPlayer(pBossPlayer))
			return pBossPlayer;

		void* const pOwner = getOwner(pCurrent);

		if (!pOwner || pOwner == pCurrent)
			break;

		pCurrent = pOwner;
	}

	return nullptr;
}

constexpr bool ShouldAcceptSmartAmmoTarget(
	const bool bTeamsDiffer,
	const bool bFfaBased,
	const bool bCandidateHasPlayerOwner,
	const bool bCandidateOwnerIsAlive,
	const bool bAttackerHasPlayerOwner,
	const bool bAttackerOwnerIsAlive,
	const bool bSamePlayerOwner) noexcept
{
	const FfaOwnerRelation relation = ResolveFfaOwnerRelation(
		bFfaBased,
		bCandidateHasPlayerOwner,
		bCandidateOwnerIsAlive,
		bAttackerHasPlayerOwner,
		bAttackerOwnerIsAlive,
		bSamePlayerOwner,
		true);

	if (relation == FfaOwnerRelation::Friendly)
		return false;
	if (relation == FfaOwnerRelation::Hostile)
		return true;

	return bTeamsDiffer;
}

constexpr bool ShouldAcceptObserverTarget(
	const bool bNativeTeamsEqual,
	const bool bFfaBased,
	const bool bObserverIsPlayer,
	const bool bCandidateIsPlayer,
	const bool bSameEntity,
	const bool bCandidateObserverModeZero,
	const bool bCandidateActive) noexcept
{
	return bNativeTeamsEqual
		|| (bFfaBased
			&& bObserverIsPlayer
			&& bCandidateIsPlayer
			&& !bSameEntity
			&& bCandidateObserverModeZero
			&& bCandidateActive);
}

constexpr bool ShouldRouteTeamChatToSenderOnly(
	const bool bFfaBased,
	const bool bTeamChat) noexcept
{
	return bFfaBased && bTeamChat;
}

constexpr bool ShouldSuppressGameplayVoice(
	const bool bFfaBased,
	const bool bAllTalkEnabled,
	const int nSenderTeam) noexcept
{
	return bFfaBased
		&& !bAllTalkEnabled
		&& (nSenderTeam == FFA_FIRST_GAMEPLAY_TEAM || nSenderTeam == FFA_SECOND_GAMEPLAY_TEAM);
}

constexpr int ResolveMinimapClassification(
	const int nOriginalClassification,
	const bool bFfaBased,
	const bool bTargetHasPlayerOwner,
	const bool bViewerHasPlayerOwner,
	const bool bSamePlayerOwner) noexcept
{
	const FfaOwnerRelation relation = ResolveFfaOwnerRelation(
		bFfaBased,
		bTargetHasPlayerOwner,
		true,
		bViewerHasPlayerOwner,
		true,
		bSamePlayerOwner,
		false);

	if (relation == FfaOwnerRelation::Friendly)
	{
		return nOriginalClassification == FFA_ENEMY_MINIMAP_CLASSIFICATION
			? FFA_FRIENDLY_MINIMAP_CLASSIFICATION
			: nOriginalClassification;
	}

	if (relation == FfaOwnerRelation::Hostile)
		return FFA_ENEMY_MINIMAP_CLASSIFICATION;

	return nOriginalClassification;
}

#endif // FFA_TARGETING_LOGIC_H
