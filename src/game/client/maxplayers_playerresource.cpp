//=============================================================================//
//
// Purpose: C_PlayerResource with MAX_PLAYER_ARRAY_SDK elements per player
//          array (docs/re/limits.md 1.6.1, docs/re/limits_impl.md).
//
//=============================================================================//
#include "core/stdafx.h"
#include "public/engine/maxplayers.h"
#include "game/client/maxplayers_playerresource_sites.h"
#include "game/shared/maxplayers_playerresource_net.h"
#include "dt_recv.h"

//-----------------------------------------------------------------------------
// Purpose: allocates the frozen snapshot buffer (zeroed) and writes the
//          pointer table over the stock snapshot static. The static is in
//          client.dll's .bss and referenced only by the patched readers (no
//          dynamic initializer or other code writes it), so it is written
//          here, before any client.dll code runs. The buffer is never freed:
//          client.dll keeps its address for the process lifetime.
//-----------------------------------------------------------------------------
static void MaxPlayers_InstallPlayerResourceSnapshot()
{
	constexpr size_t nSnapshotSize = PR_SnapshotSize(true);

	uint8* const pSnapshot = static_cast<uint8*>(VirtualAlloc(nullptr, nSnapshotSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));

	if (!pSnapshot)
	{
		Error(eDLL_T::CLIENT, SDK_FATAL_EXIT_CODE, "MaxPlayers: failed to allocate the C_PlayerResource snapshot (%zu bytes, error %lu)\n",
			nSnapshotSize, GetLastError());
	}

	uint64 slots[PR_SNAPSHOT_SLOT_COUNT];
	const uint8 original[sizeof(slots)] = {};

	for (size_t i = 0; i < PR_SNAPSHOT_SLOT_COUNT; i++)
		slots[i] = reinterpret_cast<uint64>(pSnapshot + (PR_FieldOffset(PR_SNAPSHOT_SLOTS[i], true) - PR_SNAPSHOT_SOURCE_OFFSET));

	MaxPlayers_Patch(g_ClientDll, PR_SNAPSHOT_STATIC_RVA, original, reinterpret_cast<const uint8*>(slots), sizeof(slots),
		"C_PlayerResource snapshot static (pointer table)");
}

//-----------------------------------------------------------------------------
// DT_PlayerResource on the wire (game/shared/maxplayers_playerresource_net.h)
//-----------------------------------------------------------------------------
// The table ClientClassInit<DT_PlayerResource> (0x157700) builds.
constexpr QWORD PR_RECVTABLE_RVA = 0xC8D810;

static_assert(PR_NET_ARRAY_COUNT_STOCK == PR_INT_ARRAY_COUNT);

// Per field: the stock element proxy of its array (it also feeds the frozen
// snapshot, 0x157530) and the bytes from a carrier element to its element.
static RecvVarProxyFn s_PRFieldProxy[PR_NET_CARRIER_COUNT][PR_NET_FIELDS_MAX];
static ptrdiff_t s_PRFieldDisplacement[PR_NET_CARRIER_COUNT][PR_NET_FIELDS_MAX];

//-----------------------------------------------------------------------------
// Purpose: element proxy of a carrier array: stores every packed field
//          through the stock proxy of its own array
// Input  : *pOut - the carrier element (C_PlayerResource array entry)
//-----------------------------------------------------------------------------
template <int nCarrier>
static void PR_RecvProxyPacked(const CRecvProxyData* const pData, void* const pStruct, void* const pOut)
{
	const PRNetCarrier_t& carrier = PR_NET_CARRIERS[nCarrier];
	const uint32 nPacked = static_cast<uint32>(pData->m_Value.m_Int);
	CRecvProxyData field = *pData;
	int nShift = 0;

	for (int i = 0; i < carrier.nFields; i++)
	{
		const ptrdiff_t nDisplacement = s_PRFieldDisplacement[nCarrier][i];

		field.m_Value.m_Int = PR_NetUnpackField(carrier.fields[i], nShift, nPacked);
		s_PRFieldProxy[nCarrier][i](&field, static_cast<uint8*>(pStruct) + nDisplacement, static_cast<uint8*>(pOut) + nDisplacement);
		nShift += carrier.fields[i].nBits;
	}
}

static constexpr RecvVarProxyFn s_PRPackedProxies[] = { &PR_RecvProxyPacked<0>, &PR_RecvProxyPacked<1> };
static_assert(std::size(s_PRPackedProxies) == PR_NET_CARRIER_COUNT);

//-----------------------------------------------------------------------------
// Purpose: index of a DT_PlayerResource array prop
//-----------------------------------------------------------------------------
static int PR_FindRecvArray(const RecvTable* const pTable, const char* const pszArray)
{
	for (int i = 0; i < pTable->m_nProps; i++)
	{
		if (!strcmp(pTable->m_pProps[i].m_pVarName, pszArray))
			return i;
	}

	Error(eDLL_T::CLIENT, SDK_FATAL_EXIT_CODE, "MaxPlayers: DT_PlayerResource (client) has no array '%s'\n", pszArray);
	return -1;
}

//-----------------------------------------------------------------------------
// Purpose: receives DT_PlayerResource as the server sends it (see
//          SvPR_PackSendTable): the carrier elements unpack their fields and
//          the carried arrays leave the table
//-----------------------------------------------------------------------------
static void PR_PackRecvTable()
{
	static bool s_bPacked = false;
	RecvTable* const pTable = g_ClientDll.Offset(PR_RECVTABLE_RVA).RCast<RecvTable*>();

	// The builder rewrites the prop count on every call.
	if (s_bPacked)
	{
		pTable->m_nProps = PR_NET_ARRAY_COUNT;
		return;
	}

	if (pTable->m_nProps != PR_NET_ARRAY_COUNT_STOCK)
	{
		Error(eDLL_T::CLIENT, SDK_FATAL_EXIT_CODE, "MaxPlayers: DT_PlayerResource (client) has %d props, expected %d\n",
			pTable->m_nProps, PR_NET_ARRAY_COUNT_STOCK);
	}

	for (int i = 0; i < pTable->m_nProps; i++)
	{
		const RecvProp& prop = pTable->m_pProps[i];
		const ptrdiff_t nEnd = prop.m_Offset + static_cast<ptrdiff_t>(PR_IntArrayBytes(true));

		if (prop.m_RecvType != DPT_DataTable || !prop.m_pDataTable || prop.m_pDataTable->m_nProps != MAX_PLAYER_ARRAY_SDK ||
			prop.m_Offset < PR_SDK_INT_ARRAYS_OFFSET || nEnd > PR_SDK_DATA_END)
		{
			Error(eDLL_T::CLIENT, SDK_FATAL_EXIT_CODE, "MaxPlayers: DT_PlayerResource (client) prop %d (%s, offset 0x%X) is not an SDK array\n",
				i, prop.m_pVarName, prop.m_Offset);
		}
	}

	bool bCarried[PR_NET_ARRAY_COUNT_STOCK] = {}; // Travels inside a carrier's elements.
	bool bCarrier[PR_NET_ARRAY_COUNT_STOCK] = {};

	for (int c = 0; c < PR_NET_CARRIER_COUNT; c++)
	{
		const PRNetCarrier_t& carrier = PR_NET_CARRIERS[c];
		const int nCarrierArray = PR_FindRecvArray(pTable, carrier.fields[0].pszArray);
		const RecvProp& carrierProp = pTable->m_pProps[nCarrierArray];
		const RecvTable* const pCarrierElements = carrierProp.m_pDataTable;

		for (int f = 0; f < carrier.nFields; f++)
		{
			const int nArray = PR_FindRecvArray(pTable, carrier.fields[f].pszArray);
			const RecvTable* const pElements = pTable->m_pProps[nArray].m_pDataTable;
			const RecvVarProxyFn proxy = pElements->m_pProps[0].m_ProxyFn;
			bool bMatches = proxy != nullptr && !bCarried[nArray] && !(f > 0 && bCarrier[nArray]);

			// Same element layout, one proxy for the whole array.
			for (int i = 0; i < pElements->m_nProps; i++)
			{
				const RecvProp& element = pElements->m_pProps[i];
				bMatches &= element.m_RecvType == DPT_Int && element.m_ProxyFn == proxy &&
					element.m_Offset == pCarrierElements->m_pProps[i].m_Offset;
			}

			if (!bMatches)
			{
				Error(eDLL_T::CLIENT, SDK_FATAL_EXIT_CODE, "MaxPlayers: DT_PlayerResource (client) %s cannot travel in %s\n",
					carrier.fields[f].pszArray, carrier.fields[0].pszArray);
			}

			s_PRFieldProxy[c][f] = proxy;
			s_PRFieldDisplacement[c][f] = pTable->m_pProps[nArray].m_Offset - carrierProp.m_Offset;
			(f > 0 ? bCarried : bCarrier)[nArray] = true;
		}

		for (int i = 0; i < pCarrierElements->m_nProps; i++)
			pCarrierElements->m_pProps[i].m_ProxyFn = s_PRPackedProxies[c];
	}

	// The carried arrays leave the table; the others keep their order.
	int nProps = 0;

	for (int i = 0; i < PR_NET_ARRAY_COUNT_STOCK; i++)
	{
		if (bCarried[i])
			continue;

		if (nProps != i)
			pTable->m_pProps[nProps] = pTable->m_pProps[i];

		nProps++;
	}

	if (nProps != PR_NET_ARRAY_COUNT)
	{
		Error(eDLL_T::CLIENT, SDK_FATAL_EXIT_CODE, "MaxPlayers: DT_PlayerResource (client) keeps %d arrays, the server sends %d\n",
			nProps, PR_NET_ARRAY_COUNT);
	}

	pTable->m_nProps = nProps;
	s_bPacked = true;
}

//-----------------------------------------------------------------------------
// Purpose: builds DT_PlayerResource (a CRT initializer of client.dll), then
//          shrinks it to the props the server sends
//-----------------------------------------------------------------------------
DECLARE_HOOK(ClientClassInit_DT_PlayerResource,
	"client.dll + 0x157700 : 48 8B C4 55 48 8D 68 E8 48 81 EC 10 01 00 00 48 C7 45 00 FE FF FF FF",
	[](auto& hook) -> int
{
	const int nResult = hook.Original();
	PR_PackRecvTable();
	return nResult;
});

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD_CLIENT("client.dll", VMaxPlayersPlayerResourcePatches, [](CModule&)
{
	// Every site: the stock instruction(s) with the operand recomputed for
	// the SDK layout (Appendix B; see maxplayers_playerresource_sites.h).
	for (const PRPatchSite_t& site : PR_PATCH_SITES)
	{
		const MaxPlayersBytes_t original = MaxPlayers_ParseHex(site.pszOriginal);
		const MaxPlayersBytes_t patched = PR_SiteBytes(site, true);

		MaxPlayers_Patch(g_ClientDll, site.nRVA, original.data, patched.data, original.size, site.pszWhat);
	}

	MaxPlayers_InstallPlayerResourceSnapshot();
});
