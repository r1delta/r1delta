//=============================================================================//
//
// Purpose: native weapon name registry and class building blocks (see
//          dynamic_weapons_registry.h)
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "game/shared/dynamic_weapons_registry.h"

#include <cstdarg>

const char* const g_DynamicWeaponsStockNames[DYNAMIC_WEAPONS_STOCK_COUNT] =
{
	"mp_titanweapon_40mm", "mp_titanweapon_arc_cannon", "mp_titanweapon_dumbfire_rockets",
	"mp_titanweapon_mortar", "mp_titanweapon_rocket_launcher", "mp_titanweapon_shoulder_rockets",
	"mp_titanweapon_homing_rockets", "mp_titanweapon_airburst_rockets", "mp_titanweapon_salvo_rockets",
	"mp_titanweapon_shotgun", "mp_titanweapon_minigun", "mp_titanweapon_charge_cannon", "mp_titanweapon_sniper",
	"mp_titanweapon_triple_threat", "mp_titanweapon_xo16", "mp_titanweapon_vortex_shield",
	"mp_titanweapon_shoulder_turret", "mp_titanweapon_orbital_strike", "mp_projectile_orbital_strike",
	"mp_projectile_cluster_burst", "mp_titanability_bubble_shield", "mp_titanability_cloak",
	"mp_titanability_emp", "mp_titanability_fusion_core", "mp_titanability_healthdrop",
	"mp_titanability_ogre_core", "mp_titanability_smoke", "mp_titanability_trophy", "mp_weapon_arcrifle",
	"mp_weapon_autopistol", "mp_weapon_anti_titan_rifle", "mp_weapon_arc_rifle", "mp_weapon_car",
	"mp_weapon_ai_car", "mp_weapon_chargerifle", "mp_weapon_dmr", "mp_weapon_defender",
	"mp_weapon_frag_grenade", "mp_weapon_g2", "mp_weapon_garand", "mp_weapon_grenade_emp", "mp_weapon_hemlok",
	"mp_weapon_laser_mine", "mp_weapon_lmg", "mp_weapon_proximity_mine", "mp_weapon_mgl", "mp_weapon_pss",
	"mp_weapon_rocket_launcher", "mp_weapon_shotgun", "mp_weapon_semipistol", "mp_weapon_smart_pistol",
	"mp_weapon_skyfish_pistol", "mp_weapon_smr", "mp_weapon_sniper", "mp_weapon_suck", "mp_weapon_r97",
	"mp_weapon_ai_r97", "mp_weapon_rspn101", "mp_weapon_ai_r101", "mp_weapon_satchel", "mp_weapon_vortex_rifle",
	"mp_weapon_wingman", "mp_weapon_sr_valkyrie", "mp_weapon_twinb_shotgun", "mp_ability_cloak",
	"mp_ability_heal", "mp_ability_emp", "mp_ability_sonar", "mp_turretweapon_rockets", "mp_weapon_mega_turret",
	"mp_weapon_mega_turret_aa", "mp_weapon_yh803", "mp_weapon_yh803_bullet", "mp_weapon_mega1",
	"mp_weapon_mega2", "mp_weapon_mega3", "mp_weapon_mega4", "mp_weapon_mega5", "mp_weapon_mega6",
	"mp_weapon_mega7", "mp_weapon_mega8", "mp_weapon_mega9", "mp_weapon_mega10", "weapon_rspn101",
	"weapon_mega1", "weapon_mega2", "weapon_mega3", "weapon_mega4", "weapon_mega5", "weapon_cubemap",
	"mp_weapon_test01", "mp_weapon_test02", "mp_weapon_test03", "mp_weapon_test04", "mp_weapon_test05",
	"mp_weapon_test06", "mp_weapon_test07", "mp_weapon_test08", "mp_weapon_test09", "mp_weapon_test10",
};

// CUtlRBTree<char*> as the engine lays it out.
constexpr ptrdiff_t RBTREE_COMPARATOR_OFFSET = 0x00; // bool(*)(const Row*, const Row*): "less"
constexpr ptrdiff_t RBTREE_NODES_OFFSET = 0x08;
constexpr ptrdiff_t RBTREE_ROOT_OFFSET = 0x20;
constexpr ptrdiff_t RBTREE_COUNT_OFFSET = 0x24;
constexpr int RBTREE_INVALID_INDEX = -1;

constexpr size_t RBTREE_NODE_SIZE = 0x20;
constexpr ptrdiff_t RBTREE_NODE_LEFT_OFFSET = 0x00;
constexpr ptrdiff_t RBTREE_NODE_RIGHT_OFFSET = 0x04;
constexpr ptrdiff_t RBTREE_NODE_ROW_OFFSET = 0x10;

// Nodes in the tree after the static initializers: the empty name plus the stock names.
constexpr int WEAPON_REGISTRY_STOCK_NODES = static_cast<int>(DYNAMIC_WEAPONS_STOCK_COUNT) + 1;

template<typename T>
static T& At(void* pBase, const ptrdiff_t nOffset)
{
	return *reinterpret_cast<T*>(static_cast<uint8*>(pBase) + nOffset);
}

//-----------------------------------------------------------------------------
// Purpose: fatal error with a message naming the problem
//-----------------------------------------------------------------------------
void DynamicWeapons_Fatal(const char* pszFormat, ...)
{
	char szMessage[512];

	va_list args;
	va_start(args, pszFormat);
	vsnprintf(szMessage, sizeof(szMessage), pszFormat, args);
	va_end(args);

	Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "R1Delta dynamic weapons: %s\n", szMessage);
	TerminateProcess(GetCurrentProcess(), ERROR_INVALID_DATA);
	__assume(0);
}

void DynamicWeapons_PinRegistrationModule(const void* pCallback)
{
	// Hook shutdown can detach detours, but cannot revoke callbacks already
	// stored in the native class/factory registries. Keep their code mapped
	// until process exit, matching the tables' and metadata's lifetime.
	static const HMODULE owner = [pCallback]
	{
		HMODULE module = nullptr;
		if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
			reinterpret_cast<LPCWSTR>(pCallback), &module))
		{
			DynamicWeapons_Fatal("could not retain the SDK callback module before native weapon registration (error %lu)",
				GetLastError());
		}
		return module;
	}();
	(void)owner;
}

int WeaponRegistry_Find(const WeaponRegistry_t& registry, const char* pszName)
{
	typedef bool(*LessFn_t)(const char* const* pLeft, const char* const* pRight);

	void* const pTree = registry.m_pTree;
	const LessFn_t pfnLess = At<LessFn_t>(pTree, RBTREE_COMPARATOR_OFFSET);
	uint8* const pNodes = At<uint8*>(pTree, RBTREE_NODES_OFFSET);
	int nNode = At<int>(pTree, RBTREE_ROOT_OFFSET);

	while (nNode != RBTREE_INVALID_INDEX)
	{
		uint8* const pRow = pNodes + static_cast<size_t>(nNode) * RBTREE_NODE_SIZE;
		const char* const* const pKey = reinterpret_cast<const char* const*>(pRow + RBTREE_NODE_ROW_OFFSET);

		if (pfnLess(&pszName, pKey))
			nNode = At<int>(pRow, RBTREE_NODE_LEFT_OFFSET);
		else if (pfnLess(pKey, &pszName))
			nNode = At<int>(pRow, RBTREE_NODE_RIGHT_OFFSET);
		else
			return nNode;
	}

	return RBTREE_INVALID_INDEX;
}

int WeaponRegistry_Add(const WeaponRegistry_t& registry, const char* pszName)
{
	if (WeaponRegistry_Find(registry, pszName) != RBTREE_INVALID_INDEX)
		DynamicWeapons_Fatal("%s weapon registry already holds %s", registry.m_pszSide, pszName);

	// The name must outlive the registry and be freeable by the module's own CRT.
	const WeaponRegistryRow_t row = { registry.m_pfnDuplicate(pszName), 0, 0 };

	if (!row.m_pszName)
		DynamicWeapons_Fatal("%s weapon registry could not copy the name %s", registry.m_pszSide, pszName);

	const int nIndex = registry.m_pfnInsert(registry.m_pTree, &row);

	if (nIndex < 0 || WeaponRegistry_Find(registry, pszName) != nIndex)
		DynamicWeapons_Fatal("%s weapon registry rejected %s", registry.m_pszSide, pszName);

	if (nIndex > DYNAMIC_WEAPONS_MAX_WEAPON_ID)
	{
		DynamicWeapons_Fatal("%s weapon registry gave %s the ID %d; projectiles network IDs up to %d only",
			registry.m_pszSide, pszName, nIndex, DYNAMIC_WEAPONS_MAX_WEAPON_ID);
	}

	return nIndex;
}

int WeaponRegistry_Count(const WeaponRegistry_t& registry)
{
	return At<int>(registry.m_pTree, RBTREE_COUNT_OFFSET);
}

int CWeaponIdMap::Translate(const int nId) const
{
	const std::vector<uint16>* const pTable = m_pTable.load(std::memory_order_acquire);

	if (!pTable)
		return nId;

	return nId >= 0 && static_cast<size_t>(nId) < pTable->size() ? (*pTable)[static_cast<size_t>(nId)] : 0;
}

void CWeaponIdMap::Publish(std::vector<uint16> table)
{
	// Most new games keep the roster; only a change costs a table.
	if (!m_Published.empty() && *m_Published.back() == table)
		return;

	m_Published.push_back(std::make_unique<const std::vector<uint16>>(std::move(table)));
	m_pTable.store(m_Published.back().get(), std::memory_order_release);
}

void WeaponRegistry_CheckStock(const WeaponRegistry_t& registry)
{
	void* const pTree = registry.m_pTree;
	uint8* const pNodes = At<uint8*>(pTree, RBTREE_NODES_OFFSET);
	const int nCount = At<int>(pTree, RBTREE_COUNT_OFFSET);

	if (nCount != WEAPON_REGISTRY_STOCK_NODES || !pNodes)
	{
		DynamicWeapons_Fatal("%s weapon registry holds %d names, expected %d: not the TFO build the SDK supports",
			registry.m_pszSide, nCount, WEAPON_REGISTRY_STOCK_NODES);
	}

	const char* const pszEmpty = At<const char*>(pNodes, RBTREE_NODE_ROW_OFFSET);

	if (!pszEmpty || *pszEmpty != '\0')
		DynamicWeapons_Fatal("%s weapon registry slot 0 is not the empty name", registry.m_pszSide);

	for (size_t i = 0; i < DYNAMIC_WEAPONS_STOCK_COUNT; i++)
	{
		const char* const pszName = At<const char*>(pNodes + (i + 1) * RBTREE_NODE_SIZE, RBTREE_NODE_ROW_OFFSET);

		if (!pszName || strcmp(pszName, g_DynamicWeaponsStockNames[i]) != 0)
		{
			DynamicWeapons_Fatal("%s weapon registry ID %zu is %s, expected %s", registry.m_pszSide, i + 1,
				pszName ? pszName : "(null)", g_DynamicWeaponsStockNames[i]);
		}
	}
}

// MSVC RTTI complete object locator: signature, offset, cdOffset, pTypeDescriptor (image relative).
constexpr ptrdiff_t RTTI_COL_TYPE_DESCRIPTOR_OFFSET = 12;
constexpr ptrdiff_t RTTI_TYPE_DESCRIPTOR_NAME_OFFSET = 16;

bool DynamicWeapons_IsModuleCode(const uintp nModuleBase, const void* pAddress)
{
	const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(nModuleBase);
	const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(nModuleBase + dos->e_lfanew);
	const uintp value = reinterpret_cast<uintp>(pAddress);
	if (value < nModuleBase || value - nModuleBase >= nt->OptionalHeader.SizeOfImage)
		return false;
	const uintp rva = value - nModuleBase;
	const IMAGE_SECTION_HEADER* section = IMAGE_FIRST_SECTION(nt);
	for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section)
	{
		if ((section->Characteristics & IMAGE_SCN_MEM_EXECUTE) && rva >= section->VirtualAddress
			&& rva - section->VirtualAddress < section->Misc.VirtualSize)
			return true;
	}
	return false;
}

void DynamicWeapons_CheckVTable(const uintp nModuleBase, void* const* pVTable, const size_t nSlots,
	const size_t nSubobjectOffset, const char* pszTypeName)
{
	const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(nModuleBase);
	const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(nModuleBase + dos->e_lfanew);
	const uintp imageEnd = nModuleBase + nt->OptionalHeader.SizeOfImage;
	const auto InImage = [nModuleBase, imageEnd](const void* address, size_t size)
	{
		const uintp value = reinterpret_cast<uintp>(address);
		return value >= nModuleBase && value <= imageEnd && size <= imageEnd - value;
	};
	const auto IsCode = [nModuleBase](const void* address) { return DynamicWeapons_IsModuleCode(nModuleBase, address); };
	if (!InImage(pVTable - 1, (nSlots + 2) * sizeof(void*)))
		DynamicWeapons_Fatal("%s vtable exceeds its native image", pszTypeName);
	const uint8* const pLocator = static_cast<const uint8*>(pVTable[-1]);
	if (!InImage(pLocator, 24) || *reinterpret_cast<const uint32*>(pLocator) != 1
		|| *reinterpret_cast<const uint32*>(pLocator + 4) != nSubobjectOffset)
		DynamicWeapons_Fatal("%s has unexpected native subobject RTTI", pszTypeName);
	const uint32 nTypeRva = *reinterpret_cast<const uint32*>(pLocator + RTTI_COL_TYPE_DESCRIPTOR_OFFSET);
	const char* const pszName = reinterpret_cast<const char*>(nModuleBase + nTypeRva + RTTI_TYPE_DESCRIPTOR_NAME_OFFSET);
	if (!InImage(pszName, strlen(pszTypeName) + 1) || strcmp(pszName, pszTypeName) != 0)
		DynamicWeapons_Fatal("native weapon vtable type differs from %s", pszTypeName);
	for (size_t i = 0; i < nSlots; ++i)
	{
		if (!IsCode(pVTable[i]))
			DynamicWeapons_Fatal("%s vtable ends before slot %zu", pszTypeName, i);
	}
	if (IsCode(pVTable[nSlots]))
		DynamicWeapons_Fatal("%s vtable exceeds its checked %zu slots", pszTypeName, nSlots);
}

void DynamicWeapons_CheckCode(const void* pFunction, const uint8* pBytes, const size_t nLength, const char* pszName)
{
	if (memcmp(pFunction, pBytes, nLength) != 0)
		DynamicWeapons_Fatal("unexpected code in %s", pszName);
}


void CWeaponStubs::Allocate(const size_t nStubs)
{
	m_nSize = nStubs * WEAPON_STUB_SIZE;
	m_pPage = static_cast<uint8*>(VirtualAlloc(nullptr, m_nSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));

	if (!m_pPage)
		DynamicWeapons_Fatal("could not allocate %zu bytes for class stubs", m_nSize);
}

void CWeaponStubs::Seal()
{
	DWORD nPrevious = 0;

	if (!VirtualProtect(m_pPage, m_nSize, PAGE_EXECUTE_READ, &nPrevious)
		|| !FlushInstructionCache(GetCurrentProcess(), m_pPage, m_nSize))
	{
		DynamicWeapons_Fatal("could not make the class stubs executable");
	}
}

void CWeaponStubs::WriteReturnInt(uint8* pCode, const int nValue)
{
	pCode[0] = 0xB8; // mov eax, imm32
	memcpy(pCode + 1, &nValue, sizeof(nValue));
	pCode[5] = 0xC3; // ret
}

void CWeaponStubs::WriteReturnPointer(uint8* pCode, const void* pValue)
{
	pCode[0] = 0x48; // mov rax, imm64
	pCode[1] = 0xB8;
	memcpy(pCode + 2, &pValue, sizeof(pValue));
	pCode[10] = 0xC3; // ret
}

static void WriteTailCall(uint8* pCode, const uint8 nRex, const uint8 nOpcode, const void* pArgument, const void* pTarget)
{
	// Leaf tail call of the Windows x64 convention: the stub changes no stack
	// and needs no unwind data.
	pCode[0] = nRex; // mov <reg>, imm64
	pCode[1] = nOpcode;
	memcpy(pCode + 2, &pArgument, sizeof(pArgument));
	pCode[10] = 0x48; // mov rax, imm64
	pCode[11] = 0xB8;
	memcpy(pCode + 12, &pTarget, sizeof(pTarget));
	pCode[20] = 0xFF; // jmp rax
	pCode[21] = 0xE0;
}

void CWeaponStubs::WriteTailCallR8(uint8* pCode, const void* pArgument, const void* pTarget)
{
	WriteTailCall(pCode, 0x49, 0xB8, pArgument, pTarget); // mov r8, imm64
}

void CWeaponStubs::WriteTailCallRcx(uint8* pCode, const void* pArgument, const void* pTarget)
{
	WriteTailCall(pCode, 0x48, 0xB9, pArgument, pTarget); // mov rcx, imm64
}
