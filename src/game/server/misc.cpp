//=============================================================================//
//
// Purpose: Small server fixes: titans cannot wallrun, the R1 entity class
//          'prop_control_panel', and the server log echo
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "game/server/util_server.h"
#include "game/shared/shareddefs.h"
#include "game/shared/gamemovement.h"

static IEntityFactory* g_pPropDynamicFactory;

// Movement state: the moving player at +8, its player settings name at +0xD8.
constexpr ptrdiff_t WALLRUN_MOVE_PLAYER_OFFSET = 0x8;
constexpr ptrdiff_t PLAYER_SETTINGS_NAME_OFFSET = 0xD8;



//-----------------------------------------------------------------------------
// Purpose: case-insensitive substring test
//-----------------------------------------------------------------------------
static bool Misc_ContainsNoCase(const char* const pszText, const char* const pszNeedle)
{
	const size_t nTextLen = strlen(pszText);
	const size_t nNeedleLen = strlen(pszNeedle);

	for (size_t i = 0; i + nNeedleLen <= nTextLen; ++i)
	{
		if (_strnicmp(pszText + i, pszNeedle, nNeedleLen) == 0)
			return true;
	}

	return false;
}

//-----------------------------------------------------------------------------
// Purpose: titans never wallrun; the game lets them start one
//-----------------------------------------------------------------------------
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(WallrunMove, "server_local.dll + 0x1532A0 : 40 55 56 57 41 55 48 8D 6C 24 C1 48 81 EC B8 00 00 00",
	[](auto& hook, void* pMove, void* a2, void* a3) -> bool
{
	const uint8* const pPlayer = *reinterpret_cast<const uint8* const*>(static_cast<const uint8*>(pMove) + WALLRUN_MOVE_PLAYER_OFFSET);

	if (pPlayer)
	{
		const char* const pszSettings = *reinterpret_cast<const char* const*>(pPlayer + PLAYER_SETTINGS_NAME_OFFSET);

		if (pszSettings && Misc_ContainsNoCase(pszSettings, "titan"))
			return false;
	}

	const int nSavedCount = R2Wallrun_SuppressSameWallForOtherWall(R2Wallrun_ServerWallHistory(), pMove, a2);
	const bool bResult = hook.Original(pMove, a2, a3);
	R2Wallrun_RestoreWallHistory(R2Wallrun_ServerWallHistory(), pMove, nSavedCount);
	return bResult;
});

//-----------------------------------------------------------------------------
// Purpose: R1 maps place 'prop_control_panel' entities that the R1 scripts
//          drive as 'prop_dynamic'. Replaces the static initializer that
//          registers CControlPanelProp under that name, so the name maps to
//          the prop_dynamic factory alone. (Registering both would leave two
//          entries with one name in the factory tree; its lookup returns
//          whichever the tree shape puts first.)
//-----------------------------------------------------------------------------
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(InitFactory_prop_control_panel, "server_local.dll + 0x1DC590 : 48 89 5C 24 08 57 48 83 EC 30 48 8D 05 ?? ?? ?? ?? 48 89 05",
	[](auto&, void* /*a1*/, void* /*a2*/, void* /*a3*/) -> void*
{
	IEntityFactoryDictionary* const pDictionary = EntityFactoryDictionary();

	pDictionary->InstallFactory(g_pPropDynamicFactory, "prop_control_panel");

	return pDictionary;
});


ON_DLL_LOAD("server_local.dll", VServerMisc, [](CModule&)
{
	g_pPropDynamicFactory = g_ServerDll.Offset(0xB2F278).RCast<IEntityFactory*>();
	LogVarAdr("g_pPropDynamicFactory", g_pPropDynamicFactory);
});

