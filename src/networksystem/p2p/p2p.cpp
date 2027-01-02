//=============================================================================//
//
// Purpose: Start-up of the P2P layer: convars, console commands, settings
//          snapshot, logging and the master server heartbeat extension.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/icommandline.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "engine/host.h"
#include "eossdk/eos_network.h"
#include "networksystem/masterserver.h"
#include "networksystem/p2p/p2p.h"
#include "networksystem/p2p/p2p_connect.h"
#include "networksystem/p2p/p2p_identity.h"
#include "networksystem/p2p/p2p_log.h"
#include "networksystem/p2p/p2p_mux.h"
#include "networksystem/p2p/p2p_server.h"
#include "networksystem/p2p/p2p_settings.h"
#include "networksystem/p2p/p2p_socket.h"

#include <nlohmann/json.hpp>

// Game port used when an overlay address comes without one.
static constexpr uint16 P2P_DEFAULT_GAME_PORT = 37015;
// delta_p2p_connect_timeout_ms, probe_ms, probe_interval_ms clamp ranges.
static constexpr int P2P_CONNECT_TIMEOUT_MIN_MS = 300;
static constexpr int P2P_CONNECT_TIMEOUT_MAX_MS = 15000;
static constexpr int P2P_PROBE_MIN_MS = 200;
static constexpr int P2P_PROBE_MAX_MS = 10000;
static constexpr int P2P_PROBE_INTERVAL_MIN_MS = 15;
static constexpr int P2P_PROBE_INTERVAL_MAX_MS = 500;
// Convar strings are read on the main thread; the snapshot other threads
// read is refreshed this often.
static constexpr double P2P_SETTINGS_REFRESH_INTERVAL = 1.0;
static constexpr size_t P2P_LOG_LINE_LENGTH = 2048;

static std::atomic<bool> s_bEnabled{ false };

//-----------------------------------------------------------------------------
// Convars (created by VP2P unless -nop2p)
//-----------------------------------------------------------------------------
static ConVar* s_pEnable = nullptr;
static ConVar* s_pServerUpnp = nullptr;
static ConVar* s_pServerPunch = nullptr;
static ConVar* s_pServerEos = nullptr;
static ConVar* s_pServerIroh = nullptr;
static ConVar* s_pServerTailcat = nullptr;
static ConVar* s_pServerTurn = nullptr;
static ConVar* s_pPunchSpray = nullptr;
static ConVar* s_pConnectTimeout = nullptr;
static ConVar* s_pProbeMs = nullptr;
static ConVar* s_pProbeIntervalMs = nullptr;
static ConVar* s_pMaxLoss = nullptr;
static ConVar* s_pFailoverLoss = nullptr;
static ConVar* s_pRelayPenalty = nullptr;
static ConVar* s_pPrefer = nullptr;
static ConVar* s_pIrohRelay = nullptr;
static ConVar* s_pTailcatDerpMap = nullptr;
static ConVar* s_pDebug = nullptr;
static ConVar* s_pRequireIdentity = nullptr;
static ConVar* s_pIdentityKey = nullptr;

static std::mutex s_SettingsMutex;
static p2p::Settings s_Settings = [] {
	p2p::Settings settings;
	settings.enable = false; // until the convars exist
	return settings;
}();
static double s_flSettingsRefreshed = 0.0;
static std::atomic<bool> s_bDebug{ false };

//-----------------------------------------------------------------------------
// Purpose: snapshot of the convars (main thread)
//-----------------------------------------------------------------------------
static p2p::Settings P2P_ReadSettings()
{
	p2p::Settings settings;
	settings.enable = s_pEnable->GetInt() != 0;
	settings.serverUpnp = s_pServerUpnp->GetInt() != 0;
	settings.serverPunch = s_pServerPunch->GetInt() != 0;
	settings.serverEos = s_pServerEos->GetInt() != 0;
	settings.serverIroh = s_pServerIroh->GetInt() != 0;
	settings.serverTailcat = s_pServerTailcat->GetInt() != 0;
	settings.serverTurn = s_pServerTurn->GetInt() != 0;
	settings.punchSpray = s_pPunchSpray->GetInt();
	settings.connectTimeoutMs = std::clamp(s_pConnectTimeout->GetInt(), P2P_CONNECT_TIMEOUT_MIN_MS, P2P_CONNECT_TIMEOUT_MAX_MS);
	settings.probeMs = std::clamp(s_pProbeMs->GetInt(), P2P_PROBE_MIN_MS, P2P_PROBE_MAX_MS);
	settings.probeIntervalMs = std::clamp(s_pProbeIntervalMs->GetInt(), P2P_PROBE_INTERVAL_MIN_MS, P2P_PROBE_INTERVAL_MAX_MS);
	settings.maxLoss = std::clamp(s_pMaxLoss->GetFloat(), 0.0f, 1.0f);
	settings.failoverLoss = std::clamp(s_pFailoverLoss->GetFloat(), 0.0f, 1.0f);
	settings.relayPenaltyMs = s_pRelayPenalty->GetInt();
	settings.prefer = s_pPrefer->GetString();
	settings.irohRelayUrl = s_pIrohRelay->GetString();
	settings.tailcatDerpMapUrl = s_pTailcatDerpMap->GetString();
	settings.masterServerUrl = MasterServer_GetUrl();
	settings.requireIdentity = s_pRequireIdentity->GetInt();
	settings.identityPublicKeyHex = s_pIdentityKey->GetString();
	if (settings.identityPublicKeyHex.empty())
		settings.identityPublicKeyHex = p2p::kDefaultIdentityPublicKeyHex;
	settings.debug = s_pDebug->GetInt() != 0;
	return settings;
}

namespace p2p
{

bool IsEnabled()
{
	return s_bEnabled.load(std::memory_order_acquire);
}

Settings GetSettings()
{
	std::lock_guard lock(s_SettingsMutex);
	return s_Settings;
}

void RefreshSettings()
{
	if (!s_pEnable)
		return;

	Settings fresh = P2P_ReadSettings();
	s_bDebug.store(fresh.debug, std::memory_order_relaxed);

	std::lock_guard lock(s_SettingsMutex);
	s_Settings = std::move(fresh);
}

void RefreshSettingsNumeric()
{
	if (!s_pEnable)
		return;

	std::lock_guard lock(s_SettingsMutex);
	s_Settings.enable = s_pEnable->GetInt() != 0;
	s_Settings.serverUpnp = s_pServerUpnp->GetInt() != 0;
	s_Settings.serverPunch = s_pServerPunch->GetInt() != 0;
	s_Settings.serverEos = s_pServerEos->GetInt() != 0;
	s_Settings.serverIroh = s_pServerIroh->GetInt() != 0;
	s_Settings.serverTailcat = s_pServerTailcat->GetInt() != 0;
	s_Settings.serverTurn = s_pServerTurn->GetInt() != 0;
	s_Settings.punchSpray = s_pPunchSpray->GetInt();
	s_Settings.connectTimeoutMs = std::clamp(s_pConnectTimeout->GetInt(), P2P_CONNECT_TIMEOUT_MIN_MS, P2P_CONNECT_TIMEOUT_MAX_MS);
	s_Settings.probeMs = std::clamp(s_pProbeMs->GetInt(), P2P_PROBE_MIN_MS, P2P_PROBE_MAX_MS);
	s_Settings.probeIntervalMs = std::clamp(s_pProbeIntervalMs->GetInt(), P2P_PROBE_INTERVAL_MIN_MS, P2P_PROBE_INTERVAL_MAX_MS);
	s_Settings.maxLoss = std::clamp(s_pMaxLoss->GetFloat(), 0.0f, 1.0f);
	s_Settings.failoverLoss = std::clamp(s_pFailoverLoss->GetFloat(), 0.0f, 1.0f);
	s_Settings.relayPenaltyMs = s_pRelayPenalty->GetInt();
	s_Settings.requireIdentity = s_pRequireIdentity->GetInt();
	s_Settings.debug = s_pDebug->GetInt() != 0;
}

void Log(const char* fmt, ...)
{
	char szBuffer[P2P_LOG_LINE_LENGTH];
	va_list args;
	va_start(args, fmt);
	vsnprintf(szBuffer, sizeof(szBuffer), fmt, args);
	va_end(args);
	Msg(eDLL_T::ENGINE, "[P2P] %s", szBuffer);
}

void Debug(const char* fmt, ...)
{
	if (!s_bDebug.load(std::memory_order_relaxed))
		return;

	char szBuffer[P2P_LOG_LINE_LENGTH];
	va_list args;
	va_start(args, fmt);
	vsnprintf(szBuffer, sizeof(szBuffer), fmt, args);
	va_end(args);
	Msg(eDLL_T::ENGINE, "[P2P] %s", szBuffer);
}

} // namespace p2p

//-----------------------------------------------------------------------------
// Purpose: game port argument of the overlay connect commands
//-----------------------------------------------------------------------------
static uint16 P2P_ParsePort(const char* const pszText, const uint16 nFallback)
{
	if (!pszText || !*pszText)
		return nFallback;

	const long nValue = strtol(pszText, nullptr, 10);
	return nValue > 0 && nValue <= 0xFFFF ? static_cast<uint16>(nValue) : nFallback;
}

//-----------------------------------------------------------------------------
// Console commands
//-----------------------------------------------------------------------------
static void P2P_Connect_f(const CCommand& args)
{
	p2p::RefreshSettings();
	if (args.ArgC() < 2)
	{
		Msg(eDLL_T::ENGINE, "usage: delta_connect <ip[:port]>  (port defaults to %u)\n", static_cast<unsigned>(p2p::kDefaultServerPort));
		return;
	}
	p2p::ConnectBest(args.Arg(1));
}

static void P2P_ConnectIroh_f(const CCommand& args)
{
	p2p::RefreshSettings();
	if (args.ArgC() < 2)
	{
		Msg(eDLL_T::ENGINE, "usage: delta_connect_iroh <iroh address> [game port]\n");
		return;
	}
	p2p::ConnectOverlay(p2p::Backend::Iroh, args.Arg(1), P2P_ParsePort(args.ArgC() > 2 ? args.Arg(2) : nullptr, P2P_DEFAULT_GAME_PORT));
}

static void P2P_ConnectTailcat_f(const CCommand& args)
{
	p2p::RefreshSettings();
	if (args.ArgC() < 2)
	{
		Msg(eDLL_T::ENGINE, "usage: delta_connect_tailcat <tailcat address> [game port]\n");
		return;
	}
	p2p::ConnectOverlay(p2p::Backend::Tailcat, args.Arg(1), P2P_ParsePort(args.ArgC() > 2 ? args.Arg(2) : nullptr, P2P_DEFAULT_GAME_PORT));
}

static void P2P_Status_f(const CCommand& /*args*/)
{
	p2p::RefreshSettings();
	std::string svOut = "Server transports:\n" + p2p::ServerDescribe();
	svOut += "Engine sockets: client " + std::string(p2p::GetEngineSocket(p2p::Route::Client) != INVALID_SOCKET ? "seen" : "not seen") +
		", server " + (p2p::GetEngineSocket(p2p::Route::Server) != INVALID_SOCKET ? "seen" : "not seen") + "; overlay peers " +
		std::to_string(p2p::PeerCount()) + "\n";
	svOut += "Last connection attempt:\n" + p2p::ClientDescribe();
	Msg(eDLL_T::ENGINE, "%s", svOut.c_str());
}

//-----------------------------------------------------------------------------
// Master server heartbeat extension (master server worker thread)
//-----------------------------------------------------------------------------
static void P2P_AddHeartbeatFields(nlohmann::json& heartbeat, const int nPort)
{
	if (nPort <= 0 || nPort > 0xFFFF)
		return;
	p2p::ServerAddHeartbeatFields(heartbeat, static_cast<uint16>(nPort));
}

static void P2P_OnHeartbeatResponse(const std::string& svBody)
{
	if (!p2p::GetSettings().enable)
		return;
	p2p::ServerHandleHeartbeatResponse(svBody);
}

static void P2P_OnServerHidden(const int nPort)
{
	if (nPort <= 0 || nPort > 0xFFFF)
		return;
	p2p::ServerEnsureServices(static_cast<uint16>(nPort));
}

//-----------------------------------------------------------------------------
// Host callbacks (main thread)
//-----------------------------------------------------------------------------
static void P2P_OnHostInit()
{
	p2p::Socket_Init();
	eos::InitializeNetworking();
	p2p::RefreshSettings();
}

static void P2P_OnHostFrame(const double flRealTime)
{
	p2p::ClientMonitorFrame(flRealTime);

	if (flRealTime - s_flSettingsRefreshed < P2P_SETTINGS_REFRESH_INTERVAL)
		return;

	s_flSettingsRefreshed = flRealTime;
	p2p::RefreshSettings();
}

static void P2P_OnHostShutdown()
{
	// Stops server P2P background services (service loop, UPnP, TURN) and joins
	// the EOS pump thread while every thread is still alive.
	p2p::ServerShutdown();
	eos::ShutdownNetworking();
}

//-----------------------------------------------------------------------------
// Purpose: creates the convars and commands and hooks into the host and the
//          master server client
//-----------------------------------------------------------------------------
static void P2P_Init()
{
	const ICommandLine* const pCommandLine = CommandLine();
	if (pCommandLine && pCommandLine->CheckParm("-nop2p"))
	{
		Msg(eDLL_T::ENGINE, "p2p: disabled by -nop2p\n");
		return;
	}

	s_pEnable = new ConVar("delta_p2p_enable", "1", FCVAR_NONE,
		"Enable NAT traversal and alternative transports (EOS, iroh, tailcat, TURN, hole punching, UPnP)");
	s_pServerUpnp = new ConVar("delta_p2p_server_upnp", "1", FCVAR_NONE, "Servers ask the router to forward hostport via UPnP / NAT-PMP");
	s_pServerPunch = new ConVar("delta_p2p_server_punch", "1", FCVAR_NONE, "Servers register with the master server rendezvous for UDP hole punching");
	s_pServerEos = new ConVar("delta_p2p_server_eos", "1", FCVAR_NONE, "Servers log into EOS and advertise their ProductUserId");
	s_pServerIroh = new ConVar("delta_p2p_server_iroh", "1", FCVAR_NONE, "Servers accept connections over iroh (needs r1delta_iroh.dll)");
	s_pServerTailcat = new ConVar("delta_p2p_server_tailcat", "1", FCVAR_NONE, "Servers accept connections over tailcat (needs r1delta_tailcat.dll)");
	s_pServerTurn = new ConVar("delta_p2p_server_turn", "0", FCVAR_NONE,
		"Opt in to Cloudflare TURN when the master server provides credentials (disabled for this rollout)");
	s_pPunchSpray = new ConVar("delta_p2p_punch_spray", "2", FCVAR_NONE,
		"Extra ports above the client's mapped port to punch (sequential NAT port prediction)");
	s_pConnectTimeout = new ConVar("delta_p2p_connect_timeout_ms", "3800", FCVAR_ARCHIVE, "How long delta_connect probes routes before connecting");
	s_pProbeMs = new ConVar("delta_p2p_probe_ms", "1400", FCVAR_ARCHIVE,
		"Per-route probe measurement window in milliseconds");
	s_pProbeIntervalMs = new ConVar("delta_p2p_probe_interval_ms", "50", FCVAR_ARCHIVE,
		"Interval between probe pings in milliseconds");
	s_pMaxLoss = new ConVar("delta_p2p_max_loss", "0.25", FCVAR_ARCHIVE,
		"Maximum packet loss fraction (0..1) for a probed route to be considered healthy");
	s_pFailoverLoss = new ConVar("delta_p2p_failover_loss", "0.15", FCVAR_ARCHIVE,
		"Rolling keepalive packet loss fraction (0..1) that triggers active P2P route failover");
	s_pRelayPenalty = new ConVar("delta_p2p_relay_penalty_ms", "20", FCVAR_ARCHIVE,
		"Latency handicap applied to relayed routes (TURN, iroh/tailcat relays) when choosing");
	s_pPrefer = new ConVar("delta_p2p_prefer", "", FCVAR_ARCHIVE,
		"Force a route when it answers: direct, punch, lan, tailscale, eos, iroh, tailcat or turn");
	s_pIrohRelay = new ConVar("delta_p2p_iroh_relay_url", "", FCVAR_NONE, "Custom iroh relay URL (default: n0 public relays)");
	s_pTailcatDerpMap = new ConVar("delta_p2p_tailcat_derpmap_url", "", FCVAR_NONE, "Custom tailcat DERP map URL (default: tailcat.dev)");
	s_pDebug = new ConVar("delta_p2p_debug", "0", FCVAR_NONE, "Verbose NAT traversal logging");
	s_pRequireIdentity = new ConVar("delta_p2p_require_identity", "1", FCVAR_NONE,
		"Servers only accept EOS/iroh/tailcat players that present a master-server attested IP (so IP bans apply on every transport): 0 = off, 1 = when the master server supports it, 2 = always");
	s_pIdentityKey = new ConVar("delta_p2p_identity_pubkey", "", FCVAR_NONE,
		"Hex X||Y of the master server's P-256 identity key (empty = official master server)");

	new ConCommand("delta_connect", &P2P_Connect_f,
		"Connect to a server using the lowest-latency route (direct, hole punched, LAN, Tailscale, EOS, iroh, tailcat, TURN)", FCVAR_NONE);
	new ConCommand("delta_connect_iroh", &P2P_ConnectIroh_f, "Connect to a server by its iroh address", FCVAR_NONE);
	new ConCommand("delta_connect_tailcat", &P2P_ConnectTailcat_f, "Connect to a server by its tailcat address", FCVAR_NONE);
	new ConCommand("delta_p2p_status", &P2P_Status_f, "Show NAT traversal / transport status", FCVAR_NONE);

	MasterServer_SetHeartbeatExtension(&P2P_AddHeartbeatFields, &P2P_OnHeartbeatResponse, &P2P_OnServerHidden);

	Host_AddInitCallback(&P2P_OnHostInit);
	Host_AddFrameCallback(&P2P_OnHostFrame);
	// Shut down P2P/EOS transports AFTER native Host_Shutdown completes so
	// CNetChan::Shutdown can still transmit net_disconnect over P2P/EOS on exit.
	Host_AddPostShutdownCallback(&P2P_OnHostShutdown);

	s_bEnabled.store(true, std::memory_order_release);
}

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD_RELIESON("engine.dll", VP2PPatches, VSV_BansPatches, [](CModule&)
{
	// Runs once when engine.dll is mapped; nothing to undo on detach.

	P2P_Init();
});
