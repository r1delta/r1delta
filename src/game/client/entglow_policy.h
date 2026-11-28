//=============================================================================//
//
// Purpose: Engine-free fallback material classification and policy helpers for
//          CEntGlowEffect (src/game/client/entglow_fix.{h,cpp}).
//
//=============================================================================//
#ifndef GAME_CLIENT_ENTGLOW_POLICY_H
#define GAME_CLIENT_ENTGLOW_POLICY_H

#include "tier0/platform.h"

#include <cctype>
#include <cstring>

enum class EEntGlowKind
{
	Enemy = 0,
	Friendly,
	Item,
};

struct EntGlowFallbackSpec_t
{
	EEntGlowKind m_Kind;
	const char* m_pszMaterialName;
	const char* m_pszColor;
};

inline bool EntGlow_ContainsInsensitive(const char* const pszHaystack, const char* const pszNeedle)
{
	if (!pszHaystack || !pszNeedle || !*pszNeedle)
		return false;

	const size_t nNeedleLen = std::strlen(pszNeedle);
	for (const char* p = pszHaystack; *p; ++p)
	{
		size_t i = 0;
		while (i < nNeedleLen && p[i] != '\0' &&
			std::tolower(static_cast<unsigned char>(p[i])) ==
			std::tolower(static_cast<unsigned char>(pszNeedle[i])))
		{
			++i;
		}
		if (i == nNeedleLen)
			return true;
	}
	return false;
}

//-----------------------------------------------------------------------------
// Purpose: maps a missing TFO outline material name (e.g.
//          "models/utilities/outline_pilot", "outline_pilot_friend",
//          "outline_item", "outline_bbpanel") to a procedural UnlitGeneric
//          fallback material name and RGB tint.
//-----------------------------------------------------------------------------
inline EntGlowFallbackSpec_t EntGlow_ClassifyFallbackMaterial(const char* const pszRequestedMaterial)
{
	if (EntGlow_ContainsInsensitive(pszRequestedMaterial, "friend"))
		return { EEntGlowKind::Friendly, "__r1d_outline_friend", "[0.22 0.65 1.0]" };

	if (EntGlow_ContainsInsensitive(pszRequestedMaterial, "item") ||
		EntGlow_ContainsInsensitive(pszRequestedMaterial, "panel"))
	{
		return { EEntGlowKind::Item, "__r1d_outline_item", "[1.0 0.82 0.2]" };
	}

	return { EEntGlowKind::Enemy, "__r1d_outline_enemy", "[1.0 0.22 0.14]" };
}

//-----------------------------------------------------------------------------
// Purpose: true when an outline/blur material slot resolved to null or the
//          engine's ___error material (which has depth-write enabled and
//          overwrites scene depth with z = 0 during the blur passes).
//-----------------------------------------------------------------------------
inline bool EntGlow_ShouldReplaceMaterial(const bool bIsNull, const bool bIsErrorMaterial)
{
	return bIsNull || bIsErrorMaterial;
}

#endif // GAME_CLIENT_ENTGLOW_POLICY_H
