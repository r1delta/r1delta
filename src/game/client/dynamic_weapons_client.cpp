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

#include <memory>
#include <mutex>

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
//          a game the client registers the classes of the new manifest and
//          publishes its roster token at once; during a connection the server
//          keeps the roster it signed the client on with, so the change takes
//          effect on the next connect or new game (which publish it anyway).
//-----------------------------------------------------------------------------
static void ClientWeapon_OnAddonsChanged()
{
	if (g_pClientState && g_pClientState->GetSignonState() != SIGNONSTATE::SIGNONSTATE_NONE)
	{
		Msg(eDLL_T::CLIENT, "R1Delta dynamic weapons: the addon selection changed; the roster updates on the next connect or game\n");
		return;
	}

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
	s_ClientRegistry = { "client", g_pClientWeaponRegistry, v_ClientWeaponRegistry__Insert, v_ClientCrt_strdup };
	DynamicWeapons_SetClientPrepare(&ClientWeapon_Prepare);
	Host_AddInitCallback(&DynamicWeapons_PublishRosterToken);
	FileSystem_AddAddonsChangedCallback(&ClientWeapon_OnAddonsChanged);
});
