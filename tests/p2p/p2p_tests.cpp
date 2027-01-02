//=============================================================================//
//
// Purpose: Engine-free tests of P2P route monitoring and codecs: R1NX
//          packets, overlay framing, STUN/TURN (RFC 5769 vectors), UPnP /
//          NAT-PMP, identity tokens and Discord invites.
//
//=============================================================================//
#include "tier0/platform.h"
#include "core/stdafx.h"
#include "networksystem/p2p/p2p_protocol.h"
#include "networksystem/p2p/p2p_route_monitor.h"
#include "networksystem/p2p/stun.h"
#include "networksystem/p2p/upnp_codec.h"
#include "networksystem/p2p/p2p_identity.h"
#include "networksystem/p2p/p2p_invite.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#pragma warning(push, 0)
#include "thirdparty/httplib/httplib.h"
#pragma warning(pop)

void TestRouteProbe(int& failures);

namespace
{
int g_failures = 0;

void Check(bool condition, const char* what)
{
	if (!condition)
	{
		std::printf("FAIL: %s\n", what);
		++g_failures;
	}
}

void TestRouteMonitor()
{
	using namespace std::chrono_literals;
	using Monitor = p2p::RouteMonitor;
	using Phase = Monitor::Phase;
	using Action = Monitor::Action;
	using Time = std::chrono::steady_clock::time_point;
	const Time start{ 100s };
	const auto tick = 500ms;

	Monitor healthy;
	Monitor filtered;
	Monitor lossy;
	Monitor idle;
	for (int i = 0; i < 80; ++i)
	{
		const auto now = start + i * tick;
		Check(healthy.Update(now, Phase::Gameplay, 1, i, 0, 0.15f, {}) == Action::Probe,
			"healthy but slower route stays connected");
		healthy.OnPong(healthy.ProbeStamp(), now + 420ms);
		Check(filtered.Update(now, Phase::Gameplay, 1, i, 0, 0, {}) == Action::Probe,
			"missing control replies alone cannot displace flowing gameplay");
		Check(lossy.Update(now, Phase::Gameplay, 1, i, 0.30f, 0, {}) == Action::Probe,
			"archived low threshold cannot promote modest probe loss");
		if (i % 4)
			lossy.OnPong(lossy.ProbeStamp(), now + 20ms);
		Check(idle.Update(now, Phase::Idle, 1, 1, 1, 0, {}) == Action::Wait,
			"idle menu and pause do not trigger probes or retries");
	}

	Monitor stalled;
	for (int i = 0; i < 16; ++i)
		Check(stalled.Update(start + i * tick, Phase::Gameplay, 1, 7, 0, 1, {}) == Action::Probe,
			"transient blackout does not cause a reconnect");
	Check(stalled.Update(start + 8s, Phase::Gameplay, 1, 7, 0, 1, {}) == Action::Silence,
		"eight seconds with neither game nor control traffic can fail over");

	Monitor severe;
	Monitor recovered;
	Monitor stricter;
	for (int i = 0; i <= 23; ++i)
	{
		const auto now = start + i * tick;
		Check(severe.Update(now, Phase::Gameplay, 1, i, 0.4f, 0.15f, {}) ==
			(i == 23 ? Action::Loss : Action::Probe), "require a mature window then eight seconds of severe loss");
		Check(recovered.Update(now, Phase::Gameplay, 1, i, i == 20 ? 0.0f : 0.4f, 0.15f, {}) == Action::Probe,
			"recovered game traffic resets sustained loss even with a bad keepalive window");
		Check(stricter.Update(now, Phase::Gameplay, 1, i, 0.4f, 0.95f, {}) == Action::Probe,
			"configured stricter loss threshold still applies");
		if (i % 3 == 0)
		{
			severe.OnPong(severe.ProbeStamp(), now + 60ms);
			recovered.OnPong(recovered.ProbeStamp(), now + 60ms);
			stricter.OnPong(stricter.ProbeStamp(), now + 60ms);
		}
	}

	Monitor gameOnly;
	Monitor belowFloor;
	Monitor strictGame;
	Monitor dip;
	for (int i = 0; i <= 23; ++i)
	{
		const auto now = start + i * tick;
		Check(gameOnly.Update(now, Phase::Gameplay, 1, i, 0.5f, 0.15f, {}) ==
			(i == 23 ? Action::Loss : Action::Probe), "sustained 50% game loss fails over despite perfect PONGs");
		gameOnly.OnPong(gameOnly.ProbeStamp(), now + 20ms);
		Check(belowFloor.Update(now, Phase::Gameplay, 1, i, i == 23 ? 1.0f : 0.49f, 0, {}) == Action::Probe,
			"one spike after sub-threshold game loss does not trigger failover");
		belowFloor.OnPong(belowFloor.ProbeStamp(), now + 20ms);
		Check(strictGame.Update(now, Phase::Gameplay, 1, i, 0.6f, 0.75f, {}) == Action::Probe,
			"stricter configured threshold applies to game loss alone");
		strictGame.OnPong(strictGame.ProbeStamp(), now + 20ms);
		Check(dip.Update(now, Phase::Gameplay, 1, i, 0.6f, 0.15f, {}) == Action::Probe,
			"even a partial recovery interrupts the game-only streak");
		dip.OnPong(dip.ProbeStamp(), now + 20ms);
		if (i == 20)
			Check(dip.Update(now + 100ms, Phase::Gameplay, 1, i, 0.4f, 0.15f, {}) == Action::Wait,
				"game-only loss is sampled between probes");
	}

	Monitor signingOn;
	Monitor flowing;
	for (int i = 0; i <= 64; ++i)
	{
		const auto now = start + i * tick;
		Check(signingOn.Update(now, Phase::Signon, 1, i < 40 ? 7 : 8, 1, 0, {}, i <= 20 ? 2 : 3) ==
			(i == 64 ? Action::Stall : Action::Probe),
			"signon stalls after twelve seconds without stage or sequence progress despite PONGs");
		signingOn.OnPong(signingOn.ProbeStamp(), now + 20ms);
		if (i == 20)
			Check(signingOn.Update(now + 100ms, Phase::Signon, 1, 7, 1, 0, {}, 3) == Action::Wait,
				"signon advancement between probes does not send another probe");
		Check(flowing.Update(now, Phase::Signon, 1, i, 1, 0, {}, 2) == Action::Probe,
			"progressing signon ignores game loss and filtered keepalives");
	}

	Monitor loading;
	for (int i = 0; i < 48; ++i)
	{
		const auto now = start + i * tick + (i < 24 ? 0s : 5s);
		Check(loading.Update(now, Phase::Signon, 1, 7, 1, 0, {}, 2) == Action::Probe,
			"loading gap restarts signon timeout and missing PONGs cannot shorten it");
	}
	Check(loading.Update(start + 29s, Phase::Gameplay, 1, 7, 1, 0, {}) == Action::Probe,
		"signon inactivity cannot carry into gameplay");

	Monitor transition;
	for (int i = 0; i < 7; ++i)
		Check(transition.Update(start + i * tick, Phase::Lobby, 1, 0, 0, 0.15f, {}) == Action::Probe,
			"remote lobby waits for enough observations");
	for (int i = 7; i < 23; ++i)
		Check(transition.Update(start + i * tick, Phase::Gameplay, 1, 0, 0, 0.15f, {}) == Action::Probe,
			"lobby silence cannot carry into gameplay");
	Check(transition.Update(start + 30s, Phase::Gameplay, 1, 0, 0, 0.15f, {}) == Action::Probe,
		"missing measurements during a frame gap restart observation");
	Check(transition.Measure(start + 30s).total == 0, "expired samples and in-flight probe do not count as loss");
	Check(transition.Update(start + 31s, Phase::Idle, 1, 0, 0, 0.15f, {}) == Action::Wait &&
		!transition.Active(), "leaving the server stops monitoring");

	Monitor burst;
	for (int i = 0; i < 25; ++i)
	{
		const auto now = start + i * tick;
		Check(burst.Update(now, Phase::Gameplay, 1, i, 0.5f, 0.15f, {}) == Action::Probe,
			"brief recovery between probes breaks a severe loss streak");
		if (i == 18)
			Check(burst.Update(now + 100ms, Phase::Gameplay, 1, i, 0, 0.15f, {}) == Action::Wait,
				"recovery must not schedule extra probes");
	}
	const auto stamp = burst.ProbeStamp();
	burst.OnPong(stamp, start + 12100ms);
	burst.OnPong(stamp, start + 12200ms);
	const auto sample = burst.Measure(start + 13s);
	Check(sample.answered == 1 && sample.medianMs == 100.0, "duplicate replies do not hide lost probes");

	Monitor lobby;
	for (int i = 0; i <= 7; ++i)
		Check(lobby.Update(start + i * tick, Phase::Lobby, 1, 0, 0, 0.15f, {}) ==
			(i == 7 ? Action::Silence : Action::Probe), "remote lobby can fail over before gameplay");

	Monitor replacement;
	Monitor joining;
	const auto cooldown = start + Monitor::kCooldown;
	for (auto now = start; now < cooldown; now += tick)
	{
		Check(replacement.Update(now, Phase::Gameplay, 1, 0, 1, 0, cooldown) == Action::Probe,
			"replacement route cannot start a reconnect loop during cooldown");
		Check(joining.Update(now, Phase::Signon, 1, 0, 1, 0, cooldown, 2) == Action::Probe,
			"signon stall respects replacement cooldown");
	}
	Check(joining.Update(cooldown, Phase::Signon, 1, 0, 1, 0, cooldown, 2) == Action::Stall,
		"ongoing signon stall can fail over when cooldown expires");
	Check(replacement.Update(cooldown, Phase::Gameplay, 2, 0, 1, 0, cooldown) == Action::Probe,
		"new map on the same server requires fresh evidence");
}

std::string Hex(const uint8* data, size_t size)
{
	static const char k[] = "0123456789abcdef";
	std::string s;
	for (size_t i = 0; i < size; ++i)
	{
		s += k[data[i] >> 4];
		s += k[data[i] & 0xF];
	}
	return s;
}

std::vector<uint8> Bytes(std::initializer_list<unsigned> list)
{
	std::vector<uint8> v;
	for (unsigned b : list)
		v.push_back(static_cast<uint8>(b));
	return v;
}

void TestHashes()
{
	using namespace p2p::stun;
	const auto md5Empty = Md5(nullptr, 0);
	Check(Hex(md5Empty.data(), 16) == "d41d8cd98f00b204e9800998ecf8427e", "md5 empty");
	const std::string fox = "The quick brown fox jumps over the lazy dog";
	const auto md5Fox = Md5(reinterpret_cast<const uint8*>(fox.data()), fox.size());
	Check(Hex(md5Fox.data(), 16) == "9e107d9d372bb6826bd81d3542a419d6", "md5 fox");

	const auto sha = Sha1(reinterpret_cast<const uint8*>("abc"), 3);
	Check(Hex(sha.data(), 20) == "a9993e364706816aba3e25717850c26c9cd0d89d", "sha1 abc");
	const std::string longMsg = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
	const auto sha2 = Sha1(reinterpret_cast<const uint8*>(longMsg.data()), longMsg.size());
	Check(Hex(sha2.data(), 20) == "84983e441c3bd26ebaae4aa1f95129e5e54670f1", "sha1 two blocks");

	std::vector<uint8> key(20, 0x0b);
	const auto mac = HmacSha1(key.data(), key.size(), reinterpret_cast<const uint8*>("Hi There"), 8);
	Check(Hex(mac.data(), 20) == "b617318655057264e28bc0b6fb378c8ef146be00", "hmac-sha1 rfc2202 #1");
	std::vector<uint8> bigKey(80, 0xaa);
	const std::string data6 = "Test Using Larger Than Block-Size Key - Hash Key First";
	const auto mac6 = HmacSha1(bigKey.data(), bigKey.size(), reinterpret_cast<const uint8*>(data6.data()), data6.size());
	Check(Hex(mac6.data(), 20) == "aa4ae5e15272d00e95705637ce8a3b55ed402112", "hmac-sha1 rfc2202 #6");

	Check(Crc32(reinterpret_cast<const uint8*>("123456789"), 9) == 0xCBF43926u, "crc32 check value");
}

// RFC 5769 section 2.1: sample request.
void TestRfc5769Request()
{
	using namespace p2p::stun;
	const auto msg = Bytes({
		0x00, 0x01, 0x00, 0x58, 0x21, 0x12, 0xa4, 0x42, 0xb7, 0xe7, 0xa7, 0x01, 0xbc, 0x34, 0xd6, 0x86,
		0xfa, 0x87, 0xdf, 0xae, 0x80, 0x22, 0x00, 0x10, 0x53, 0x54, 0x55, 0x4e, 0x20, 0x74, 0x65, 0x73,
		0x74, 0x20, 0x63, 0x6c, 0x69, 0x65, 0x6e, 0x74, 0x00, 0x24, 0x00, 0x04, 0x6e, 0x00, 0x01, 0xff,
		0x80, 0x29, 0x00, 0x08, 0x93, 0x2f, 0xf9, 0xb1, 0x51, 0x26, 0x3b, 0x36, 0x00, 0x06, 0x00, 0x09,
		0x65, 0x76, 0x74, 0x6a, 0x3a, 0x68, 0x36, 0x76, 0x59, 0x20, 0x20, 0x20, 0x00, 0x08, 0x00, 0x14,
		0x9a, 0xea, 0xa7, 0x0c, 0xbf, 0xd8, 0xcb, 0x56, 0x78, 0x1e, 0xf2, 0xb5, 0xb2, 0xd3, 0xf2, 0x49,
		0xc1, 0xb5, 0x71, 0xa2, 0x80, 0x28, 0x00, 0x04, 0xe5, 0x7a, 0x3b, 0xcf,
	});
	Message m;
	Check(m.Parse(msg.data(), msg.size()), "rfc5769 request parses");
	Check(m.GetMethod() == kBinding && m.GetClass() == kRequest, "rfc5769 request type");
	std::string user;
	Check(m.GetString(kUsername, user) && user == "evtj:h6vY", "rfc5769 username");
	const std::string pw = "VOkJxbRl1RmTxUk/WvJxBt";
	Check(m.VerifyIntegrity(std::vector<uint8>(pw.begin(), pw.end())), "rfc5769 request integrity");
	Check(!m.VerifyIntegrity(std::vector<uint8>(pw.begin(), pw.end() - 1)), "rfc5769 wrong key rejected");
	Check(m.VerifyFingerprint(), "rfc5769 request fingerprint");
}

// RFC 5769 section 2.2: sample IPv4 response.
void TestRfc5769Response()
{
	using namespace p2p::stun;
	const auto msg = Bytes({
		0x01, 0x01, 0x00, 0x3c, 0x21, 0x12, 0xa4, 0x42, 0xb7, 0xe7, 0xa7, 0x01, 0xbc, 0x34, 0xd6, 0x86,
		0xfa, 0x87, 0xdf, 0xae, 0x80, 0x22, 0x00, 0x0b, 0x74, 0x65, 0x73, 0x74, 0x20, 0x76, 0x65, 0x63,
		0x74, 0x6f, 0x72, 0x20, 0x00, 0x20, 0x00, 0x08, 0x00, 0x01, 0xa1, 0x47, 0xe1, 0x12, 0xa6, 0x43,
		0x00, 0x08, 0x00, 0x14, 0x2b, 0x91, 0xf5, 0x99, 0xfd, 0x9e, 0x90, 0xc3, 0x8c, 0x74, 0x89, 0xf9,
		0x2a, 0xf9, 0xba, 0x53, 0xf0, 0x6b, 0xe7, 0xd7, 0x80, 0x28, 0x00, 0x04, 0xc0, 0x7d, 0x4c, 0x96,
	});
	Message m;
	Check(m.Parse(msg.data(), msg.size()), "rfc5769 response parses");
	Check(m.GetMethod() == kBinding && m.GetClass() == kSuccess, "rfc5769 response type");
	p2p::Ipv4Endpoint ep;
	Check(m.GetXorAddress(kXorMappedAddress, ep), "rfc5769 xor-mapped present");
	Check(ep.ToString() == "192.0.2.1:32853", "rfc5769 xor-mapped value");
	const std::string pw = "VOkJxbRl1RmTxUk/WvJxBt";
	Check(m.VerifyIntegrity(std::vector<uint8>(pw.begin(), pw.end())), "rfc5769 response integrity");
	Check(m.VerifyFingerprint(), "rfc5769 response fingerprint");
}

void TestBuilderRoundTrip()
{
	using namespace p2p::stun;
	TxId tx{};
	for (size_t i = 0; i < tx.size(); ++i)
		tx[i] = static_cast<uint8>(i * 7);
	const auto key = LongTermKey("user", "realm", "pass");
	MessageBuilder b(kCreatePermission, kRequest, tx);
	p2p::Ipv4Endpoint peer{ 0x01020304, 4242 };
	b.AddXorAddress(kXorPeerAddress, peer);
	b.AddString(kUsername, "user");
	b.AddString(kRealm, "realm");
	b.AddString(kNonce, "abc");
	b.AddIntegrity(key);
	b.AddFingerprint();

	Message m;
	Check(m.Parse(b.Bytes().data(), b.Bytes().size()), "builder output parses");
	Check(m.GetMethod() == kCreatePermission && m.GetClass() == kRequest && m.GetTx() == tx, "builder header");
	p2p::Ipv4Endpoint got;
	Check(m.GetXorAddress(kXorPeerAddress, got) && got == peer, "builder xor-peer");
	Check(m.VerifyIntegrity(key), "builder integrity");
	Check(m.VerifyFingerprint(), "builder fingerprint");

	const uint8 payload[] = { 1, 2, 3, 4, 5 };
	const auto cd = BuildChannelData(0x4001, payload, sizeof(payload));
	uint16 ch = 0;
	const uint8* p = nullptr;
	size_t n = 0;
	Check(ParseChannelData(cd.data(), cd.size(), ch, p, n) && ch == 0x4001 && n == 5 && p[4] == 5, "channeldata");
	Check(!LooksLikeStun(cd.data(), cd.size()), "channeldata is not stun");
}

void TestControlPackets()
{
	using namespace p2p;
	const auto ping = BuildPing(0x1122334455667788ull, 99);
	ParsedControl pc;
	PingPong pp;
	Check(ParseControl(ping.data(), ping.size(), pc) && pc.type == PacketType::Ping, "ping header");
	Check(ParsePingPong(pc, pp) && pp.probeId == 0x1122334455667788ull && pp.timestampUs == 99, "ping payload");
	const auto pong = BuildPong(5, 6, 7);
	Check(ParseControl(pong.data(), pong.size(), pc) && ParsePingPong(pc, pp) && pp.flags == 7, "pong");

	const uint8 engineChallenge[] = { 0xFF, 0xFF, 0xFF, 0xFF, 0x48, 'c', 'o', 'n', 'n', 'e', 'c', 't' };
	Check(!IsControlPacket(engineChallenge, sizeof(engineChallenge)), "engine packet not control");

	// Master -> server punch request as produced by masterserver2/nat.go.
	const auto req = Bytes({ 0xFF, 0xFF, 0xFF, 0xFF, 'R', '1', 'N', 'X', 1, 0x04,
							 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
							 1, 2, 3, 4, 0x13, 0x88 });
	PunchRequest pr;
	Check(ParseControl(req.data(), req.size(), pc) && ParsePunchRequest(pc, pr) && !pr.haveMac, "punch request parses");
	Check(pr.client.ToString() == "1.2.3.4:5000" && pr.ticket[15] == 15, "punch request fields");

	const auto ack = Bytes({ 0xFF, 0xFF, 0xFF, 0xFF, 'R', '1', 'N', 'X', 1, 0x02,
							 9, 8, 7, 6, 0x00, 0x50, 0x01, 5, 6, 7, 8, 0x93, 0xA7 });
	RegisterAck ra;
	Check(ParseControl(ack.data(), ack.size(), pc) && ParseRegisterAck(pc, ra), "register ack parses");
	Check(ra.observed.ToString() == "9.8.7.6:80" && ra.server && ra.server->ToString() == "5.6.7.8:37799", "register ack fields");

	const auto reqAck = BuildPunchReqAck(pr.ticket, pr.client);
	Check(reqAck.size() == kNatHeaderSize + 22 && reqAck[kNatHeaderSize + 16] == 1 && reqAck.back() == 0x88, "punch request ack carries client");

	Id16 id{};
	Check(HexToId16("000102030405060708090a0b0c0d0e0f", id) && id[10] == 10, "hex id");
	Check(Id16ToHex(id) == "000102030405060708090a0b0c0d0e0f", "id hex");
	Check(Ipv4Endpoint::Parse("10.0.0.1:37015").value().port == 37015, "endpoint parse");
	Check(!Ipv4Endpoint::Parse("10.0.0.1").has_value(), "endpoint parse rejects missing port");
	Check(Ipv4Endpoint::ParseWithDefaultPort("10.0.0.1", kDefaultServerPort).value().port == 27015, "bare address gets the engine default port");
	Check(Ipv4Endpoint::ParseWithDefaultPort("10.0.0.1:4242", kDefaultServerPort).value().port == 4242, "explicit port is kept");
	Check(Ipv4Endpoint::ParseWithDefaultPort("10.0.0.1:0", kDefaultServerPort).value().port == 0, "port 0 is left for ConnectBest to default");
	Check(!Ipv4Endpoint::ParseWithDefaultPort("localhost", kDefaultServerPort).has_value(), "hostname is not an IPv4 endpoint");
	Check(!Ipv4Endpoint::ParseWithDefaultPort("[::1]:27015", kDefaultServerPort).has_value(), "IPv6 literal is not an IPv4 endpoint");
	Check(!Ipv4Endpoint::Parse("256.0.0.1:1").has_value(), "endpoint parse rejects big octet");
	Check(!Ipv4Endpoint::Parse("1.2.3.4:70000").has_value(), "endpoint parse rejects big port");
	Check(!Ipv4Endpoint::Parse("1.2.3.4:5x").has_value(), "endpoint parse rejects trailing junk");
	Check(!Ipv4Endpoint::Parse("1..3.4:5").has_value(), "endpoint parse rejects empty octet");
	Check(Ipv4Endpoint::Parse("255.255.255.255:65535").value().ip == 0xFFFFFFFFu, "endpoint parse max");
}

void TestOverlayAddressAndFraming()
{
	using namespace p2p;
	const auto addr = EncodeOverlayAddress(Backend::Tailcat, 0x0102030405060708ull);
	Backend backend;
	uint64 peer;
	Check(DecodeOverlayAddress(addr, backend, peer) && backend == Backend::Tailcat && peer == 0x0102030405060708ull, "overlay addr");
	Check(FormatIpv6Connect(addr, 37015) == "[3ffd:2::102:304:506:708]:37015", "overlay connect string");
	Check(FormatIpv6Connect(EncodeOverlayAddress(Backend::Iroh, 5), 1) == "[3ffd:1::5]:1", "overlay connect string short");

	uint16 msgId = 1;
	std::vector<uint8> big(3000);
	for (size_t i = 0; i < big.size(); ++i)
		big[i] = static_cast<uint8>(i * 31);
	auto frames = FrameDatagram(big.data(), big.size(), 1200, msgId);
	Check(frames.size() == 3, "fragment count");
	Reassembler r;
	std::vector<uint8> out;
	// Deliver out of order with a duplicate.
	Check(!r.Push(frames[2].data(), frames[2].size(), out), "frag 3 incomplete");
	Check(!r.Push(frames[0].data(), frames[0].size(), out), "frag 1 incomplete");
	Check(!r.Push(frames[0].data(), frames[0].size(), out), "dup ignored");
	Check(r.Push(frames[1].data(), frames[1].size(), out) && out == big, "reassembled");
	Check(r.PendingCount() == 0, "no pending after reassembly");

	const uint8 small[] = { 9, 9, 9 };
	frames = FrameDatagram(small, sizeof(small), 1200, msgId);
	Check(frames.size() == 1 && frames[0].size() == 4, "whole frame");
	Check(r.Push(frames[0].data(), frames[0].size(), out) && out.size() == 3, "whole frame decode");

	// Stale fragments expire.
	frames = FrameDatagram(big.data(), big.size(), 1200, msgId);
	const auto t0 = Reassembler::Clock::now();
	r.Push(frames[0].data(), frames[0].size(), out, t0);
	r.Push(frames[1].data(), frames[1].size(), out, t0 + std::chrono::seconds(5));
	Check(r.PendingCount() == 1, "stale fragment expired");
}

void TestUpnp()
{
	using namespace p2p::upnp;
	const std::string ssdp =
		"HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=120\r\nST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n"
		"USN: uuid:1::urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\nEXT:\r\nSERVER: Router UPnP/1.0\r\n"
		"location: http://192.168.1.1:5000/rootDesc.xml \r\n\r\n";
	const auto loc = ParseSsdpLocation(ssdp);
	Check(loc && *loc == "http://192.168.1.1:5000/rootDesc.xml", "ssdp location");
	Check(BuildMSearch("ssdp:all").find("MAN: \"ssdp:discover\"") != std::string::npos, "msearch");

	const std::string desc = R"(<?xml version="1.0"?>
<root xmlns="urn:schemas-upnp-org:device-1-0">
 <specVersion><major>1</major><minor>0</minor></specVersion>
 <device>
  <deviceType>urn:schemas-upnp-org:device:InternetGatewayDevice:1</deviceType>
  <serviceList><service>
	<serviceType>urn:schemas-upnp-org:service:Layer3Forwarding:1</serviceType>
	<controlURL>/ctl/L3F</controlURL>
  </service></serviceList>
  <deviceList><device>
   <deviceType>urn:schemas-upnp-org:device:WANDevice:1</deviceType>
   <deviceList><device>
	<deviceType>urn:schemas-upnp-org:device:WANConnectionDevice:1</deviceType>
	<serviceList>
	 <service>
	  <serviceType>urn:schemas-upnp-org:service:WANPPPConnection:1</serviceType>
	  <controlURL>/ctl/PPP</controlURL>
	 </service>
	 <service>
	  <serviceType>urn:schemas-upnp-org:service:WANIPConnection:1</serviceType>
	  <serviceId>urn:upnp-org:serviceId:WANIPConn1</serviceId>
	  <controlURL>ctl/IPConn</controlURL>
	 </service>
	</serviceList>
   </device></deviceList>
  </device></deviceList>
 </device>
</root>)";
	const auto svc = FindWanService(desc, "http://192.168.1.1:5000/rootDesc.xml");
	Check(svc && svc->serviceType == "urn:schemas-upnp-org:service:WANIPConnection:1", "upnp prefers WANIPConnection");
	Check(svc && svc->controlUrl == "http://192.168.1.1:5000/ctl/IPConn", "upnp relative control url");

	const auto body = BuildAddPortMapping(svc->serviceType, 37015, "UDP", 37015, "192.168.1.20", "R1Delta <server>", 3600);
	Check(body.find("<NewExternalPort>37015</NewExternalPort>") != std::string::npos, "soap external port");
	Check(body.find("R1Delta &lt;server&gt;") != std::string::npos, "soap escapes description");
	Check(SoapAction(svc->serviceType, "AddPortMapping") == "\"urn:schemas-upnp-org:service:WANIPConnection:1#AddPortMapping\"", "soap action");

	const std::string ext = R"(<?xml version="1.0"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body>
<u:GetExternalIPAddressResponse xmlns:u="urn:schemas-upnp-org:service:WANIPConnection:1">
<NewExternalIPAddress>203.0.113.7</NewExternalIPAddress></u:GetExternalIPAddressResponse></s:Body></s:Envelope>)";
	const auto ip = XmlValue(ext, "NewExternalIPAddress");
	Check(ip && *ip == "203.0.113.7", "soap external ip");
	const std::string fault = R"(<s:Envelope><s:Body><s:Fault><faultcode>s:Client</faultcode><detail><UPnPError xmlns="urn:schemas-upnp-org:control-1-0"><errorCode>725</errorCode><errorDescription>OnlyPermanentLeasesSupported</errorDescription></UPnPError></detail></s:Fault></s:Body></s:Envelope>)";
	Check(SoapErrorCode(fault) == 725, "soap error code");
	Check(SoapErrorCode(ext) == 0, "soap no error");

	Check(ParseUrl("http://[fe80::1]:80/x") .has_value(), "url ipv6 host");
	Check(!ParseUrl("https://x/").has_value(), "url rejects https");
	const auto u = ParseUrl("http://10.0.0.1/desc/root.xml");
	Check(u && u->port == 80 && ResolveUrl(*u, "ctl") == "http://10.0.0.1:80/desc/ctl", "url resolve relative dir");

	const auto req = BuildNatPmpMapUdpRequest(37015, 37015, 7200);
	Check(req.size() == 12 && req[1] == 1 && req[4] == 0x90 && req[5] == 0x97, "natpmp map request");
	const uint8 mapResp[] = { 0, 129, 0, 0, 0, 0, 0, 5, 0x90, 0x97, 0x90, 0x98, 0, 0, 0x1C, 0x20 };
	const auto r = ParseNatPmpResponse(mapResp, sizeof(mapResp));
	Check(r && r->result == 0 && r->mappedPort == 37016 && r->lifetime == 7200, "natpmp map response");
	const uint8 extResp[] = { 0, 128, 0, 0, 0, 0, 0, 5, 203, 0, 113, 9 };
	const auto e = ParseNatPmpResponse(extResp, sizeof(extResp));
	Check(e && e->externalIp == 0xCB007109u, "natpmp external address");
}

void TestIdentity()
{
	using namespace p2p;
	const auto e = Sha256(nullptr, 0);
	Check(Hex(e.data(), 32) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "sha256 empty");
	const std::string abc = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
	const auto h = Sha256(reinterpret_cast<const uint8*>(abc.data()), abc.size());
	Check(Hex(h.data(), 32) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1", "sha256 two blocks");

	const std::string jefe = "Jefe", what = "what do ya want for nothing?";
	const auto mac = HmacSha256(reinterpret_cast<const uint8*>(jefe.data()), jefe.size(),
								reinterpret_cast<const uint8*>(what.data()), what.size());
	Check(Hex(mac.data(), 32) == "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843", "hmac-sha256 rfc4231 #2");

	P256PublicKey defaultKey;
	Check(ParsePublicKeyHex(kDefaultIdentityPublicKeyHex, defaultKey), "default identity key parses");

	// Vector produced by the master server's signing code with a test-only key.
	P256PublicKey key;
	Check(ParsePublicKeyHex("4ff841ed51da467d1330208eeb759f793c670ffb0437868083a3c65601f0d4fa"
							"4f1adb950eff900d7e9b1e9864d08f0510ac0165dbb79419b78a65c43cba66bc", key), "test key parses");
	std::vector<uint8> token;
	Check(HexToBytes("5231494401cb00712d00000000713fb30000112233445566778899aabbccddeeff308fa6b4b73b759ab781fccadf8e5e1cc55c0266725105b3bc4e44ebebeaeef6ff940254394ff90fc423f8f90e8e0ea758e9ad08f91a48ba39eb3863e366c6a559d4174e5f77eca0b7bcb3861da7c41beec2f5895f790e58ada37ddd94a61e3b", token), "token hex");
	IdentityToken parsed;
	Check(ParseIdentityToken(token.data(), token.size(), parsed), "token parses");
	Check(parsed.ip == 0xCB00712Du && parsed.expires == 1900000000ull && parsed.nonce[1] == 0x11, "token fields");
	Check(parsed.targetHash == TargetHash("198.51.100.7:37015"), "token target hash");
	Check(VerifyP256(key, parsed.digest, parsed.signature), "token signature verifies");
	Check(!VerifyP256(defaultKey, parsed.digest, parsed.signature), "token rejected under another key");
	auto tampered = parsed;
	tampered.digest[0] ^= 1;
	Check(!VerifyP256(key, tampered.digest, parsed.signature), "tampered token rejected");

	IdentityTable table;
	const Ipv6Bytes peerA = EncodeOverlayAddress(Backend::Iroh, 7);
	const Ipv6Bytes peerB = EncodeOverlayAddress(Backend::Tailcat, 9);
	const int64 now = 1899999000;
	Check(table.Present(token.data(), token.size(), peerA, now) == IdentityVerdict::NoKey, "no key -> rejected");
	table.SetPublicKey(key);
	table.SetServerTargets({ "iroh:someotherserver" });
	Check(table.Present(token.data(), token.size(), peerA, now) == IdentityVerdict::WrongServer, "wrong server rejected");
	table.SetServerTargets({ "198.51.100.7:37015", "iroh:abc" });
	Check(table.Present(token.data(), token.size(), peerA, 1900001000) == IdentityVerdict::Expired, "expired rejected");
	uint32 ip = 0;
	Check(table.Present(token.data(), token.size(), peerA, now, &ip) == IdentityVerdict::Accepted && ip == 0xCB00712Du, "valid token accepted");
	Check(table.Present(token.data(), token.size(), peerA, now) == IdentityVerdict::Accepted, "same peer may re-present");
	Check(table.Present(token.data(), token.size(), peerB, now) == IdentityVerdict::Replayed, "replay from another peer rejected");
	Check(table.Lookup(peerA, ip) && ip == 0xCB00712Du && !table.Lookup(peerB, ip), "lookup");
	auto bad = token;
	bad[20] ^= 0x40; // nonce byte: signature no longer matches
	Check(table.Present(bad.data(), bad.size(), peerB, now) == IdentityVerdict::BadSignature, "bad signature rejected");
	Check(table.Present(token.data(), token.size() - 1, peerB, now) == IdentityVerdict::Malformed, "short token rejected");

	const auto identify = BuildIdentify(token);
	ParsedControl pc;
	Check(ParseControl(identify.data(), identify.size(), pc) && pc.type == PacketType::Identify && pc.payloadSize == token.size(), "identify packet");
	const auto ack = BuildIdentifyAck(parsed.nonce, IdentityVerdict::Replayed);
	Id16 nonce;
	IdentityVerdict verdict;
	Check(ParseControl(ack.data(), ack.size(), pc) && ParseIdentifyAck(pc, nonce, verdict) && nonce == parsed.nonce &&
		  verdict == IdentityVerdict::Replayed, "identify ack");

	uint32 mapped = 0;
	Check(IsMappedIpv4(MappedIpv4(0xC0A80105u).data(), &mapped) && mapped == 0xC0A80105u, "mapped ipv4");
}

void TestInvites()
{
	using namespace p2p;
	const auto legacy = ParseInviteTarget("203.0.113.7");
	Check(legacy && legacy->route == InviteRoute::Server && legacy->port == 0 &&
		  InviteConnectCommand(*legacy) == "disconnect;delta_connect 203.0.113.7\n", "legacy bare IPv4 invite");
	const auto server = ParseInviteTarget("203.0.113.7:65535");
	Check(server && server->port == 65535 && InviteConnectCommand(*server) ==
		  "disconnect;delta_connect 203.0.113.7:65535\n", "legacy explicit port invite");
	const auto eos = ParseInviteTarget("[3ffe::1234:abcd]:37015");
	Check(eos && eos->route == InviteRoute::Eos && InviteConnectCommand(*eos) ==
		  "disconnect;delta_connect [3ffe::1234:abcd]:37015\n", "portable EOS invite");

	const std::string id(64, 'a');
	const std::string raw = id + "|https://r.example/|127.0.0.1:1,[::1]:65535";
	const auto encoded = EncodeOverlayInvite(Backend::Iroh, raw, 37015);
	const auto iroh = ParseInviteTarget(encoded);
	Check(iroh && iroh->address == raw && iroh->port == 37015 &&
		  InviteConnectCommand(*iroh) == "disconnect;delta_connect_iroh \"" + raw + "\" 37015\n",
		  "iroh preserves relay and direct endpoint metadata");
	const std::string fqdnRelay = id + "|https://use1-1.relay.n0.iroh.link./|";
	const auto fqdnInvite = ParseInviteTarget(EncodeOverlayInvite(Backend::Iroh, fqdnRelay, 27015));
	Check(fqdnInvite && fqdnInvite->address == fqdnRelay,
		  "iroh accepts absolute DNS relay names emitted by the plugin");
	const auto minimal = ParseInviteTarget("r1di1|iroh|1|" + id);
	Check(minimal && minimal->port == 1, "overlay minimum port");
	Check(ParseInviteTarget("r1di1|iroh|65535|" + id).has_value(), "overlay maximum port");
	Check(ParseInviteTarget("r1di1|iroh|37015|" + id + "||").has_value(), "iroh empty optional metadata");
	const auto tailcat = ParseInviteTarget("r1di1|tailcat|37015|tcomFwWCAB");
	Check(tailcat && InviteConnectCommand(*tailcat) ==
		  "disconnect;delta_connect_tailcat \"tcomFwWCAB\" 37015\n", "tailcat URL-safe address command");

	// A valid relay path supplies the exact Discord SDK boundary without truncation.
	const std::string prefix = "r1di1|iroh|1|" + id + "|https://r.example/";
	const std::string boundary = prefix + std::string(127 - prefix.size(), 'x');
	const auto atLimit = ParseInviteTarget(boundary);
	Check(atLimit && EncodeOverlayInvite(Backend::Iroh, atLimit->address, 1) == boundary,
		  "127-byte invite round trip");
	Check(!ParseInviteTarget(boundary + "x") && atLimit &&
		  EncodeOverlayInvite(Backend::Iroh, atLimit->address + "x", 1).empty(),
		  "128-byte invite rejected rather than truncated");

	const std::vector<std::string> invalid = {
		"", "1.2.3", "256.2.3.4", "1.2.3.4:0", "1.2.3.4:65536", "1.2.3.4:999999999999",
		" 1.2.3.4", "1.2.3.4\n", "1.2.3.4;quit", "1.2.3.4\\quit", "1.2.3.4\"",
		"[3ffd:1::5]:37015", "[2001:db8::1]:37015", "[3ffe:::1]:37015", "[3ffe::1]:0",
		"r1di1|eos|1|x", "r1di1|iroh", "r1di1|iroh|0|" + id, "r1di1|iroh|65536|" + id,
		"r1di1|iroh|-1|" + id, "r1di1|iroh|1|" + id.substr(1),
		"r1di1|iroh|1|" + id + "|garbage", "r1di1|iroh|1|" + id + "|https://",
		"r1di1|iroh|1|" + id + "|https://r.example|bad:3",
		"r1di1|iroh|1|" + id + "||127.0.0.1:1,",
		"r1di1|iroh|1|" + id + "|||", "r1di1|tailcat|1|tc", "r1di1|tailcat|1|tcA",
		"r1di1|tailcat|1|tcAB+C", "r1di1|tailcat|1|tcAB=="
	};
	for (const auto& secret : invalid) Check(!ParseInviteTarget(secret), "malformed invite rejected");
	for (char injected : std::string("\r\n\t ;\"\\"))
		Check(!ParseInviteTarget("r1di1|iroh|1|" + id + injected), "overlay command injection rejected");
	Check(!ParseInviteTarget(std::string("1.2.3.4\0:1", 10)), "embedded NUL rejected");
	Check(InviteConnectCommand({InviteRoute::Iroh, id + ";quit", 1}).empty(),
		  "forged overlay target cannot bypass command validation");
	Check(InviteConnectCommand({InviteRoute::Server, "1.2.3.4;quit", 0}).empty(),
		  "forged server target cannot bypass command validation");
	Check(InviteConnectCommand({InviteRoute::Eos, "[3ffd:1::5]:1", 1}).empty(),
		  "forged local peer target rejected");
	Check(InviteConnectCommand({InviteRoute::Server, "1.2.3.4:1", 2}).empty(),
		  "forged target port mismatch rejected");
	Check(!ParseInviteTarget("r1di1|iroh|1|" + id + "||[3ffd:1::5]:1"),
		  "process-local endpoint cannot be an iroh direct hint");
	Check(EncodeOverlayInvite(Backend::Turn, id, 1).empty() &&
		  EncodeOverlayInvite(Backend::Iroh, id, 0).empty(), "unsupported and zero-port encoding rejected");
}

void TestHostInvites()
{
	using namespace p2p;
	Check(IsPublicIpv4(0x08080808u) && IsPublicIpv4(0xCB007107u) && IsPublicIpv4(0xAC200001u) && IsPublicIpv4(0x64800001u),
		  "public IPv4 recognised (incl. 172.32/12 edge and 100.128/10 edge)");
	for (uint32 ip : { 0u, 0x0A000001u, 0x7F000001u, 0xAC100001u, 0xAC1FFFFFu, 0xC0A80101u, 0xA9FE0101u, 0x64400001u,
						 0x647FFFFFu, 0xE0000001u, 0xFFFFFFFFu })
		Check(!IsPublicIpv4(ip), "private, loopback, link-local, CGNAT, multicast and reserved IPv4 are not public");

	const std::string id(64, 'b');
	const std::string n0Relay = "https://use1-1.relay.n0.iroh.link./";

	// The real n0 relay URL leaves no room for direct addresses at a 5-digit port; nothing private may be added.
	const std::string full = id + "|" + n0Relay + "|192.168.1.5:11111,203.0.113.7:22222,[2001:db8::1]:3333,100.64.1.2:4,10.0.0.1:5";
	const std::string portableFull = PortableIrohAddress(full, 27015);
	Check(portableFull == id + "|" + n0Relay, "iroh invite keeps id and relay, drops what does not fit");
	const std::string fullInvite = EncodeOverlayInvite(Backend::Iroh, portableFull, 27015);
	Check(fullInvite.size() == 117 && ParseInviteTarget(fullInvite).has_value(), "n0 relay invite is 117 bytes and parses");

	// With room, only public IPv4 direct addresses survive, in order (the invite is capped at 127 bytes:
	// the shorter first port leaves room for the second public address).
	const std::string shortRelay = id + "|https://r.example/|192.168.1.5:1,203.0.113.7:22,[2001:db8::1]:3,100.64.1.2:4,10.0.0.1:5,198.51.100.1:6";
	Check(PortableIrohAddress(shortRelay, 1) == id + "|https://r.example/|203.0.113.7:22,198.51.100.1:6",
		  "only public IPv4 direct addresses are published");
	Check(PortableIrohAddress(id + "||203.0.113.7:22222", 1) == id + "||203.0.113.7:22222", "no relay: direct address only");
	Check(PortableIrohAddress(id + "|garbage|203.0.113.7:2", 1) == id + "||203.0.113.7:2", "invalid relay dropped");
	Check(PortableIrohAddress(id + "|https://r.example/|192.168.1.5:1,[::1]:2", 1) == id + "|https://r.example/",
		  "no private endpoint can leak");
	Check(PortableIrohAddress(id + "||192.168.1.5:1", 1) == id, "private-only address list leaves the bare id");
	Check(PortableIrohAddress(id, 1) == id && PortableIrohAddress(id.substr(1), 1).empty() &&
		  PortableIrohAddress(std::string(64, 'g'), 1).empty() && PortableIrohAddress("", 1).empty(),
		  "bare id accepted, malformed id rejected");
	const std::string longRelay = "https://" + std::string(100, 'a') + ".example/";
	Check(PortableIrohAddress(id + "|" + longRelay, 27015) == id, "a relay URL that cannot fit is dropped, not truncated");
	Check(PortableIrohAddress(id + "|https://r.example/", 0).empty(), "port 0 cannot be encoded");

	// EOS fake IP of a local ProductUserId; inverse of EnsureEosIdentity's decode.
	const std::string puid = "00020123456789abcdef0123456789ab";
	const std::string eosInvite = EosInviteForProductUserId(puid, 27015);
	Check(eosInvite == "[3ffe:123:4567:89ab:cdef:123:4567:89ab]:27015", "EOS invite from ProductUserId");
	const auto eosTarget = ParseInviteTarget(eosInvite);
	Check(eosTarget && eosTarget->route == InviteRoute::Eos && eosTarget->port == 27015 &&
		  InviteConnectCommand(*eosTarget) == "disconnect;delta_connect " + eosInvite + "\n", "EOS host invite round trips");
	Check(EosInviteForProductUserId("00020000000000000000000000ab", 1).empty() &&
		  EosInviteForProductUserId("0002" + std::string(26, '0') + "ab", 1) == "[3ffe::ab]:1",
		  "EOS invite compresses zero groups");
	Check(EosInviteForProductUserId("00020123456789ABCDEF0123456789AB", 27015) == eosInvite, "uppercase ProductUserId normalised");
	Check(EosInviteForProductUserId("00030123456789abcdef0123456789ab", 1).empty() &&
		  EosInviteForProductUserId(puid.substr(1), 1).empty() && EosInviteForProductUserId(puid, 0).empty() &&
		  EosInviteForProductUserId("0002" + std::string(27, '0') + "g", 1).empty(),
		  "malformed ProductUserId or zero port rejected");

	// Route preference: iroh, tailcat, EOS.
	const std::string irohRaw = id + "|" + n0Relay + "|192.168.1.5:1";
	HostRoutes routes{ irohRaw, "tcomFwWCAB", puid };
	const std::string best = HostOverlayInvite(routes, 27015);
	const auto bestTarget = ParseInviteTarget(best);
	Check(best.size() <= kMaxInviteSecretSize && bestTarget && bestTarget->route == InviteRoute::Iroh &&
		  bestTarget->port == 27015 && bestTarget->address == id + "|" + n0Relay, "host invite prefers iroh");
	routes.iroh.clear();
	Check(HostOverlayInvite(routes, 27015) == "r1di1|tailcat|27015|tcomFwWCAB", "host invite falls back to tailcat");
	routes.iroh = "garbage";
	Check(HostOverlayInvite(routes, 27015) == "r1di1|tailcat|27015|tcomFwWCAB", "malformed iroh address is skipped");
	routes.tailcat = "tc" + std::string(120, 'A'); // valid base64url, too long for 127 bytes
	Check(HostOverlayInvite(routes, 27015) == eosInvite, "an oversized tailcat address falls back to EOS");
	routes.tailcat.clear();
	Check(HostOverlayInvite(routes, 27015) == eosInvite, "host invite falls back to EOS");
	routes.eosPuid.clear();
	Check(HostOverlayInvite(routes, 27015).empty(), "no route: empty so the caller keeps ip:port");
}

void TestUpnpHttpResponseCap()
{
	httplib::Server svr;
	const std::string smallBody(1024, 'x');
	const std::string exactBody(p2p::upnp::kMaxHttpResponseBytes, 'y');
	const std::string overBody(p2p::upnp::kMaxHttpResponseBytes + 1, 'z');

	svr.Get("/small", [&](const httplib::Request&, httplib::Response& res) {
		res.set_content(smallBody, "text/xml");
	});
	svr.Get("/exact", [&](const httplib::Request&, httplib::Response& res) {
		res.set_content(exactBody, "text/xml");
	});
	svr.Get("/over", [&](const httplib::Request&, httplib::Response& res) {
		res.set_content(overBody, "text/xml");
	});

	const int port = svr.bind_to_any_port("127.0.0.1");
	Check(port > 0, "upnp http cap: loopback test server bound");
	if (port <= 0)
		return;

	std::thread serverThread([&] { svr.listen_after_bind(); });
	svr.wait_until_ready();

	httplib::Client cli("127.0.0.1", port);
	cli.set_connection_timeout(2, 0);
	cli.set_read_timeout(3, 0);
	cli.set_write_timeout(3, 0);
	cli.set_max_timeout(p2p::upnp::kMaxHttpTotalTimeoutMs);
	cli.set_payload_max_length(p2p::upnp::kMaxHttpResponseBytes);

	const auto resSmall = cli.Get("/small");
	Check(resSmall && resSmall->status == 200 && resSmall->body == smallBody, "upnp http cap: normal response accepted");

	const auto resExact = cli.Get("/exact");
	Check(resExact && resExact->status == 200 && resExact->body.size() == p2p::upnp::kMaxHttpResponseBytes,
		  "upnp http cap: exact cap response accepted");

	const auto resOver = cli.Get("/over");
	Check(!resOver, "upnp http cap: oversized response rejected");

	svr.stop();
	serverThread.join();
}
} // namespace

int main()
{
	TestHashes();
	TestRouteMonitor();
	TestRouteProbe(g_failures);
	TestRfc5769Request();
	TestRfc5769Response();
	TestBuilderRoundTrip();
	TestControlPackets();
	TestOverlayAddressAndFraming();
	TestUpnp();
	TestUpnpHttpResponseCap();
	TestIdentity();
	TestInvites();
	TestHostInvites();
	std::printf("%s\n", g_failures == 0 ? "p2p tests passed" : "p2p tests FAILED");
	return g_failures == 0 ? 0 : 1;
}
