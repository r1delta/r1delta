//=============================================================================//
//
// Purpose: delta_connect route probing and connection.
//
//=============================================================================//
#include "core/stdafx.h"
#include "networksystem/p2p/p2p_connect.h"

#include "engine/cmd.h"
#include "engine/baseclientstate.h"
#include "engine/common.h"
#include "networksystem/httpclient.h"
#include "networksystem/masterserver.h"
#include "security/command_policy.h"
#include "security/guard.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>
#include <vector>
#include <ws2tcpip.h>

#include <nlohmann/json.hpp>

#include "networksystem/p2p/p2p_challenge_watch.h"
#include "networksystem/p2p/p2p_eos_bridge.h"
#include "networksystem/p2p/p2p_identity.h"
#include "networksystem/p2p/p2p_log.h"
#include "networksystem/p2p/p2p_invite.h"
#include "networksystem/p2p/p2p_mux.h"
#include "networksystem/p2p/p2p_netinfo.h"
#include "networksystem/p2p/p2p_plugin.h"
#include "networksystem/p2p/p2p_settings.h"

namespace p2p
{
namespace
{

using Clock = std::chrono::steady_clock;
using json = nlohmann::json;

constexpr auto kLoopStep = std::chrono::milliseconds(10);
constexpr int kMaxProbeSamples = 32;
// 26-byte Ping header+payload + 1074 zero padding = 1100 bytes (< 1170 EOS max, < 1472 UDP MTU).
constexpr size_t kPaddedPingBytes = 1074;
constexpr double kLossScoreWeightMs = 800.0;
constexpr int kMinHealthyAnswers = 5;
constexpr int kMinLateHealthyAnswers = 3;
constexpr size_t kMaxCandidates = 64; // probe ids carry the index in 8 bits

// Post-connect active P2P route keepalive monitor constants.
constexpr uint64 kMonitorProbeFlag = 1ULL << 63;
constexpr auto kMonitorPingInterval = std::chrono::milliseconds(500);     // 2 Hz keepalive pings
constexpr auto kMonitorPingMaturity = std::chrono::milliseconds(500);     // in-flight grace before counting lost
constexpr auto kMonitorWindow = std::chrono::milliseconds(3500);          // 3.0s matured rolling window (6 pings)
constexpr auto kMonitorSustainedLossDuration = std::chrono::seconds(4);
constexpr auto kMonitorNoPongDuration = std::chrono::seconds(3);
constexpr double kMonitorFailoverCooldownSec = 20.0;
constexpr double kMonitorFrameStepSec = 0.05;
constexpr int kMonitorMinPingsForLoss = 6;
constexpr int kMonitorMinPingsForNoPong = 4;

enum class Kind
{
	Direct,
	Punch,
	Lan,
	Tailscale,
	Eos,
	Iroh,
	Tailcat,
	Turn,
};

const char* KindName(Kind k)
{
	switch (k)
	{
	case Kind::Direct: return "direct";
	case Kind::Punch: return "punch";
	case Kind::Lan: return "lan";
	case Kind::Tailscale: return "tailscale";
	case Kind::Eos: return "eos";
	case Kind::Iroh: return "iroh";
	case Kind::Tailcat: return "tailcat";
	case Kind::Turn: return "turn";
	}
	return "?";
}

// Small tie-breaker (ms) so that when two routes measure about the same the
// simpler one wins: plain UDP needs no extra process-side work, overlays add
// encryption/framing and depend on third-party infrastructure.
double KindBiasMs(Kind k)
{
	switch (k)
	{
	case Kind::Direct:
	case Kind::Lan: return 0.0;
	case Kind::Punch: return 0.25;
	case Kind::Tailscale: return 0.5;
	default: return 1.0;
	}
}

bool IsUdpKind(Kind k)
{
	return k == Kind::Direct || k == Kind::Punch || k == Kind::Lan || k == Kind::Tailscale || k == Kind::Turn;
}

enum class CandState
{
	Preparing,
	Probing,
	Answered,
	Failed,
};

struct Candidate
{
	Kind kind = Kind::Direct;
	std::string label;
	Ipv4Endpoint udp;
	std::string remote; // overlay address / EOS ProductUserId
	uint64 probeId = 0;

	CandState state = CandState::Preparing;
	bool relay = false;
	uint64 sentStamps[kMaxProbeSamples] = {};
	bool answered[kMaxProbeSamples] = {};
	double samples[kMaxProbeSamples] = {};
	int sent = 0;
	int answers = 0;
	bool windowClosed = false;
	Clock::time_point firstPing{};
	Clock::time_point lastPing{};
	uint64 muxId = 0;
	uint64 pluginHandle = 0;
	Ipv6Bytes eosAddress{};
	uint16 eosPort = 0;
	std::string note;
	std::string ConnectAddress(uint16 serverPort) const
	{
		switch (kind)
		{
		case Kind::Eos: return FormatIpv6Connect(eosAddress, eosPort);
		case Kind::Iroh:
		case Kind::Tailcat:
			return FormatIpv6Connect(EncodeOverlayAddress(kind == Kind::Iroh ? Backend::Iroh : Backend::Tailcat, muxId),
									 serverPort);
		default: return udp.ToString();
		}
	}
};

struct RttStats
{
	double p50 = -1.0;
	double p90 = -1.0;
	double effRtt = -1.0;
};

double CandidateLoss(const Candidate& c)
{
	return c.sent > 0 ? static_cast<double>(c.sent - c.answers) / static_cast<double>(c.sent) : 1.0;
}

double Percentile(const double* sorted, int n, double q)
{
	if (n <= 0)
		return -1.0;
	if (n == 1)
		return sorted[0];
	const double pos = q * static_cast<double>(n - 1);
	const int lo = static_cast<int>(pos);
	const int hi = std::min(lo + 1, n - 1);
	const double frac = pos - static_cast<double>(lo);
	return sorted[lo] + frac * (sorted[hi] - sorted[lo]);
}

RttStats ComputeRttStats(const Candidate& c)
{
	RttStats st;
	if (c.answers <= 0)
		return st;
	double sorted[kMaxProbeSamples];
	std::copy_n(c.samples, c.answers, sorted);
	std::sort(sorted, sorted + c.answers);
	st.p50 = Percentile(sorted, c.answers, 0.50);
	st.p90 = Percentile(sorted, c.answers, 0.90);
	st.effRtt = st.p50 + 0.5 * (st.p90 - st.p50);
	return st;
}

bool IsCandidateHealthy(const Candidate& c, const Settings& settings)
{
	if (c.state != CandState::Answered || c.sent <= 0)
		return false;
	if (CandidateLoss(c) > static_cast<double>(settings.maxLoss))
		return false;
	const int minAnswers = c.sent < kMinHealthyAnswers ? kMinLateHealthyAnswers : kMinHealthyAnswers;
	return c.answers >= minAnswers;
}

struct Session
{
	std::mutex mutex;
	uint64 generation = 0;
	std::string target;
	uint16 serverPort = 0;
	Id16 ticket{};
	bool haveTicket = false;
	Ipv4Endpoint rendezvous;
	Ipv4Endpoint directServer;
	std::vector<Candidate> candidates;
	SOCKET socket = INVALID_SOCKET;
	bool ownsSocket = false;
	bool serverPunched = false;
	Clock::time_point started;
	bool overlayOnly = false;
	std::vector<uint8> identity; // master-attested identity token for this server
	uint64 expectedTag = 0;      // PONG server tag of the listed server (0 = don't check)
	Ipv6Bytes inviteAddress{};
	uint16 invitePort = 0;
	std::string inviteTarget;
	std::string joinCommand;
	std::string resolvedAddress;
	bool p2pRoute = false;
};

enum class PendingConnectKind
{
	None,
	P2pRoute,
	PlainFallback,
};

struct MonitorPing
{
	uint64 timestampUs = 0;
	Clock::time_point sentAt{};
	double rttMs = -1.0;
	bool answered = false;
};

struct ActiveRoute
{
	static constexpr size_t kRingSize = 16;

	bool active = false;
	uint64 generation = 0;
	std::string target;
	std::string joinCommand;
	Kind kind = Kind::Direct;
	std::string label;
	Ipv4Endpoint udp;
	uint64 muxId = 0;
	Ipv6Bytes eosAddress{};
	uint64 expectedTag = 0;
	bool relay = false;

	bool monitoring = false;
	Clock::time_point lastPing{};
	Clock::time_point lastPong{};
	Clock::time_point highLossSince{};
	uint64 lastSentStamp = 0;
	int pingsSentSinceStart = 0;

	MonitorPing ring[kRingSize] = {};
	size_t ringHead = 0;
	size_t ringCount = 0;

	double lastLoss = 0.0;
	double lastRttP50 = -1.0;
	int lastWindowAnswered = 0;
	int lastWindowTotal = 0;
};

std::mutex g_mutex;
std::shared_ptr<Session> g_session;
std::atomic<uint64> g_generation{ 0 };
std::string g_lastSummary;
uint64 g_activeOverlayPeer = 0; // overlay route of the current/last connection
std::map<Id16, uint8> g_identityAcks; // token nonce -> IdentityVerdict
std::set<Ipv6Bytes> g_eosIdentityStarted;
PendingConnectKind g_pendingConnectKind = PendingConnectKind::None;
std::string g_pendingConnectAddress;
ActiveRoute g_activeRoute;
std::atomic<bool> g_hasActiveRoute{ false };
double g_lastFailoverRealTime = -1000.0;
double g_lastMonitorFrameTime = -1000.0;

void ClearActiveRouteLocked()
{
	g_activeRoute = ActiveRoute{};
	g_hasActiveRoute.store(false, std::memory_order_release);
}

std::string NormalizeConnectAddress(const char* pszText)
{
	if (!pszText)
		return {};
	std::string s(pszText);
	while (!s.empty() && (std::isspace(static_cast<unsigned char>(s.front())) || s.front() == '"'))
		s.erase(s.begin());
	while (!s.empty() && (std::isspace(static_cast<unsigned char>(s.back())) || s.back() == '"'))
		s.pop_back();
	for (char& c : s)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return s;
}

bool SameConnectAddress(const char* pszA, const std::string& svB)
{
	const std::string a = NormalizeConnectAddress(pszA);
	const std::string b = NormalizeConnectAddress(svB.c_str());
	if (a.empty() || b.empty())
		return false;
	if (a == b)
		return true;
	const std::string defaultSuffix = ":" + std::to_string(kDefaultServerPort);
	if (a.find(':') == std::string::npos && a + defaultSuffix == b)
		return true;
	if (b.find(':') == std::string::npos && b + defaultSuffix == a)
		return true;
	return false;
}

bool ParseIpv6ConnectAddress(const char* pszText, Ipv6Bytes& outAddr)
{
	const std::string s = NormalizeConnectAddress(pszText);
	if (s.empty())
		return false;
	std::string literal;
	if (s.front() == '[')
	{
		const size_t close = s.find(']');
		if (close == std::string::npos || close <= 1)
			return false;
		literal = s.substr(1, close - 1);
	}
	else
	{
		const size_t firstColon = s.find(':');
		if (firstColon == std::string::npos || s.find(':', firstColon + 1) == std::string::npos)
			return false;
		literal = s;
	}
	return inet_pton(AF_INET6, literal.c_str(), outAddr.data()) == 1;
}

std::shared_ptr<Session> CurrentSession()
{
	std::lock_guard lock(g_mutex);
	return g_session;
}

bool StillCurrent(const std::shared_ptr<Session>& s)
{
	return g_generation.load() == s->generation;
}

std::string ClientPluginConfig(Backend backend, const Settings& settings)
{
	json cfg = json::object();
	if (backend == Backend::Iroh && !settings.irohRelayUrl.empty())
		cfg["relay_url"] = settings.irohRelayUrl;
	if (backend == Backend::Tailcat)
	{
		if (!settings.tailcatDerpMapUrl.empty())
			cfg["relay_url"] = settings.tailcatDerpMapUrl;
		cfg["verbose"] = settings.debug;
	}
	return cfg.dump();
}

struct MasterInfo
{
	bool ok = false;
	int status = 0; // HTTP status of /nat/connect: 404 = not listed, 0 = no master URL or no answer
	bool p2p = false; // server runs a build that answers R1NX pings
	json transports;
	Id16 ticket{};
	bool haveTicket = false;
	Ipv4Endpoint rendezvous;
	Ipv4Endpoint serverMapped;
	std::vector<Ipv4Endpoint> lan;
	std::vector<uint8> identity;
};

// Same bounds as the original's master queries: 2 s to connect, 2 s to read.
constexpr HttpTimeouts_t kMasterTimeouts = { 2000, 2000 };
constexpr int kHttpOk = 200;
constexpr int kHttpNotFound = 404;

// POSTs a JSON body to the master server over IPv4 (the rendezvous compares
// our HTTP and UDP IPv4, and identity tokens carry it). Returns the parsed
// reply of a 200 answer, a discarded value otherwise; pStatus receives the
// HTTP status when given.
json PostMaster(const std::string& msUrl, const char* path, const json& body, int* const pStatus = nullptr)
{
	HttpResponse_t response;
	HTTP_Request(msUrl.c_str(), "POST", path, "application/json", body.dump(), kMasterTimeouts, response);
	if (pStatus)
		*pStatus = response.m_nStatus;
	if (response.m_nStatus != kHttpOk)
	{
		Debug("master %s failed (%d%s%s)\n", path, response.m_nStatus, response.m_svError.empty() ? "" : ": ",
			response.m_svError.c_str());
		return json(json::value_t::discarded);
	}
	constexpr int kMasterJsonMaxDepth = 16;
	if (!SecJson_CheckNestingDepth(response.m_svBody.data(), response.m_svBody.size(), kMasterJsonMaxDepth))
	{
		Sec_Refused("p2p_json_depth", "master %s response exceeded max JSON nesting depth", path);
		return json(json::value_t::discarded);
	}
	return json::parse(response.m_svBody, nullptr, false);
}

MasterInfo QueryMaster(const std::string& msUrl, const std::string& target)
{
	MasterInfo info;
	if (msUrl.empty())
		return info;
	const json r = PostMaster(msUrl, "/nat/connect", json{ { "server", target } }, &info.status);
	if (!r.is_object())
		return info;
	info.ok = true;
	if (r.contains("p2p") && r["p2p"].is_boolean())
		info.p2p = r["p2p"].get<bool>();
	if (r.contains("transports") && r["transports"].is_object())
		info.transports = r["transports"];
	if (r.contains("ticket") && r["ticket"].is_string())
		info.haveTicket = HexToId16(r["ticket"].get<std::string>(), info.ticket);
	if (r.contains("rendezvous") && r["rendezvous"].is_string())
		if (auto ep = Ipv4Endpoint::Parse(r["rendezvous"].get<std::string>()))
			info.rendezvous = *ep;
	if (r.contains("server_mapped") && r["server_mapped"].is_string())
		if (auto ep = Ipv4Endpoint::Parse(r["server_mapped"].get<std::string>()))
			info.serverMapped = *ep;
	if (r.contains("identity") && r["identity"].is_string())
		HexToBytes(r["identity"].get<std::string>(), info.identity);
	constexpr size_t kMaxLanEndpoints = 16;
	if (r.contains("lan") && r["lan"].is_array())
		for (const auto& l : r["lan"])
			if (info.lan.size() < kMaxLanEndpoints && l.is_string())
				if (auto ep = Ipv4Endpoint::Parse(l.get<std::string>()))
					info.lan.push_back(*ep);
	return info;
}

// Identity token for a server reached by an overlay address (/nat/attest).
std::vector<uint8> RequestIdentity(const std::string& msUrl, const std::string& target)
{
	std::vector<uint8> token;
	if (msUrl.empty())
		return token;
	const json r = PostMaster(msUrl, "/nat/attest", json{ { "target", target } });
	if (r.is_object() && r.contains("identity") && r["identity"].is_string() &&
		!HexToBytes(r["identity"].get<std::string>(), token))
		token.clear();
	return token;
}

bool TokenNonce(const std::vector<uint8>& token, Id16& nonce)
{
	IdentityToken parsed;
	if (!ParseIdentityToken(token.data(), token.size(), parsed))
		return false;
	nonce = parsed.nonce;
	return true;
}

bool TakeIdentityAck(const Id16& nonce, uint8& verdict)
{
	std::lock_guard lock(g_mutex);
	auto it = g_identityAcks.find(nonce);
	if (it == g_identityAcks.end())
		return false;
	verdict = it->second;
	g_identityAcks.erase(it);
	return true;
}

std::string JsonString(const json& j, const char* key)
{
	constexpr size_t kMaxOverlayFieldLen = 1024;
	if (j.is_object() && j.contains(key) && j[key].is_string())
	{
		const std::string& val = j[key].get_ref<const std::string&>();
		if (val.size() > kMaxOverlayFieldLen)
			return {};
		for (const char c : val)
			if (static_cast<unsigned char>(c) < 0x20)
				return {};
		return val;
	}
	return {};
}

void AddCandidate(Session& s, Kind kind, const std::string& label)
{
	Candidate c;
	c.kind = kind;
	c.label = label;
	c.probeId = (s.generation << 8) | static_cast<uint64>(s.candidates.size());
	s.candidates.push_back(std::move(c));
}

void BuildCandidates(Session& s, const Ipv4Endpoint& server, const MasterInfo& info, const json& transports,
					 const Settings& settings)
{
	s.directServer = server;
	AddCandidate(s, Kind::Direct, server.ToString());
	s.candidates.back().udp = server;
	s.candidates.back().state = CandState::Probing;

	// A punched hole only exists for the socket that registered it; when we
	// probe from a private socket it would not carry the engine's traffic.
	// Dedupe Direct/Punch when serverMapped == server (if Direct fails on a
	// port-preserving NAT, RunSession adds Punch once Direct's window closes).
	if (!s.ownsSocket && info.serverMapped.Valid() && info.serverMapped != server)
	{
		AddCandidate(s, Kind::Punch, info.serverMapped.ToString());
		s.candidates.back().udp = info.serverMapped;
		s.candidates.back().state = CandState::Probing;
	}
	for (const auto& lan : info.lan)
	{
		AddCandidate(s, Kind::Lan, lan.ToString());
		s.candidates.back().udp = lan;
		s.candidates.back().state = CandState::Probing;
	}

	const LocalAddresses local = GetLocalAddresses();
	if (!local.tailscale.empty() && transports.contains("tailscale"))
	{
		const json& ts = transports["tailscale"];
		if (ts.contains("ips") && ts["ips"].is_array())
		{
			for (const auto& ip : ts["ips"])
			{
				if (!ip.is_string())
					continue;
				auto ep = Ipv4Endpoint::Parse(ip.get<std::string>() + ":" + std::to_string(server.port));
				if (ep && IsTailscaleIpv4(ep->ip))
				{
					AddCandidate(s, Kind::Tailscale, ep->ToString());
					s.candidates.back().udp = *ep;
					s.candidates.back().state = CandState::Probing;
				}
			}
		}
	}

	if (transports.contains("eos"))
	{
		const std::string puid = JsonString(transports["eos"], "puid");
		if (!puid.empty())
		{
			AddCandidate(s, Kind::Eos, "puid " + puid.substr(0, 8) + "...");
			s.candidates.back().remote = puid;
		}
	}
	if (transports.contains("iroh") && IrohPlugin().IsAvailable())
	{
		const json& ir = transports["iroh"];
		const std::string id = JsonString(ir, "id");
		if (!id.empty())
		{
			std::string remote = id + "|" + JsonString(ir, "relay") + "|";
			if (ir.contains("addrs") && ir["addrs"].is_array())
			{
				bool first = true;
				size_t count = 0;
				for (const auto& a : ir["addrs"])
				{
					if (!a.is_string() || count >= 16)
						continue;
					const std::string& sAddr = a.get_ref<const std::string&>();
					if (sAddr.empty() || sAddr.size() > 128)
						continue;
					bool valid = true;
					for (const char c : sAddr)
						if (static_cast<unsigned char>(c) < 0x20)
							valid = false;
					if (!valid)
						continue;
					remote += (first ? "" : ",") + sAddr;
					first = false;
					++count;
				}
			}
			AddCandidate(s, Kind::Iroh, id.substr(0, 10) + "...");
			s.candidates.back().remote = remote;
		}
	}
	if (transports.contains("tailcat") && TailcatPlugin().IsAvailable())
	{
		const std::string addr = JsonString(transports["tailcat"], "addr");
		if (!addr.empty())
		{
			AddCandidate(s, Kind::Tailcat, addr.substr(0, 12) + "...");
			s.candidates.back().remote = addr;
		}
	}
	if (transports.contains("turn"))
	{
		if (auto relay = Ipv4Endpoint::Parse(JsonString(transports["turn"], "relay")))
		{
			AddCandidate(s, Kind::Turn, relay->ToString());
			s.candidates.back().udp = *relay;
			s.candidates.back().relay = true;
			s.candidates.back().state = CandState::Probing;
		}
	}
	(void)settings;
}

// Prepares an overlay candidate on a worker thread (plugin load, EOS login,
// connection setup can all block for seconds).
void PrepareOverlay(std::shared_ptr<Session> session, size_t index, Settings settings)
{
	Kind kind;
	std::string remote;
	uint16 port;
	{
		std::lock_guard lock(session->mutex);
		kind = session->candidates[index].kind;
		remote = session->candidates[index].remote;
		port = session->serverPort;
	}

	auto fail = [&](const char* why) {
		std::lock_guard lock(session->mutex);
		session->candidates[index].state = CandState::Failed;
		session->candidates[index].note = why;
	};

	if (kind == Kind::Eos)
	{
		if (!eos_bridge::EnsureInitialized())
			return fail("EOS unavailable");
		Ipv6Bytes addr;
		uint16 eosPort = 0;
		if (!eos_bridge::RegisterPeer(remote, addr, eosPort))
			return fail("EOS peer registration failed");
		std::lock_guard lock(session->mutex);
		auto& c = session->candidates[index];
		c.eosAddress = addr;
		c.eosPort = eosPort;
		c.state = CandState::Probing;
		return;
	}

	PluginBackend& plugin = kind == Kind::Iroh ? IrohPlugin() : TailcatPlugin();
	if (!plugin.EnsureReady(ClientPluginConfig(plugin.Kind(), settings)))
		return fail("plugin failed to start");
	uint64 handle = 0;
	if (!plugin.Connect(remote, port, handle))
		return fail("connect failed");
	const uint64 muxId = AddOutgoingPeer(plugin.Kind(), handle, port);
	std::lock_guard lock(session->mutex);
	auto& c = session->candidates[index];
	c.pluginHandle = handle;
	c.muxId = muxId;
	// Stays Preparing until the plugin reports the connection as up.
}

// Sends a control packet to the server over one candidate route.
void SendControl(Session& s, const Candidate& c, const std::vector<uint8>& pkt)
{
	switch (c.kind)
	{
	case Kind::Eos:
		eos_bridge::SendTo(c.eosAddress, pkt.data(), pkt.size(), Route::Client);
		break;
	case Kind::Iroh:
	case Kind::Tailcat:
		SendToPeer(c.muxId, pkt.data(), pkt.size());
		break;
	default:
		RealSendTo(s.socket, pkt, c.udp);
		break;
	}
}

struct PendingPing
{
	Kind kind = Kind::Direct;
	Ipv4Endpoint udp;
	uint64 probeId = 0;
	uint64 muxId = 0;
	Ipv6Bytes eosAddress{};
	uint64 timestampUs = 0;
	size_t padBytes = 0;
};

void SendPendingPing(Session& s, const PendingPing& p)
{
	if (p.kind == Kind::Punch && s.haveTicket)
		RealSendTo(s.socket, BuildPunch(s.ticket, 0), p.udp);
	const auto pkt = BuildPing(p.probeId, p.timestampUs, p.padBytes);
	switch (p.kind)
	{
	case Kind::Eos:
		eos_bridge::SendTo(p.eosAddress, pkt.data(), pkt.size(), Route::Client);
		break;
	case Kind::Iroh:
	case Kind::Tailcat:
		SendToPeer(p.muxId, pkt.data(), pkt.size());
		break;
	default:
		RealSendTo(s.socket, pkt, p.udp);
		break;
	}
}

void PollOwnSocket(Session& s)
{
	if (!s.ownsSocket || s.socket == INVALID_SOCKET)
		return;
	uint8 buf[2048];
	for (int i = 0; i < 64; ++i)
	{
		fd_set readSet;
		FD_ZERO(&readSet);
		FD_SET(s.socket, &readSet);
		timeval tv{ 0, 0 };
		if (select(0, &readSet, nullptr, nullptr, &tv) <= 0)
			return;
		sockaddr_storage from{};
		int fromLen = sizeof(from);
		const int n = RealRecvFrom(s.socket, buf, sizeof(buf), reinterpret_cast<sockaddr*>(&from), &fromLen);
		if (n <= 0)
			return;
		ControlContext ctx;
		ctx.route = Route::Client;
		ctx.viaEngineUdp = true;
		FromSockaddr(reinterpret_cast<sockaddr*>(&from), fromLen, ctx.udpFrom);
		TryConsumeControl(buf, static_cast<size_t>(n), ctx);
	}
}

std::string FormatSummary(const Session& s, const Candidate* chosen, double elapsedMs, const Settings& settings)
{
	std::string out;
	char line[256];
	std::snprintf(line, sizeof(line), "Route probe for %s (%.0f ms):\n", s.target.c_str(), elapsedMs);
	out += line;
	for (const auto& c : s.candidates)
	{
		std::string result;
		if (c.state == CandState::Answered)
		{
			const RttStats rtt = ComputeRttStats(c);
			const double lossPct = CandidateLoss(c) * 100.0;
			char rttBuf[128];
			std::snprintf(rttBuf, sizeof(rttBuf), "p50 %.1f / p90 %.1f ms, %d/%d (%.0f%% loss)%s%s",
						  rtt.p50, rtt.p90, c.answers, c.sent, lossPct,
						  c.relay ? " (relayed)" : "",
						  IsCandidateHealthy(c, settings) ? "" : " [lossy]");
			result = rttBuf;
		}
		else if (c.state == CandState::Failed)
			result = "failed" + (c.note.empty() ? std::string() : ": " + c.note);
		else
			result = c.state == CandState::Preparing ? "not ready" : "no answer";
		std::snprintf(line, sizeof(line), "  %s %-10s %-28s %s\n", &c == chosen ? "*" : " ", KindName(c.kind),
					  c.label.c_str(), result.c_str());
		out += line;
	}
	return out;
}
void RunSession(std::shared_ptr<Session> s, Settings settings, std::string fallbackTarget)
{
	bool plainFallback = false;
	// Master lookup / attestation is not part of the route-probe timeout.
	s->started = Clock::now();
	const auto deadline = s->started + std::chrono::milliseconds(settings.connectTimeoutMs);

	// Kick off overlay preparation.
	{
		std::lock_guard lock(s->mutex);
		for (size_t i = 0; i < s->candidates.size(); ++i)
		{
			const Kind k = s->candidates[i].kind;
			if (k == Kind::Eos || k == Kind::Iroh || k == Kind::Tailcat)
				std::thread(PrepareOverlay, s, i, settings).detach();
		}
	}

	int registerSends = 0;
	Clock::time_point lastRegister{};
	bool eosCandidate = false;
	for (;;)
	{
		std::this_thread::sleep_for(kLoopStep);
		if (!StillCurrent(s))
			break;
		const auto now = Clock::now();

		// Drain everything that might carry a PONG.
		PollEngineSocket(Route::Client);
		PollOwnSocket(*s);
		PumpBackends();
		if (eosCandidate)
			eos_bridge::PollControl(Route::Client);

		// Plugin calls can block and PONGs are handled on the engine thread
		// under s->mutex, so no FFI call is made while holding it.
		std::vector<std::pair<size_t, uint64>> statusQueries;
		{
			std::lock_guard lock(s->mutex);
			for (size_t i = 0; i < s->candidates.size(); ++i)
			{
				const auto& c = s->candidates[i];
				if ((c.kind == Kind::Iroh || c.kind == Kind::Tailcat) && c.pluginHandle && c.state != CandState::Failed)
					statusQueries.emplace_back(i, c.pluginHandle);
			}
		}
		std::vector<std::pair<size_t, PluginBackend::Status>> statuses;
		for (const auto& [index, handle] : statusQueries)
		{
			Kind kind;
			{
				std::lock_guard lock(s->mutex);
				kind = s->candidates[index].kind;
			}
			statuses.emplace_back(index, (kind == Kind::Iroh ? IrohPlugin() : TailcatPlugin()).PeerStatus(handle));
		}

		const auto probeWindow = std::chrono::milliseconds(settings.probeMs);
		const auto pingInterval = std::chrono::milliseconds(settings.probeIntervalMs);
		const auto drainWindow = std::chrono::milliseconds(std::min(200, settings.probeMs / 4));
		const auto sendWindow = probeWindow - drainWindow;

		std::vector<PendingPing> toPing;
		bool sendRegister = false;
		bool finished = false;
		{
			std::lock_guard lock(s->mutex);

			for (const auto& [index, st] : statuses)
			{
				auto& c = s->candidates[index];
				if (st.state == "connected" && c.state == CandState::Preparing)
					c.state = CandState::Probing;
				else if (st.state == "failed" || st.state == "closed")
				{
					c.state = CandState::Failed;
					c.note = st.error;
				}
				c.relay = st.path == "relay";
			}

			// Close expired windows first so Direct's final state is known before
			// deciding whether port-preserving NAT punch assistance is needed.
			bool directFailed = false;
			bool hasPunchCandidate = false;
			bool hasPunchForDirect = false;
			for (auto& c : s->candidates)
			{
				const bool windowOver =
					c.firstPing.time_since_epoch().count() != 0 && now - c.firstPing >= probeWindow;
				if (windowOver)
				{
					c.windowClosed = true;
					if (c.state == CandState::Probing)
					{
						c.state = CandState::Failed;
						c.note = "no answer";
					}
				}
				if (c.kind == Kind::Direct && c.state == CandState::Failed)
					directFailed = true;
				if (c.kind == Kind::Punch)
				{
					if (c.state != CandState::Failed)
						hasPunchCandidate = true;
					if (c.udp == s->directServer)
						hasPunchForDirect = true;
				}
			}

			// Register our client-socket mapping with the rendezvous so the
			// master can tell the server where to punch. Let Direct finish its
			// window first; if Direct failed on a port-preserving NAT where
			// serverMapped == server, add the Punch candidate now.
			const bool assistanceReady = !s->ownsSocket && now - s->started >= probeWindow;
			if (assistanceReady && directFailed && !hasPunchForDirect && s->haveTicket && s->rendezvous.Valid() &&
				s->directServer.Valid() && s->candidates.size() < kMaxCandidates)
			{
				AddCandidate(*s, Kind::Punch, s->directServer.ToString());
				s->candidates.back().udp = s->directServer;
				s->candidates.back().state = CandState::Probing;
				hasPunchCandidate = true;
			}
			if (assistanceReady && hasPunchCandidate && s->haveTicket && s->rendezvous.Valid() && registerSends < 4 &&
				now - lastRegister > std::chrono::milliseconds(200))
			{
				sendRegister = true;
				lastRegister = now;
				++registerSends;
			}

			bool allDone = true;
			for (auto& c : s->candidates)
			{
				if (c.kind == Kind::Eos)
					eosCandidate = true;
				if ((c.state == CandState::Probing || c.state == CandState::Answered) && !c.windowClosed &&
					c.sent < kMaxProbeSamples)
				{
					const bool punchWaiting = c.kind == Kind::Punch && s->haveTicket && s->rendezvous.Valid() &&
											  registerSends == 0;
					const bool inSendWindow =
						c.firstPing.time_since_epoch().count() == 0 || now - c.firstPing < sendWindow;
					if (!punchWaiting && inSendWindow && (c.sent == 0 || now - c.lastPing >= pingInterval))
					{
						if (c.firstPing.time_since_epoch().count() == 0)
							c.firstPing = now;
						c.lastPing = now;
						const int pingIndex = c.sent++;
						uint64 ts = NowMicros();
						if (pingIndex > 0 && ts <= c.sentStamps[pingIndex - 1])
							ts = c.sentStamps[pingIndex - 1] + 1;
						c.sentStamps[pingIndex] = ts;
						c.answered[pingIndex] = false;

						PendingPing p;
						p.kind = c.kind;
						p.udp = c.udp;
						p.probeId = c.probeId;
						p.muxId = c.muxId;
						p.eosAddress = c.eosAddress;
						p.timestampUs = ts;
						p.padBytes = (pingIndex % 3 == 2) ? kPaddedPingBytes : 0;
						toPing.push_back(p);
					}
				}
				const bool done = c.state == CandState::Failed || c.windowClosed;
				allDone &= done;
			}

			// Every route gets the full probe window so packet loss is measured
			// rather than stopping after a few lucky answers.
			finished = allDone || now >= deadline;
		}

		if (sendRegister)
			RealSendTo(s->socket, BuildCliRegister(s->ticket), s->rendezvous);
		for (const auto& p : toPing)
			SendPendingPing(*s, p);
		if (finished)
			break;
	}

	if (!StillCurrent(s))
	{
		std::vector<uint64> peers;
		{
			std::lock_guard lock(s->mutex);
			for (auto& c : s->candidates)
				if (c.muxId)
					peers.push_back(c.muxId);
		}
		for (uint64 id : peers)
			ClosePeer(id);
		if (s->ownsSocket)
			closesocket(s->socket);
		return;
	}

	// Pick the winner.
	std::string command;
	std::string resolvedAddr;
	std::string summary;
	size_t bestIndex = SIZE_MAX;
	std::vector<uint64> losers;
	Ipv6Bytes inviteAddress{};
	uint16 invitePort = 0;
	std::string inviteTarget;
	uint64 invitePeer = 0;
	ActiveRoute nextActiveRoute;
	{
		std::lock_guard lock(s->mutex);
		for (auto& c : s->candidates)
			c.windowClosed = true;

		const Candidate* bestHealthy = nullptr;
		double bestHealthyScore = 1e18;
		const Candidate* bestFallback = nullptr;
		double bestFallbackScore = 1e18;
		const Candidate* preferred = nullptr;
		double preferredScore = 1e18;

		for (const auto& c : s->candidates)
		{
			if (c.state != CandState::Answered)
				continue;
			const double loss = CandidateLoss(c);
			const RttStats rtt = ComputeRttStats(c);
			const double score = rtt.effRtt + loss * kLossScoreWeightMs + KindBiasMs(c.kind) +
								 (c.relay ? settings.relayPenaltyMs : 0);
			if (!settings.prefer.empty() && settings.prefer == KindName(c.kind))
			{
				if (score < preferredScore)
				{
					preferredScore = score;
					preferred = &c;
				}
			}
			if (IsCandidateHealthy(c, settings))
			{
				if (score < bestHealthyScore)
				{
					bestHealthyScore = score;
					bestHealthy = &c;
				}
			}
			if (score < bestFallbackScore)
			{
				bestFallbackScore = score;
				bestFallback = &c;
			}
		}
		const Candidate* best = preferred ? preferred : (bestHealthy ? bestHealthy : bestFallback);
		const double elapsed = std::chrono::duration<double, std::milli>(Clock::now() - s->started).count();
		summary = FormatSummary(*s, best, elapsed, settings);
		if (best)
		{
			resolvedAddr = best->ConnectAddress(s->serverPort);
			command = "connect \"" + resolvedAddr + "\"";
			summary += std::string("  -> connecting via ") + KindName(best->kind) + " (" + resolvedAddr + ")\n";
			inviteAddress = IsUdpKind(best->kind) ? MappedIpv4(best->udp.ip)
				: best->kind == Kind::Eos ? best->eosAddress
				: EncodeOverlayAddress(best->kind == Kind::Iroh ? Backend::Iroh : Backend::Tailcat, best->muxId);
			invitePort = IsUdpKind(best->kind) ? best->udp.port
				: best->kind == Kind::Eos ? best->eosPort : s->serverPort;
			inviteTarget = s->overlayOnly
				? EncodeOverlayInvite(best->kind == Kind::Iroh ? Backend::Iroh : Backend::Tailcat, best->remote, s->serverPort)
				: s->target;
			invitePeer = best->muxId;

			s->resolvedAddress = resolvedAddr;
			s->p2pRoute = true;

			nextActiveRoute.active = true;
			nextActiveRoute.generation = s->generation;
			nextActiveRoute.target = s->target;
			nextActiveRoute.joinCommand = s->joinCommand;
			nextActiveRoute.kind = best->kind;
			nextActiveRoute.label = best->label;
			nextActiveRoute.udp = best->udp;
			nextActiveRoute.muxId = best->muxId;
			nextActiveRoute.eosAddress = best->eosAddress;
			nextActiveRoute.expectedTag = s->expectedTag;
			nextActiveRoute.relay = best->relay;
		}
		else if (!fallbackTarget.empty())
		{
			resolvedAddr = fallbackTarget;
			command = "connect \"" + fallbackTarget + "\"";
			plainFallback = true;
			summary += "  -> no path answered, falling back to a plain connect\n";
			inviteAddress = MappedIpv4(s->candidates.front().udp.ip);
			invitePort = s->serverPort;
			inviteTarget = s->target;
			s->resolvedAddress = fallbackTarget;
			s->p2pRoute = false;
		}
		else
		{
			summary += "  -> no path answered\n";
			s->resolvedAddress.clear();
			s->p2pRoute = false;
		}
		for (const auto& c : s->candidates)
			if (c.muxId && &c != best)
				losers.push_back(c.muxId);
		if (best && best->muxId)
		{
			std::lock_guard globalLock(g_mutex);
			g_activeOverlayPeer = best->muxId;
		}
		if (best)
			bestIndex = static_cast<size_t>(best - s->candidates.data());
	}

	for (uint64 id : losers)
		ClosePeer(id);

	// Present our master-attested identity over the chosen route before the
	// engine connects: servers drop overlay/EOS traffic from peers that have
	// not identified, and ban on the attested address.
	if (bestIndex != SIZE_MAX && !s->identity.empty())
	{
		Id16 nonce{};
		TokenNonce(s->identity, nonce);
		const auto identify = BuildIdentify(s->identity);
		Candidate chosen;
		{
			std::lock_guard lock(s->mutex);
			chosen = s->candidates[bestIndex];
			if (chosen.kind == Kind::Eos)
			{
				std::lock_guard globalLock(g_mutex);
				g_eosIdentityStarted.insert(chosen.eosAddress);
			}
		}
		const auto until = Clock::now() + std::chrono::milliseconds(1500);
		Clock::time_point lastSend{};
		uint8 verdict = 0xFF;
		while (Clock::now() < until && StillCurrent(s))
		{
			if (Clock::now() - lastSend > std::chrono::milliseconds(200))
			{
				SendControl(*s, chosen, identify);
				lastSend = Clock::now();
			}
			std::this_thread::sleep_for(kLoopStep);
			PollEngineSocket(Route::Client);
			PollOwnSocket(*s);
			PumpBackends();
			if (chosen.kind == Kind::Eos)
				eos_bridge::PollControl(Route::Client);
			if (TakeIdentityAck(nonce, verdict))
				break;
		}
		if (verdict == static_cast<uint8>(IdentityVerdict::Accepted))
			summary += "  identity accepted by the server\n";
		else if (verdict != 0xFF)
			summary += std::string("  server rejected our identity: ") + IdentityVerdictName(static_cast<IdentityVerdict>(verdict)) + "\n";
		else
			summary += "  no identity acknowledgement (older server?)\n";
	}

	// Keep a private probe socket alive through IDENTIFY and its ACK. Closing
	// it before that exchange sends on an invalid (potentially reused) handle.
	if (s->ownsSocket)
	{
		closesocket(s->socket);
		s->socket = INVALID_SOCKET;
	}

	{
		std::lock_guard lock(g_mutex);
		g_lastSummary = summary;
	}
	Log("%s", summary.c_str());
	if (!command.empty() && StillCurrent(s))
	{
		{
			std::lock_guard lock(s->mutex);
			s->inviteAddress = inviteAddress;
			s->invitePort = invitePort;
			if (invitePeer)
				SetPeerInviteTarget(invitePeer, inviteTarget);
			s->inviteTarget = std::move(inviteTarget);
		}
		{
			std::lock_guard lock(g_mutex);
			g_pendingConnectKind = nextActiveRoute.active ? PendingConnectKind::P2pRoute : PendingConnectKind::PlainFallback;
			g_pendingConnectAddress = resolvedAddr;
			if (nextActiveRoute.active)
			{
				g_activeRoute = std::move(nextActiveRoute);
				g_hasActiveRoute.store(true, std::memory_order_release);
			}
			else
			{
				ClearActiveRouteLocked();
			}
		}
		command += "\n";
		Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, command.c_str());
		if (plainFallback)
			WatchChallengeHang([s] { return StillCurrent(s); }, fallbackTarget, "none of the probed routes answered", s->serverPort);
	}
}

// A new connection attempt replaces whatever overlay route the previous
// connection used.
void ReleaseActiveOverlay()
{
	uint64 previous = 0;
	{
		std::lock_guard lock(g_mutex);
		previous = g_activeOverlayPeer;
		g_activeOverlayPeer = 0;
	}
	if (previous)
		ClosePeer(previous);
}

std::shared_ptr<Session> NewSession(const std::string& target, uint16 port)
{
	ReleaseActiveOverlay();
	auto s = std::make_shared<Session>();
	s->generation = ++g_generation;
	s->target = target;
	s->serverPort = port;
	s->started = Clock::now();
	s->socket = GetEngineSocket(Route::Client);
	if (s->socket == INVALID_SOCKET)
	{
		// The engine has not touched its client socket yet; probe from a
		// private socket (hole punching then only helps the probe, but
		// direct/TURN/LAN results stay meaningful).
		s->socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
		s->ownsSocket = s->socket != INVALID_SOCKET;
	}
	std::lock_guard lock(g_mutex);
	ClearActiveRouteLocked();
	g_pendingConnectKind = PendingConnectKind::None;
	g_pendingConnectAddress.clear();
	g_session = s;
	return s;
}

} // namespace

uint64 NowMicros()
{
	return static_cast<uint64>(
		std::chrono::duration_cast<std::chrono::microseconds>(Clock::now().time_since_epoch()).count());
}

void ConnectBest(const std::string& targetIn)
{
	if (!Sec_GuardDisabled("connect_target") && !SecConnect_IsSafeTarget(targetIn.c_str()))
	{
		Sec_Refused("connect_target", "delta_connect target '%.64s' rejected", targetIn.c_str());
		return;
	}

	const Settings settings = GetSettings();
	std::string target = targetIn;
	auto server = Ipv4Endpoint::ParseWithDefaultPort(target, kDefaultServerPort);
	if (!settings.enable || !server)
	{
		++g_generation;
		ReleaseActiveOverlay();
		{
			std::lock_guard lock(g_mutex);
			ClearActiveRouteLocked();
			g_pendingConnectKind = PendingConnectKind::None;
			g_pendingConnectAddress.clear();
		}
		CL_AccountHold_SetServerIdentity(nullptr);
		// Hostnames, IPv6 literals and fake addresses go straight to the engine.
		Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, ("connect \"" + target + "\"\n").c_str());
		return;
	}
	if (server->port == 0)
		server->port = kDefaultServerPort;
	target = server->ToString();

	// Transports the server list advertised for this server (the master's
	// /nat/connect answer takes precedence).
	json cached;
	{
		MasterServerEntry_t entry;
		if (MasterServer_FindServer(Ipv4ToString(server->ip), server->port, entry) && !entry.m_svTransportsJson.empty())
			cached = json::parse(entry.m_svTransportsJson, nullptr, false);
	}

	Log("Finding the best route to %s...\n", target.c_str());
	auto s = NewSession(target, server->port);
	{
		std::lock_guard lock(s->mutex);
		s->joinCommand = "delta_connect \"" + target + "\"";
	}
	CL_AccountHold_SetServerIdentity(target.c_str());
	std::thread([s, target, server = *server, cached, settings] {
		const MasterInfo info = QueryMaster(settings.masterServerUrl, target);
		if (!StillCurrent(s))
		{
			if (s->ownsSocket)
				closesocket(s->socket);
			return;
		}
		if (!info.ok || !info.p2p)
		{
			if (s->ownsSocket)
				closesocket(s->socket);
			// Unlisted server, master unreachable, or a server build that
			// would not answer our pings: behave exactly like "connect".
			if (!StillCurrent(s))
				return;
			{
				std::lock_guard lock(s->mutex);
				s->inviteAddress = MappedIpv4(server.ip);
				s->invitePort = server.port;
				s->inviteTarget = target;
				s->resolvedAddress = target;
				s->p2pRoute = false;
			}
			{
				std::lock_guard lock(g_mutex);
				g_pendingConnectKind = PendingConnectKind::PlainFallback;
				g_pendingConnectAddress = target;
				ClearActiveRouteLocked();
			}
			Log("%s does not advertise p2p routes; connecting directly\n", target.c_str());
			Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, ("connect \"" + target + "\"\n").c_str());
			WatchChallengeHang([s] { return StillCurrent(s); }, target,
				info.status == kHttpNotFound ? "it is not listed on the master server, so there is no NAT assistance"
				: info.status == kHttpOk ? "its build does not advertise p2p routes"
				: "the master server could not be reached", server.port);
			return;
		}
		const json transports = info.transports.is_object() ? info.transports : cached;
		{
			std::lock_guard lock(s->mutex);
			s->haveTicket = info.haveTicket;
			s->ticket = info.ticket;
			s->rendezvous = info.rendezvous;
			s->identity = info.identity;
			s->expectedTag = ServerTagFor(target);
			BuildCandidates(*s, server, info, transports.is_object() ? transports : json::object(), settings);
		}
		RunSession(s, settings, target);
	}).detach();
}

void ConnectOverlay(Backend backend, const std::string& address, uint16 port)
{
	Settings settings = GetSettings();
	if (port == 0)
		port = kDefaultServerPort;
	PluginBackend& plugin = backend == Backend::Iroh ? IrohPlugin() : TailcatPlugin();
	if (!plugin.IsAvailable())
	{
		Log("%s plugin (%s) is not installed\n", BackendName(backend), backend == Backend::Iroh ? "r1delta_iroh.dll" : "r1delta_tailcat.dll");
		return;
	}
	settings.connectTimeoutMs = 20000; // overlay bootstrap can take a while
	auto s = NewSession(std::string(BackendName(backend)) + " " + address.substr(0, 16) + "...", port);
	const std::string joinCommand = std::string("delta_connect_") + (backend == Backend::Iroh ? "iroh" : "tailcat") +
									" \"" + address + "\" " + std::to_string(port);
	{
		std::lock_guard lock(s->mutex);
		s->joinCommand = joinCommand;
	}
	CL_AccountHold_SetServerIdentity(joinCommand.c_str());
	std::thread([s, backend, address, port, settings] {
		// Same names the server registers as identity targets.
		const std::string target = backend == Backend::Iroh ? "iroh:" + address.substr(0, address.find('|'))
															: "tailcat:" + address;
		std::vector<uint8> identity = RequestIdentity(settings.masterServerUrl, target);
		if (!StillCurrent(s))
		{
			if (s->ownsSocket)
				closesocket(s->socket);
			return;
		}
		{
			std::lock_guard lock(s->mutex);
			s->identity = std::move(identity);
			s->overlayOnly = true;
			AddCandidate(*s, backend == Backend::Iroh ? Kind::Iroh : Kind::Tailcat, address.substr(0, 16) + "...");
			s->candidates.back().remote = address;
		}
		RunSession(s, settings, "");
	}).detach();
}

std::string ClientInviteTarget(const Ipv6Bytes& address, uint16 port)
{
	if (IsOverlayAddress(address.data()))
		return PeerInviteTarget(address, port);
	auto session = CurrentSession();
	if (!session)
		return {};
	std::lock_guard lock(session->mutex);
	if (session->generation != g_generation.load() || session->invitePort != port
		|| session->inviteAddress != address)
		return {};
	return session->inviteTarget;
}

void ClientOnPong(uint64 probeId, uint64 timestampUs, const char* via, uint64 serverTag,
				  bool viaEngineUdp, const Ipv4Endpoint& udpFrom)
{
	const uint64 nowUs = NowMicros();
	if (timestampUs > nowUs)
		return;
	const double rtt = static_cast<double>(nowUs - timestampUs) / 1000.0;

	if (probeId & kMonitorProbeFlag)
	{
		const uint64 gen = probeId & ~kMonitorProbeFlag;
		std::lock_guard lock(g_mutex);
		if (!g_activeRoute.active || !g_activeRoute.monitoring || g_activeRoute.generation != gen)
			return;
		if (g_activeRoute.expectedTag != 0 && serverTag != 0 && serverTag != g_activeRoute.expectedTag)
			return;
		const bool udpKind = IsUdpKind(g_activeRoute.kind);
		if (udpKind != viaEngineUdp)
			return;
		if (udpKind ? !(udpFrom == g_activeRoute.udp) : (!via || std::strcmp(via, KindName(g_activeRoute.kind)) != 0))
			return;
		for (size_t i = 0; i < g_activeRoute.ringCount; ++i)
		{
			auto& slot = g_activeRoute.ring[i];
			if (slot.timestampUs != timestampUs)
				continue;
			if (slot.answered)
				return; // duplicate PONG
			slot.answered = true;
			slot.rttMs = rtt;
			g_activeRoute.lastPong = Clock::now();
			return;
		}
		return;
	}

	auto s = CurrentSession();
	if (!s || (probeId >> 8) != s->generation)
		return;
	// A different server that happens to live at a probed LAN / Tailscale
	// address answers with its own tag.
	if (s->expectedTag != 0 && serverTag != 0 && serverTag != s->expectedTag)
	{
		Debug("ignoring pong from a different server via %s\n", via);
		return;
	}
	const size_t index = static_cast<size_t>(probeId & 0xFF);
	std::lock_guard lock(s->mutex);
	if (index >= s->candidates.size())
		return;
	auto& c = s->candidates[index];
	if (c.state == CandState::Failed || c.windowClosed)
		return;
	// Only credit a PONG that arrived over its candidate's own transport: the
	// same probe id could otherwise be satisfied by a packet that rode in on a
	// different queue (mux overlay, EOS, or the raw engine socket).
	const bool udpKind = IsUdpKind(c.kind);
	if (udpKind != viaEngineUdp)
		return;
	if (udpKind ? !(udpFrom == c.udp) : (!via || std::strcmp(via, KindName(c.kind)) != 0))
		return;
	// Match against recorded probe timestamps so duplicate, forged, or
	// unsolicited PONGs cannot inflate answers.
	int slotIndex = -1;
	for (int i = 0; i < c.sent; ++i)
	{
		if (c.sentStamps[i] == timestampUs)
		{
			slotIndex = i;
			break;
		}
	}
	if (slotIndex < 0 || c.answered[slotIndex] || c.answers >= kMaxProbeSamples)
		return;
	c.answered[slotIndex] = true;
	c.state = CandState::Answered;
	c.samples[c.answers++] = rtt;
	Debug("pong from %s via %s: %.1f ms\n", KindName(c.kind), via, rtt);
}

void ClientOnRegisterAck(const RegisterAck& ack, const Ipv4Endpoint& from)
{
	auto s = CurrentSession();
	if (!s)
		return;
	std::lock_guard lock(s->mutex);
	if (from != s->rendezvous || s->candidates.size() >= kMaxCandidates || s->ownsSocket)
		return;
	Debug("rendezvous sees this client at %s\n", ack.observed.ToString().c_str());
	// The master may learn the server mapping later than our HTTP query.
	if (ack.server && ack.server->Valid())
	{
		for (const auto& c : s->candidates)
			if ((c.kind == Kind::Direct || c.kind == Kind::Punch) && c.udp == *ack.server)
				return;
		AddCandidate(*s, Kind::Punch, ack.server->ToString());
		s->candidates.back().udp = *ack.server;
		s->candidates.back().state = CandState::Probing;
	}
}

void ClientOnPunch(const Id16& ticket, const Ipv4Endpoint& from)
{
	auto s = CurrentSession();
	if (!s)
		return;
	std::lock_guard lock(s->mutex);
	if (!s->haveTicket || ticket != s->ticket || s->candidates.size() >= kMaxCandidates || s->ownsSocket)
		return;
	if (!s->serverPunched)
		Debug("server punched through from %s\n", from.ToString().c_str());
	s->serverPunched = true;
	// A punch from an address we do not know yet means the server's NAT
	// mapped it differently for us; probe it too.
	for (const auto& c : s->candidates)
		if (IsUdpKind(c.kind) && c.udp == from)
			return;
	AddCandidate(*s, Kind::Punch, from.ToString());
	s->candidates.back().udp = from;
	s->candidates.back().state = CandState::Probing;
}

void ClientOnIdentifyAck(const Id16& nonce, uint8 verdict)
{
	std::lock_guard lock(g_mutex);
	if (g_identityAcks.size() > 256)
		g_identityAcks.clear();
	g_identityAcks[nonce] = verdict;
}

void EnsureEosIdentity(const Ipv6Bytes& address)
{
	{
		std::lock_guard lock(g_mutex);
		if (!g_eosIdentityStarted.insert(address).second)
			return;
	}
	std::thread([address] {
		// 3ffe:<14 bytes> encodes ProductUserId 0002<14 bytes> (fake_ip_layer.cpp).
		static const char kHex[] = "0123456789abcdef";
		std::string puid = "0002";
		for (size_t i = 2; i < address.size(); ++i)
		{
			puid += kHex[address[i] >> 4];
			puid += kHex[address[i] & 0xF];
		}
		const std::vector<uint8> token = RequestIdentity(GetSettings().masterServerUrl, "eos:" + puid);
		Id16 nonce{};
		if (!TokenNonce(token, nonce))
			return;
		const auto identify = BuildIdentify(token);
		uint8 verdict = 0xFF;
		for (int i = 0; i < 20 && verdict == 0xFF; ++i)
		{
			eos_bridge::SendTo(address, identify.data(), identify.size(), Route::Client);
			for (int j = 0; j < 25 && !TakeIdentityAck(nonce, verdict); ++j)
				std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}
		if (verdict != 0xFF && verdict != static_cast<uint8>(IdentityVerdict::Accepted))
			Log("EOS server rejected our identity: %s\n", IdentityVerdictName(static_cast<IdentityVerdict>(verdict)));
	}).detach();
}

bool ClientRetryCommand(const char* pszRetryAddress, std::string& outCommand)
{
	if (!pszRetryAddress || !*pszRetryAddress)
		return false;
	auto s = CurrentSession();
	if (!s)
		return false;
	std::lock_guard lock(s->mutex);
	if (!s->p2pRoute || s->joinCommand.empty() || s->resolvedAddress.empty())
		return false;
	if (!SameConnectAddress(pszRetryAddress, s->resolvedAddress))
		return false;
	outCommand = s->joinCommand;
	return true;
}

void PrepareRetry(const char* pszRetryAddress)
{
	Ipv6Bytes addr{};
	if (!ParseIpv6ConnectAddress(pszRetryAddress, addr) || !IsEosFakeAddress(addr.data()))
		return;
	std::lock_guard lock(g_mutex);
	if (g_eosIdentityStarted.erase(addr) > 0)
		Debug("retry: cleared cached EOS identity state for %s\n", pszRetryAddress);
}

void OnEngineConnect(const char* pszTarget)
{
	if (!pszTarget || !*pszTarget)
		return;

	std::shared_ptr<Session> sessionToClear;
	bool isP2pConnect = false;
	bool isPlainFallback = false;
	{
		std::lock_guard lock(g_mutex);
		if (g_pendingConnectKind == PendingConnectKind::P2pRoute &&
			SameConnectAddress(pszTarget, g_pendingConnectAddress))
		{
			g_pendingConnectKind = PendingConnectKind::None;
			g_pendingConnectAddress.clear();
			isP2pConnect = true;
		}
		else if (g_pendingConnectKind == PendingConnectKind::PlainFallback &&
				 SameConnectAddress(pszTarget, g_pendingConnectAddress))
		{
			g_pendingConnectKind = PendingConnectKind::None;
			g_pendingConnectAddress.clear();
			ClearActiveRouteLocked();
			isPlainFallback = true;
		}
		else
		{
			g_pendingConnectKind = PendingConnectKind::None;
			g_pendingConnectAddress.clear();
			ClearActiveRouteLocked();
			sessionToClear = g_session;
		}
	}

	if (isP2pConnect)
		return;

	if (!isPlainFallback && sessionToClear)
	{
		std::lock_guard lock(sessionToClear->mutex);
		sessionToClear->p2pRoute = false;
		sessionToClear->resolvedAddress.clear();
	}
	CL_AccountHold_SetServerIdentity(nullptr);
}

void ClientMonitorFrame(double flRealTime)
{
	if (!g_hasActiveRoute.load(std::memory_order_acquire) || IsDedicated() || !g_pClientState)
		return;
	if (flRealTime - g_lastMonitorFrameTime < kMonitorFrameStepSec)
		return;
	g_lastMonitorFrameTime = flRealTime;

	const SIGNONSTATE signon = g_pClientState->GetSignonState();
	const Settings settings = GetSettings();
	const auto now = Clock::now();

	bool shouldSendPing = false;
	PendingPing pingToSend;
	std::string failoverCommand;
	std::string failoverReason;

	{
		std::lock_guard lock(g_mutex);
		if (!g_activeRoute.active)
		{
			g_hasActiveRoute.store(false, std::memory_order_release);
			return;
		}
		if (g_activeRoute.generation != g_generation.load())
		{
			ClearActiveRouteLocked();
			return;
		}
		if (signon < SIGNONSTATE::SIGNONSTATE_CONNECTED)
		{
			if (g_activeRoute.monitoring)
			{
				g_activeRoute.monitoring = false;
				g_activeRoute.ringHead = 0;
				g_activeRoute.ringCount = 0;
				g_activeRoute.pingsSentSinceStart = 0;
				g_activeRoute.highLossSince = Clock::time_point{};
				g_activeRoute.lastLoss = 0.0;
				g_activeRoute.lastRttP50 = -1.0;
				g_activeRoute.lastWindowAnswered = 0;
				g_activeRoute.lastWindowTotal = 0;
			}
			return;
		}

		if (!g_activeRoute.monitoring)
		{
			g_activeRoute.monitoring = true;
			g_activeRoute.lastPing = Clock::time_point{};
			g_activeRoute.lastPong = now;
			g_activeRoute.highLossSince = Clock::time_point{};
			g_activeRoute.pingsSentSinceStart = 0;
			g_activeRoute.ringHead = 0;
			g_activeRoute.ringCount = 0;
		}

		// Compute rolling window loss and p50 RTT over matured pings.
		int windowTotal = 0;
		int windowAnswered = 0;
		double rtts[ActiveRoute::kRingSize];
		int rttCount = 0;
		for (size_t i = 0; i < g_activeRoute.ringCount; ++i)
		{
			const auto& slot = g_activeRoute.ring[i];
			if (slot.timestampUs == 0)
				continue;
			const auto age = now - slot.sentAt;
			if (age > kMonitorWindow)
				continue;
			if (!slot.answered && age < kMonitorPingMaturity)
				continue;
			++windowTotal;
			if (slot.answered)
			{
				++windowAnswered;
				if (slot.rttMs >= 0.0 && rttCount < static_cast<int>(ActiveRoute::kRingSize))
					rtts[rttCount++] = slot.rttMs;
			}
		}

		const double windowLoss = windowTotal > 0
			? static_cast<double>(windowTotal - windowAnswered) / static_cast<double>(windowTotal)
			: 0.0;
		double p50Rtt = -1.0;
		if (rttCount > 0)
		{
			std::sort(rtts, rtts + rttCount);
			p50Rtt = Percentile(rtts, rttCount, 0.50);
		}
		g_activeRoute.lastLoss = windowLoss;
		g_activeRoute.lastRttP50 = p50Rtt;
		g_activeRoute.lastWindowAnswered = windowAnswered;
		g_activeRoute.lastWindowTotal = windowTotal;

		if (windowTotal >= kMonitorMinPingsForLoss && windowLoss > static_cast<double>(settings.failoverLoss))
		{
			if (g_activeRoute.highLossSince.time_since_epoch().count() == 0)
				g_activeRoute.highLossSince = now;
		}
		else
		{
			g_activeRoute.highLossSince = Clock::time_point{};
		}

		const bool sustainedLoss = g_activeRoute.highLossSince.time_since_epoch().count() != 0 &&
								   (now - g_activeRoute.highLossSince) >= kMonitorSustainedLossDuration;
		const bool noPongs = g_activeRoute.pingsSentSinceStart >= kMonitorMinPingsForNoPong &&
							 (now - g_activeRoute.lastPong) >= kMonitorNoPongDuration;
		const bool cooldownElapsed = (g_lastFailoverRealTime < 0.0) ||
									 (flRealTime - g_lastFailoverRealTime >= kMonitorFailoverCooldownSec);

		if ((sustainedLoss || noPongs) && cooldownElapsed && !g_activeRoute.joinCommand.empty())
		{
			char buf[256];
			if (noPongs)
			{
				const double silentSec = std::chrono::duration<double>(now - g_activeRoute.lastPong).count();
				std::snprintf(buf, sizeof(buf),
							  "Active P2P route (%s %s) received no keepalive PONGs for %.1fs; re-probing via %s",
							  KindName(g_activeRoute.kind), g_activeRoute.label.c_str(), silentSec,
							  g_activeRoute.joinCommand.c_str());
			}
			else
			{
				std::snprintf(buf, sizeof(buf),
							  "Active P2P route (%s %s) sustained %.0f%% packet loss (%d/%d, threshold %.0f%%); re-probing via %s",
							  KindName(g_activeRoute.kind), g_activeRoute.label.c_str(), windowLoss * 100.0,
							  windowAnswered, windowTotal, static_cast<double>(settings.failoverLoss) * 100.0,
							  g_activeRoute.joinCommand.c_str());
			}
			failoverReason = buf;
			failoverCommand = g_activeRoute.joinCommand;
			g_lastFailoverRealTime = flRealTime;
			ClearActiveRouteLocked();
		}
		else if (g_activeRoute.lastPing.time_since_epoch().count() == 0 ||
				 (now - g_activeRoute.lastPing) >= kMonitorPingInterval)
		{
			uint64 ts = NowMicros();
			if (g_activeRoute.lastSentStamp != 0 && ts <= g_activeRoute.lastSentStamp)
				ts = g_activeRoute.lastSentStamp + 1;
			g_activeRoute.lastSentStamp = ts;

			auto& slot = g_activeRoute.ring[g_activeRoute.ringHead];
			slot.timestampUs = ts;
			slot.sentAt = now;
			slot.rttMs = -1.0;
			slot.answered = false;
			g_activeRoute.ringHead = (g_activeRoute.ringHead + 1) % ActiveRoute::kRingSize;
			if (g_activeRoute.ringCount < ActiveRoute::kRingSize)
				++g_activeRoute.ringCount;
			g_activeRoute.lastPing = now;
			++g_activeRoute.pingsSentSinceStart;

			pingToSend.kind = g_activeRoute.kind;
			pingToSend.udp = g_activeRoute.udp;
			pingToSend.probeId = kMonitorProbeFlag | g_activeRoute.generation;
			pingToSend.muxId = g_activeRoute.muxId;
			pingToSend.eosAddress = g_activeRoute.eosAddress;
			pingToSend.timestampUs = ts;
			pingToSend.padBytes = 0;
			shouldSendPing = true;
		}
	}

	if (!failoverCommand.empty())
	{
		Warning(eDLL_T::ENGINE, "[P2P] %s\n", failoverReason.c_str());
		failoverCommand += '\n';
		Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, failoverCommand.c_str());
		return;
	}

	if (shouldSendPing)
	{
		const auto pkt = BuildPing(pingToSend.probeId, pingToSend.timestampUs, 0);
		switch (pingToSend.kind)
		{
		case Kind::Eos:
			eos_bridge::SendTo(pingToSend.eosAddress, pkt.data(), pkt.size(), Route::Client);
			break;
		case Kind::Iroh:
		case Kind::Tailcat:
			SendToPeer(pingToSend.muxId, pkt.data(), pkt.size());
			break;
		default:
		{
			const SOCKET sock = GetEngineSocket(Route::Client);
			if (sock != INVALID_SOCKET)
				RealSendTo(sock, pkt, pingToSend.udp);
			break;
		}
		}
	}
}

std::string ClientDescribe()
{
	std::lock_guard lock(g_mutex);
	std::string out = g_lastSummary.empty() ? "  no connection attempt yet\n" : g_lastSummary;
	if (g_activeRoute.active && g_activeRoute.monitoring)
	{
		char buf[192];
		if (g_activeRoute.lastWindowTotal > 0)
		{
			if (g_activeRoute.lastRttP50 >= 0.0)
			{
				std::snprintf(buf, sizeof(buf), "Active route: %s %s%s - p50 %.1f ms, %d/%d (%.0f%% loss)\n",
							  KindName(g_activeRoute.kind), g_activeRoute.label.c_str(),
							  g_activeRoute.relay ? " (relayed)" : "",
							  g_activeRoute.lastRttP50, g_activeRoute.lastWindowAnswered,
							  g_activeRoute.lastWindowTotal, g_activeRoute.lastLoss * 100.0);
			}
			else
			{
				std::snprintf(buf, sizeof(buf), "Active route: %s %s%s - no pongs, 0/%d (100%% loss)\n",
							  KindName(g_activeRoute.kind), g_activeRoute.label.c_str(),
							  g_activeRoute.relay ? " (relayed)" : "", g_activeRoute.lastWindowTotal);
			}
		}
		else
		{
			std::snprintf(buf, sizeof(buf), "Active route: %s %s%s - monitoring\n",
						  KindName(g_activeRoute.kind), g_activeRoute.label.c_str(),
						  g_activeRoute.relay ? " (relayed)" : "");
		}
		out += buf;
	}
	return out;
}

} // namespace p2p
