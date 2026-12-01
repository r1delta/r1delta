//=============================================================================//
//
// Purpose: Server half of the dynamic weapon registration (see
//          dynamic_weapons_server.h)
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "game/server/dynamic_weapons_server.h"
#include "game/server/util_server.h"
#include "game/server/baseentity.h"
#include "game/shared/dynamic_weapons_registry.h"
#include "server_class.h"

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
#include "game/shared/dynamic_weapons.h"

#include <memory>
#include <mutex>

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
	CDynamicWeaponFactory m_Factory;
	std::vector<void*> m_VTable;
};

}

static std::mutex s_ServerMutex;
static bool s_bServerRegistered = false;
static bool s_bServerRegistering = false;
// The native factory/class lists retain these records until process teardown;
// SDK hook shutdown must not leave those lists pointing into freed storage.
static auto& s_ServerClasses = *new std::vector<std::unique_ptr<ServerWeaponClass_t>>;
static CWeaponStubs s_ServerStubs;
static WeaponRegistry_t s_ServerRegistry;

//-----------------------------------------------------------------------------
// Purpose: builds a CWeaponX of the class, the way the stock factories do;
//          returns its IServerNetworkable
//-----------------------------------------------------------------------------
IServerNetworkable* CDynamicWeaponFactory::Create(const char* pszClassName)
{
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
// Purpose: the entity factory dictionary, the class list and the weapon
//          registry must not know the class yet
//-----------------------------------------------------------------------------
static void ServerWeapon_CheckCollisions(IEntityFactoryDictionary* pDictionary, const ServerWeaponClass_t& weaponClass)
{
	if (pDictionary->FindFactory(weaponClass.m_svName.c_str()))
		DynamicWeapons_Fatal("the manifest class %s collides with the server entity of that name", weaponClass.m_svName.c_str());

	for (const ServerClass* pClass = *g_ppServerClassHead; pClass; pClass = pClass->m_pNext)
	{
		if (_stricmp(pClass->m_pNetworkName, weaponClass.m_svNetworkName.c_str()) == 0)
			DynamicWeapons_Fatal("the manifest class %s collides with the server class %s", weaponClass.m_svName.c_str(), pClass->m_pNetworkName);
	}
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
	const std::vector<std::string>& roster = DynamicWeapons_ReadRoster("server");

	if (!roster.empty())
	{
		WeaponRegistry_CheckStock(s_ServerRegistry);
		ServerWeapon_CheckTemplates();

		IEntityFactoryDictionary* const pDictionary = EntityFactoryDictionary();

		for (const std::string& svName : roster)
		{
			// A class the engine already registers keeps its native identity and factory.
			if (WeaponRegistry_Find(s_ServerRegistry, svName.c_str()) != -1)
				continue;

			std::unique_ptr<ServerWeaponClass_t> pClass = std::make_unique<ServerWeaponClass_t>();
			pClass->m_svName = svName;
			pClass->m_svNetworkName = SERVER_NETWORK_PREFIX + svName;
			pClass->m_Factory.m_pClass = pClass.get();

			ServerWeapon_CheckCollisions(pDictionary, *pClass);
			// Inspect only our SDK-created factory's real Create callback;
			// never discover a native detour target from a live object's table.
			void* const* const callbacks = *reinterpret_cast<void* const* const*>(&pClass->m_Factory);
			DynamicWeapons_PinRegistrationModule(callbacks[0]);
			pClass->m_nWeaponId = WeaponRegistry_Add(s_ServerRegistry, svName.c_str());
			s_ServerClasses.push_back(std::move(pClass));
		}

		if (!s_ServerClasses.empty())
		{
			s_ServerStubs.Allocate(s_ServerClasses.size() * SERVER_STUBS_PER_CLASS);

			for (size_t i = 0; i < s_ServerClasses.size(); i++)
			{
				ServerWeaponClass_t& weaponClass = *s_ServerClasses[i];
				uint8* const pStubs = s_ServerStubs.Get(i * SERVER_STUBS_PER_CLASS);

				CWeaponStubs::WriteReturnInt(pStubs + SERVER_STUB_WEAPON_ID * WEAPON_STUB_SIZE, weaponClass.m_nWeaponId);
				CWeaponStubs::WriteReturnPointer(pStubs + SERVER_STUB_SERVER_CLASS * WEAPON_STUB_SIZE, &weaponClass.m_ServerClass);
			}

			s_ServerStubs.Seal();

			for (size_t i = 0; i < s_ServerClasses.size(); i++)
			{
				ServerWeaponClass_t& weaponClass = *s_ServerClasses[i];
				uint8* const pStubs = s_ServerStubs.Get(i * SERVER_STUBS_PER_CLASS);

				weaponClass.m_VTable.assign(g_pServerWeaponVTable - 1, g_pServerWeaponVTable + SERVER_WEAPON_VTABLE_SLOTS);
				weaponClass.m_VTable[1 + SERVER_WEAPON_SERVERCLASS_SLOT] = pStubs + SERVER_STUB_SERVER_CLASS * WEAPON_STUB_SIZE;
				weaponClass.m_VTable[1 + SERVER_WEAPON_ID_SLOT] = pStubs + SERVER_STUB_WEAPON_ID * WEAPON_STUB_SIZE;

				// What the static initializers of a stock class do: link the ServerClass
				// into the list and install the entity factory.
				new (&weaponClass.m_ServerClass) ServerClass(weaponClass.m_svNetworkName.c_str(), g_pServerWeaponSendTable);
				pDictionary->InstallFactory(&weaponClass.m_Factory, weaponClass.m_svName.c_str());

				Msg(eDLL_T::SERVER, "R1Delta dynamic weapons: server class %s, weapon ID %d\n", weaponClass.m_svName.c_str(), weaponClass.m_nWeaponId);
			}
		}

		DynamicWeapons_NoteRegistered(false, &s_ServerRegistry);
	}

	s_bServerRegistered = true;
	s_bServerRegistering = false;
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
	s_ServerRegistry = { "server", g_pServerWeaponRegistry, v_ServerWeaponRegistry__Insert, v_ServerCrt_strdup };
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
