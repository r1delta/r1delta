// Exercise pre-connect wire compatibility and ranking under asymmetric loss.
#include "tier0/platform.h"
#include "core/stdafx.h"
#include "networksystem/p2p/p2p_protocol.h"
#include "networksystem/p2p/p2p_route_probe.h"
#include "networksystem/p2p/p2p_settings.h"

#include <cstdio>

namespace
{
using namespace p2p;

void CheckProbe(bool ok, int& failures, const char* description)
{
	if (!ok)
	{
		std::printf("FAIL: %s\n", description);
		++failures;
	}
}

void TestProbeReply(int& failures)
{
	const auto request = BuildPing(17, 921, kRouteProbePadding);
	ParsedControl packet;
	PingPong fields;
	CheckProbe(request.size() == 1100 && ParseControl(request.data(), request.size(), packet) && ParsePingPong(packet, fields),
		failures, "probe fits the overlay datagram budget");
	const auto reply = BuildPong(fields.probeId, fields.timestampUs, 0, 87, packet.payloadSize);
	CheckProbe(reply.size() == request.size() && ParseControl(reply.data(), reply.size(), packet) &&
		ParsePingPong(packet, fields) && fields.probeId == 17 && fields.timestampUs == 921 && fields.serverTag == 87,
		failures, "full-size downstream probe preserves the timestamp and server tag");
	CheckProbe(BuildPong(1, 2, 0, 3, 65535).size() == request.size(), failures, "oversized input cannot increase reply size");
	const auto keepalive = BuildPing(1, 2);
	const auto small = BuildPong(1, 2, 0, 3, keepalive.size() - kNatHeaderSize);
	CheckProbe(small.size() == 35 && ParseControl(small.data(), small.size(), packet) && ParsePingPong(packet, fields) &&
		fields.serverTag == 3, failures, "small old-server replies and keepalives remain usable");
}

void TestProbeRanking(int& failures)
{
	const Settings settings;
	RouteProbe udp, relay, congested, jitter, delayed;
	for (int i = 0; i < 24; ++i)
	{
		const uint64 stamp = (i + 1) * 50000;
		for (auto* probe : { &udp, &relay, &congested, &jitter, &delayed })
			probe->RecordBurst(stamp);
		for (int j = 0; j < RouteProbe::kBurst; ++j)
		{
			if (i > 2 && !(i == 16 && j == 0))
				udp.Answer(stamp + j, 75, kRouteProbeBytes);
			if (i >= 10)
				delayed.Answer(stamp + j, 75, kRouteProbeBytes);
			relay.Answer(stamp + j, 126, kRouteProbeBytes);
			jitter.Answer(stamp + j, i % 4 == 0 ? 500 : 70, kRouteProbeBytes);
		}
		congested.Answer(stamp, 20, kRouteProbeBytes);
	}
	CheckProbe(!udp.Answer(1200000, 0, kRouteProbeBytes) && !udp.Answer(77, 0, kRouteProbeBytes), failures,
		"duplicate and unsolicited replies cannot hide real loss");
	const auto punched = udp.Measure(true);
	CheckProbe(punched.setup == 6 && punched.sent == 42 && punched.answers == 41 && udp.Measure(false).sent == 48,
		failures, "only the initial NAT punch misses are excluded, not subsequent losses or direct misses");
	CheckProbe(delayed.Measure(true).setup == 10 && delayed.Measure(true).sent == 38, failures,
		"a long blackout cannot all count as NAT setup");
	const auto clean = relay.Measure(false);
	const auto rank = [&](const RouteMeasurement& data, bool relayed, bool failed = false, bool forced = false) {
		return data.Rank(settings.maxLoss, relayed ? settings.relayPenaltyMs : 0, forced, failed);
	};
	CheckProbe(rank(punched, false) < rank(clean, true), failures, "low latency punched path wins after setup");
	CheckProbe(rank(clean, true) < rank(congested.Measure(false), false), failures, "burst loss beats misleading low ping");
	CheckProbe(rank(clean, true) < rank(jitter.Measure(false), false), failures, "tail latency counts under load");
	CheckProbe(rank(clean, true) < rank(punched, false, true) && rank(punched, false, true) < rank(congested.Measure(false), false),
		failures, "a healthy alternative displaces the failed route but a lossy one does not");
	CheckProbe(rank(clean, true, true, true) < rank(punched, false), failures, "explicit route preference still wins");
}
} // namespace

void TestRouteProbe(int& failures)
{
	TestProbeReply(failures);
	TestProbeRanking(failures);
}
