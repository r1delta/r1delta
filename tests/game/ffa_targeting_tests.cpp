//=============================================================================//
//
// Purpose: Tests of the FFA targeting rules and the ownership resolution
//          (ported from the original tests/ffa_targeting_tests.cpp; the
//          binary patch installer tests are not ported: the rewrite checks
//          patch sites through Module_CheckedRVA at module load).
//
//=============================================================================//
#include "tier0/platform.h"
#include "core/stdafx.h"
#include "game_tests.h"
#include "game/shared/ffa_targeting.h"

#include <array>

namespace
{
constexpr size_t FAKE_ENTITY_SIZE = 0x1700;

struct FakeEntity_t
{
	std::array<uint8, FAKE_ENTITY_SIZE> m_State{};
	bool m_bIsPlayer = false;
	bool m_bAlive = true;
	FakeEntity_t* m_pBoss = nullptr;
	FakeEntity_t* m_pOwner = nullptr;
};

bool FakeIsPlayer(void* pEntity) { return static_cast<FakeEntity_t*>(pEntity)->m_bIsPlayer; }
void* FakeGetBoss(void* pEntity) { return static_cast<FakeEntity_t*>(pEntity)->m_pBoss; }
void* FakeGetOwner(void* pEntity) { return static_cast<FakeEntity_t*>(pEntity)->m_pOwner; }
bool FakeIsAlive(void* pEntity) { return static_cast<FakeEntity_t*>(pEntity)->m_bAlive; }

const FfaEntityApi_t s_FakeApi = { &FakeIsPlayer, &FakeGetBoss, &FakeGetOwner, &FakeIsAlive };

FakeEntity_t MakeEntity(const bool bPlayer)
{
	FakeEntity_t entity;
	entity.m_bIsPlayer = bPlayer;
	return entity;
}

void SetObserverState(FakeEntity_t& entity, const int nMode, const bool bActive)
{
	uint8* const pBytes = reinterpret_cast<uint8*>(&entity);
	memcpy(pBytes + FFA_PLAYER_OBSERVER_MODE_OFFSET, &nMode, sizeof(nMode));
	pBytes[FFA_PLAYER_ACTIVE_OFFSET] = bActive ? 1 : 0;
}

void RunLogicTests()
{
	Check(!AreOpposingFfaPlayers(false, true, true, false), "non-FFA distinct players keep the engine team result");
	Check(AreOpposingFfaPlayers(true, true, true, false), "FFA distinct players are opponents");
	Check(!AreOpposingFfaPlayers(true, true, true, true), "a player is never their own opponent");
	Check(!AreOpposingFfaPlayers(true, false, true, false), "non-player targets retain native relationships");
	Check(!AreOpposingFfaPlayers(true, true, false, false), "non-player viewers retain native relationships");

	Check(ShouldAcceptSmartAmmoTarget(false, true, true, true, true, true, false), "FFA smart ammo accepts distinct live owners despite shared engine teams");
	Check(!ShouldAcceptSmartAmmoTarget(false, false, true, true, true, true, false), "non-FFA smart ammo preserves native same-team rejection");
	Check(!ShouldAcceptSmartAmmoTarget(false, true, true, true, true, true, true), "FFA smart ammo rejects the same owner's entity");
	Check(!ShouldAcceptSmartAmmoTarget(true, true, true, true, true, true, true), "same ownership overrides contradictory native teams");
	Check(!ShouldAcceptSmartAmmoTarget(false, true, false, true, true, true, false), "unowned smart-ammo candidates preserve native same-team rejection");
	Check(ShouldAcceptSmartAmmoTarget(true, true, false, true, true, true, false), "unowned smart-ammo candidates preserve native different-team acceptance");
	Check(!ShouldAcceptSmartAmmoTarget(false, true, true, false, true, true, false), "dead distinct target owners preserve native same-team rejection");
	Check(ShouldAcceptSmartAmmoTarget(true, true, true, false, true, true, false), "dead distinct target owners preserve native different-team acceptance");
	Check(!ShouldAcceptSmartAmmoTarget(false, true, true, true, true, false, false), "dead distinct attacker owners preserve native same-team rejection");
	Check(!ShouldAcceptSmartAmmoTarget(true, true, true, false, true, false, true), "dead same ownership still overrides contradictory native teams");
	Check(ShouldAcceptSmartAmmoTarget(true, false, false, false, false, false, true), "non-FFA different-team smart ammo preserves native acceptance");

	Check(ShouldAcceptObserverTarget(false, true, true, true, false, true, true), "FFA observers can target a distinct active same-team player");
	Check(!ShouldAcceptObserverTarget(false, false, true, true, false, true, true), "non-FFA observers retain the native team gate");
	Check(!ShouldAcceptObserverTarget(false, true, true, false, false, true, true), "FFA observer bypass does not admit non-player targets");
	Check(!ShouldAcceptObserverTarget(false, true, true, true, true, true, true), "FFA observer bypass does not admit self");
	Check(!ShouldAcceptObserverTarget(false, true, true, true, false, false, true), "FFA observer bypass does not admit targets already observing");
	Check(!ShouldAcceptObserverTarget(false, true, true, true, false, true, false), "FFA observer bypass does not admit inactive targets");
	Check(ShouldAcceptObserverTarget(true, false, false, false, true, false, false), "native same-team observer targets remain accepted");

	Check(ShouldRouteTeamChatToSenderOnly(true, true), "FFA team chat is private to its sender");
	Check(!ShouldRouteTeamChatToSenderOnly(true, false), "FFA global chat retains native broadcast");
	Check(!ShouldRouteTeamChatToSenderOnly(false, true), "non-FFA team chat retains native routing");

	Check(ShouldSuppressGameplayVoice(true, false, 2), "FFA gameplay voice is private when all-talk is disabled");
	Check(ShouldSuppressGameplayVoice(true, false, 3), "both gameplay factions use FFA voice isolation");
	Check(!ShouldSuppressGameplayVoice(true, true, 2), "explicit all-talk broadcasts FFA gameplay voice");
	Check(!ShouldSuppressGameplayVoice(false, false, 2), "non-FFA voice retains native routing");
	Check(!ShouldSuppressGameplayVoice(true, false, 1), "spectator voice retains native routing");

	constexpr int nOriginal = 7;
	constexpr int nBossPlayer = 3;
	constexpr int nPartyMember = 4;
	Check(ResolveMinimapClassification(nOriginal, false, true, true, false) == nOriginal, "non-FFA minimap classification is unchanged");
	Check(ResolveMinimapClassification(FFA_FRIENDLY_MINIMAP_CLASSIFICATION, true, true, true, false) == FFA_ENEMY_MINIMAP_CLASSIFICATION, "distinct owners override a false friendly minimap classification");
	Check(ResolveMinimapClassification(nBossPlayer, true, true, true, false) == FFA_ENEMY_MINIMAP_CLASSIFICATION, "distinct owners override another player's boss material");
	Check(ResolveMinimapClassification(FFA_ENEMY_MINIMAP_CLASSIFICATION, true, true, true, true) == FFA_FRIENDLY_MINIMAP_CLASSIFICATION, "same ownership repairs a false enemy minimap classification");
	Check(ResolveMinimapClassification(nBossPlayer, true, true, true, true) == nBossPlayer, "same ownership preserves the local boss-player material");
	Check(ResolveMinimapClassification(nPartyMember, true, true, true, true) == nPartyMember, "same ownership preserves structural party materials");
	Check(ResolveMinimapClassification(nOriginal, true, false, true, false) == nOriginal, "unresolved minimap ownership preserves native classification");
}

void RunOwnerResolutionTests()
{
	FakeEntity_t player = MakeEntity(true);
	Check(FFA_ResolveOwningPlayer(s_FakeApi, &player) == &player, "direct players own themselves");

	FakeEntity_t bossOwnedNpc = MakeEntity(false);
	bossOwnedNpc.m_pBoss = &player;
	Check(FFA_ResolveOwningPlayer(s_FakeApi, &bossOwnedNpc) == &player, "boss-player ownership resolves before generic owner");

	FakeEntity_t ownerMiddle = MakeEntity(false);
	FakeEntity_t ownerLeaf = MakeEntity(false);
	ownerMiddle.m_pOwner = &ownerLeaf;
	ownerLeaf.m_pOwner = &player;
	Check(FFA_ResolveOwningPlayer(s_FakeApi, &ownerMiddle) == &player, "generic owner chains resolve to a player");

	FakeEntity_t unowned = MakeEntity(false);
	Check(FFA_ResolveOwningPlayer(s_FakeApi, &unowned) == nullptr, "unowned entities preserve native relationships");
	unowned.m_pOwner = &unowned;
	Check(FFA_ResolveOwningPlayer(s_FakeApi, &unowned) == nullptr, "self-owned entities terminate safely");

	std::array<FakeEntity_t, 5> tooDeep;
	for (FakeEntity_t& entity : tooDeep)
		entity = MakeEntity(false);
	for (size_t i = 0; i + 1 < tooDeep.size(); ++i)
		tooDeep[i].m_pOwner = &tooDeep[i + 1];
	tooDeep.back().m_bIsPlayer = true;
	Check(FFA_ResolveOwningPlayer(s_FakeApi, &tooDeep.front()) == nullptr, "owner resolution is bounded to four entities");
}

void RunRelationTests()
{
	FakeEntity_t first = MakeEntity(true);
	FakeEntity_t second = MakeEntity(true);
	FakeEntity_t grenade = MakeEntity(false);
	grenade.m_pOwner = &first;

	Check(FFA_ResolveRelation(s_FakeApi, false, &first, &second, true) == FfaOwnerRelation::Native, "relations are native without FFA");
	Check(FFA_ResolveRelation(s_FakeApi, true, &first, &second, true) == FfaOwnerRelation::Hostile, "distinct live players are hostile");
	Check(FFA_ResolveRelation(s_FakeApi, true, &grenade, &first, true) == FfaOwnerRelation::Friendly, "an owned entity is friendly to its owner");
	Check(FFA_ResolveRelation(s_FakeApi, true, &grenade, &second, false) == FfaOwnerRelation::Hostile, "an owned entity is hostile to other players");
	Check(FFA_ResolveRelation(s_FakeApi, true, &first, nullptr, true) == FfaOwnerRelation::Native, "a missing entity keeps native relations");

	second.m_bAlive = false;
	Check(FFA_ResolveRelation(s_FakeApi, true, &first, &second, true) == FfaOwnerRelation::Native, "dead owners keep native live relations");
	Check(FFA_ResolveRelation(s_FakeApi, true, &first, &second, false) == FfaOwnerRelation::Hostile, "dead owners stay hostile on the minimap");

	FakeEntity_t unowned = MakeEntity(false);
	Check(FFA_ResolveRelation(s_FakeApi, true, &unowned, &first, false) == FfaOwnerRelation::Native, "unowned entities keep native relations");
}

void RunObserverTests()
{
	FakeEntity_t observer = MakeEntity(true);
	FakeEntity_t candidate = MakeEntity(true);
	SetObserverState(candidate, 0, true);

	Check(FFA_IsValidObserverTarget(s_FakeApi, true, &observer, &candidate), "FFA observers may watch an active player");
	Check(!FFA_IsValidObserverTarget(s_FakeApi, false, &observer, &candidate), "observer bypass needs FFA");
	Check(!FFA_IsValidObserverTarget(s_FakeApi, true, &observer, &observer), "observers never watch themselves through the bypass");

	SetObserverState(candidate, 4, true);
	Check(!FFA_IsValidObserverTarget(s_FakeApi, true, &observer, &candidate), "observing players are not observer targets");

	SetObserverState(candidate, 0, false);
	Check(!FFA_IsValidObserverTarget(s_FakeApi, true, &observer, &candidate), "inactive players are not observer targets");

	FakeEntity_t npc = MakeEntity(false);
	SetObserverState(npc, 0, true);
	Check(!FFA_IsValidObserverTarget(s_FakeApi, true, &observer, &npc), "the bypass does not admit non-players");
}

void RunStateTests()
{
	FFA_SetServerFfaBased(true);
	FFA_SetClientFfaBased(false);
	Check(FFA_IsServerFfaBased() && !FFA_IsClientFfaBased(), "server and client FFA states are independent");
	FFA_SetServerFfaBased(false);
	Check(!FFA_IsServerFfaBased(), "server FFA state resets");
}
}

void FfaTargeting_RunTests()
{
	RunLogicTests();
	RunOwnerResolutionTests();
	RunRelationTests();
	RunObserverTests();
	RunStateTests();
}
