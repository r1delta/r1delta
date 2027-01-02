//=============================================================================//
//
// Purpose: Server half of the dynamic weapon registration (see
//          dynamic_weapons_server.h)
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/filesystem_engine.h"
#include "engine/baseserver.h"
#include "filesystem/addonmanager.h"
#include "filesystem/basefilesystem.h"
#include "filesystem/filecache.h"
#include "inetchannel.h"
#include "game/server/dynamic_weapons_server.h"
#include "game/server/util_server.h"
#include "game/server/baseentity.h"
#include "game/shared/dynamic_weapons_registry.h"
#include "server_class.h"
#include "dt_send.h"

static char*(*v_ServerCrt_strdup)(const char*);
static void*(*v_ServerCrt_calloc)(size_t, size_t);
static int(*v_ServerWeaponRegistry__Insert)(void*, const WeaponRegistryRow_t*);
static void*(*v_CWeaponX__CWeaponX)(void*);
static bool(*v_CWeaponX__PostConstruct)(void*, const char*);
static void* g_pServerWeaponRegistry;
static ServerClass** g_ppServerClassHead;
static bool* g_pbServerClassListLocked;
static SendTable* g_pServerWeaponSendTable;
static void* const* g_pServerWeaponVTable;
static SendProp* g_pServerProjectileWeaponIdProp;
static SendProp* g_pServerProjectileTrailWeaponIdProp;
// engine.dll: CGameServer::AssignClassIds(IServerGameDLL*) and the two game DLL
// interfaces SV_InitGameDLL runs it on.
static void(*v_CGameServer__AssignClassIds)(void* pServerGameDLL);
static void** g_ppLocalServerGameDLL;
static void** g_ppMultiServerGameDLL;
// server_local.dll weapon KV cache (g_WeaponInfoDict / ResetWeaponInfoEntry / weapon_reparse_server)
static void(*v_ServerWeaponInfo_ResetEntry)(void* pInfo);
static void(*v_ServerWeapon_Reparse)();
static void** g_ppServerGameRules;            // server_local.dll + 0xC31140
static void*** g_pppServerWeaponInfoBase;     // server_local.dll + 0xB6B588
static uint16* g_pnServerWeaponInfoCount;     // server_local.dll + 0xB6B5A2 (WORD1(qword_180B6B5A0))
static uint8* g_pbServerWeaponSpringsParsed;  // server_local.dll + 0xC4216F
static int* g_pnServerWeaponSpringsCount;     // server_local.dll + 0xC42304
static uint64 s_nServerWeaponCacheRevision = 0;
static uint64 s_nServerWeaponCacheStamp = 0;
#include "game/shared/dynamic_weapons.h"

constexpr size_t SERVER_WEAPON_INFO_PARSED_OFFSET = 0x0A;
constexpr size_t SERVER_WEAPON_INFO_HUD_LOADED_OFFSET = 0x0B;
constexpr size_t SERVER_WEAPON_INFO_PRECACHED_OFFSET = 0x0C;
constexpr size_t SERVER_WEAPON_INFO_CLASSNAME_OFFSET = 0x0D;
constexpr uint64 SERVER_WEAPON_STAMP_FNV_OFFSET = 14695981039346656037ULL;
constexpr uint64 SERVER_WEAPON_STAMP_FNV_PRIME = 1099511628211ULL;

#include <algorithm>
#include <memory>
#include <mutex>
#include <new>
#include <vector>

// CWeaponX: allocated size, vtable slots and the functions of the ones we replace.
constexpr size_t SERVER_WEAPON_SIZE = 0x1500;
constexpr size_t SERVER_WEAPON_VTABLE_SLOTS = 347;
constexpr size_t SERVER_WEAPON_SERVERCLASS_SLOT = 9;  // ServerClass* GetServerClass()
constexpr size_t SERVER_WEAPON_ID_SLOT = 346;         // int GetWeaponID(), 0 in CWeaponX
constexpr size_t SERVER_WEAPON_DESTRUCTOR_SLOT = 0;   // deleting destructor
constexpr size_t SERVER_WEAPON_NETWORKABLE_OFFSET = 0x28; // the IServerNetworkable sub-object

constexpr char SERVER_NETWORK_PREFIX[] = "C";

// Stubs of one class, in the order they sit in the stub page.
constexpr size_t SERVER_STUB_WEAPON_ID = 0;
constexpr size_t SERVER_STUB_SERVER_CLASS = 1;
constexpr size_t SERVER_STUBS_PER_CLASS = 2;

// CGameServer::AssignClassIds stops the game with an Error above this many
// server classes (engine.dll 0x1508C0: 'cmp ebx, 1FFh').
constexpr int SERVER_MAX_CLASSES = 0x1FF;

// The networked weapon IDs: name and storage offset of the two SendProps.
constexpr char SERVER_WEAPON_ID_PROP_NAME[] = "m_weaponClassIndex";
constexpr int SERVER_PROJECTILE_WEAPON_ID_OFFSET = 0xC14;       // CProjectile
constexpr int SERVER_PROJECTILE_TRAIL_WEAPON_ID_OFFSET = 0x34;  // CTEProjectileTrail

namespace {

struct ServerWeaponClass_t;

// One real Source entity-factory interface per SDK-registered weapon class.
class CDynamicWeaponFactory : public IEntityFactory
{
public:
	IServerNetworkable* Create(const char* pszClassName) override;
	void Destroy(IServerNetworkable* pNetworkable) override;
	size_t GetEntitySize() override;

	const ServerWeaponClass_t* m_pClass = nullptr;
};

struct ServerWeaponClass_t
{
	std::string m_svName;
	std::string m_svNetworkName;
	int m_nWeaponId = -1;
	ServerClass m_ServerClass = {};
	bool m_bLinked = false;
	CDynamicWeaponFactory m_Factory;
	std::vector<void*> m_VTable;
};

}

static std::mutex s_ServerMutex;
static bool s_bServerRegistered = false;
static bool s_bServerRegistering = false;
static bool s_bServerTemplatesChecked = false;
static bool s_bServerProxiesInstalled = false;
// The native factory/class lists retain these records until process teardown;
// SDK hook shutdown must not leave those lists pointing into freed storage.
static auto& s_ServerClasses = *new std::vector<std::unique_ptr<ServerWeaponClass_t>>;
// One stub page per registration batch, executable while the classes exist.
static auto& s_ServerStubPages = *new std::vector<std::unique_ptr<CWeaponStubs>>;
static auto& s_ServerIdMap = *new CWeaponIdMap;
static WeaponRegistry_t s_ServerRegistry;
static SendVarProxyFn s_pfnServerProjectileWeaponIdProxy;
static SendVarProxyFn s_pfnServerProjectileTrailWeaponIdProxy;

//-----------------------------------------------------------------------------
// Purpose: builds a CWeaponX of the class, the way the stock factories do;
//          returns its IServerNetworkable. A class whose addon is disabled is
//          not created: its weapon definition may be gone, and the engine
//          stops the game when it cannot load one (server_local.dll
//          +0x62D18E "Couldn't load weapon settings file").
//-----------------------------------------------------------------------------
IServerNetworkable* CDynamicWeaponFactory::Create(const char* pszClassName)
{
	if (!DynamicWeapons_IsServerClassEnabled(m_pClass->m_svName.c_str()))
	{
		Warning(eDLL_T::SERVER, "R1Delta dynamic weapons: %s is not in this game's weapon manifest (its addon is disabled); not created\n",
			m_pClass->m_svName.c_str());
		return nullptr;
	}

	void* const pEntity = v_ServerCrt_calloc(1, SERVER_WEAPON_SIZE);

	if (!pEntity)
		return nullptr;

	v_CWeaponX__CWeaponX(pEntity);
	// Construction only: this allocation has never been published to native
	// callers. Native tables and existing native objects are never modified.
	*static_cast<void**>(pEntity) = const_cast<void**>(m_pClass->m_VTable.data() + 1);

	if (!v_CWeaponX__PostConstruct(pEntity, pszClassName))
	{
		// Preserve the native scalar-deleting entry and module CRT pairing
		// even when PostConstruct fails before the entity is published.
		typedef void(*DeleteFn_t)(void* thisptr, int nFlags);
		(*static_cast<DeleteFn_t**>(pEntity))[SERVER_WEAPON_DESTRUCTOR_SLOT](pEntity, 1);
		return nullptr;
	}

	return reinterpret_cast<IServerNetworkable*>(static_cast<uint8*>(pEntity) + SERVER_WEAPON_NETWORKABLE_OFFSET);
}

void CDynamicWeaponFactory::Destroy(IServerNetworkable* pNetworkable)
{
	if (!pNetworkable)
		return;

	pNetworkable->Release();
}

size_t CDynamicWeaponFactory::GetEntitySize()
{
	return SERVER_WEAPON_SIZE;
}

//-----------------------------------------------------------------------------
// Purpose: checks what a dynamic class is built from: the vtable is
//          CWeaponX's, and the two slots we replace hold the stock stubs
//-----------------------------------------------------------------------------
static void ServerWeapon_CheckTemplates()
{
	DynamicWeapons_CheckVTable(g_ServerDll.GetModuleBase(), g_pServerWeaponVTable,
		SERVER_WEAPON_VTABLE_SLOTS, 0, ".?AVCWeaponX@@");

	// xor eax, eax; ret
	static const uint8 s_WeaponIdCode[] = { 0x33, 0xC0, 0xC3 };
	// lea rax, [rip+disp32]
	static const uint8 s_ServerClassCode[] = { 0x48, 0x8D, 0x05 };

	DynamicWeapons_CheckCode(g_pServerWeaponVTable[SERVER_WEAPON_ID_SLOT], s_WeaponIdCode, sizeof(s_WeaponIdCode), "CWeaponX weapon ID getter");
	DynamicWeapons_CheckCode(g_pServerWeaponVTable[SERVER_WEAPON_SERVERCLASS_SLOT], s_ServerClassCode, sizeof(s_ServerClassCode), "CWeaponX ServerClass getter");
}

//-----------------------------------------------------------------------------
// Purpose: the entity factory dictionary and the class list must not know the
//          class yet; false with the reason when one does
//-----------------------------------------------------------------------------
static bool ServerWeapon_CheckCollisions(IEntityFactoryDictionary* pDictionary, const std::string& svName,
	const std::string& svNetworkName, std::string& svError)
{
	if (pDictionary->FindFactory(svName.c_str()))
	{
		svError = "the manifest class " + svName + " collides with the server entity of that name";
		return false;
	}

	for (const ServerClass* pClass = *g_ppServerClassHead; pClass; pClass = pClass->m_pNext)
	{
		if (_stricmp(pClass->m_pNetworkName, svNetworkName.c_str()) == 0)
		{
			svError = "the manifest class " + svName + " collides with the server class " + pClass->m_pNetworkName;
			return false;
		}
	}

	return true;
}

static int ServerWeapon_CountClasses()
{
	int nClasses = 0;

	for (const ServerClass* pClass = *g_ppServerClassHead; pClass; pClass = pClass->m_pNext)
		nClasses++;

	return nClasses;
}

//-----------------------------------------------------------------------------
// Purpose: registers the classes of 'roster' the module does not have yet;
//          false with the reason, registering nothing, when one cannot be.
//          Caller holds s_ServerMutex.
//-----------------------------------------------------------------------------
static bool ServerWeapon_RegisterMissing(const DynamicWeaponsRoster_t& roster, size_t& nAdded, std::string& svError)
{
	nAdded = 0;
	IEntityFactoryDictionary* const pDictionary = EntityFactoryDictionary();
	std::vector<std::string> missing;

	for (const std::string& svName : roster.m_Names)
	{
		// A class the module already registers (natively or earlier) keeps its identity and factory.
		if (WeaponRegistry_Find(s_ServerRegistry, svName.c_str()) != -1)
			continue;

		if (!ServerWeapon_CheckCollisions(pDictionary, svName, SERVER_NETWORK_PREFIX + svName, svError))
			return false;

		missing.push_back(svName);
	}

	if (missing.empty())
		return true;

	const int nClasses = ServerWeapon_CountClasses() + static_cast<int>(missing.size());

	if (nClasses > SERVER_MAX_CLASSES)
	{
		svError = "the weapon manifest needs " + std::to_string(nClasses) + " server classes; the engine holds "
			+ std::to_string(SERVER_MAX_CLASSES) + " (restart the game to drop the classes of disabled addons)";
		return false;
	}

	if (!s_bServerTemplatesChecked)
	{
		WeaponRegistry_CheckStock(s_ServerRegistry);
		ServerWeapon_CheckTemplates();
		s_bServerTemplatesChecked = true;
	}

	const size_t nFirst = s_ServerClasses.size();

	for (const std::string& svName : missing)
	{
		std::unique_ptr<ServerWeaponClass_t> pClass = std::make_unique<ServerWeaponClass_t>();
		pClass->m_svName = svName;
		pClass->m_svNetworkName = SERVER_NETWORK_PREFIX + svName;
		pClass->m_Factory.m_pClass = pClass.get();

		// Inspect only our SDK-created factory's real Create callback;
		// never discover a native detour target from a live object's table.
		void* const* const callbacks = *reinterpret_cast<void* const* const*>(&pClass->m_Factory);
		DynamicWeapons_PinRegistrationModule(callbacks[0]);
		pClass->m_nWeaponId = WeaponRegistry_Add(s_ServerRegistry, svName.c_str());
		s_ServerClasses.push_back(std::move(pClass));
	}

	CWeaponStubs& stubs = *s_ServerStubPages.emplace_back(std::make_unique<CWeaponStubs>());
	stubs.Allocate(missing.size() * SERVER_STUBS_PER_CLASS);

	for (size_t i = 0; i < missing.size(); i++)
	{
		ServerWeaponClass_t& weaponClass = *s_ServerClasses[nFirst + i];
		uint8* const pStubs = stubs.Get(i * SERVER_STUBS_PER_CLASS);

		CWeaponStubs::WriteReturnInt(pStubs + SERVER_STUB_WEAPON_ID * WEAPON_STUB_SIZE, weaponClass.m_nWeaponId);
		CWeaponStubs::WriteReturnPointer(pStubs + SERVER_STUB_SERVER_CLASS * WEAPON_STUB_SIZE, &weaponClass.m_ServerClass);
	}

	stubs.Seal();

	// The class list is locked once the engine assigned the class IDs; the
	// constructor refuses a class then ('Class list is locked'). A new game
	// assigns the IDs again (DynamicWeapons_PrepareServerGame), so the lock
	// is lifted around the insertion only.
	const bool bLocked = *g_pbServerClassListLocked;
	*g_pbServerClassListLocked = false;

	for (size_t i = 0; i < missing.size(); i++)
	{
		ServerWeaponClass_t& weaponClass = *s_ServerClasses[nFirst + i];
		uint8* const pStubs = stubs.Get(i * SERVER_STUBS_PER_CLASS);

		weaponClass.m_VTable.assign(g_pServerWeaponVTable - 1, g_pServerWeaponVTable + SERVER_WEAPON_VTABLE_SLOTS);
		weaponClass.m_VTable[1 + SERVER_WEAPON_SERVERCLASS_SLOT] = pStubs + SERVER_STUB_SERVER_CLASS * WEAPON_STUB_SIZE;
		weaponClass.m_VTable[1 + SERVER_WEAPON_ID_SLOT] = pStubs + SERVER_STUB_WEAPON_ID * WEAPON_STUB_SIZE;

		// What the static initializers of a stock class do: link the ServerClass
		// into the list and install the entity factory.
		new (&weaponClass.m_ServerClass) ServerClass(weaponClass.m_svNetworkName.c_str(), g_pServerWeaponSendTable);
		weaponClass.m_bLinked = true;
		pDictionary->InstallFactory(&weaponClass.m_Factory, weaponClass.m_svName.c_str());

		Msg(eDLL_T::SERVER, "R1Delta dynamic weapons: server class %s, weapon ID %d\n", weaponClass.m_svName.c_str(), weaponClass.m_nWeaponId);
	}

	*g_pbServerClassListLocked = bLocked;
	nAdded = missing.size();
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: links a dynamic ServerClass into the engine's sorted class list
//          again (only between games; the object is never freed)
//-----------------------------------------------------------------------------
static void ServerWeapon_Relink(ServerWeaponClass_t& weaponClass)
{
	if (weaponClass.m_bLinked)
		return;

	// The ServerClass constructor inserts in the engine's case-insensitive
	// sorted order, the same as at startup.
	new (&weaponClass.m_ServerClass) ServerClass(weaponClass.m_svNetworkName.c_str(), g_pServerWeaponSendTable);
	weaponClass.m_bLinked = true;
}

static void ServerWeapon_Unlink(ServerWeaponClass_t& weaponClass)
{
	if (!weaponClass.m_bLinked)
		return;

	for (ServerClass** ppClass = g_ppServerClassHead; *ppClass; ppClass = &(*ppClass)->m_pNext)
	{
		if (*ppClass != &weaponClass.m_ServerClass)
			continue;

		*ppClass = weaponClass.m_ServerClass.m_pNext;
		weaponClass.m_ServerClass.m_pNext = nullptr;
		weaponClass.m_bLinked = false;
		return;
	}

	weaponClass.m_bLinked = false;
}

static bool ServerWeapon_RosterContains(const DynamicWeaponsRoster_t& roster, const std::string& svName)
{
	return std::binary_search(roster.m_Names.begin(), roster.m_Names.end(), svName,
		[](const std::string& svLeft, const std::string& svRight) { return svLeft < svRight; });
}

//-----------------------------------------------------------------------------
// Purpose: brings the linked ServerClass list in line with 'roster': the
//          classes an addon added are registered, the classes a disabled
//          addon left behind are unlinked (and linked again if the addon comes
//          back). The engine assigns the class IDs from the list afterwards.
//          Caller holds s_ServerMutex and the class list is not locked.
//-----------------------------------------------------------------------------
static bool ServerWeapon_SyncRoster(const DynamicWeaponsRoster_t& roster, bool& bChanged, std::string& svError)
{
	bChanged = false;

	// Remember what was linked so a failed registration can restore the
	// previous list untouched.
	std::vector<bool> vecWasLinked;
	vecWasLinked.reserve(s_ServerClasses.size());
	for (const std::unique_ptr<ServerWeaponClass_t>& pClass : s_ServerClasses)
		vecWasLinked.push_back(pClass->m_bLinked);

	// Free the list slots of disabled classes before considering new ones.
	for (std::unique_ptr<ServerWeaponClass_t>& pClass : s_ServerClasses)
	{
		if (pClass->m_bLinked && !ServerWeapon_RosterContains(roster, pClass->m_svName))
		{
			ServerWeapon_Unlink(*pClass);
			bChanged = true;
		}
	}

	size_t nAdded = 0;
	if (!ServerWeapon_RegisterMissing(roster, nAdded, svError))
	{
		// Restore the previous links.
		for (size_t i = 0; i < s_ServerClasses.size(); i++)
		{
			const bool bWasLinked = i < vecWasLinked.size() ? vecWasLinked[i] : false;

			if (bWasLinked && !s_ServerClasses[i]->m_bLinked)
				ServerWeapon_Relink(*s_ServerClasses[i]);
			else if (!bWasLinked && s_ServerClasses[i]->m_bLinked)
				ServerWeapon_Unlink(*s_ServerClasses[i]);
		}

		bChanged = false;
		return false;
	}

	if (nAdded)
		bChanged = true;

	for (std::unique_ptr<ServerWeaponClass_t>& pClass : s_ServerClasses)
	{
		if (!pClass->m_bLinked && ServerWeapon_RosterContains(roster, pClass->m_svName))
		{
			ServerWeapon_Relink(*pClass);
			bChanged = true;
		}
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: the two weapon ID SendProps send the network order's IDs
//          (DynamicWeapons_NetworkOrder) instead of this registry's
//-----------------------------------------------------------------------------
static void ServerWeapon_ProjectileWeaponIdProxy(const SendProp* pProp, const void* pStructBase, const void* pData, DVariant* pOut, int iElement, int objectID)
{
	const int nNetworkId = s_ServerIdMap.Translate(*static_cast<const int*>(pData));
	s_pfnServerProjectileWeaponIdProxy(pProp, pStructBase, &nNetworkId, pOut, iElement, objectID);
}

static void ServerWeapon_ProjectileTrailWeaponIdProxy(const SendProp* pProp, const void* pStructBase, const void* pData, DVariant* pOut, int iElement, int objectID)
{
	const int nNetworkId = s_ServerIdMap.Translate(*static_cast<const int*>(pData));
	s_pfnServerProjectileTrailWeaponIdProxy(pProp, pStructBase, &nNetworkId, pOut, iElement, objectID);
}

static SendVarProxyFn ServerWeapon_SwapProxy(SendProp* pProp, const int nOffset, const SendVarProxyFn pfnProxy, const char* pszTable)
{
	if (pProp->m_Type != DPT_Int || !pProp->m_pVarName || strcmp(pProp->m_pVarName, SERVER_WEAPON_ID_PROP_NAME) != 0
		|| pProp->m_Offset != nOffset || pProp->m_nBits != DYNAMIC_WEAPONS_PROJECTILE_ID_BITS
		|| !DynamicWeapons_IsModuleCode(g_ServerDll.GetModuleBase(), reinterpret_cast<const void*>(pProp->m_ProxyFn)))
	{
		DynamicWeapons_Fatal("%s.%s is not the SendProp the SDK expects", pszTable, SERVER_WEAPON_ID_PROP_NAME);
	}

	const SendVarProxyFn pfnOriginal = pProp->m_ProxyFn;
	pProp->m_ProxyFn = pfnProxy;
	return pfnOriginal;
}

//-----------------------------------------------------------------------------
// Purpose: once a dynamic class exists. The engine reads the proxy of each
//          SendProp when it encodes (and when it pairs a listen server's
//          props with the local client's, engine.dll 0x1E6200, which sends a
//          prop with its own proxies through them), so the swap holds for
//          every later game.
//-----------------------------------------------------------------------------
static void ServerWeapon_InstallProxies()
{
	if (s_bServerProxiesInstalled)
		return;

	s_pfnServerProjectileWeaponIdProxy = ServerWeapon_SwapProxy(g_pServerProjectileWeaponIdProp, SERVER_PROJECTILE_WEAPON_ID_OFFSET,
		&ServerWeapon_ProjectileWeaponIdProxy, "DT_Projectile");
	s_pfnServerProjectileTrailWeaponIdProxy = ServerWeapon_SwapProxy(g_pServerProjectileTrailWeaponIdProp, SERVER_PROJECTILE_TRAIL_WEAPON_ID_OFFSET,
		&ServerWeapon_ProjectileTrailWeaponIdProxy, "DT_TEProjectileTrail");
	s_bServerProxiesInstalled = true;
}

//-----------------------------------------------------------------------------
// Purpose: maps every registry ID to the ID it travels as under 'roster':
//          the stock IDs to themselves, a class of the roster to its place in
//          the network order, a class outside it to 0. Caller holds
//          s_ServerMutex.
//-----------------------------------------------------------------------------
static void ServerWeapon_PublishIdMap(const DynamicWeaponsRoster_t& roster)
{
	std::vector<uint16> table(static_cast<size_t>(WeaponRegistry_Count(s_ServerRegistry)), 0);

	for (size_t i = 0; i <= DYNAMIC_WEAPONS_STOCK_COUNT && i < table.size(); i++)
		table[i] = static_cast<uint16>(i);

	const std::vector<std::string> order = DynamicWeapons_NetworkOrder(roster.m_Names);

	for (size_t i = 0; i < order.size(); i++)
	{
		const int nId = WeaponRegistry_Find(s_ServerRegistry, order[i].c_str());

		if (nId >= 0 && static_cast<size_t>(nId) < table.size())
			table[static_cast<size_t>(nId)] = static_cast<uint16>(DYNAMIC_WEAPONS_STOCK_COUNT + 1 + i);
	}

	s_ServerIdMap.Publish(std::move(table));
}

//-----------------------------------------------------------------------------
// Purpose: registers the manifest classes the module does not have
// Input  : bDeferrable - the first class list request may precede the game
//          filesystem; the request passes through and the lock registers
//-----------------------------------------------------------------------------
void DynamicWeapons_RegisterServer(const bool bDeferrable)
{
	std::lock_guard<std::mutex> lock(s_ServerMutex);

	if (s_bServerRegistered)
		return;

	if (bDeferrable && !s_bServerRegistering && !DynamicWeapons_FileSystemReady())
		return;

	if (s_bServerRegistering)
		DynamicWeapons_Fatal("server class registration is reentrant");

	if (*g_pbServerClassListLocked)
		DynamicWeapons_Fatal("the server class list is already locked; the weapon manifest was read too late");

	s_bServerRegistering = true;
	const DynamicWeaponsRoster_t roster = DynamicWeapons_ReadStartupRoster("server");
	size_t nAdded = 0;
	std::string svError;

	if (!ServerWeapon_RegisterMissing(roster, nAdded, svError))
		DynamicWeapons_Fatal("%s", svError.c_str());

	if (!s_ServerClasses.empty())
	{
		ServerWeapon_InstallProxies();
		ServerWeapon_PublishIdMap(roster);
	}

	DynamicWeapons_SetServerRoster(roster);
	s_bServerRegistered = true;
	s_bServerRegistering = false;
}

//-----------------------------------------------------------------------------
// Purpose: a connected client keeps the network order and class table it
//          signed on with; when the roster changes, clients whose userinfo
//          token no longer matches are dropped so they reconnect with the new
//          roster (the server's own listen host updates its token after this).
//-----------------------------------------------------------------------------
static void ServerWeapon_ReconcileConnectedClients(const DynamicWeaponsRoster_t& roster)
{
	if (!g_pServer)
		return;

	const int nMaxClients = g_pServer->GetMaxClients();

	for (int i = 0; i < nMaxClients; i++)
	{
		IClient* const pClient = g_pServer->GetClient(i);

		if (!pClient || !pClient->IsConnected() || pClient->IsFakeClient() || pClient->IsHLTV())
			continue;

		INetChannel* const pChannel = pClient->GetNetChannel();
		const char* const pszAddress = pChannel ? pChannel->GetAddress() : nullptr;

		if (pszAddress && (strcmp(pszAddress, "loopback") == 0 || strncmp(pszAddress, "[::1]", 5) == 0))
			continue;

		const char* const pszToken = pClient->GetUserSetting("delta_weapon_roster");
		const std::string svToken = pszToken && *pszToken ? pszToken : "none";

		if (svToken == roster.m_Token)
			continue;

		Msg(eDLL_T::SERVER, "R1Delta dynamic weapons: client %d has weapon roster %s, the new roster is %s; disconnecting it to reconnect with matching mods\n",
			i, svToken.c_str(), roster.m_Token.c_str());
		g_pServer->DisconnectClient(pClient, "Server weapon mods changed; reconnect to join with matching mods");
	}
}

static void ServerWeapon_HashU64(uint64& nHash, const uint64 nValue)
{
	nHash ^= nValue;
	nHash *= SERVER_WEAPON_STAMP_FNV_PRIME;
}

static void ServerWeapon_HashString(uint64& nHash, const char* const pszText)
{
	if (!pszText)
		return;

	for (const unsigned char* p = reinterpret_cast<const unsigned char*>(pszText); *p; ++p)
	{
		nHash ^= *p;
		nHash *= SERVER_WEAPON_STAMP_FNV_PRIME;
	}
}

static void ServerWeapon_HashFileStamp(uint64& nHash, const char* const pszRelativePath)
{
	ServerWeapon_HashString(nHash, pszRelativePath);

	char szNorm[MODFILE_MAX_PATH];
	char szResolved[MODFILE_MAX_PATH];
	if (CModFileCache::NormalizePath(pszRelativePath, szNorm, sizeof(szNorm)) > 0
		&& ModFileCache().Resolve(szNorm, szResolved, sizeof(szResolved)))
	{
		WIN32_FILE_ATTRIBUTE_DATA attr = {};
		if (GetFileAttributesExA(szResolved, GetFileExInfoStandard, &attr))
		{
			const uint64 nTime = (static_cast<uint64>(attr.ftLastWriteTime.dwHighDateTime) << 32)
				| static_cast<uint64>(attr.ftLastWriteTime.dwLowDateTime);
			const uint64 nSize = (static_cast<uint64>(attr.nFileSizeHigh) << 32)
				| static_cast<uint64>(attr.nFileSizeLow);
			ServerWeapon_HashU64(nHash, nTime);
			ServerWeapon_HashU64(nHash, nSize);
		}
	}

	if (g_pFullFileSystem)
	{
		const int64 nFsSize = g_pFullFileSystem->Size(pszRelativePath, "GAME");
		if (nFsSize >= 0)
			ServerWeapon_HashU64(nHash, static_cast<uint64>(nFsSize));
	}
}

static void ServerWeapon_HashWeaponScriptStamp(uint64& nHash, const char* const pszWeaponName)
{
	if (!pszWeaponName || !pszWeaponName[0])
		return;

	char szPath[MODFILE_MAX_PATH];
	snprintf(szPath, sizeof(szPath), "scripts/weapons/%s.txt", pszWeaponName);
	ServerWeapon_HashFileStamp(nHash, szPath);

	snprintf(szPath, sizeof(szPath), "overrides/scripts/weapons/%s.txt", pszWeaponName);
	ServerWeapon_HashFileStamp(nHash, szPath);

	snprintf(szPath, sizeof(szPath), "scripts/weapons/%s.ctx", pszWeaponName);
	ServerWeapon_HashFileStamp(nHash, szPath);
}

static uint64 ServerWeapon_ComputeContentStamp(const DynamicWeaponsRoster_t* const pRoster)
{
	uint64 nHash = SERVER_WEAPON_STAMP_FNV_OFFSET;
	ServerWeapon_HashU64(nHash, Addons_GetRevision());

	if (pRoster)
		ServerWeapon_HashString(nHash, pRoster->m_Token.c_str());

	ServerWeapon_HashFileStamp(nHash, "scripts/weapon_manifest.txt");
	ServerWeapon_HashFileStamp(nHash, "scripts/weapons/springs.txt");

	if (g_pppServerWeaponInfoBase && g_pnServerWeaponInfoCount)
	{
		void** const pEntries = *g_pppServerWeaponInfoBase;
		const uint16 nCount = *g_pnServerWeaponInfoCount;
		for (uint16 i = 0; pEntries && i < nCount; ++i)
		{
			const uint8* const pInfo = static_cast<const uint8*>(pEntries[3u * i + 2u]);
			if (pInfo && pInfo[SERVER_WEAPON_INFO_CLASSNAME_OFFSET] != 0)
				ServerWeapon_HashWeaponScriptStamp(nHash, reinterpret_cast<const char*>(pInfo + SERVER_WEAPON_INFO_CLASSNAME_OFFSET));
		}
	}

	if (pRoster)
	{
		for (const std::string& svName : pRoster->m_Names)
			ServerWeapon_HashWeaponScriptStamp(nHash, svName.c_str());
	}

	return nHash;
}

static void ServerWeapon_InvalidateWeaponInfoCache(const uint64 nNewStamp)
{
	if (!g_pppServerWeaponInfoBase || !g_pnServerWeaponInfoCount)
		return;

	void** const pEntries = *g_pppServerWeaponInfoBase;
	const uint16 nCount = *g_pnServerWeaponInfoCount;
	const bool bCanReparseLive = g_ppServerGameRules && *g_ppServerGameRules && v_ServerWeapon_Reparse;

	if (pEntries && nCount > 0)
	{
		for (uint16 i = 0; i < nCount; ++i)
		{
			uint8* const pInfo = static_cast<uint8*>(pEntries[3u * i + 2u]);
			if (!pInfo)
				continue;
			if (!bCanReparseLive && v_ServerWeaponInfo_ResetEntry)
				v_ServerWeaponInfo_ResetEntry(pInfo);
			pInfo[SERVER_WEAPON_INFO_PARSED_OFFSET] = 0;
			pInfo[SERVER_WEAPON_INFO_HUD_LOADED_OFFSET] = 0;
			pInfo[SERVER_WEAPON_INFO_PRECACHED_OFFSET] = 0;
		}
	}

	if (bCanReparseLive)
	{
		v_ServerWeapon_Reparse();
	}
	else
	{
		if (g_pnServerWeaponSpringsCount)
			*g_pnServerWeaponSpringsCount = 0;
		if (g_pbServerWeaponSpringsParsed)
			*g_pbServerWeaponSpringsParsed = 0;
	}

	s_nServerWeaponCacheRevision = Addons_GetRevision();
	s_nServerWeaponCacheStamp = nNewStamp;
}

bool DynamicWeapons_ValidateServerRoster()
{
	std::lock_guard<std::mutex> lock(s_ServerMutex);
	if (!s_bServerRegistered)
		return true;

	DynamicWeaponsRoster_t roster;
	std::string svError;
	if (!DynamicWeapons_ReadRoster(roster, svError))
	{
		Warning(eDLL_T::SERVER, "R1Delta dynamic weapons: %s; the map is not loaded\n", svError.c_str());
		return false;
	}
	return true;
}

bool DynamicWeapons_PrepareServerGame(const bool /*bServerDead*/)
{
	bool bChanged = false;
	DynamicWeaponsRoster_t roster;
	{
		std::lock_guard<std::mutex> lock(s_ServerMutex);

		// server_local.dll publishes its classes before any game; nothing to follow before that.
		if (!s_bServerRegistered)
			return true;

		std::string svError;

		if (!DynamicWeapons_ReadRoster(roster, svError))
		{
			Warning(eDLL_T::SERVER, "R1Delta dynamic weapons: %s; the map is not loaded\n", svError.c_str());
			return false;
		}

		const bool bWasLocked = *g_pbServerClassListLocked;
		*g_pbServerClassListLocked = false;
		const bool bSynced = ServerWeapon_SyncRoster(roster, bChanged, svError);
		*g_pbServerClassListLocked = bWasLocked;

		if (!bSynced)
		{
			Warning(eDLL_T::SERVER, "R1Delta dynamic weapons: %s; the map is not loaded\n", svError.c_str());
			return false;
		}

		if (!s_ServerClasses.empty())
		{
			ServerWeapon_InstallProxies();
			ServerWeapon_PublishIdMap(roster);
		}

		DynamicWeapons_SetServerRoster(roster);

		if (roster.m_bPresent)
			Msg(eDLL_T::SERVER, "R1Delta dynamic weapons: this game's weapon roster: %zu classes (%s)\n", roster.m_Names.size(), roster.m_Token.c_str());
	}

	const uint64 nStamp = ServerWeapon_ComputeContentStamp(&roster);
	if (s_nServerWeaponCacheRevision != Addons_GetRevision() || s_nServerWeaponCacheStamp != nStamp)
		ServerWeapon_InvalidateWeaponInfoCache(nStamp);

	// What SV_InitGameDLL (engine.dll 0x150960) does once: number the classes
	// again, now with the new ones (the list is sorted by name, so later IDs
	// shift); CGameServer::SpawnServer copies the count and its bit width
	// into the new game (0x153695). It calls LockServerClasses, whose hook
	// takes s_ServerMutex, so it runs after the lock is released.
	if (bChanged)
	{
		if (*g_ppLocalServerGameDLL)
			v_CGameServer__AssignClassIds(*g_ppLocalServerGameDLL);

		if (*g_ppMultiServerGameDLL)
			v_CGameServer__AssignClassIds(*g_ppMultiServerGameDLL);

		ServerWeapon_ReconcileConnectedClients(roster);
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: applies a changed addon selection while no game is running; with
//          a game running the next game applies it (PrepareServerGame), as
//          connected clients keep the class table they signed on with.
//-----------------------------------------------------------------------------
static void ServerWeapon_OnAddonsChanged()
{
	if (!s_bServerRegistered)
		return;

	if (g_pServer && g_pServer->GetState() != ss_dead)
	{
		Msg(eDLL_T::SERVER, "R1Delta dynamic weapons: the addon selection changed; the next game applies the new weapon roster\n");
		return;
	}

	ServerWeapon_InvalidateWeaponInfoCache(ServerWeapon_ComputeContentStamp(nullptr));

	bool bChanged = false;
	DynamicWeaponsRoster_t roster;
	std::string svError;
	{
		std::lock_guard<std::mutex> lock(s_ServerMutex);

		if (!DynamicWeapons_ReadRoster(roster, svError))
		{
			Warning(eDLL_T::SERVER, "R1Delta dynamic weapons: %s\n", svError.c_str());
			return;
		}

		const bool bWasLocked = *g_pbServerClassListLocked;
		*g_pbServerClassListLocked = false;
		const bool bSynced = ServerWeapon_SyncRoster(roster, bChanged, svError);
		*g_pbServerClassListLocked = bWasLocked;

		if (!bSynced)
		{
			Warning(eDLL_T::SERVER, "R1Delta dynamic weapons: %s\n", svError.c_str());
			return;
		}

		if (!s_ServerClasses.empty())
		{
			ServerWeapon_InstallProxies();
			ServerWeapon_PublishIdMap(roster);
		}

		DynamicWeapons_SetServerRoster(roster);
	}

	if (bChanged)
	{
		if (*g_ppLocalServerGameDLL)
			v_CGameServer__AssignClassIds(*g_ppLocalServerGameDLL);

		if (*g_ppMultiServerGameDLL)
			v_CGameServer__AssignClassIds(*g_ppMultiServerGameDLL);
	}
}

ON_DLL_LOAD("server_local.dll", DynamicWeaponServerBindings, [](CModule& module)
{
	Module_CheckedRVA(module, 0x7224FC, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 30 48 8B F9").GetPtr(v_ServerCrt_strdup);
	Module_CheckedRVA(module, 0x71C080, "E9 37 20 00 00 CC CC CC").GetPtr(v_ServerCrt_calloc);
	Module_CheckedRVA(module, 0xED7A0, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18").GetPtr(v_ServerWeaponRegistry__Insert);
	Module_CheckedRVA(module, 0x5E9E80, "48 89 4C 24 08 57 48 83 EC 40 48 C7 44 24 20 FE FF FF FF").GetPtr(v_CWeaponX__CWeaponX);
	Module_CheckedRVA(module, 0x3A3B80, "48 89 5C 24 18 48 89 74 24 20 57 48 83 EC 30").GetPtr(v_CWeaponX__PostConstruct);
	g_pServerWeaponRegistry = module.Offset(0xB6A430).RCast<void*>();
	g_ppServerClassHead = module.Offset(0xC31270).RCast<ServerClass**>();
	g_pbServerClassListLocked = module.Offset(0xC3113E).RCast<bool*>();
	g_pServerWeaponSendTable = module.Offset(0xE0A670).RCast<SendTable*>();
	g_pServerWeaponVTable = module.Offset(0x97AF08).RCast<void* const*>();
	// The SendProps the DT_Projectile (0x59EDC0) and DT_TEProjectileTrail
	// (0x5A09D0) builders construct m_weaponClassIndex in: 'lea rcx, prop'
	// before their SendPropInt calls.
	g_pServerProjectileWeaponIdProp = Module_CheckedRVA(module, 0x59EF1A, "48 8D 0D 8F DB 90 00").ResolveRelativeAddress(3, 7).RCast<SendProp*>();
	g_pServerProjectileTrailWeaponIdProp = Module_CheckedRVA(module, 0x5A0BAB, "48 8D 0D 56 C4 90 00").ResolveRelativeAddress(3, 7).RCast<SendProp*>();
	Module_CheckedRVA(module, 0x62D450, "40 53 48 83 EC 20 48 8B 91 08 02 00 00 48 8B D9 48 85 D2 74").GetPtr(v_ServerWeaponInfo_ResetEntry);
	Module_CheckedRVA(module, 0x630EC0, "48 83 EC 38 48 83 3D 74 02 60 00 00 0F 84 33 01 00 00 48 89 7C 24 30 B1").GetPtr(v_ServerWeapon_Reparse);
	g_ppServerGameRules = module.Offset(0xC31140).RCast<void**>();
	g_pppServerWeaponInfoBase = module.Offset(0xB6B588).RCast<void***>();
	g_pnServerWeaponInfoCount = module.Offset(0xB6B5A2).RCast<uint16*>();
	g_pbServerWeaponSpringsParsed = module.Offset(0xC4216F).RCast<uint8*>();
	g_pnServerWeaponSpringsCount = module.Offset(0xC42304).RCast<int*>();
	s_nServerWeaponCacheRevision = Addons_GetRevision();
	s_nServerWeaponCacheStamp = 0;
	s_ServerRegistry = { "server", g_pServerWeaponRegistry, v_ServerWeaponRegistry__Insert, v_ServerCrt_strdup };
	FileSystem_AddAddonsChangedCallback(&ServerWeapon_OnAddonsChanged);
});

// Deferred post-teardown roster sync: runs inside CGameServer::SpawnServer right
// after CGameServer::Clear() tears down the old level and right before SpawnServer
// copies m_nServerClasses (engine.dll+0x153695), so ServerClass unlinking/renumbering
// never mutates class IDs while live entities from the previous level still exist.
DECLARE_HOOK(DynamicWeapons_PostServerClearSync,
	"engine.dll + 0x14FCB0 : 48 83 EC 28 80 3D BB F7 19 02 00 0F 84 93 00 00 00 48 8B 0D A8 B9 1A 02",
	[](auto& hook) -> char
{
	const char nRes = hook.Original();
	DynamicWeapons_PrepareServerGame(true);
	return nRes;
});

ON_DLL_LOAD("engine.dll", DynamicWeaponServerEngineBindings, [](CModule& module)
{
	// CGameServer::AssignClassIds: calls LockServerClasses (+0x60) and GetAllServerClasses (+0x50) of its argument.
	Module_CheckedRVA(module, 0x1508C0, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B 01 48 8B F9 FF 50 60").GetPtr(v_CGameServer__AssignClassIds);
	// SV_InitGameDLL: 'mov rcx, localServerGameDLL' and 'mov rdx, multiServerGameDLL' before its AssignClassIds calls.
	g_ppLocalServerGameDLL = Module_CheckedRVA(module, 0x150AC3, "48 8B 0D 76 A8 1A 02").ResolveRelativeAddress(3, 7).RCast<void**>();
	g_ppMultiServerGameDLL = Module_CheckedRVA(module, 0x150AE2, "48 8B 15 3F A7 1A 02").ResolveRelativeAddress(3, 7).RCast<void**>();
});

//-----------------------------------------------------------------------------
// A projectile networks the weapon ID of the weapon that fired it
// (CProjectile+0xC14, an int set from CWeaponX::GetWeaponID by the
// FireWeapon* natives through 0x59F4E0) in the unsigned SendPropInt (0xF3CA0)
// "m_weaponClassIndex" of DT_Projectile (builder 0x59EDC0) and of the
// DT_TEProjectileTrail temp entity (builder 0x5A09D0); both pass
// 'mov dword ptr [rsp+20h],7' as nBits. 7 bits hold the stock IDs (0..100)
// but not the dynamic ones (101 and up): the client got the ID masked to its
// low 7 bits (157 -> 29, mp_weapon_arcrifle), assigned that weapon to the
// projectile (client 0x487C30) and stopped with the fatal "Weapon %s not
// precached; cannot assign to projectile" when it was not precached, or
// silently used the wrong weapon's settings when it was. The bit count is
// part of the transmitted SendTable, so the client's decoder follows the
// server; the SendTable CRC changes with it. This runs before the module's
// static initializers build the tables.
//-----------------------------------------------------------------------------
ON_DLL_LOAD("server_local.dll", DynamicWeaponProjectileIdBits, [](CModule& module)
{
	static_assert(DYNAMIC_WEAPONS_PROJECTILE_ID_BITS > 7 && DYNAMIC_WEAPONS_PROJECTILE_ID_BITS < 32);
	constexpr uint8 nBits = static_cast<uint8>(DYNAMIC_WEAPONS_PROJECTILE_ID_BITS);

	// DT_Projectile::m_weaponClassIndex (flags: r9d = SPROP_UNSIGNED).
	Module_CheckedRVA(module, 0x59EF32, "C7 44 24 20 07 00 00 00").Offset(4).Patch({ nBits });
	// DT_TEProjectileTrail::m_weaponClassIndex (flags: 'mov dword ptr [rsp+28h],1', SPROP_UNSIGNED).
	Module_CheckedRVA(module, 0x5A0BB2, "C7 44 24 20 07 00 00 00").Offset(4).Patch({ nBits });
});
