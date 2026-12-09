//=============================================================================//
//
// Purpose: Script sync parity (see script_sync_parity.h).
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/convar.h"
#include "engine/host.h"
#include "game/server/util_server.h"
#include "game/shared/parity_common.h"
#include "game/shared/script_sync_parity.h"

#include <algorithm>
#include <iterator>

static ConVar delta_scriptsync_check("delta_scriptsync_check", "1", FCVAR_GAMEDLL,
	"Clients whose remote functions, server/entity vars or registered strings differ from this server's disconnect (0 = they only get a warning)");


static const char* const s_ScriptSyncCategoryLabels[SCRIPTSYNC_CATEGORY_COUNT] =
{
	"remote functions", "server vars", "entity vars", "registered strings"
};

using ScriptSyncLists_t = std::array<vector<string>, SCRIPTSYNC_CATEGORY_COUNT>;

// The game's remote function table holds 256 entries; bound what a server can
// make a client hold.
constexpr size_t SCRIPTSYNC_MAX_NAMES_PER_CATEGORY = 4096;

constexpr size_t SCRIPTSYNC_COMMAND_SIZE = 512;

// Share of the disconnect reason each differing list gets.
constexpr size_t SCRIPTSYNC_REASON_LIST_BUDGET = 150;
constexpr size_t SCRIPTSYNC_REASON_MIN_LIST_BUDGET = 24;

static ScriptSyncLists_t ScriptSync_SplitLists(const ScriptSyncText_t& text)
{
	ScriptSyncLists_t lists;

	for (int nCategory = 0; nCategory < SCRIPTSYNC_CATEGORY_COUNT; ++nCategory)
	{
		const char* const pszText = text[nCategory];

		if (!pszText)
			continue;

		for (const char* c = pszText; *c;)
		{
			const char* pszEnd = strchr(c, '\n');

			if (!pszEnd)
				pszEnd = c + strlen(c);

			if (pszEnd > c && lists[nCategory].size() < SCRIPTSYNC_MAX_NAMES_PER_CATEGORY)
				lists[nCategory].emplace_back(c, pszEnd);

			c = *pszEnd ? pszEnd + 1 : pszEnd;
		}
	}

	return lists;
}

//-----------------------------------------------------------------------------
// State
//-----------------------------------------------------------------------------
static std::mutex s_ServerListsMutex;
static ScriptSyncLists_t s_ServerLists;
static bool s_bServerPublished = false;

struct ScriptSyncClientState_t
{
	ScriptSyncLists_t m_Local;
	bool m_bLocalReady = false;

	ScriptSyncLists_t m_Server;
	bool m_bServerBegun = false;
	bool m_bServerEnded = false;
	bool m_bServerHasNoLists = false;
	bool m_bEnforce = true;

	bool m_bVerdictDone = false;
	bool m_bVerdictMatched = false;
	bool m_bRetailMismatch = false;
	bool m_bRetailHandled = false;
};

static ScriptSyncClientState_t s_SyncClient;

static void ScriptSync_PrintNames(const char* const pszCategory, const char* const pszSide, const vector<string>& names)
{
	if (names.empty())
		return;

	Parity_Report(true, "R1Delta script sync: %s only %s (%zu):\n", pszCategory, pszSide, names.size());

	for (const string& svName : names)
		Parity_Report(false, "    %s\n", svName.c_str());
}

// client.dll's checksum mismatch, with no named verdict to explain it.
static void ScriptSync_RetailMismatch()
{
	if (s_SyncClient.m_bRetailHandled)
		return;

	s_SyncClient.m_bRetailHandled = true;
	const bool bEnforce = !s_SyncClient.m_bServerBegun || s_SyncClient.m_bEnforce;

	if (!bEnforce)
	{
		Parity_Report(true, "R1Delta script sync: the server uses different script remotes (allowed by the server)\n");
		return;
	}

	Parity_DisconnectWithReason("Server uses different script remotes, disconnecting");
}

static void ScriptSync_TryVerdict()
{
	ScriptSyncClientState_t& c = s_SyncClient;

	if (c.m_bVerdictDone || !c.m_bLocalReady || !c.m_bServerEnded)
		return;

	c.m_bVerdictDone = true;

	bool bMatched = true;
	std::array<bool, SCRIPTSYNC_CATEGORY_COUNT> differs = {};
	std::array<vector<string>, SCRIPTSYNC_CATEGORY_COUNT> clientOnly;
	std::array<vector<string>, SCRIPTSYNC_CATEGORY_COUNT> serverOnly;
	size_t nNamedLists = 0;

	for (int nCategory = 0; nCategory < SCRIPTSYNC_CATEGORY_COUNT; ++nCategory)
	{
		const vector<string>& mine = c.m_Local[nCategory];
		const vector<string>& theirs = c.m_Server[nCategory];

		if (mine == theirs)
			continue;

		bMatched = false;
		differs[nCategory] = true;

		vector<string> mineSorted = mine;
		vector<string> theirsSorted = theirs;
		std::sort(mineSorted.begin(), mineSorted.end());
		std::sort(theirsSorted.begin(), theirsSorted.end());
		std::set_difference(mineSorted.begin(), mineSorted.end(), theirsSorted.begin(), theirsSorted.end(), std::back_inserter(clientOnly[nCategory]));
		std::set_difference(theirsSorted.begin(), theirsSorted.end(), mineSorted.begin(), mineSorted.end(), std::back_inserter(serverOnly[nCategory]));

		nNamedLists += static_cast<size_t>(!clientOnly[nCategory].empty()) + static_cast<size_t>(!serverOnly[nCategory].empty());
	}

	const size_t nBudget = nNamedLists ? std::max(SCRIPTSYNC_REASON_MIN_LIST_BUDGET, SCRIPTSYNC_REASON_LIST_BUDGET / nNamedLists) : 0;
	string svDetail;

	for (int nCategory = 0; nCategory < SCRIPTSYNC_CATEGORY_COUNT; ++nCategory)
	{
		if (!differs[nCategory])
			continue;

		if (!svDetail.empty())
			svDetail += "; ";

		svDetail += s_ScriptSyncCategoryLabels[nCategory];
		svDetail += ": ";

		if (clientOnly[nCategory].empty() && serverOnly[nCategory].empty())
		{
			svDetail += "same " + std::to_string(c.m_Local[nCategory].size()) + " in a different order";
			continue;
		}

		if (!clientOnly[nCategory].empty())
			svDetail += "only you have " + Parity_QuotedList(clientOnly[nCategory], nBudget);

		if (!serverOnly[nCategory].empty())
		{
			if (!clientOnly[nCategory].empty())
				svDetail += ", ";
			svDetail += "only the server has " + Parity_QuotedList(serverOnly[nCategory], nBudget);
		}
	}

	c.m_bVerdictMatched = bMatched;

	if (bMatched)
	{
		Parity_Report(false, "R1Delta script sync: matches the server (%zu remote functions, %zu server vars, %zu entity vars, %zu registered strings)\n",
			c.m_Local[SCRIPTSYNC_REMOTE_FUNCTIONS].size(), c.m_Local[SCRIPTSYNC_SERVER_VARS].size(),
			c.m_Local[SCRIPTSYNC_ENTITY_VARS].size(), c.m_Local[SCRIPTSYNC_STRINGS].size());

		if (c.m_bRetailMismatch)
			ScriptSync_RetailMismatch();

		return;
	}

	char szReason[PARITY_MAX_REASON + 1] = {};
	snprintf(szReason, sizeof(szReason), "%s (%s)",
		c.m_bEnforce ? "Client/server scripts do not match, disconnecting" : "Client/server scripts do not match",
		svDetail.c_str());

	Parity_Report(true, "R1Delta script sync: %s\n", szReason);

	for (int nCategory = 0; nCategory < SCRIPTSYNC_CATEGORY_COUNT; ++nCategory)
	{
		ScriptSync_PrintNames(s_ScriptSyncCategoryLabels[nCategory], "on this client", clientOnly[nCategory]);
		ScriptSync_PrintNames(s_ScriptSyncCategoryLabels[nCategory], "on the server", serverOnly[nCategory]);
	}

	// A named verdict also answers the checksum mismatch.
	c.m_bRetailHandled = true;

	if (c.m_bEnforce)
		Parity_DisconnectWithReason(szReason);
}

static void ScriptSync_Command_f(const CCommand& args)
{
	if (args.ArgC() < 2)
		return;

	ScriptSyncClientState_t& c = s_SyncClient;
	const char* const pszVerb = args.Arg(1);

	if (strcmp(pszVerb, "begin") == 0 && args.ArgC() == 3)
	{
		c.m_Server = {};
		c.m_bServerBegun = true;
		c.m_bServerEnded = false;
		c.m_bServerHasNoLists = false;
		c.m_bEnforce = atoi(args.Arg(2)) != 0;
		c.m_bVerdictDone = false;
	}
	else if (strcmp(pszVerb, "names") == 0 && args.ArgC() == 4 && c.m_bServerBegun && !c.m_bServerEnded)
	{
		const int nCategory = atoi(args.Arg(2));

		if (nCategory < 0 || nCategory >= SCRIPTSYNC_CATEGORY_COUNT)
			return;

		vector<string>& list = c.m_Server[nCategory];

		for (string& svName : Parity_DecodeNameList(args.Arg(3), SCRIPTSYNC_MAX_NAMES_PER_CATEGORY))
		{
			if (list.size() < SCRIPTSYNC_MAX_NAMES_PER_CATEGORY)
				list.push_back(std::move(svName));
		}
	}
	else if (strcmp(pszVerb, "end") == 0 && args.ArgC() == 2 + SCRIPTSYNC_CATEGORY_COUNT && c.m_bServerBegun)
	{
		for (int nCategory = 0; nCategory < SCRIPTSYNC_CATEGORY_COUNT; ++nCategory)
		{
			const size_t nExpected = static_cast<size_t>(strtoul(args.Arg(2 + nCategory), nullptr, 10));

			if (c.m_Server[nCategory].size() != nExpected)
			{
				Parity_Report(true, "R1Delta script sync: received %zu of %zu server %s; not comparing\n",
					c.m_Server[nCategory].size(), nExpected, s_ScriptSyncCategoryLabels[nCategory]);
				c.m_bServerBegun = false;
				return;
			}
		}

		c.m_bServerEnded = true;
		ScriptSync_TryVerdict();
	}
	else if (strcmp(pszVerb, "none") == 0)
	{
		c.m_bServerHasNoLists = true;
	}
}

static void ScriptSync_RetailMismatch_f(const CCommand& /*args*/)
{
	ScriptSyncClientState_t& c = s_SyncClient;

	if (c.m_bVerdictDone)
	{
		if (c.m_bVerdictMatched)
			ScriptSync_RetailMismatch();
		return;
	}

	if (!c.m_bServerBegun || c.m_bServerHasNoLists)
	{
		// This server does not send its lists; nothing can name the difference.
		ScriptSync_RetailMismatch();
		return;
	}

	// The named verdict decides once both lists are known.
	c.m_bRetailMismatch = true;
}

//-----------------------------------------------------------------------------
// Purpose: replace the server's published registration-order lists
//-----------------------------------------------------------------------------
void ScriptSyncParity_PublishServer(const ScriptSyncText_t& text)
{
	ScriptSyncLists_t lists = ScriptSync_SplitLists(text);

	std::lock_guard<std::mutex> lock(s_ServerListsMutex);
	s_ServerLists = std::move(lists);
	s_bServerPublished = true;
}

//-----------------------------------------------------------------------------
// Purpose: the client VM's lists, from its ScriptSyncPublish native. The
//          verdict waits for ScriptSync_Frame: its disconnect shuts this VM
//          down, and the VM crashes returning from the native.
//-----------------------------------------------------------------------------
void ScriptSyncParity_PublishClient(const ScriptSyncText_t& text)
{
	s_SyncClient.m_Local = ScriptSync_SplitLists(text);
	s_SyncClient.m_bLocalReady = true;
}

static void ScriptSync_Frame(double /*flRealTime*/)
{
	ScriptSync_TryVerdict();
}


//-----------------------------------------------------------------------------
// Purpose: sends one client the server's lists
//-----------------------------------------------------------------------------
void ScriptSyncParity_ServerPush(const int nSlot)
{
	if (nSlot < 0)
		return;

	std::lock_guard<std::mutex> lock(s_ServerListsMutex);
	char szCommand[SCRIPTSYNC_COMMAND_SIZE];

	if (!s_bServerPublished)
	{
		snprintf(szCommand, sizeof(szCommand), "%s none", SCRIPTSYNC_COMMAND);
		UTIL_ClientCommand(nSlot, szCommand);
		return;
	}

	snprintf(szCommand, sizeof(szCommand), "%s begin %d", SCRIPTSYNC_COMMAND, Parity_ServerConVarEnabled("delta_scriptsync_check") ? 1 : 0);
	UTIL_ClientCommand(nSlot, szCommand);

	vector<const char*> names;

	for (int nCategory = 0; nCategory < SCRIPTSYNC_CATEGORY_COUNT; ++nCategory)
	{
		names.clear();

		for (const string& svName : s_ServerLists[nCategory])
			names.push_back(svName.c_str());

		char szPrefix[64];
		snprintf(szPrefix, sizeof(szPrefix), "%s names %d", SCRIPTSYNC_COMMAND, nCategory);
		Parity_SendEncodedNames(nSlot, szPrefix, names);
	}

	snprintf(szCommand, sizeof(szCommand), "%s end %zu %zu %zu %zu", SCRIPTSYNC_COMMAND,
		s_ServerLists[SCRIPTSYNC_REMOTE_FUNCTIONS].size(), s_ServerLists[SCRIPTSYNC_SERVER_VARS].size(),
		s_ServerLists[SCRIPTSYNC_ENTITY_VARS].size(), s_ServerLists[SCRIPTSYNC_STRINGS].size());
	UTIL_ClientCommand(nSlot, szCommand);
}

void ScriptSyncParity_ClientSignon()
{
	// A new map's client VM publishes its own lists after this.
	s_SyncClient = ScriptSyncClientState_t{};
}

void ScriptSyncParity_RegisterClient()
{
	new ConCommand(SCRIPTSYNC_COMMAND, ScriptSync_Command_f,
		"Server reply in the R1Delta script-sync parity check", FCVAR_SERVER_CAN_EXECUTE);
	new ConCommand(SCRIPTSYNC_RETAIL_MISMATCH_COMMAND, ScriptSync_RetailMismatch_f,
		"client.dll remote-function checksum mismatch (replaces retail's retry)", FCVAR_CLIENTCMD_CAN_EXECUTE);
	Host_AddFrameCallback(&ScriptSync_Frame);
}

ON_DLL_LOAD("client.dll", VScriptSyncParity, [](CModule&)
{
	g_pRemoteChecksumRetryCommand = Module_CheckedRVA(g_ClientDll, 0x93554C, "72 65 74 72 79 00");
	// Both references must still be the checksum readers' 'lea rdx, "retry"'.
	Module_CheckedRVA(g_ClientDll, 0x4A691C, "48 8D 15 29 EC 48 00");
	Module_CheckedRVA(g_ClientDll, 0x4A7502, "48 8D 15 43 E0 48 00");
	LogVarAdr("g_pRemoteChecksumRetryCommand", g_pRemoteChecksumRetryCommand);
});

ON_DLL_LOAD_CLIENT_RELIESON("client.dll", VScriptSyncParityPatches, VScriptSyncParity, [](CModule&)
{
	// client.dll sends "retry" when the server's remote function checksum
	// differs from its own, which reconnects into the same mismatch
	// forever. The literal becomes "r1drm" (same length, the terminator
	// stays); both of its references are the checksum readers.
	static_assert(sizeof(SCRIPTSYNC_RETAIL_MISMATCH_COMMAND) == sizeof("retry"), "replacement must fit the retail literal");
	g_pRemoteChecksumRetryCommand.PatchString(SCRIPTSYNC_RETAIL_MISMATCH_COMMAND);
});
