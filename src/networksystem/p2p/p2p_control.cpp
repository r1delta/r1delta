//=============================================================================//
//
// Purpose: Dispatch of R1NX control packets from every transport.
//
//=============================================================================//
#include "core/stdafx.h"
#include "networksystem/p2p/p2p_connect.h"
#include "networksystem/p2p/p2p_identity.h"
#include "networksystem/p2p/p2p_log.h"
#include "networksystem/p2p/p2p_mux.h"
#include "networksystem/p2p/p2p_server.h"

#include <chrono>
#include <ctime>

namespace p2p
{
namespace
{

// Pings arrive on the public game port and may carry spoofed sources, so
// answers are rate limited per source IP (and globally).
constexpr double kPerIpRate = 120, kPerIpBurst = 240, kGlobalRate = 4000, kGlobalBurst = 8000;
constexpr size_t kMaxRateBuckets = 8192;

bool AllowPong(uint32 ip)
{
	struct Bucket
	{
		double tokens = 0;
		std::chrono::steady_clock::time_point last{};
	};
	static std::mutex mutex;
	static std::unordered_map<uint32, Bucket> buckets;
	static Bucket global;
	const auto now = std::chrono::steady_clock::now();
	auto take = [&](Bucket& b, double rate, double burst) {
		if (b.last.time_since_epoch().count() == 0)
			b.tokens = burst;
		else
			b.tokens = std::min(burst, b.tokens + std::chrono::duration<double>(now - b.last).count() * rate);
		b.last = now;
		if (b.tokens < 1)
			return false;
		b.tokens -= 1;
		return true;
	};
	std::lock_guard lock(mutex);
	if (buckets.size() > kMaxRateBuckets)
		buckets.clear();
	return take(buckets[ip], kPerIpRate, kPerIpBurst) && take(global, kGlobalRate, kGlobalBurst);
}

std::string Ipv4ToStringCompat(uint32 ip)
{
	const std::string s = Ipv4Endpoint{ ip, 0 }.ToString();
	return s.substr(0, s.rfind(':'));
}

} // namespace

void HandleControl(const ParsedControl& pkt, const ControlContext& ctx)
{
	switch (pkt.type)
	{
	case PacketType::Ping:
	{
		// Only game servers answer; the reply goes back over the transport
		// the ping arrived on, which is what the client is measuring.
		PingPong pp;
		if (ctx.route == Route::Server && ctx.reply && ParsePingPong(pkt, pp) &&
			(!ctx.viaEngineUdp || AllowPong(ctx.udpFrom.ip)))
			ctx.reply(BuildPong(pp.probeId, pp.timestampUs, 0, ServerPongTag(), pkt.payloadSize));
		break;
	}
	case PacketType::Pong:
	{
		PingPong pp;
		if (ctx.route == Route::Client && ParsePingPong(pkt, pp))
			ClientOnPong(pp.probeId, pp.timestampUs, ctx.via, pp.serverTag, ctx.viaEngineUdp, ctx.udpFrom,
						 kNatHeaderSize + pkt.payloadSize);
		break;
	}
	case PacketType::RegisterAck:
	{
		RegisterAck ack;
		if (!ctx.viaEngineUdp || !ParseRegisterAck(pkt, ack))
			break;
		if (ctx.route == Route::Server)
			ServerOnRegisterAck(ack, ctx.udpFrom);
		else
			ClientOnRegisterAck(ack, ctx.udpFrom);
		break;
	}
	case PacketType::PunchRequest:
	{
		PunchRequest req;
		if (ctx.route == Route::Server && ctx.viaEngineUdp && ParsePunchRequest(pkt, req))
			ServerOnPunchRequest(req, ctx.udpFrom);
		break;
	}
	case PacketType::Identify:
	{
		if (ctx.route != Route::Server || !ctx.haveSource || !ctx.reply)
			break;
		const int64 now = static_cast<int64>(std::time(nullptr));
		uint32 ip = 0;
		const IdentityVerdict verdict = Identities().Present(pkt.payload, pkt.payloadSize, ctx.source, now, &ip);
		IdentityToken token;
		Id16 nonce{};
		if (ParseIdentityToken(pkt.payload, pkt.payloadSize, token))
			nonce = token.nonce;
		ctx.reply(BuildIdentifyAck(nonce, verdict));
		if (verdict == IdentityVerdict::Accepted)
			Debug("peer via %s identified as %s\n", ctx.via, Ipv4ToStringCompat(ip).c_str());
		else
			Log("rejected identity from a peer via %s: %s\n", ctx.via, IdentityVerdictName(verdict));
		break;
	}
	case PacketType::IdentifyAck:
	{
		Id16 nonce;
		IdentityVerdict verdict;
		if (ctx.route == Route::Client && ParseIdentifyAck(pkt, nonce, verdict))
			ClientOnIdentifyAck(nonce, static_cast<uint8>(verdict));
		break;
	}
	case PacketType::Punch:
	{
		Id16 ticket;
		if (ctx.route == Route::Client && ctx.viaEngineUdp && ParseTicket(pkt, ticket))
			ClientOnPunch(ticket, ctx.udpFrom);
		break;
	}
	default:
		break;
	}
}

} // namespace p2p
