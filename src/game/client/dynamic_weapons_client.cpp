//=============================================================================//
//
// Purpose: Client half of the dynamic weapon registration (see
//          dynamic_weapons_client.h)
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/host.h"
#include "engine/baseclientstate.h"
#include "engine/filesystem_engine.h"
#include "filesystem/addonmanager.h"
#include "filesystem/basefilesystem.h"
#include "filesystem/filecache.h"
#include "game/client/dynamic_weapons_client.h"
#include "game/shared/dynamic_weapons.h"
#include "game/shared/dynamic_weapons_registry.h"
#include "game/client/c_baseentity.h"
#include "client_class.h"
#include "dt_recv.h"

// Private native placement-construction bindings. These do not expose a
// second C_WeaponX interface or mutate any native class table.
static char*(*v_ClientCrt_strdup)(const char*);
static void*(*v_ClientCrt_malloc)(size_t);
static int(*v_ClientWeaponRegistry__Insert)(void*, const WeaponRegistryRow_t*);
static void*(*v_ClassMap__Get)();
static void(*v_ClassMap__Add)(void*, const char*, const char*, int, void*);
static void*(*v_ClassMap__Find)(void*, const char*);
static void*(*v_C_WeaponX__C_WeaponX)(void*);
static void* g_pClientWeaponRegistry;
static ClientClass** g_ppClientClassHead;
static RecvTable* g_pClientWeaponRecvTable;
static void* const* g_pClientWeaponVTables[5];
static RecvProp* g_pClientProjectileWeaponIdProp;
static RecvProp* g_pClientProjectileTrailWeaponIdProp;
// client.dll weapon KV cache & native reparse helpers (verified from weapon_reparse @ 0x36BE70)
static void(*v_ClientWeaponInfo_ResetEntry)(void* pInfo);
static void(*v_ClientWeapon_RefreshLocalPlayerHud)();
static void(*v_ClientWeapon_SetSuppressSyncOpens)(bool bSuppress);
static void(*v_ClientWeapon_ParseSprings)(void* pFileSystem);
static void*(*v_ClientWeapon_ReadKV)(void* pFileSystem, const char* pszWeaponName, const char* pszEncKey);
static void(*v_ClientWeapon_ReloadHandles)(uint16 nSlot);
static void(*v_ClientWeapon_UpdateLiveEntities)();
static void** g_ppClientGameRules;            // client.dll + 0xC70238
static void** g_ppClientFileSystem;           // client.dll + 0xC702B8
static void*** g_pppClientWeaponInfoBase;     // client.dll + 0xB8E9E8
static uint16* g_pnClientWeaponInfoCount;     // client.dll + 0xB8EA02 (WORD1(qword_180B8EA00))
static uint8* g_pbClientWeaponSpringsParsed;  // client.dll + 0xC7D246
static int* g_pnClientWeaponSpringsCount;     // client.dll + 0xC7D258
static uint64 s_nClientWeaponCacheRevision = 0;
static uint64 s_nClientWeaponCacheStamp = 0;

#include <cstring>
#include <memory>
#include <mutex>

constexpr size_t CLIENT_WEAPON_INFO_PARSED_OFFSET = 0x0A;
constexpr size_t CLIENT_WEAPON_INFO_HUD_LOADED_OFFSET = 0x0B;
constexpr size_t CLIENT_WEAPON_INFO_PRECACHED_OFFSET = 0x0C;
constexpr size_t CLIENT_WEAPON_INFO_CLASSNAME_OFFSET = 0x0D;
constexpr size_t CLIENT_WEAPON_INFO_HANDLE_OFFSETS[] = { 0x208, 0x260, 0x2B8, 0x310 };
constexpr size_t CLIENT_GAMERULES_GET_ENCKEY_VTABLE_INDEX = 0xD0 / sizeof(void*);
constexpr size_t CLIENT_WEAPON_INFO_PARSE_VTABLE_INDEX = 0x08 / sizeof(void*);
constexpr int CLIENT_LEVEL_TYPE_LOBBY = 1;
constexpr uint64 CLIENT_WEAPON_STAMP_FNV_OFFSET = 14695981039346656037ULL;
constexpr uint64 CLIENT_WEAPON_STAMP_FNV_PRIME = 1099511628211ULL;

// C_WeaponX: allocated size and the five interface vtables set in its constructor.
constexpr size_t CLIENT_WEAPON_SIZE = 0x31F0;
constexpr size_t CLIENT_WEAPON_VTABLE_COUNT = 5;

// Slots of each vtable and the function the ones we replace hold in C_WeaponX.
constexpr size_t CLIENT_WEAPON_VTABLE_SLOTS[CLIENT_WEAPON_VTABLE_COUNT] = { 324, 33, 18, 5, 1 };
constexpr size_t CLIENT_WEAPON_ID_SLOT = 323;           // vtable 0: int GetWeaponID(), 0 in C_WeaponX
constexpr size_t CLIENT_WEAPON_CLIENTCLASS_SLOT = 2;    // vtable 2: ClientClass* GetClientClass()
constexpr size_t CLIENT_WEAPON_ID_VTABLE = 0;
constexpr size_t CLIENT_WEAPON_CLIENTCLASS_VTABLE = 2;

// The prediction class map names a class "C_<name>".
constexpr char CLIENT_PREDICTION_PREFIX[] = "C_";
constexpr char CLIENT_NETWORK_PREFIX[] = "C";

// Stubs of one class, in the order they sit in the stub page.
constexpr size_t CLIENT_STUB_WEAPON_ID = 0;
constexpr size_t CLIENT_STUB_CLIENT_CLASS = 1;
constexpr size_t CLIENT_STUB_CREATE_NETWORKED = 2;
constexpr size_t CLIENT_STUB_CREATE_PREDICTED = 3;
constexpr size_t CLIENT_STUBS_PER_CLASS = 4;

// The networked weapon IDs: name and storage offset of the two RecvProps
// (C_Projectile+0x2494 is what client 0x487C30 resolves to a weapon; the
// temp entity's +0x3C is what its handler 0x4898A0 resolves).
constexpr char CLIENT_WEAPON_ID_PROP_NAME[] = "m_weaponClassIndex";
constexpr int CLIENT_PROJECTILE_WEAPON_ID_OFFSET = 0x2494;
constexpr int CLIENT_PROJECTILE_TRAIL_WEAPON_ID_OFFSET = 0x3C;

namespace {

struct ClientWeaponClass_t
{
	static void* Construct(const ClientWeaponClass_t& weaponClass);
	static IClientNetworkable* CreateNetworked(int nEntityIndex, int nSerial, const ClientWeaponClass_t* pClass);
	static void* CreatePredicted(const ClientWeaponClass_t* pClass);

	std::string m_svName;
	std::string m_svNetworkName;
	std::string m_svPredictionName;
	int m_nWeaponId = -1;
	ClientClass m_ClientClass = {};
	std::vector<void*> m_VTables[CLIENT_WEAPON_VTABLE_COUNT];
};

}

static std::mutex s_ClientMutex;
static bool s_bClientRegistered = false;
static bool s_bClientTemplatesChecked = false;
static bool s_bClientProxiesInstalled = false;
// Native registries retain these records until process teardown, including
// after SDK hook shutdown. Never free their tables from a static destructor.
static auto& s_ClientClasses = *new std::vector<std::unique_ptr<ClientWeaponClass_t>>;
// One stub page per registration batch, executable while the classes exist.
static auto& s_ClientStubPages = *new std::vector<std::unique_ptr<CWeaponStubs>>;
static auto& s_ClientIdMap = *new CWeaponIdMap;
static WeaponRegistry_t s_ClientRegistry;
static RecvVarProxyFn s_pfnClientProjectileWeaponIdProxy;
static RecvVarProxyFn s_pfnClientProjectileTrailWeaponIdProxy;

//-----------------------------------------------------------------------------
// Purpose: builds a C_WeaponX of a dynamic class
//-----------------------------------------------------------------------------
void* ClientWeaponClass_t::Construct(const ClientWeaponClass_t& weaponClass)
{
	void* const pEntity = v_ClientCrt_malloc(CLIENT_WEAPON_SIZE);

	if (!pEntity)
		return nullptr;

	memset(pEntity, 0, CLIENT_WEAPON_SIZE);
	v_C_WeaponX__C_WeaponX(pEntity);

	// Only this fresh, unpublished allocation receives its private subclass
	// tables. Their complete native templates (including RTTI/secondary
	// interfaces/deleting entries) stay immutable; this is not a slot hook.
	void** const pVTablePointers = static_cast<void**>(pEntity);

	for (size_t i = 0; i < CLIENT_WEAPON_VTABLE_COUNT; i++)
		pVTablePointers[i] = const_cast<void**>(weaponClass.m_VTables[i].data() + 1);

	return pEntity;
}

//-----------------------------------------------------------------------------
// Purpose: ClientClass create function: a networked weapon of the server's
//          entity index and serial; returns its IClientNetworkable
//-----------------------------------------------------------------------------
IClientNetworkable* ClientWeaponClass_t::CreateNetworked(const int nEntityIndex, const int nSerial, const ClientWeaponClass_t* pClass)
{
	void* const pEntity = Construct(*pClass);

	if (!pEntity)
		return nullptr;

	static_cast<C_BaseEntity*>(pEntity)->Entity_Init(nEntityIndex, nSerial);
	return static_cast<IClientNetworkable*>(static_cast<C_BaseEntity*>(pEntity));
}

//-----------------------------------------------------------------------------
// Purpose: prediction class map create function
//-----------------------------------------------------------------------------
void* ClientWeaponClass_t::CreatePredicted(const ClientWeaponClass_t* pClass)
{
	return Construct(*pClass);
}

//-----------------------------------------------------------------------------
// Purpose: the class list and the prediction class map must not know the
//          class yet; false with the reason when one does
//-----------------------------------------------------------------------------
static bool ClientWeapon_CheckCollisions(void* pClassMap, const std::string& svName, std::string& svError)
{
	const std::string svPredictionName = CLIENT_PREDICTION_PREFIX + svName;
	const std::string svNetworkName = CLIENT_NETWORK_PREFIX + svName;

	if (v_ClassMap__Find(pClassMap, svPredictionName.c_str()))
	{
		svError = "the manifest class " + svName + " collides with the predicted class " + svPredictionName;
		return false;
	}

	for (const ClientClass* pClass = *g_ppClientClassHead; pClass; pClass = pClass->m_pNext)
	{
		if (_stricmp(pClass->m_pNetworkName, svNetworkName.c_str()) == 0)
		{
			svError = "the manifest class " + svName + " collides with the client class " + pClass->m_pNetworkName;
			return false;
		}
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: private construction-only class tables, copied once per registered
//          class; only its weapon ID and ClientClass getters differ.
//-----------------------------------------------------------------------------
static void ClientWeapon_BuildVTables(ClientWeaponClass_t& weaponClass, const uint8* pIdStub, const uint8* pClassStub)
{
	for (size_t i = 0; i < CLIENT_WEAPON_VTABLE_COUNT; i++)
		weaponClass.m_VTables[i].assign(g_pClientWeaponVTables[i] - 1,
			g_pClientWeaponVTables[i] + CLIENT_WEAPON_VTABLE_SLOTS[i]);

	weaponClass.m_VTables[CLIENT_WEAPON_ID_VTABLE][1 + CLIENT_WEAPON_ID_SLOT] = const_cast<uint8*>(pIdStub);
	weaponClass.m_VTables[CLIENT_WEAPON_CLIENTCLASS_VTABLE][1 + CLIENT_WEAPON_CLIENTCLASS_SLOT] = const_cast<uint8*>(pClassStub);
}

//-----------------------------------------------------------------------------
// Purpose: checks what a dynamic class is built from: the vtables are
//          C_WeaponX's, and the two slots we replace hold the stock stubs
//-----------------------------------------------------------------------------
static void ClientWeapon_CheckTemplates()
{
	for (size_t i = 0; i < CLIENT_WEAPON_VTABLE_COUNT; ++i)
		DynamicWeapons_CheckVTable(g_ClientDll.GetModuleBase(), g_pClientWeaponVTables[i],
			CLIENT_WEAPON_VTABLE_SLOTS[i], i * sizeof(void*), ".?AVC_WeaponX@@");

	// xor eax, eax; ret
	static const uint8 s_WeaponIdCode[] = { 0x33, 0xC0, 0xC3 };
	// lea rax, [rip+disp32]
	static const uint8 s_ClientClassCode[] = { 0x48, 0x8D, 0x05 };

	DynamicWeapons_CheckCode(g_pClientWeaponVTables[CLIENT_WEAPON_ID_VTABLE][CLIENT_WEAPON_ID_SLOT], s_WeaponIdCode, sizeof(s_WeaponIdCode), "C_WeaponX weapon ID getter");
	DynamicWeapons_CheckCode(g_pClientWeaponVTables[CLIENT_WEAPON_CLIENTCLASS_VTABLE][CLIENT_WEAPON_CLIENTCLASS_SLOT], s_ClientClassCode, sizeof(s_ClientClassCode), "C_WeaponX ClientClass getter");
}

//-----------------------------------------------------------------------------
// Purpose: registers the classes of 'roster' the module does not have yet;
//          false with the reason, registering nothing, when one cannot be.
//          The engine looks the client classes up by name when a server's
//          class list arrives (every connect), so a class added between
//          connections is found. Caller holds s_ClientMutex.
//-----------------------------------------------------------------------------
static bool ClientWeapon_RegisterMissing(const DynamicWeaponsRoster_t& roster, std::string& svError)
{
	void* const pClassMap = v_ClassMap__Get();
	std::vector<std::string> missing;

	for (const std::string& svName : roster.m_Names)
	{
		// A class the module already registers (natively or earlier) keeps its identity.
		if (WeaponRegistry_Find(s_ClientRegistry, svName.c_str()) != -1)
			continue;

		if (!ClientWeapon_CheckCollisions(pClassMap, svName, svError))
			return false;

		missing.push_back(svName);
	}

	if (missing.empty())
		return true;

	if (!s_bClientTemplatesChecked)
	{
		WeaponRegistry_CheckStock(s_ClientRegistry);
		ClientWeapon_CheckTemplates();
		s_bClientTemplatesChecked = true;
	}

	const size_t nFirst = s_ClientClasses.size();

	for (const std::string& svName : missing)
	{
		std::unique_ptr<ClientWeaponClass_t> pClass = std::make_unique<ClientWeaponClass_t>();
		pClass->m_svName = svName;
		pClass->m_svNetworkName = CLIENT_NETWORK_PREFIX + svName;
		pClass->m_svPredictionName = CLIENT_PREDICTION_PREFIX + svName;

		DynamicWeapons_PinRegistrationModule(reinterpret_cast<const void*>(&ClientWeaponClass_t::CreateNetworked));
		pClass->m_nWeaponId = WeaponRegistry_Add(s_ClientRegistry, svName.c_str());
		s_ClientClasses.push_back(std::move(pClass));
	}

	CWeaponStubs& stubs = *s_ClientStubPages.emplace_back(std::make_unique<CWeaponStubs>());
	stubs.Allocate(missing.size() * CLIENT_STUBS_PER_CLASS);

	for (size_t i = 0; i < missing.size(); i++)
	{
		ClientWeaponClass_t& weaponClass = *s_ClientClasses[nFirst + i];
		uint8* const pStubs = stubs.Get(i * CLIENT_STUBS_PER_CLASS);

		CWeaponStubs::WriteReturnInt(pStubs + CLIENT_STUB_WEAPON_ID * WEAPON_STUB_SIZE, weaponClass.m_nWeaponId);
		CWeaponStubs::WriteReturnPointer(pStubs + CLIENT_STUB_CLIENT_CLASS * WEAPON_STUB_SIZE, &weaponClass.m_ClientClass);
		CWeaponStubs::WriteTailCallR8(pStubs + CLIENT_STUB_CREATE_NETWORKED * WEAPON_STUB_SIZE, &weaponClass, reinterpret_cast<const void*>(&ClientWeaponClass_t::CreateNetworked));
		CWeaponStubs::WriteTailCallRcx(pStubs + CLIENT_STUB_CREATE_PREDICTED * WEAPON_STUB_SIZE, &weaponClass, reinterpret_cast<const void*>(&ClientWeaponClass_t::CreatePredicted));
	}

	stubs.Seal();

	for (size_t i = 0; i < missing.size(); i++)
	{
		ClientWeaponClass_t& weaponClass = *s_ClientClasses[nFirst + i];
		uint8* const pStubs = stubs.Get(i * CLIENT_STUBS_PER_CLASS);

		ClientWeapon_BuildVTables(weaponClass, pStubs + CLIENT_STUB_WEAPON_ID * WEAPON_STUB_SIZE, pStubs + CLIENT_STUB_CLIENT_CLASS * WEAPON_STUB_SIZE);

		// What the static initializers of a stock class do: link the ClientClass
		// into the list, then add the prediction class.
		ClientClass& clientClass = weaponClass.m_ClientClass;
		clientClass.m_pCreateFn = reinterpret_cast<CreateClientClassFn>(pStubs + CLIENT_STUB_CREATE_NETWORKED * WEAPON_STUB_SIZE);
		clientClass.m_pNetworkName = weaponClass.m_svNetworkName.c_str();
		clientClass.m_pRecvTable = g_pClientWeaponRecvTable;
		clientClass.m_pMapClassname = weaponClass.m_svName.c_str();
		clientClass.m_pNext = *g_ppClientClassHead;
		*g_ppClientClassHead = &clientClass;

		v_ClassMap__Add(pClassMap, weaponClass.m_svName.c_str(), weaponClass.m_svPredictionName.c_str(),
			static_cast<int>(CLIENT_WEAPON_SIZE), pStubs + CLIENT_STUB_CREATE_PREDICTED * WEAPON_STUB_SIZE);

		Msg(eDLL_T::CLIENT, "R1Delta dynamic weapons: client class %s, weapon ID %d\n", weaponClass.m_svName.c_str(), weaponClass.m_nWeaponId);
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: the two weapon ID RecvProps store this registry's ID of the
//          network order's ID they receive (DynamicWeapons_NetworkOrder)
//-----------------------------------------------------------------------------
static void ClientWeapon_ProjectileWeaponIdProxy(const CRecvProxyData* pData, void* pStruct, void* pOut)
{
	CRecvProxyData data = *pData;
	data.m_Value.m_Int = s_ClientIdMap.Translate(pData->m_Value.m_Int);
	s_pfnClientProjectileWeaponIdProxy(&data, pStruct, pOut);
}

static void ClientWeapon_ProjectileTrailWeaponIdProxy(const CRecvProxyData* pData, void* pStruct, void* pOut)
{
	CRecvProxyData data = *pData;
	data.m_Value.m_Int = s_ClientIdMap.Translate(pData->m_Value.m_Int);
	s_pfnClientProjectileTrailWeaponIdProxy(&data, pStruct, pOut);
}

static RecvVarProxyFn ClientWeapon_SwapProxy(RecvProp* pProp, const int nOffset, const RecvVarProxyFn pfnProxy, const char* pszTable)
{
	if (pProp->m_RecvType != DPT_Int || !pProp->m_pVarName || strcmp(pProp->m_pVarName, CLIENT_WEAPON_ID_PROP_NAME) != 0
		|| pProp->m_Offset != nOffset
		|| !DynamicWeapons_IsModuleCode(g_ClientDll.GetModuleBase(), reinterpret_cast<const void*>(pProp->m_ProxyFn)))
	{
		DynamicWeapons_Fatal("%s.%s (client) is not the RecvProp the SDK expects", pszTable, CLIENT_WEAPON_ID_PROP_NAME);
	}

	const RecvVarProxyFn pfnOriginal = pProp->m_ProxyFn;
	pProp->m_ProxyFn = pfnProxy;
	return pfnOriginal;
}

//-----------------------------------------------------------------------------
// Purpose: once a dynamic class exists. The decoders the engine builds at
//          each connect call the proxy of each RecvProp (a listen server's
//          local transfer too, engine.dll 0x1E6200), so the swap holds for
//          every later connection.
//-----------------------------------------------------------------------------
static void ClientWeapon_InstallProxies()
{
	if (s_bClientProxiesInstalled)
		return;

	s_pfnClientProjectileWeaponIdProxy = ClientWeapon_SwapProxy(g_pClientProjectileWeaponIdProp, CLIENT_PROJECTILE_WEAPON_ID_OFFSET,
		&ClientWeapon_ProjectileWeaponIdProxy, "DT_Projectile");
	s_pfnClientProjectileTrailWeaponIdProxy = ClientWeapon_SwapProxy(g_pClientProjectileTrailWeaponIdProp, CLIENT_PROJECTILE_TRAIL_WEAPON_ID_OFFSET,
		&ClientWeapon_ProjectileTrailWeaponIdProxy, "DT_TEProjectileTrail");
	s_bClientProxiesInstalled = true;
}

//-----------------------------------------------------------------------------
// Purpose: maps every network ID of 'roster' to this registry's ID: the stock
//          IDs to themselves, the network order to the registered classes.
//          Caller holds s_ClientMutex.
//-----------------------------------------------------------------------------
static void ClientWeapon_PublishIdMap(const DynamicWeaponsRoster_t& roster)
{
	const std::vector<std::string> order = DynamicWeapons_NetworkOrder(roster.m_Names);
	std::vector<uint16> table(DYNAMIC_WEAPONS_STOCK_COUNT + 1 + order.size(), 0);

	for (size_t i = 0; i <= DYNAMIC_WEAPONS_STOCK_COUNT; i++)
		table[i] = static_cast<uint16>(i);

	for (size_t i = 0; i < order.size(); i++)
	{
		const int nId = WeaponRegistry_Find(s_ClientRegistry, order[i].c_str());
		table[DYNAMIC_WEAPONS_STOCK_COUNT + 1 + i] = static_cast<uint16>(nId > 0 ? nId : 0);
	}

	s_ClientIdMap.Publish(std::move(table));
}

static bool ClientWeapon_IsOutOfMatch()
{
	if (!g_pClientState)
		return true;

	const SIGNONSTATE state = g_pClientState->GetSignonState();
	if (state == SIGNONSTATE::SIGNONSTATE_NONE || state < SIGNONSTATE::SIGNONSTATE_SPAWN)
		return true;

	return g_pClientState->m_nLevelType == CLIENT_LEVEL_TYPE_LOBBY;
}

static void ClientWeapon_HashU64(uint64& nHash, const uint64 nValue)
{
	nHash ^= nValue;
	nHash *= CLIENT_WEAPON_STAMP_FNV_PRIME;
}

static void ClientWeapon_HashString(uint64& nHash, const char* const pszText)
{
	if (!pszText)
		return;

	for (const unsigned char* p = reinterpret_cast<const unsigned char*>(pszText); *p; ++p)
	{
		nHash ^= *p;
		nHash *= CLIENT_WEAPON_STAMP_FNV_PRIME;
	}
}

static void ClientWeapon_HashFileStamp(uint64& nHash, const char* const pszRelativePath)
{
	ClientWeapon_HashString(nHash, pszRelativePath);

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
			ClientWeapon_HashU64(nHash, nTime);
			ClientWeapon_HashU64(nHash, nSize);
		}
	}

	if (g_pFullFileSystem)
	{
		const int64 nFsSize = g_pFullFileSystem->Size(pszRelativePath, "GAME");
		if (nFsSize >= 0)
			ClientWeapon_HashU64(nHash, static_cast<uint64>(nFsSize));
	}
}

static void ClientWeapon_HashWeaponScriptStamp(uint64& nHash, const char* const pszWeaponName)
{
	if (!pszWeaponName || !pszWeaponName[0])
		return;

	char szPath[MODFILE_MAX_PATH];
	snprintf(szPath, sizeof(szPath), "scripts/weapons/%s.txt", pszWeaponName);
	ClientWeapon_HashFileStamp(nHash, szPath);

	snprintf(szPath, sizeof(szPath), "overrides/scripts/weapons/%s.txt", pszWeaponName);
	ClientWeapon_HashFileStamp(nHash, szPath);

	snprintf(szPath, sizeof(szPath), "scripts/weapons/%s.ctx", pszWeaponName);
	ClientWeapon_HashFileStamp(nHash, szPath);
}

static uint64 ClientWeapon_ComputeContentStamp(const DynamicWeaponsRoster_t* const pRoster)
{
	uint64 nHash = CLIENT_WEAPON_STAMP_FNV_OFFSET;
	ClientWeapon_HashU64(nHash, Addons_GetRevision());

	if (pRoster)
		ClientWeapon_HashString(nHash, pRoster->m_Token.c_str());

	ClientWeapon_HashFileStamp(nHash, "scripts/weapon_manifest.txt");
	ClientWeapon_HashFileStamp(nHash, "scripts/weapons/springs.txt");

	if (g_pppClientWeaponInfoBase && g_pnClientWeaponInfoCount)
	{
		void** const pEntries = *g_pppClientWeaponInfoBase;
		const uint16 nCount = *g_pnClientWeaponInfoCount;
		for (uint16 i = 0; pEntries && i < nCount; ++i)
		{
			const uint8* const pInfo = static_cast<const uint8*>(pEntries[3u * i + 2u]);
			if (pInfo && pInfo[CLIENT_WEAPON_INFO_CLASSNAME_OFFSET] != 0)
				ClientWeapon_HashWeaponScriptStamp(nHash, reinterpret_cast<const char*>(pInfo + CLIENT_WEAPON_INFO_CLASSNAME_OFFSET));
		}
	}

	if (pRoster)
	{
		for (const std::string& svName : pRoster->m_Names)
			ClientWeapon_HashWeaponScriptStamp(nHash, svName.c_str());
	}

	return nHash;
}

static bool ClientWeapon_InfoHasLoadedHandles(const uint8* const pInfo)
{
	for (const size_t nOffset : CLIENT_WEAPON_INFO_HANDLE_OFFSETS)
	{
		void* pHandle = nullptr;
		std::memcpy(&pHandle, pInfo + nOffset, sizeof(pHandle));
		if (pHandle != nullptr)
			return true;
	}
	return false;
}

// Executes the exact client-local weapon reparse sequence from client.dll+0x36BE70
// (weapon_reparse), omitting its unconditional engine->ServerCmd("weapon_reparse_server")
// call so lobby/remote connections never emit a cheat command over the network.
static void ClientWeapon_ReparseLiveCache()
{
	void* const pGameRules = g_ppClientGameRules ? *g_ppClientGameRules : nullptr;
	void* const pFileSystem = g_ppClientFileSystem ? *g_ppClientFileSystem : nullptr;
	if (!pGameRules || !pFileSystem)
		return;

	if (v_ClientWeapon_RefreshLocalPlayerHud)
		v_ClientWeapon_RefreshLocalPlayerHud();

	if (v_ClientWeapon_SetSuppressSyncOpens)
		v_ClientWeapon_SetSuppressSyncOpens(true);

	if (g_pnClientWeaponSpringsCount)
		*g_pnClientWeaponSpringsCount = 0;
	if (g_pbClientWeaponSpringsParsed)
		*g_pbClientWeaponSpringsParsed = 0;
	if (v_ClientWeapon_ParseSprings)
		v_ClientWeapon_ParseSprings(pFileSystem);

	void** const pEntries = *g_pppClientWeaponInfoBase;
	const uint16 nCount = *g_pnClientWeaponInfoCount;
	using GetEncKeyFn_t = const char*(*)(void* pGameRules);
	using ParseWeaponFn_t = void(*)(void* pInfo, void* pKV, const char* pszWeaponName);

	for (uint16 i = 0; pEntries && i < nCount; ++i)
	{
		uint8* const pInfo = static_cast<uint8*>(pEntries[3u * i + 2u]);
		if (!pInfo || pInfo[CLIENT_WEAPON_INFO_CLASSNAME_OFFSET] == 0)
			continue;

		const bool bHadHandles = ClientWeapon_InfoHasLoadedHandles(pInfo);
		if (v_ClientWeaponInfo_ResetEntry)
			v_ClientWeaponInfo_ResetEntry(pInfo);

		const char* const pszClassName = reinterpret_cast<const char*>(pInfo + CLIENT_WEAPON_INFO_CLASSNAME_OFFSET);
		void* const* const pRulesVTable = *static_cast<void* const* const*>(pGameRules);
		const auto pfnGetEncKey = reinterpret_cast<GetEncKeyFn_t>(pRulesVTable[CLIENT_GAMERULES_GET_ENCKEY_VTABLE_INDEX]);
		const char* const pszEncKey = pfnGetEncKey ? pfnGetEncKey(pGameRules) : nullptr;

		void* const pKV = v_ClientWeapon_ReadKV ? v_ClientWeapon_ReadKV(pFileSystem, pszClassName, pszEncKey) : nullptr;
		if (pKV)
		{
			void* const* const pInfoVTable = *reinterpret_cast<void* const* const*>(pInfo);
			const auto pfnParse = reinterpret_cast<ParseWeaponFn_t>(pInfoVTable[CLIENT_WEAPON_INFO_PARSE_VTABLE_INDEX]);
			pfnParse(pInfo, pKV, pszClassName);
			pInfo[CLIENT_WEAPON_INFO_PRECACHED_OFFSET] = 0;
		}

		if (bHadHandles && v_ClientWeapon_ReloadHandles)
			v_ClientWeapon_ReloadHandles(i);
	}

	if (v_ClientWeapon_UpdateLiveEntities)
		v_ClientWeapon_UpdateLiveEntities();

	if (v_ClientWeapon_SetSuppressSyncOpens)
		v_ClientWeapon_SetSuppressSyncOpens(false);
}

static void ClientWeapon_InvalidateWeaponInfoCache(const uint64 nNewStamp)
{
	if (!g_pppClientWeaponInfoBase || !g_pnClientWeaponInfoCount)
		return;

	void** const pEntries = *g_pppClientWeaponInfoBase;
	const uint16 nCount = *g_pnClientWeaponInfoCount;
	const bool bCanReparseLive = g_ppClientGameRules && *g_ppClientGameRules
		&& g_ppClientFileSystem && *g_ppClientFileSystem && ClientWeapon_IsOutOfMatch();

	if (pEntries && nCount > 0)
	{
		for (uint16 i = 0; i < nCount; ++i)
		{
			uint8* const pInfo = static_cast<uint8*>(pEntries[3u * i + 2u]);
			if (!pInfo)
				continue;
			if (!bCanReparseLive && v_ClientWeaponInfo_ResetEntry)
				v_ClientWeaponInfo_ResetEntry(pInfo);
			pInfo[CLIENT_WEAPON_INFO_PARSED_OFFSET] = 0;
			pInfo[CLIENT_WEAPON_INFO_HUD_LOADED_OFFSET] = 0;
			pInfo[CLIENT_WEAPON_INFO_PRECACHED_OFFSET] = 0;
		}
	}

	if (bCanReparseLive)
	{
		ClientWeapon_ReparseLiveCache();
	}
	else
	{
		if (g_pnClientWeaponSpringsCount)
			*g_pnClientWeaponSpringsCount = 0;
		if (g_pbClientWeaponSpringsParsed)
			*g_pbClientWeaponSpringsParsed = 0;
	}

	s_nClientWeaponCacheRevision = Addons_GetRevision();
	s_nClientWeaponCacheStamp = nNewStamp;
}

//-----------------------------------------------------------------------------
// Purpose: DynamicWeapons_PublishRosterToken's client half: registers what
//          'roster' adds and adopts its network order. Before the client
//          publishes its classes at startup, DynamicWeapons_RegisterClient
//          does both.
//-----------------------------------------------------------------------------
static bool ClientWeapon_Prepare(const DynamicWeaponsRoster_t& roster, std::string& svError)
{
	std::lock_guard<std::mutex> lock(s_ClientMutex);

	if (!s_bClientRegistered)
		return true;

	const uint64 nStamp = ClientWeapon_ComputeContentStamp(&roster);
	if (ClientWeapon_IsOutOfMatch()
		&& (s_nClientWeaponCacheRevision != Addons_GetRevision() || s_nClientWeaponCacheStamp != nStamp))
	{
		ClientWeapon_InvalidateWeaponInfoCache(nStamp);
	}

	if (!ClientWeapon_RegisterMissing(roster, svError))
		return false;

	if (!s_ClientClasses.empty())
	{
		ClientWeapon_InstallProxies();
		ClientWeapon_PublishIdMap(roster);
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: applies an addon selection change without a restart: while out of
//          a match (disconnected or on mp_lobby) the client reparses weapon
//          scripts, registers new classes and publishes its roster token at
//          once; during a real match the server keeps the roster it signed the
//          client on with, so the change takes effect on the next connect.
//-----------------------------------------------------------------------------
static void ClientWeapon_OnAddonsChanged()
{
	if (!ClientWeapon_IsOutOfMatch())
	{
		Msg(eDLL_T::CLIENT, "R1Delta dynamic weapons: the addon selection changed; the roster updates on the next connect or game\n");
		return;
	}

	const uint64 nStamp = ClientWeapon_ComputeContentStamp(nullptr);
	ClientWeapon_InvalidateWeaponInfoCache(nStamp);
	DynamicWeapons_PublishRosterToken();
}

//-----------------------------------------------------------------------------
// Purpose: registers the manifest classes the module does not have
//-----------------------------------------------------------------------------
void DynamicWeapons_RegisterClient()
{
	{
		std::lock_guard<std::mutex> lock(s_ClientMutex);

		if (s_bClientRegistered)
			return;

		const DynamicWeaponsRoster_t roster = DynamicWeapons_ReadStartupRoster("client");
		std::string svError;

		if (!ClientWeapon_RegisterMissing(roster, svError))
			DynamicWeapons_Fatal("%s", svError.c_str());

		if (!s_ClientClasses.empty())
		{
			ClientWeapon_InstallProxies();
			ClientWeapon_PublishIdMap(roster);
		}

		s_bClientRegistered = true;
	}

	DynamicWeapons_PublishRosterToken();
}

ON_DLL_LOAD_CLIENT("client.dll", DynamicWeaponClientBindings, [](CModule& module)
{
	Module_CheckedRVA(module, 0x77A5F4, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 30 48 8B F9 48 85 C9").GetPtr(v_ClientCrt_strdup);
	Module_CheckedRVA(module, 0x75DAC8, "E9 53 8C 01 00 CC CC CC").GetPtr(v_ClientCrt_malloc);
	Module_CheckedRVA(module, 0x1AF6B0, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56").GetPtr(v_ClientWeaponRegistry__Insert);
	Module_CheckedRVA(module, 0x1919C0, "48 83 EC 28 65 48 8B 04 25 58 00 00 00 8B 0D C9 19 AC 00").GetPtr(v_ClassMap__Get);
	Module_CheckedRVA(module, 0x191A90, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 81 EC B0 00 00 00").GetPtr(v_ClassMap__Add);
	Module_CheckedRVA(module, 0x191BB0, "40 53 48 83 EC 20 48 89 54 24 38 48 8B D9 48 85 D2 74 62").GetPtr(v_ClassMap__Find);
	Module_CheckedRVA(module, 0x506E50, "48 89 4C 24 08 57 48 83 EC 40 48 C7 44 24 20 FE FF FF FF").GetPtr(v_C_WeaponX__C_WeaponX);
	g_pClientWeaponRegistry = module.Offset(0xBA2C00).RCast<void*>();
	g_ppClientClassHead = module.Offset(0xC703A8).RCast<ClientClass**>();
	g_pClientWeaponRecvTable = module.Offset(0x146BDC8).RCast<RecvTable*>();
	g_pClientWeaponVTables[0] = module.Offset(0x951280).RCast<void* const*>();
	g_pClientWeaponVTables[1] = module.Offset(0x972FE8).RCast<void* const*>();
	g_pClientWeaponVTables[2] = module.Offset(0x975948).RCast<void* const*>();
	g_pClientWeaponVTables[3] = module.Offset(0x94EEF0).RCast<void* const*>();
	g_pClientWeaponVTables[4] = module.Offset(0x990F20).RCast<void* const*>();
	// The RecvProps the DT_Projectile (0x4872A0) and DT_TEProjectileTrail
	// (0x489490) table initializers fill in place: the store of the prop
	// name, the RecvProp's first field.
	g_pClientProjectileWeaponIdProp = Module_CheckedRVA(module, 0x48739F, "48 89 05 5A 26 40 01").ResolveRelativeAddress(3, 7).RCast<RecvProp*>();
	g_pClientProjectileTrailWeaponIdProp = Module_CheckedRVA(module, 0x489788, "48 89 05 C1 FF 3F 01").ResolveRelativeAddress(3, 7).RCast<RecvProp*>();
	// Verify weapon_reparse (0x36BE70) and bind its client-local reparse helpers.
	Module_CheckedRVA(module, 0x36BE70, "48 83 EC 38 E8 C7 01 11 00 48 8B 0D 58 44 90 00 48 8D 15 E1 8E 55 00 41");
	Module_CheckedRVA(module, 0x368060, "40 53 48 83 EC 20 48 8B 91 60 02 00 00 48 8B D9 48 85 D2 74").GetPtr(v_ClientWeaponInfo_ResetEntry);
	Module_CheckedRVA(module, 0x47C040, "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 44 0F B6 05 80 44 7F 00 48").GetPtr(v_ClientWeapon_RefreshLocalPlayerHud);
	Module_CheckedRVA(module, 0x34DEC0, "40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 40 0F B6 D9 8B").GetPtr(v_ClientWeapon_SetSuppressSyncOpens);
	Module_CheckedRVA(module, 0x6875C0, "41 56 48 83 EC 40 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 50 48 89 6C 24").GetPtr(v_ClientWeapon_ParseSprings);
	Module_CheckedRVA(module, 0x687BD0, "48 89 5C 24 08 48 89 74 24 10 57 48 81 EC 20 01 00 00 49 8B D8 48 8B FA").GetPtr(v_ClientWeapon_ReadKV);
	Module_CheckedRVA(module, 0x368000, "40 53 48 83 EC 20 0F B7 C1 48 8D 0C 40 48 8B 05 D4 69 82 00 48 8B 5C C8").GetPtr(v_ClientWeapon_ReloadHandles);
	Module_CheckedRVA(module, 0x36BD80, "40 57 48 83 EC 20 48 8B 3D CB 69 9A 00 48 85 FF 0F 84 CC 00 00 00 48 89").GetPtr(v_ClientWeapon_UpdateLiveEntities);
	g_ppClientGameRules = module.Offset(0xC70238).RCast<void**>();
	g_ppClientFileSystem = module.Offset(0xC702B8).RCast<void**>();
	g_pppClientWeaponInfoBase = module.Offset(0xB8E9E8).RCast<void***>();
	g_pnClientWeaponInfoCount = module.Offset(0xB8EA02).RCast<uint16*>();
	g_pbClientWeaponSpringsParsed = module.Offset(0xC7D246).RCast<uint8*>();
	g_pnClientWeaponSpringsCount = module.Offset(0xC7D258).RCast<int*>();
	s_nClientWeaponCacheRevision = Addons_GetRevision();
	s_nClientWeaponCacheStamp = 0;
	s_ClientRegistry = { "client", g_pClientWeaponRegistry, v_ClientWeaponRegistry__Insert, v_ClientCrt_strdup };
	DynamicWeapons_SetClientPrepare(&ClientWeapon_Prepare);
	Host_AddInitCallback(&DynamicWeapons_PublishRosterToken);
	FileSystem_AddAddonsChangedCallback(&ClientWeapon_OnAddonsChanged);
});
