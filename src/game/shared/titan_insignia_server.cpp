//=============================================================================//
//
// Purpose: Server side of the custom Titan insignia exchange
//          (game/shared/titan_insignia_wire.h): validates what clients upload
//          and relays it to the other R1Delta clients.
//
// The relay is bounded in three ways. A player's insignia changes at most
// once every CHANGE_COOLDOWN_MS (the newest upload waits for the cooldown), so
// one player cannot make every client load insignia after insignia. Commands
// to each client leave a queue at COMMANDS_PER_TICK every TICK_MS instead of
// all at once on its reliable stream. And each client's record of which
// insignias its game has holds at most MAX_DELIVERED ids.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/convar.h"
#include "game/server/util_server.h"
#include "game/shared/persistentdata_netmsg.h"
#include "game/shared/persistentdata_slots.h"
#include "game/shared/titan_insignia.h"
#include "game/shared/titan_insignia_image.h"
#include "game/shared/titan_insignia_wire.h"

#include <array>
#include <cstdarg>
#include <deque>
#include <limits>
#include <unordered_map>

namespace Wire = TitanInsignia::Wire;

static ConVar delta_titan_insignias("delta_titan_insignias", "1", FCVAR_GAMEDLL,
	"Relay players' custom Titan insignias to the other R1Delta clients (0: nobody sees them)");

constexpr double TITAN_INSIGNIA_TICK_MS = 250;
// About 32 commands (under 15 KB) a second per client: a worst-case insignia (27 parts) takes a second.
constexpr size_t COMMANDS_PER_TICK = 8;
constexpr ULONGLONG CHANGE_COOLDOWN_MS = 5000;
// The engine clears a client's reliable stream when it reconnects the client on a map change, so
// insignias that left the queue this recently may not have arrived and are sent again after its signon.
constexpr ULONGLONG STREAM_CLEAR_WINDOW_MS = 10000;
constexpr size_t MAX_DELIVERED = 256;
// 'delivered' value for the client's own uploads, which it always has.
constexpr ULONGLONG OWN_INSIGNIA = (std::numeric_limits<ULONGLONG>::max)();
constexpr int WARNING_BUDGET = 32;
constexpr size_t COMMAND_BUFFER_SIZE = 512;

namespace {

struct Outgoing_t
{
	std::string m_svCommand;
	// Set on an insignia's last data part: the id the client has once this command arrives.
	std::string m_svCompletes;
};

struct ServerPlayer_t
{
	PersistentDataState::SessionKey m_Session;
	// The client sent the marker: it understands r1d_insignia.
	bool m_bCapable = false;
	uint64 m_nInstance = 0;
	// Insignias this client's game has or is being sent: id -> tick its last part left the queue (0 while
	// queued, OWN_INSIGNIA for its own uploads).
	std::unordered_map<std::string, ULONGLONG> m_Delivered;
	std::deque<Outgoing_t> m_Outbox;

	// What the player wears, as relayed.
	std::string m_svId;
	std::string m_svPacked;
	ULONGLONG m_nLastChange = 0;
	// The newest upload, waiting for the change cooldown.
	bool m_bHasPending = false;
	std::string m_svPendingId;
	std::string m_svPendingPacked;
};

std::array<ServerPlayer_t, PersistentDataSlots::kMaximumSupportedClients> s_Server;
int s_nWarnings = WARNING_BUDGET;

void ReportWarning(const char* const pszFormat, ...)
{
	if (s_nWarnings <= 0)
		return;

	--s_nWarnings;

	char szText[512];
	va_list args;
	va_start(args, pszFormat);
	_vsnprintf_s(szText, sizeof(szText), _TRUNCATE, pszFormat, args);
	va_end(args);

	Warning(eDLL_T::SERVER, "%s", szText);
}

bool ServerEnabled()
{
	return delta_titan_insignias.GetBool();
}

bool SameSession(const PersistentDataState::SessionKey& a, const PersistentDataState::SessionKey& b)
{
	return a.netChannel == b.netChannel && a.userId == b.userId;
}

void Enqueue(ServerPlayer_t& to, std::string svCompletes, const char* const pszFormat, ...)
{
	char szCommand[COMMAND_BUFFER_SIZE];
	va_list args;
	va_start(args, pszFormat);
	_vsnprintf_s(szCommand, sizeof(szCommand), _TRUNCATE, pszFormat, args);
	va_end(args);

	to.m_Outbox.push_back({ szCommand, std::move(svCompletes) });
}

//-----------------------------------------------------------------------------
// Purpose: queues for 'nReceiver' what the player in 'nSource' wears, with the
//          data when its game lacks it. While the relay is off every player
//          wears nothing.
//-----------------------------------------------------------------------------
void SendState(const int nReceiver, const int nSource)
{
	ServerPlayer_t& to = s_Server[nReceiver];
	const ServerPlayer_t& from = s_Server[nSource];

	if (!to.m_bCapable)
		return;

	const std::string svNone;
	const std::string& svId = ServerEnabled() ? from.m_svId : svNone;

	if (!svId.empty() && !to.m_Delivered.contains(svId))
	{
		if (to.m_Delivered.size() >= MAX_DELIVERED)
			std::erase_if(to.m_Delivered, [](const auto& entry) { return entry.second != OWN_INSIGNIA; });

		to.m_Delivered[svId] = 0;
		const size_t nParts = (from.m_svPacked.size() + Wire::kCommandChunkChars - 1) / Wire::kCommandChunkChars;

		for (size_t nPart = 0; nPart < nParts; ++nPart)
		{
			const std::string svChunk = from.m_svPacked.substr(nPart * Wire::kCommandChunkChars, Wire::kCommandChunkChars);
			Enqueue(to, nPart + 1 == nParts ? svId : std::string(), "%s data %s %zu %zu %s",
				Wire::kCommand, svId.c_str(), nPart, nParts, svChunk.c_str());
		}
	}

	Enqueue(to, {}, "%s set %d %s", Wire::kCommand, nSource + 1, svId.empty() ? Wire::kNoInsignia : svId.c_str());
}

void Broadcast(const int nSource)
{
	for (int nReceiver = 0; nReceiver < PersistentDataSlots::kMaximumSupportedClients; ++nReceiver)
		SendState(nReceiver, nSource);
}

//-----------------------------------------------------------------------------
// Purpose: drops what the server knew about a slot's previous connection
//-----------------------------------------------------------------------------
void Forget(const int nSlot)
{
	ServerPlayer_t& player = s_Server[nSlot];
	const bool bWore = !player.m_svId.empty();
	player = {};

	if (bWore)
		Broadcast(nSlot);
}

void ApplyChange(const int nSlot, std::string svId, std::string svPacked, const ULONGLONG nNow)
{
	ServerPlayer_t& player = s_Server[nSlot];
	player.m_svId = std::move(svId);
	player.m_svPacked = std::move(svPacked);
	player.m_nLastChange = nNow;
	player.m_bHasPending = false;
	player.m_svPendingId.clear();
	player.m_svPendingPacked.clear();
	Broadcast(nSlot);
}

//-----------------------------------------------------------------------------
// Purpose: a client signed on (connect or map change): what was queued or
//          recently sent may be lost
//-----------------------------------------------------------------------------
void RestartStream(ServerPlayer_t& player, const ULONGLONG nNow)
{
	player.m_Outbox.clear();
	std::erase_if(player.m_Delivered, [nNow](const auto& entry) {
		return entry.second != OWN_INSIGNIA && (entry.second == 0 || nNow - entry.second < STREAM_CLEAR_WINDOW_MS);
	});
}

void Drain(const int nSlot, const ULONGLONG nNow)
{
	ServerPlayer_t& player = s_Server[nSlot];

	for (size_t nSent = 0; nSent < COMMANDS_PER_TICK && !player.m_Outbox.empty(); ++nSent)
	{
		const Outgoing_t& next = player.m_Outbox.front();

		// The client's player entity does not exist yet: the commands wait.
		if (!UTIL_ClientCommand(nSlot, next.m_svCommand.c_str()))
			return;

		if (!next.m_svCompletes.empty())
		{
			const auto found = player.m_Delivered.find(next.m_svCompletes);

			if (found != player.m_Delivered.end() && found->second != OWN_INSIGNIA)
				found->second = nNow;
		}

		player.m_Outbox.pop_front();
	}
}

}

bool TitanInsigniaUpload_t::Accept(const char* const pszName, const char* const pszValue)
{
	if (!pszName)
		return false;

	if (strcmp(pszName, Wire::kMarkerConVar) == 0)
	{
		m_bMarkerPresent = true;
		m_svMarker = pszValue ? pszValue : "";
		return true;
	}

	if (strcmp(pszName, Wire::kUploadChunkConVar) == 0)
	{
		const size_t nLength = pszValue ? strlen(pszValue) : 0;

		if (m_bOversized || m_svPacked.size() + nLength > Wire::kMaxPackedChars)
		{
			m_bOversized = true;
			m_svPacked.clear();
		}
		else
		{
			m_svPacked.append(pszValue, nLength);
		}

		return true;
	}

	return false;
}

void TitanInsignia_ServerReceive(const int nSlot, const TitanInsigniaUpload_t& upload, const bool bSignon)
{
	if (nSlot < 0 || nSlot >= PersistentDataSlots::kMaximumSupportedClients)
		return;

	PersistentDataState::SessionKey session;

	if (!PData_ResolveServerSession(nSlot, session) || !session.IsValid())
		return;

	if (!SameSession(s_Server[nSlot].m_Session, session))
	{
		Forget(nSlot);
		s_Server[nSlot].m_Session = session;
	}

	ServerPlayer_t& player = s_Server[nSlot];

	if (!upload.m_bMarkerPresent)
		return;

	Wire::Marker marker;

	if (!Wire::ParseMarker(upload.m_svMarker, marker))
	{
		ReportWarning("R1Delta: player slot %d sent a malformed custom Titan insignia marker\n", nSlot);
		return;
	}

	if (marker.nInstance != player.m_nInstance)
	{
		player.m_nInstance = marker.nInstance;
		player.m_Delivered.clear();
	}

	player.m_bCapable = true;
	const ULONGLONG nNow = GetTickCount64();

	if (bSignon)
		RestartStream(player, nNow);

	std::string svId;
	std::string svPacked;

	if (!marker.svId.empty())
	{
		TitanInsignia::TopMip mip;

		if (upload.m_svPacked.empty() && marker.svId == player.m_svId)
		{
			svId = player.m_svId;
			svPacked = player.m_svPacked;
		}
		else if (!upload.m_bOversized && Wire::Unpack(upload.m_svPacked, mip) && TitanInsignia::ComputeId(mip) == marker.svId)
		{
			svId = marker.svId;
			svPacked = upload.m_svPacked;
		}
		else
		{
			ReportWarning("R1Delta: player slot %d sent custom Titan insignia %s without valid data\n", nSlot, marker.svId.c_str());
		}
	}

	// The sender has its own insignia.
	if (!svId.empty())
		player.m_Delivered[svId] = OWN_INSIGNIA;

	if (svId == player.m_svId)
	{
		// A newer upload went back to what the player already wears.
		player.m_bHasPending = false;
	}
	else if (player.m_nLastChange == 0 || nNow - player.m_nLastChange >= CHANGE_COOLDOWN_MS)
	{
		ApplyChange(nSlot, std::move(svId), std::move(svPacked), nNow);
	}
	else
	{
		player.m_bHasPending = true;
		player.m_svPendingId = std::move(svId);
		player.m_svPendingPacked = std::move(svPacked);
	}

	if (bSignon)
	{
		for (int nSource = 0; nSource < PersistentDataSlots::kMaximumSupportedClients; ++nSource)
		{
			if (!s_Server[nSource].m_svId.empty())
				SendState(nSlot, nSource);
		}
	}
}

void TitanInsignia_ServerFrame(double /*flRealTime*/)
{
	static ULONGLONG s_nLastTick = 0;
	const ULONGLONG nNow = GetTickCount64();

	if (nNow - s_nLastTick < static_cast<ULONGLONG>(TITAN_INSIGNIA_TICK_MS))
		return;

	s_nLastTick = nNow;

	// Turning the relay off or on tells every client what each player wears now.
	static int s_nLastEnabled = -1;
	const int nEnabled = ServerEnabled() ? 1 : 0;

	if (s_nLastEnabled != -1 && nEnabled != s_nLastEnabled)
	{
		for (int nSlot = 0; nSlot < PersistentDataSlots::kMaximumSupportedClients; ++nSlot)
		{
			if (!s_Server[nSlot].m_svId.empty())
				Broadcast(nSlot);
		}
	}

	s_nLastEnabled = nEnabled;

	for (int nSlot = 0; nSlot < PersistentDataSlots::kMaximumSupportedClients; ++nSlot)
	{
		ServerPlayer_t& player = s_Server[nSlot];

		if (!player.m_Session.IsValid())
			continue;

		PersistentDataState::SessionKey session;

		// A slot the engine cannot read right now keeps its state; one that ended or changed is forgotten.
		if (!PData_ResolveServerSession(nSlot, session) || !SameSession(session, player.m_Session))
		{
			if (PData_ServerMaxClients() > 0)
			{
				Forget(nSlot);
				continue;
			}
		}

		if (player.m_bHasPending && nNow - player.m_nLastChange >= CHANGE_COOLDOWN_MS)
			ApplyChange(nSlot, std::move(player.m_svPendingId), std::move(player.m_svPendingPacked), nNow);
	}

	for (int nSlot = 0; nSlot < PersistentDataSlots::kMaximumSupportedClients; ++nSlot)
		Drain(nSlot, nNow);
}
