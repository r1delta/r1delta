//=============================================================================//
//
// Purpose: Client startup.
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/cdll_client_int.h"
#include "networkstringtabledefs.h"
#include "public/engine/maxplayers.h"
#include "game/client/dynamic_weapons_client.h"

static ClientClass* (*CHLClient__GetAllClasses)(CHLClient*);
static void (*CHLClient__CreateRealTimeShadowsForWorldGlobalLights)(CHLClient*, dworldlight_t*, unsigned int);

ClientClass* CHLClient::GetAllClasses(CHLClient* pClient)
{
	DynamicWeapons_RegisterClient();
	return CHLClient__GetAllClasses(pClient);
}

// Only slots 0..254 fit the native client's shadow tables. Higher wide RTL
// indices remain available to GPU lighting, but never create dynamic shadows.
void CHLClient::CreateRealTimeShadowsForWorldGlobalLights(CHLClient* pClient, dworldlight_t* pLights, unsigned int nLights)
{
	CHLClient__CreateRealTimeShadowsForWorldGlobalLights(pClient, pLights, (std::min)(nLights, 255u));
}

DECLARE_HOOK(CHLClient_GetAllClasses, "client.dll + 0x182130 : 48 8B 05 71 E2 AE 00 C3",
	&CHLClient__GetAllClasses, static_cast<decltype(CHLClient__GetAllClasses)>(&CHLClient::GetAllClasses));
DECLARE_HOOK(CHLClient_CreateRealTimeShadowsForWorldGlobalLights,
	"client.dll + 0x188220 : 48 8B C4 57 41 54 41 55 41 56 41 57 48 81 EC 80 02 00 00 48 C7 44 24 58",
	&CHLClient__CreateRealTimeShadowsForWorldGlobalLights,
	static_cast<decltype(CHLClient__CreateRealTimeShadowsForWorldGlobalLights)>(&CHLClient::CreateRealTimeShadowsForWorldGlobalLights));

/* ==== CHLCLIENT ======================================================================================================================================================= */
// void CHLClient::LevelInitPreEntity(const char* pszMapName) (vtable slot 10):
// the first call of a level sets the level-initialized byte and clears the
// connect-scripts flags of entity indices 1..16; later calls return early.
inline void(*CHLClient__LevelInitPreEntity)(CHLClient* thisptr, const char* pszMapName);

// uint8[16] indexed by entity index - 1 (+0x11BF93 sets an entry; +0x11BDB0,
// +0x11BE10, +0x37CC10 and +0x4A7240 read them). The 48 bytes after it are not
// referenced by any instruction or data in the module, so entries 16..63 of
// the 64-player range live there.
inline uint8* g_pClientConnectScriptsRan;

// Set by the first LevelInitPreEntity of a level, cleared by LevelShutdown.
inline uint8* g_pClientLevelInitialized;

// g_pStringTableParticleEffectNames; null outside a level's string table
// lifetime.
static INetworkStringTable** g_ppStringTableParticleEffectNames = nullptr;

ON_DLL_LOAD_CLIENT("client.dll", VDll_Client_IntBindings, [](CModule&)
{
	g_ppEngineClient = g_ClientDll.Offset(0xC702D8).RCast<IVEngineClient**>();
	LogVarAdr("g_ppEngineClient", g_ppEngineClient);
	g_pMainLoadingWaitConsoleCheck = Module_CheckedRVA(g_ClientDll, 0x21C3CC, "75 5A 4C 8B 74 24 28 4D 85 F6 40 0F 95 C5");
	LogVarAdr("g_pMainLoadingWaitConsoleCheck", g_pMainLoadingWaitConsoleCheck);
});

ON_DLL_LOAD_CLIENT_RELIESON("client.dll", VDll_Client_IntPatches, VDll_Client_IntBindings, [](CModule&)
{
	// Client startup waits until the Coherent page
	// 'coui://uiresources/Lobby/MainLoading.html' reports loaded, unless
	// '-console' is on the command line. That page ships only in the TFO
	// .pkg fileset and the game shows no Coherent pages, so the 'jnz'
	// becomes a 'jmp' and startup always takes the '-console' path.
	g_pMainLoadingWaitConsoleCheck.Patch({ 0xEB }); // jnz short -> jmp short
});

// The client clears g_pStringTableParticleEffectNames when it drops its
// string tables (client.dll+0x183EB0), but the datacache can still ask
// CPrecacheHandler::CacheResource to precache a particle system afterwards,
// during shutdown. Nothing is precached without the table.
//-----------------------------------------------------------------------------
// Purpose: returns 0 when the particle effect name table does not exist
//-----------------------------------------------------------------------------
DECLARE_HOOK(PrecacheParticleSystem, "client.dll + 0x17F030 : 48 83 EC 38 48 8B 05 2D 12 AF 00 4C 8B C1 41 83 C9 FF",
	[](auto& hook, const char* pszParticleSystemName) -> int
{
	if (!*g_ppStringTableParticleEffectNames)
		return 0;

	return hook.Original(pszParticleSystemName);
});

ON_DLL_LOAD_CLIENT("client.dll", VSecParticlePrecacheBindings, [](CModule&)
{
	g_ppStringTableParticleEffectNames = g_ClientDll.Offset(0xC70268).RCast<INetworkStringTable**>();
	LogVarAdr("g_pStringTableParticleEffectNames", g_ppStringTableParticleEffectNames);
});

// Flags LevelInitPreEntity clears itself (two 8-byte stores), one per stock
// player entity index.
constexpr size_t CONNECT_SCRIPTS_FLAGS_STOCK = 16;
static_assert(CONNECT_SCRIPTS_FLAGS_STOCK == MAX_PLAYERS_STOCK);

// One flag per player entity index 1..MAX_PLAYERS_SDK.
constexpr size_t CONNECT_SCRIPTS_FLAGS_SDK = MAX_PLAYERS_SDK;

//-----------------------------------------------------------------------------
// Purpose: clears the flags of entity indices 17..MAX_PLAYERS_SDK on the
//          call that initializes the level, the one on which the engine
//          clears those of 1..16
//-----------------------------------------------------------------------------
void CHLClient::LevelInitPreEntity(CHLClient* pClient, const char* pszMapName)
{
	// Before the call: the level-initialized byte is still 0 exactly when
	// the engine's call goes on to initialize the level.
	if (!*g_pClientLevelInitialized)
	{
		memset(g_pClientConnectScriptsRan + CONNECT_SCRIPTS_FLAGS_STOCK, 0,
			CONNECT_SCRIPTS_FLAGS_SDK - CONNECT_SCRIPTS_FLAGS_STOCK);
	}

	CHLClient__LevelInitPreEntity(pClient, pszMapName);
}

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD_CLIENT("client.dll", VMaxPlayersConnectScriptsBindings, [](CModule&)
{
	// Not written; the hook relies on them. LevelInitPreEntity: 'cmp
	// byte [level initialized], 0' (early return), then after setting it
	// two 8-byte stores of r15 (0) over the flags.
	Module_CheckedRVA(g_ClientDll, 0x18315E, "80 3D 9D D1 AE 00 00");
	Module_CheckedRVA(g_ClientDll, 0x1831AC, "C6 05 4F D1 AE 00 01 4C 89 3D 36 3E 30 01 4C 89 3D 37 3E 30 01");
	// Player think: 'lea r14, [flags]' and 'mov byte [rcx+r14], 1' with
	// rcx = entity index - 1.
	Module_CheckedRVA(g_ClientDll, 0x11BF01, "4C 8D 35 E8 B0 36 01");
	Module_CheckedRVA(g_ClientDll, 0x11BF93, "42 C6 04 31 01");
	g_pClientConnectScriptsRan = g_ClientDll.Offset(0x1486FF0).RCast<uint8*>();
	g_pClientLevelInitialized = g_ClientDll.Offset(0xC70302).RCast<uint8*>();
	LogVarAdr("g_pClientConnectScriptsRan", g_pClientConnectScriptsRan);
	LogVarAdr("g_pClientLevelInitialized", g_pClientLevelInitialized);
});

DECLARE_HOOK(VMaxPlayersConnectScripts_CHLClient__LevelInitPreEntity, "client.dll + 0x183120 : 48 8B C4 55 41 54 41 55 41 56 41 57 48 8B EC 48 83 EC 60", &CHLClient__LevelInitPreEntity,
	static_cast<decltype(CHLClient__LevelInitPreEntity)>(&CHLClient::LevelInitPreEntity));
