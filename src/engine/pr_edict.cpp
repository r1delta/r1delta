//=============================================================================//
//
// Purpose: Edict count report and low-edict warning (docs/re/entity_limits.md
//          'Implemented').
//
// Native edicts are declared in public/edict.h. Class names use the game's
// IServerNetworkable::GetClassName, vtable slot 3 (server_local.dll+0x1FDAA0
// in the CServerNetworkProperty vtable at +0x85AE70).
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include <algorithm>
#include <chrono>
#include <string>
#include <unordered_map>
#include <vector>
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "engine/baseserver.h"
#include "engine/server/sv_server.h"
#include "public/edict.h"
#include "public/iservernetworkable.h"
#include "game/shared/entitylist_base.h"

static const uint8* g_pServerEntInfoList;


// CBaseEntityList: 16384 entries of 0x30 bytes, entity pointer first. The
// first 4096 entries are the networked entities (they have edicts), the
// last 4096 (from 12288) the server-only ones.
constexpr size_t ENTINFO_SIZE = 0x30;
constexpr int ENTITY_LIST_ENTRIES = 16384;
constexpr int ENTITY_LIST_NETWORKED_ENTRIES = 4096;
constexpr int ENTITY_LIST_SERVER_ONLY_FIRST = 12288;

// Edict allocation warning.
constexpr int EDICT_LOW_FREE_THRESHOLD = 256;
constexpr std::chrono::seconds EDICT_WARN_INTERVAL(10);
// Counting walks the edict array; ED_Alloc runs per spawned entity, so the
// count of the warning check is taken at most this often.
constexpr std::chrono::milliseconds EDICT_CHECK_INTERVAL(250);

// Classes in the report.
constexpr size_t EDICT_REPORT_TOP_CLASSES = 15;
constexpr char EDICT_REPORT_NO_NETWORKABLE[] = "<no networkable>";
constexpr char EDICT_REPORT_NO_CLASSNAME[] = "<no classname>";

static_assert(sizeof(EDICT_REPORT_NO_NETWORKABLE) > 1 && sizeof(EDICT_REPORT_NO_CLASSNAME) > 1);

struct EdictUsage_t
{
	int m_nNumEdicts;      // sv.num_edicts: highest index ever used + 1.
	int m_nMaxEdicts;      // sv.max_edicts.
	int m_nInUse;          // Edicts below num_edicts without FL_EDICT_FREE.
	int m_nHighestInUse;   // Highest index in use, -1 for none.
};

//-----------------------------------------------------------------------------
// Purpose: whether the edict array exists
//-----------------------------------------------------------------------------
static bool SV_Edicts_Valid()
{
	const CGameServer* const pServer = static_cast<const CGameServer*>(g_pServer);
	return pServer->edicts && pServer->num_edicts > 0 && pServer->num_edicts <= pServer->max_edicts;
}

//-----------------------------------------------------------------------------
// Purpose: counts the edicts in use. Edicts at or above num_edicts were never
//          used, so the free count is max_edicts minus the edicts in use.
//-----------------------------------------------------------------------------
static EdictUsage_t SV_Edicts_Count()
{
	const CGameServer* const pServer = static_cast<const CGameServer*>(g_pServer);
	EdictUsage_t usage = { pServer->num_edicts, pServer->max_edicts, 0, -1 };
	const edict_t* const pEdicts = pServer->edicts;

	for (int i = 0; i < usage.m_nNumEdicts; i++)
	{
		if (pEdicts[i].IsFree())
			continue;

		usage.m_nInUse++;
		usage.m_nHighestInUse = i;
	}

	return usage;
}

//-----------------------------------------------------------------------------
// Purpose: the class name of an edict's entity (the game's own accessor)
// Output : the name, nullptr when the edict has no networkable or the call faults
//-----------------------------------------------------------------------------
static const char* SV_Edict_ClassName(edict_t* const pEdict)
{
	__try
	{
		IServerNetworkable* const pNetworkable = pEdict->GetNetworkable();

		if (!pNetworkable)
			return nullptr;

		return pNetworkable->GetClassName();
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		return nullptr;
	}
}

//-----------------------------------------------------------------------------
// Purpose: delta_edict_report
//-----------------------------------------------------------------------------
static void SV_EdictReport_f(const CCommand& args)
{
	NOTE_UNUSED(args);

	if (g_pServer->GetState() < ss_active || !SV_Edicts_Valid())
	{
		Msg(eDLL_T::NONE, "delta_edict_report: no server is running.\n");
		return;
	}

	const EdictUsage_t usage = SV_Edicts_Count();
	edict_t* const pEdicts = static_cast<const CGameServer*>(g_pServer)->edicts;

	std::unordered_map<std::string, int> classCounts;

	for (int i = 0; i < usage.m_nNumEdicts; i++)
	{
		edict_t* const pEdict = &pEdicts[i];

		if (pEdict->IsFree())
			continue;

		const char* pszClassName = SV_Edict_ClassName(pEdict);

		if (!pszClassName)
			pszClassName = EDICT_REPORT_NO_NETWORKABLE;
		else if (!*pszClassName)
			pszClassName = EDICT_REPORT_NO_CLASSNAME;

		classCounts[pszClassName]++;
	}

	std::vector<std::pair<std::string, int>> classes(classCounts.begin(), classCounts.end());

	// Most edicts first, the name decides ties so the output is stable.
	std::sort(classes.begin(), classes.end(), [](const auto& a, const auto& b)
	{
		return a.second != b.second ? a.second > b.second : a.first < b.first;
	});

	Msg(eDLL_T::NONE, "edicts in use : %d\n", usage.m_nInUse);
	Msg(eDLL_T::NONE, "edicts free   : %d\n", usage.m_nMaxEdicts - usage.m_nInUse);
	Msg(eDLL_T::NONE, "highest index ever used : %d\n", usage.m_nNumEdicts - 1);
	Msg(eDLL_T::NONE, "highest index in use    : %d\n", usage.m_nHighestInUse);
	Msg(eDLL_T::NONE, "edict limit   : %d\n", usage.m_nMaxEdicts);

	if (g_ServerDll.IsLoaded() && g_pServerEntInfoList)
	{
		int nNetworked = 0;
		int nServerOnly = 0;

		for (int i = 0; i < ENTITY_LIST_ENTRIES; i++)
		{
			const CEntInfo* const pEntry = reinterpret_cast<const CEntInfo*>(
				g_pServerEntInfoList + static_cast<size_t>(i) * ENTINFO_SIZE);
			if (!pEntry->m_pEntity)
				continue;

			if (i < ENTITY_LIST_NETWORKED_ENTRIES)
				nNetworked++;
			else if (i >= ENTITY_LIST_SERVER_ONLY_FIRST)
				nServerOnly++;
		}

		Msg(eDLL_T::NONE, "entity list   : %d networked entities, %d server-only entities (of %d slots)\n",
			nNetworked, nServerOnly, ENTITY_LIST_NETWORKED_ENTRIES);
	}

	const size_t nShown = std::min(classes.size(), EDICT_REPORT_TOP_CLASSES);

	Msg(eDLL_T::NONE, "top %zu classes by edict count (%zu classes in use):\n", nShown, classes.size());

	for (size_t i = 0; i < nShown; i++)
		Msg(eDLL_T::NONE, "  %5d  %s\n", classes[i].second, classes[i].first.c_str());
}

// Server command: usable on listen and dedicated servers, and over RCON.
static ConCommand delta_edict_report("delta_edict_report", SV_EdictReport_f,
	"Print the edicts in use and free, the highest index used and the classes holding the most edicts.", FCVAR_GAMEDLL);

//-----------------------------------------------------------------------------
// Purpose: logs a warning while fewer than EDICT_LOW_FREE_THRESHOLD edicts are
//          free, at most once per EDICT_WARN_INTERVAL
//-----------------------------------------------------------------------------
static void SV_Edicts_CheckLowFree()
{
	using Clock = std::chrono::steady_clock;

	static Clock::time_point s_NextCheck;
	static Clock::time_point s_NextWarning;

	if (!SV_Edicts_Valid())
		return;

	// At least max_edicts - num_edicts edicts were never used.
	const CGameServer* const pServer = static_cast<const CGameServer*>(g_pServer);
	if (pServer->max_edicts - pServer->num_edicts >= EDICT_LOW_FREE_THRESHOLD)
		return;

	const Clock::time_point now = Clock::now();

	if (now < s_NextCheck)
		return;

	s_NextCheck = now + EDICT_CHECK_INTERVAL;

	const EdictUsage_t usage = SV_Edicts_Count();
	const int nFree = usage.m_nMaxEdicts - usage.m_nInUse;

	if (nFree >= EDICT_LOW_FREE_THRESHOLD || now < s_NextWarning)
		return;

	s_NextWarning = now + EDICT_WARN_INTERVAL;

	Warning(eDLL_T::ENGINE, "Only %d of %d edicts are free (%d in use, highest index ever used %d). "
		"The server exits when none is left; 'delta_edict_report' lists the classes that hold them.\n",
		nFree, usage.m_nMaxEdicts, usage.m_nInUse, usage.m_nNumEdicts - 1);
}

//-----------------------------------------------------------------------------
// Purpose: edict allocation; the warning check runs first because the engine
//          exits the process inside the original when it finds no free edict
// Input  : iForceEdictIndex - the slot to take, negative for the first free one
//-----------------------------------------------------------------------------
DECLARE_HOOK(ED_Alloc, "engine.dll + 0x1A3810 : 40 53 B8 20 10 00 00 E8 D4 98 2F 00 48 2B E0 85 C9 78 3E 3B 0D 4B 4C 7F 02",
	[](auto& hook, int iForceEdictIndex) -> void*
{
	SV_Edicts_CheckLowFree();
	return hook.Original(iForceEdictIndex);
});

static_assert(CGameServer::NATIVE_RVA + offsetof(CGameServer, num_edicts) == 0x2998474);
static_assert(CGameServer::NATIVE_RVA + offsetof(CGameServer, max_edicts) == 0x2998478);
static_assert(CGameServer::NATIVE_RVA + offsetof(CGameServer, edicts) == 0x2998480);

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD_RELIESON("engine.dll", VSV_EdictReportBindings, VBaseServerSplitScreenBindings, [](CModule&)
{
	// Preserve the instruction checks that established the native sv fields.
	Module_CheckedRVA(g_EngineDll, 0x1A3823, "3B 0D 4B 4C 7F 02");
	Module_CheckedRVA(g_EngineDll, 0x1A390B, "8B 05 67 4B 7F 02");
	Module_CheckedRVA(g_EngineDll, 0x1A383D, "48 03 1D 3C 4C 7F 02");

	const CGameServer* const pServer = static_cast<const CGameServer*>(g_pServer);
	LogVarAdr("sv.num_edicts", &pServer->num_edicts);
	LogVarAdr("sv.max_edicts", &pServer->max_edicts);
	LogVarAdr("sv.edicts", &pServer->edicts);
});

ON_DLL_LOAD("server_local.dll", VSV_EdictReportServerBindings, [](CModule&)
{
	// lea rbx, [m_EntInfo] in the entity list constructor (+0x3D74D0).
	g_pServerEntInfoList = Module_CheckedRVA(g_ServerDll, 0x3D74F9, "48 8D 1D C8 B0 96 00").ResolveRelativeAddress(3, 7).RCast<const uint8*>();

	LogVarAdr("g_pServerEntInfoList", g_pServerEntInfoList);
});
