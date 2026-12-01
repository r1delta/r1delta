//=============================================================================//
//
// Purpose: native weapon name registry shared by client.dll and
//          server_local.dll, and the helpers the dynamic weapon classes are
//          built from (docs/re/dynamic_weapons.md)
//
// Each game module keeps its weapon class names in a CUtlRBTree<char*> filled
// by static initializers; the index of a name in the tree is the weapon ID the
// module and its scripts use. The TFO client and server register the same
// 100 names in the same order (plus the empty name at index 0), so the stock
// IDs agree everywhere. Names appended later take the next index, so their
// IDs depend on what a process registered before; the networked IDs are
// translated (CWeaponIdMap).
//
//=============================================================================//
#ifndef DYNAMIC_WEAPONS_REGISTRY_H
#define DYNAMIC_WEAPONS_REGISTRY_H

#include "tier0/platform.h"
#include <atomic>
#include <memory>
#include <vector>

// Weapon names the TFO modules register, in registration order (ID = index + 1).
constexpr size_t DYNAMIC_WEAPONS_STOCK_COUNT = 100;
extern const char* const g_DynamicWeaponsStockNames[DYNAMIC_WEAPONS_STOCK_COUNT];

// Bits a projectile's weapon ID travels in: the server widens the
// "m_weaponClassIndex" SendProps of DT_Projectile and DT_TEProjectileTrail
// from TFO's 7 bits (IDs 0..127) to this (dynamic_weapons_server.cpp), so a
// registered ID may not exceed DYNAMIC_WEAPONS_MAX_WEAPON_ID.
constexpr int DYNAMIC_WEAPONS_PROJECTILE_ID_BITS = 16;
constexpr int DYNAMIC_WEAPONS_MAX_WEAPON_ID = (1 << DYNAMIC_WEAPONS_PROJECTILE_ID_BITS) - 1;

// A tree node holds this row at +0x10.
struct WeaponRegistryRow_t
{
	char* m_pszName;
	uint32 m_nExtra;
	uint32 m_nPadding;
};

typedef int(*WeaponRegistryInsertFn_t)(void* pTree, const WeaponRegistryRow_t* pRow);
typedef char*(*WeaponRegistryDuplicateFn_t)(const char* pszName);

// One module's registry: the tree and that module's own functions.
struct WeaponRegistry_t
{
	const char* m_pszSide; // "client" or "server", for messages
	void* m_pTree;
	WeaponRegistryInsertFn_t m_pfnInsert;
	WeaponRegistryDuplicateFn_t m_pfnDuplicate;
};

// Tree index of 'pszName' (the weapon ID), -1 when it is not registered. Uses
// the tree's own comparator, so case and ordering follow the engine.
int WeaponRegistry_Find(const WeaponRegistry_t& registry, const char* pszName);

// Appends 'pszName' and returns its ID; fatal when it exists, the insert fails
// or the ID exceeds DYNAMIC_WEAPONS_MAX_WEAPON_ID.
int WeaponRegistry_Add(const WeaponRegistry_t& registry, const char* pszName);

// Number of names in the registry; the IDs are 0 .. count - 1 (nothing is
// ever removed).
int WeaponRegistry_Count(const WeaponRegistry_t& registry);

// Fatal unless the live registry is exactly the empty name plus
// g_DynamicWeaponsStockNames: only then the stock IDs are the network IDs on
// every side. Checked before a module's first addition.
void WeaponRegistry_CheckStock(const WeaponRegistry_t& registry);

// Translation of one networked weapon ID field between this module's registry
// IDs and the network order (DynamicWeapons_NetworkOrder). The network proxies
// read it on whatever thread encodes or decodes entities while the main thread
// publishes a new table between games, so a published table is never changed
// or freed (a few per session).
class CWeaponIdMap
{
public:
	// The ID 'nId' maps to; 0 (no weapon) outside the table, unchanged before
	// the first table.
	int Translate(int nId) const;
	// Main thread only.
	void Publish(std::vector<uint16> table);

private:
	std::atomic<const std::vector<uint16>*> m_pTable{ nullptr };
	std::vector<std::unique_ptr<const std::vector<uint16>>> m_Published;
};

// Fatal with a message naming the problem. Never returns.
[[noreturn]] void DynamicWeapons_Fatal(const char* pszFormat, ...);

// Native class/factory registries have no removal API. Before the first
// irreversible insertion, retain the module containing the actual SDK callback.
void DynamicWeapons_PinRegistrationModule(const void* pCallback);

// True when 'pAddress' lies in an executable section of the module at
// 'nModuleBase' (a native callback the SDK chains to).
bool DynamicWeapons_IsModuleCode(uintp nModuleBase, const void* pAddress);

// Checks the exact immutable native template, its complete executable extent
// and the RTTI subobject displacement before private dynamic-class construction.
void DynamicWeapons_CheckVTable(uintp nModuleBase, void* const* pVTable, size_t nSlots,
	size_t nSubobjectOffset, const char* pszTypeName);

// Fatal unless the code at 'pFunction' starts with these bytes. Used on the
// virtual functions whose slot a dynamic class replaces.
void DynamicWeapons_CheckCode(const void* pFunction, const uint8* pBytes, size_t nLength, const char* pszName);


// Executable stubs of the dynamic classes. Allocate, fill, then Seal: the page
// is writable until Seal and executable after it.
constexpr size_t WEAPON_STUB_SIZE = 32;

class CWeaponStubs
{
public:
	CWeaponStubs() = default;
	CWeaponStubs(const CWeaponStubs&) = delete;
	CWeaponStubs& operator=(const CWeaponStubs&) = delete;

	void Allocate(size_t nStubs);
	void Seal();

	uint8* Get(size_t nIndex) const { return m_pPage + nIndex * WEAPON_STUB_SIZE; }

	// mov eax, nValue; ret
	static void WriteReturnInt(uint8* pCode, int nValue);
	// mov rax, pValue; ret
	static void WriteReturnPointer(uint8* pCode, const void* pValue);
	// mov <r8 or rcx>, pArgument; mov rax, pTarget; jmp rax: calls the target with one more argument
	static void WriteTailCallR8(uint8* pCode, const void* pArgument, const void* pTarget);
	static void WriteTailCallRcx(uint8* pCode, const void* pArgument, const void* pTarget);

private:
	uint8* m_pPage = nullptr;
	size_t m_nSize = 0;
};

#endif // DYNAMIC_WEAPONS_REGISTRY_H
