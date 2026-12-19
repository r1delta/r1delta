//=============================================================================//
//
// Purpose: Server side of persistent data.
//
// Each player slot keeps the session it is bound to (netchannel, userid), a
// mirror of every value the client reported (the TFO engine keeps no
// per-client userinfo table the SDK reads) and the writes the client has not
// echoed yet. Writes travel as '__ "<key>" "<value>"' client commands and are
// resent after a full snapshot and on a doubling timer (2 s, at most 5).
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/util_server.h"
#include "game/shared/persistentdata.h"
#include "game/shared/persistentdata_netmsg.h"
#include "game/shared/persistentdata_server.h"
#include "game/shared/persistentdata_slots.h"
#include "game/shared/persistentdata_state.h"
#include "public/engine/maxplayers.h"
#include "engine/host_transition_trace.h"
#include <atomic>
#include <chrono>

// Natives service due resends at most this often.
constexpr double PDATA_NATIVE_SERVICE_INTERVAL = 0.25;

// Bound of the command the engine's ClientCommand formats into.
constexpr size_t PDATA_CLIENT_COMMAND_SIZE = 1024;

static std::mutex s_ServerMutex;
static std::array<PersistentDataState::PlayerState, PersistentDataSlots::kMaximumSupportedClients> s_ServerPlayers;
static double s_flLastService = 0.0;
// Set whenever a slot may have pending writes; cleared by the frame pass once
// every slot is empty, so the common no-pending-worker case takes no lock and
// scans no slots.
static std::atomic<bool> s_bPendingWrites{ false };

static bool PData_IsServerPlayerSlot(const int nSlot)
{
	return PersistentDataSlots::IsValidPlayerSlot(nSlot, PData_ServerMaxClients());
}

//-----------------------------------------------------------------------------
// Purpose: the slot's state bound to its current connection, or null for
//          slots without a real client (bots, empty slots)
//-----------------------------------------------------------------------------
static PersistentDataState::PlayerState* PData_BindServerPlayer(const int nSlot)
{
	PersistentDataState::SessionKey session;

	if (!PData_ResolveServerSession(nSlot, session))
		return nullptr;

	PersistentDataState::PlayerState& state = s_ServerPlayers[static_cast<size_t>(nSlot)];
	return PersistentDataState::BeginSession(state, session) ? &state : nullptr;
}

static bool PData_SendPersistentCommand(const int nSlot, const char* const pszKey, const char* const pszValue)
{
	char szCommand[PDATA_CLIENT_COMMAND_SIZE];
	snprintf(szCommand, sizeof(szCommand), PERSIST_COMMAND " \"%s\" \"%s\"", pszKey, pszValue);

	return UTIL_ClientCommand(nSlot, szCommand);
}

static void PData_SendResends(const int nSlot, PersistentDataState::PlayerState& state, const double flNow)
{
	if (state.pending.empty())
		return;

	for (const auto& [svName, svValue] : PersistentDataState::CollectResends(state, flNow))
	{
		if (PData_IsPersistentConVarName(svName.c_str()))
			PData_SendPersistentCommand(nSlot, svName.c_str() + PDATA_CONVAR_PREFIX_LENGTH, svValue.c_str());
	}
}

//-----------------------------------------------------------------------------
// Purpose: resends due writes. A write only goes to the connection it was
//          made for; an unresolvable slot (mid changelevel) keeps its writes.
//-----------------------------------------------------------------------------
static void PData_ServiceServerPlayers(const bool bThrottle, const double flNow)
{
	if (bThrottle && flNow - s_flLastService < PDATA_NATIVE_SERVICE_INTERVAL)
		return;

	s_flLastService = flNow;
	const int nMaxClients = PData_ServerMaxClients();

	for (int nSlot = 0; nSlot < nMaxClients; ++nSlot)
	{
		PersistentDataState::PlayerState& state = s_ServerPlayers[static_cast<size_t>(nSlot)];

		if (state.pending.empty())
			continue;

		PersistentDataState::SessionKey session;

		if (!PData_ResolveServerSession(nSlot, session) || !PersistentDataState::BeginSession(state, session))
			continue;

		PData_SendResends(nSlot, state, flNow);
	}
}

//-----------------------------------------------------------------------------
// Purpose: the value the server considers current for '__ <key>'
//-----------------------------------------------------------------------------
static bool PData_ServerRead(const int nSlot, const string& svName, string& svValue)
{
	if (!PData_IsServerPlayerSlot(nSlot) || PersistentDataSlots::IsReplayPlayerSlot(nSlot, MaxPlayers_GetServerSlotCount()))
		return false;

	PersistentDataState::PlayerState* pState = PData_BindServerPlayer(nSlot);

	// A bot's unbound mirror, never a previous connection's data.
	if (!pState && !s_ServerPlayers[static_cast<size_t>(nSlot)].session.IsValid())
		pState = &s_ServerPlayers[static_cast<size_t>(nSlot)];

	if (!pState)
		return false;

	const string* const pFound = PersistentDataState::Find(*pState, svName);

	if (!pFound)
		return false;

	svValue = *pFound;
	return true;
}

static void PData_ServerWrite(const int nSlot, const char* const pszKey, const string& svName, const char* const pszValue)
{
	if (!PData_IsServerPlayerSlot(nSlot) || PersistentDataSlots::IsReplayPlayerSlot(nSlot, MaxPlayers_GetServerSlotCount()))
		return;

	PersistentDataState::PlayerState* const pState = PData_BindServerPlayer(nSlot);
	PersistentDataState::WriteOutcome outcome;

	if (pState)
	{
		outcome = PersistentDataState::RecordServerWrite(*pState, svName, pszValue, nullptr, PData_Now(), true);
		if (!pState->pending.empty())
			s_bPendingWrites.store(true, std::memory_order_relaxed);
	}
	else
	{
		// No real connection behind the slot (bot): no delivery tracking. A
		// previously bound slot that cannot be resolved right now is between
		// maps; its data must not be read or changed through an unbound player.
		PersistentDataState::PlayerState& unbound = s_ServerPlayers[static_cast<size_t>(nSlot)];

		if (unbound.session.IsValid())
			return;

		string& svSlotValue = unbound.values[svName];
		outcome = svSlotValue != pszValue ? PersistentDataState::WriteOutcome::Send : PersistentDataState::WriteOutcome::Unchanged;
		svSlotValue = pszValue;
	}

	if (outcome == PersistentDataState::WriteOutcome::KeepLocal)
	{
		// Kept (never sent) writes logged before the log goes quiet. The line
		// carries no "R1Delta:" marker: a dedicated server drops marked
		// diagnostics (core/logger.cpp), and this one has to be visible there.
		static constexpr int PDATA_KEPT_WRITE_LOG_BUDGET = 32;
		static int s_nBudget = PDATA_KEPT_WRITE_LOG_BUDGET;

		if (s_nBudget-- > 0)
		{
			Warning(eDLL_T::SERVER, "Persistent data write %s=%s kept on the server for player slot %d: %s\n",
				pszKey, pszValue, nSlot, pState->dataReceived
					? "this server cannot read the client's value"
					: "the client's data has not arrived");
		}

		return;
	}

	if (outcome == PersistentDataState::WriteOutcome::Send && !PData_SendPersistentCommand(nSlot, pszKey, pszValue))
		Warning(eDLL_T::SERVER, "R1Delta: failed to send persistent data update to player slot %d\n", nSlot);
}

void PData_ServerReconcileIncoming(const int nSlot, std::vector<NET_SetConVar::cvar_t>& staged,
	const PersistentDataState::KeyList& rejected, const PersistentDataState::ReportKind kind)
{
	const bool bProfile = HostTransition_ProfileEnabled();
	const auto profileStart = bProfile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();

	struct CScopeTimer
	{
		bool bProfile;
		std::chrono::steady_clock::time_point start;
		int nSlot;
		~CScopeTimer()
		{
			if (!bProfile)
				return;
			const double flMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
			if (flMs >= 0.25)
			{
				char szDetail[32];
				snprintf(szDetail, sizeof(szDetail), "slot=%d", nSlot);
				HostTransition_ProfileMarkMs("pdata-reconcile", flMs, szDetail);
			}
		}
	} profileScope{ bProfile, profileStart, nSlot };

	std::lock_guard<std::mutex> lock(s_ServerMutex);

	if (!PData_IsServerPlayerSlot(nSlot))
		return;

	PersistentDataState::SessionKey session;
	PersistentDataState::PlayerState& state = s_ServerPlayers[static_cast<size_t>(nSlot)];

	if (!PData_ResolveServerSession(nSlot, session) || !PersistentDataState::BeginSession(state, session))
	{
		Warning(eDLL_T::SERVER, "R1Delta: NET_SetConVar could not reconcile persistence for player slot %d\n", nSlot);
		return;
	}

	std::vector<size_t> indices;
	PersistentDataState::EntryList entries;
	indices.reserve(staged.size());
	entries.reserve(staged.size());

	for (size_t i = 0; i < staged.size(); ++i)
	{
		if (!PData_IsPersistentConVarName(staged[i].name))
			continue;

		indices.push_back(i);
		entries.emplace_back(staged[i].name, staged[i].value);
	}

	if (kind == PersistentDataState::ReportKind::Delta && entries.empty() && rejected.empty() && state.pending.empty())
		return;

	PersistentDataState::ApplyClientUpdate(state, entries, rejected, kind, true);

	for (size_t i = 0; i < entries.size(); ++i)
	{
		const string& svName = entries[i].first;
		const string& svValue = entries[i].second;

		if (i < indices.size())
		{
			NET_SetConVar::cvar_t& entry = staged[indices[i]];

			if (svValue != entry.value)
				strncpy_s(entry.value, svValue.c_str(), _TRUNCATE);

			continue;
		}

		NET_SetConVar::cvar_t entry = {};

		if (strcpy_s(entry.name, svName.c_str()) == 0 && strcpy_s(entry.value, svValue.c_str()) == 0)
			staged.push_back(entry);
	}

	PData_SendResends(nSlot, state, PData_Now());
	if (!state.pending.empty())
		s_bPendingWrites.store(true, std::memory_order_relaxed);
}

void PData_ServerOnClientCleared(const int nSlot)
{
	const bool bProfile = HostTransition_ProfileEnabled();
	const auto profileStart = bProfile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
	{
		std::lock_guard<std::mutex> lock(s_ServerMutex);

		if (nSlot >= 0 && nSlot < PersistentDataSlots::kMaximumSupportedClients)
			PersistentDataState::Reset(s_ServerPlayers[static_cast<size_t>(nSlot)]);
	}
	if (bProfile)
	{
		const double flMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - profileStart).count();
		char szDetail[32];
		snprintf(szDetail, sizeof(szDetail), "slot=%d", nSlot);
		HostTransition_ProfileMarkMs("pdata-client-cleared", flMs, szDetail);
	}
}

void PData_ServerRunFrame(const double flNow)
{
	if (PData_ServerMaxClients() <= 0 || !s_bPendingWrites.load(std::memory_order_relaxed))
		return;

	std::lock_guard<std::mutex> lock(s_ServerMutex);
	PData_ServiceServerPlayers(false, flNow);

	bool bAnyPending = false;
	const int nMaxClients = PData_ServerMaxClients();
	for (int nSlot = 0; nSlot < nMaxClients; ++nSlot)
	{
		if (!s_ServerPlayers[static_cast<size_t>(nSlot)].pending.empty())
		{
			bAnyPending = true;
			break;
		}
	}
	s_bPendingWrites.store(bAnyPending, std::memory_order_relaxed);
}

bool PData_ServerGetValue(int nSlot, const char* pszKey, std::string& svOut)
{
	string svName;

	if (!pszKey || !PData_MakeConVarName(pszKey, svName))
		return false;

	std::lock_guard<std::mutex> lock(s_ServerMutex);
	return PData_ServerRead(nSlot, svName, svOut);
}


// Keys with out-of-range array indices are rejected instead of producing a
// bogus name.
static bool PData_BuildScriptPersistName(const char* const pszKey, string& svName)
{
	return PDef_ValidateKeyIndices(pszKey) && PData_MakeConVarName(pszKey, svName);
}

bool PData_ServerGetCurrentValue(const int nSlot, const char* const pszKey, std::string& svValue)
{
	string svName;

	if (!PData_BuildScriptPersistName(pszKey, svName))
		return false;

	std::lock_guard<std::mutex> lock(s_ServerMutex);
	PData_ServiceServerPlayers(true, PData_Now());
	return PData_ServerRead(nSlot, svName, svValue);
}

void PData_ServerSetCurrentValue(const int nSlot, const char* const pszKey, const char* const pszValue)
{
	string svName;

	if (!PData_BuildScriptPersistName(pszKey, svName))
	{
		static int s_nBudget = 16;

		if (s_nBudget-- > 0)
			Warning(eDLL_T::SERVER, "R1Delta: ignoring persistent data write with invalid key %s\n", pszKey);

		return;
	}

	std::lock_guard<std::mutex> lock(s_ServerMutex);
	PData_ServiceServerPlayers(true, PData_Now());
	PData_ServerWrite(nSlot, pszKey, svName, pszValue);
}

bool PData_ServerIsReady(const int nSlot)
{
	std::lock_guard<std::mutex> lock(s_ServerMutex);
	if (!PData_IsServerPlayerSlot(nSlot))
		return true;
	if (const PersistentDataState::PlayerState* const pState = PData_BindServerPlayer(nSlot))
		return pState->dataReceived;
	// A previously bound slot with no current connection is between maps.
	return !s_ServerPlayers[static_cast<size_t>(nSlot)].session.IsValid();
}

