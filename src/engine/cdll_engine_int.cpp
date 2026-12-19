//========= Copyright © 1996-2005, Valve Corporation, All rights reserved. ============//
// Purpose: Native engine-client playlist and current level queries.
#include "core/stdafx.h"
#include "engine/cdll_engine_int.h"
#include "tier1/convar.h"

static constexpr const char* PLAYLIST_VAR_ENEMY_OUTLINE = "enemy_outline";

static ConVar delta_enemy_outline("delta_enemy_outline", "1", FCVAR_ARCHIVE,
	"Enable enemy player outlines when the playlist does not define enemy_outline (0 = off, 1 = on)");

//-----------------------------------------------------------------------------
// Purpose: CEngineClient::GetCurrentPlaylistVar replacement. A playlist that does not
//          define "enemy_outline" reads from delta_enemy_outline (default 0).
//          The client reads the var once per player; unset it defaults to 1
//          (client.dll 0x1800F2D60: byte 9288 of the player is set to 1 before
//          the lookup), which draws the Titanfall Online outline pass for every
//          enemy player. The Titanfall 1 playlists have no such var; with the
//          pass on, missing outline materials and the unguarded depth pass clip
//          the viewmodel to the enemy's silhouette (docs/VIEWMODEL_STENCIL.md).
//          A playlist that sets the var keeps it.
//-----------------------------------------------------------------------------
const char* CEngineClient::GetCurrentPlaylistVar(CEngineClient* engine, const char* pszName)
{
	const char* pszValue = v_CEngineClient__GetPlaylistVar(engine, pszName);

	if (!pszValue && pszName && strcmp(pszName, PLAYLIST_VAR_ENEMY_OUTLINE) == 0)
		return delta_enemy_outline.GetBool() ? "1" : "0";

	return pszValue;
}

const char* CEngineClient::GetLevelNameShort()
{
	return CEngineClient__GetLevelNameShort();
}


ON_DLL_LOAD("engine.dll", VR2MapsBindings, [](CModule&)
{
	Module_CheckedRVA(g_EngineDll, 0x6E180, "80 3D F1 A1 92 02 00 74 08 48 8D 05 20 46 4C 00 C3 83 3D").GetPtr(CEngineClient__GetLevelNameShort);
	// VEngineClient013's native factory returns this existing engine-owned instance.
	Module_CheckedRVA(g_EngineDll, 0x6C300, "48 8D 05 51 1B 65 00 C3");
	g_pEngineClient = g_EngineDll.Offset(0x6BDE58).RCast<CEngineClient*>();
	LogFunAdr("CEngineClient::GetLevelNameShort", CEngineClient__GetLevelNameShort);
	LogVarAdr("g_EngineClient", g_pEngineClient);
});

DECLARE_HOOK(VPlaylists_v_CEngineClient__GetPlaylistVar, "engine.dll + 0x6B9E0 : 40 57 48 83 EC 20 48 83 3D ?? ?? ?? ?? 00 48 8B FA 75 08", &v_CEngineClient__GetPlaylistVar, static_cast<const char*(*)(CEngineClient*, const char*)>(&CEngineClient::GetCurrentPlaylistVar));
