//=============================================================================//
//
// Purpose: Unit tests for CEntGlowEffect fallback material classification and
//          replacement policy (src/game/client/entglow_policy.h).
//
//=============================================================================//
#include "rendering_tests.h"
#include "game/client/entglow_policy.h"

#include <cstdio>
#include <cstring>

static int s_nEntGlowFailures = 0;

static void EntGlowCheck(const bool bCond, const char* const pszName)
{
	if (bCond)
	{
		std::printf("ok: %s\n", pszName);
		return;
	}

	++s_nEntGlowFailures;
	std::printf("FAILED: %s\n", pszName);
}

int RunEntGlowPolicyTests()
{
	s_nEntGlowFailures = 0;

	// Enemy pilot / titan / unknown defaults to enemy fallback material.
	{
		const EntGlowFallbackSpec_t pilot = EntGlow_ClassifyFallbackMaterial("models/utilities/outline_pilot");
		EntGlowCheck(pilot.m_Kind == EEntGlowKind::Enemy, "entglow: outline_pilot -> Enemy");
		EntGlowCheck(std::strcmp(pilot.m_pszMaterialName, "__r1d_outline_enemy") == 0, "entglow: enemy material name");

		const EntGlowFallbackSpec_t titan = EntGlow_ClassifyFallbackMaterial("models/utilities/outline_titan");
		EntGlowCheck(titan.m_Kind == EEntGlowKind::Enemy, "entglow: outline_titan -> Enemy");

		const EntGlowFallbackSpec_t nullSpec = EntGlow_ClassifyFallbackMaterial(nullptr);
		EntGlowCheck(nullSpec.m_Kind == EEntGlowKind::Enemy, "entglow: null -> Enemy default");
	}

	// Friendly outline classification (case-insensitive).
	{
		const EntGlowFallbackSpec_t friendly = EntGlow_ClassifyFallbackMaterial("models/utilities/outline_pilot_friend");
		EntGlowCheck(friendly.m_Kind == EEntGlowKind::Friendly, "entglow: outline_pilot_friend -> Friendly");
		EntGlowCheck(std::strcmp(friendly.m_pszMaterialName, "__r1d_outline_friend") == 0, "entglow: friendly material name");

		const EntGlowFallbackSpec_t friendlyUpper = EntGlow_ClassifyFallbackMaterial("MODELS/UTILITIES/OUTLINE_FRIEND_TITAN");
		EntGlowCheck(friendlyUpper.m_Kind == EEntGlowKind::Friendly, "entglow: case-insensitive friend match");
	}

	// Item and panel outline classification.
	{
		const EntGlowFallbackSpec_t item = EntGlow_ClassifyFallbackMaterial("models/utilities/outline_item");
		EntGlowCheck(item.m_Kind == EEntGlowKind::Item, "entglow: outline_item -> Item");
		EntGlowCheck(std::strcmp(item.m_pszMaterialName, "__r1d_outline_item") == 0, "entglow: item material name");

		const EntGlowFallbackSpec_t panel = EntGlow_ClassifyFallbackMaterial("models/utilities/outline_bbpanel");
		EntGlowCheck(panel.m_Kind == EEntGlowKind::Item, "entglow: outline_bbpanel -> Item");
	}

	// Replacement policy.
	EntGlowCheck(EntGlow_ShouldReplaceMaterial(true, false), "entglow: replace null material");
	EntGlowCheck(EntGlow_ShouldReplaceMaterial(false, true), "entglow: replace ___error material");
	EntGlowCheck(EntGlow_ShouldReplaceMaterial(true, true), "entglow: replace null+error");
	EntGlowCheck(!EntGlow_ShouldReplaceMaterial(false, false), "entglow: keep valid loaded material");

	return s_nEntGlowFailures;
}
