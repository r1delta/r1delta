//=============================================================================//
//
// Purpose: Client half of the dynamic weapon registration (see
//          dynamic_weapons_client.h)
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/host.h"
#include "game/client/dynamic_weapons_client.h"
#include "game/shared/dynamic_weapons.h"
#include "game/shared/dynamic_weapons_registry.h"
#include "game/client/c_baseentity.h"
#include "client_class.h"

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
// Native registries retain these records until process teardown, including
// after SDK hook shutdown. Never free their tables from a static destructor.
static auto& s_ClientClasses = *new std::vector<std::unique_ptr<ClientWeaponClass_t>>;
static CWeaponStubs s_ClientStubs;
static WeaponRegistry_t s_ClientRegistry;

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
// Purpose: the weapon registry, the class list and the prediction class map
//          must not know the class yet
//-----------------------------------------------------------------------------
static void ClientWeapon_CheckCollisions(void* pClassMap, const ClientWeaponClass_t& weaponClass)
{
	if (v_ClassMap__Find(pClassMap, weaponClass.m_svPredictionName.c_str()))
		DynamicWeapons_Fatal("the manifest class %s collides with the predicted class %s", weaponClass.m_svName.c_str(), weaponClass.m_svPredictionName.c_str());

	for (const ClientClass* pClass = *g_ppClientClassHead; pClass; pClass = pClass->m_pNext)
	{
		if (_stricmp(pClass->m_pNetworkName, weaponClass.m_svNetworkName.c_str()) == 0)
			DynamicWeapons_Fatal("the manifest class %s collides with the client class %s", weaponClass.m_svName.c_str(), pClass->m_pNetworkName);
	}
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
// Purpose: registers the manifest classes the module does not have
//-----------------------------------------------------------------------------
void DynamicWeapons_RegisterClient()
{
	std::lock_guard<std::mutex> lock(s_ClientMutex);

	if (s_bClientRegistered)
		return;

	const std::vector<std::string>& roster = DynamicWeapons_ReadRoster("client");

	if (!roster.empty())
	{
		WeaponRegistry_CheckStock(s_ClientRegistry);
		ClientWeapon_CheckTemplates();

		void* const pClassMap = v_ClassMap__Get();

		for (const std::string& svName : roster)
		{
			// A class the engine already registers keeps its native identity.
			if (WeaponRegistry_Find(s_ClientRegistry, svName.c_str()) != -1)
				continue;

			std::unique_ptr<ClientWeaponClass_t> pClass = std::make_unique<ClientWeaponClass_t>();
			pClass->m_svName = svName;
			pClass->m_svNetworkName = CLIENT_NETWORK_PREFIX + svName;
			pClass->m_svPredictionName = CLIENT_PREDICTION_PREFIX + svName;

			ClientWeapon_CheckCollisions(pClassMap, *pClass);
			DynamicWeapons_PinRegistrationModule(reinterpret_cast<const void*>(&ClientWeaponClass_t::CreateNetworked));
			pClass->m_nWeaponId = WeaponRegistry_Add(s_ClientRegistry, svName.c_str());
			s_ClientClasses.push_back(std::move(pClass));
		}

		if (!s_ClientClasses.empty())
		{
			s_ClientStubs.Allocate(s_ClientClasses.size() * CLIENT_STUBS_PER_CLASS);

			for (size_t i = 0; i < s_ClientClasses.size(); i++)
			{
				ClientWeaponClass_t& weaponClass = *s_ClientClasses[i];
				uint8* const pStubs = s_ClientStubs.Get(i * CLIENT_STUBS_PER_CLASS);

				CWeaponStubs::WriteReturnInt(pStubs + CLIENT_STUB_WEAPON_ID * WEAPON_STUB_SIZE, weaponClass.m_nWeaponId);
				CWeaponStubs::WriteReturnPointer(pStubs + CLIENT_STUB_CLIENT_CLASS * WEAPON_STUB_SIZE, &weaponClass.m_ClientClass);
				CWeaponStubs::WriteTailCallR8(pStubs + CLIENT_STUB_CREATE_NETWORKED * WEAPON_STUB_SIZE, &weaponClass, reinterpret_cast<const void*>(&ClientWeaponClass_t::CreateNetworked));
				CWeaponStubs::WriteTailCallRcx(pStubs + CLIENT_STUB_CREATE_PREDICTED * WEAPON_STUB_SIZE, &weaponClass, reinterpret_cast<const void*>(&ClientWeaponClass_t::CreatePredicted));
			}

			s_ClientStubs.Seal();

			for (size_t i = 0; i < s_ClientClasses.size(); i++)
			{
				ClientWeaponClass_t& weaponClass = *s_ClientClasses[i];
				uint8* const pStubs = s_ClientStubs.Get(i * CLIENT_STUBS_PER_CLASS);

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
		}

		DynamicWeapons_NoteRegistered(true, &s_ClientRegistry);
	}

	s_bClientRegistered = true;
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
	s_ClientRegistry = { "client", g_pClientWeaponRegistry, v_ClientWeaponRegistry__Insert, v_ClientCrt_strdup };
	Host_AddInitCallback(&DynamicWeapons_PublishRosterToken);
});
