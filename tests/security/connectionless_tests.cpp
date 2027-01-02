//===========================================================================//
//
// Purpose: Tests of the canonical connectionless datagram policy.
//
//===========================================================================//
#include "tier0/platform.h"
#include "core/stdafx.h"
#include "security/datagram_policy.h"
#include "security_tests.h"

//-----------------------------------------------------------------------------
// Purpose: a C2S_CONNECT laid out as SendConnectPacket (engine+0x5E950)
//          writes it
//-----------------------------------------------------------------------------
static std::vector<uint8> Connectionless_Connect(const char* pszName, const char* pszPassword, const char* pszId, bool bTerminateId = true)
{
	std::vector<uint8> packet = { 0xFF, 0xFF, 0xFF, 0xFF, C2S_CONNECT };
	const int32 fields[5] = { 1040, 0x2E08CD8, 12345, 0, 0 };
	packet.insert(packet.end(), reinterpret_cast<const uint8*>(fields), reinterpret_cast<const uint8*>(fields) + sizeof(fields));
	const uint64 nId = 9000000000000000001ull;
	packet.insert(packet.end(), reinterpret_cast<const uint8*>(&nId), reinterpret_cast<const uint8*>(&nId) + sizeof(nId));

	for (const char* psz : { pszName, pszPassword })
		packet.insert(packet.end(), psz, psz + strlen(psz) + 1);

	packet.insert(packet.end(), pszId, pszId + strlen(pszId) + (bTerminateId ? 1 : 0));
	return packet;
}

static bool Connectionless_ConnectIdAccepted(const std::vector<uint8>& packet)
{
	char szId[CONNECT_STRING_BUFFER];
	return Sec_ReadConnectPlatformUserId(packet.data(), packet.size(), szId, sizeof(szId)) && Sec_IsValidPlatformUserId(szId);
}

static void Connectionless_TestConnect()
{
	const std::vector<uint8> legit = Connectionless_Connect("E2ETester", "", "9000000000000000001");
	Check(Sec_ConnectionlessType(legit.data(), legit.size()) == C2S_CONNECT, "connect: type byte");

	char szId[CONNECT_STRING_BUFFER];
	Check(Sec_ReadConnectPlatformUserId(legit.data(), legit.size(), szId, sizeof(szId)) && strcmp(szId, "9000000000000000001") == 0, "connect: id text read at the right offset");
	Check(Connectionless_ConnectIdAccepted(legit), "connect: legitimate id accepted");
	Check(Connectionless_ConnectIdAccepted(Connectionless_Connect("x", "pw", "32100010123")), "connect: stock TFO id format accepted");
	Check(Connectionless_ConnectIdAccepted(Connectionless_Connect("x", "", "18446744073709551615")), "connect: 2^64-1 accepted");
	Check(Connectionless_ConnectIdAccepted(Connectionless_Connect("x", "", "-1234567890123456789")), "connect: derived negative id accepted");
	Check(Connectionless_ConnectIdAccepted(Connectionless_Connect("x", "", "-1")), "connect: small negative id accepted");
	Check(Connectionless_ConnectIdAccepted(Connectionless_Connect("x", "", "-9223372036854775808")), "connect: INT64_MIN accepted");
	Check(Connectionless_ConnectIdAccepted(Connectionless_Connect("x", "", "-18446744073709551615")), "connect: -(2^64-1) accepted");

	// Every id below is malformed or makes std::stoull throw in the stock handler.
	Check(!Sec_IsValidPlatformUserId(nullptr), "connect: null id refused");
	Check(!Connectionless_ConnectIdAccepted(Connectionless_Connect("x", "", "")), "connect: empty id refused");
	Check(!Connectionless_ConnectIdAccepted(Connectionless_Connect("x", "", "x")), "connect: non-numeric id refused");
	Check(!Connectionless_ConnectIdAccepted(Connectionless_Connect("x", "", "-")), "connect: bare minus refused");
	Check(!Connectionless_ConnectIdAccepted(Connectionless_Connect("x", "", "--1")), "connect: double minus refused");
	Check(!Connectionless_ConnectIdAccepted(Connectionless_Connect("x", "", "+1")), "connect: plus sign refused");
	Check(!Connectionless_ConnectIdAccepted(Connectionless_Connect("x", "", "18446744073709551616")), "connect: 2^64 refused (out of range)");
	Check(!Connectionless_ConnectIdAccepted(Connectionless_Connect("x", "", "-18446744073709551616")), "connect: -2^64 refused (out of range)");
	Check(!Connectionless_ConnectIdAccepted(Connectionless_Connect("x", "", "123456789012345678901")), "connect: 21 digits refused");
	Check(!Connectionless_ConnectIdAccepted(Connectionless_Connect("x", "", "-123456789012345678901")), "connect: negative 21 digits refused");
	Check(!Connectionless_ConnectIdAccepted(Connectionless_Connect("x", "", " 12")), "connect: leading space refused");
	Check(!Connectionless_ConnectIdAccepted(Connectionless_Connect("x", "", " -1")), "connect: leading space before minus refused");
	Check(!Connectionless_ConnectIdAccepted(Connectionless_Connect("x", "", "- 1")), "connect: space after minus refused");
	Check(!Connectionless_ConnectIdAccepted(Connectionless_Connect("x", "", "123", false)), "connect: unterminated id refused");

	std::vector<uint8> truncated = legit;
	truncated.resize(20);
	Check(!Connectionless_ConnectIdAccepted(truncated), "connect: packet ending before the strings refused");

	// A 300-character name is truncated to 255 like bf_read::ReadString and
	// the id after it is still found.
	const std::string svLongName(300, 'n');
	Check(Connectionless_ConnectIdAccepted(Connectionless_Connect(svLongName.c_str(), "", "42")), "connect: id after an over-long name found");
}

static void Connectionless_TestLevelNames()
{
	Check(Sec_IsPlainLevelName("mp_fracture"), "level: mp_fracture");
	Check(Sec_IsPlainLevelName("mp_angel_city"), "level: mp_angel_city");
	Check(Sec_IsPlainLevelName("mp_npe"), "level: mp_npe");
	Check(!Sec_IsPlainLevelName(""), "level: empty refused");
	Check(!Sec_IsPlainLevelName("../../x"), "level: traversal refused");
	Check(!Sec_IsPlainLevelName("..\\cfg\\autoexec"), "level: backslash traversal refused");
	Check(!Sec_IsPlainLevelName("c:x"), "level: drive refused");
	Check(!Sec_IsPlainLevelName("maps/x"), "level: separator refused");
	Check(!Sec_IsPlainLevelName("a..b"), "level: double dot refused");
	Check(!Sec_IsPlainLevelName(std::string(64, 'm').c_str()), "level: 64 characters refused (64-byte path buffer)");
}

static void Connectionless_TestStrings()
{
	const uint8 data[] = { 'a', 'b', 0, 'c' };
	size_t nOffset = 0;
	char sz[4];
	Check(Sec_ReadConnectionlessString(data, sizeof(data), nOffset, sz, sizeof(sz)) && strcmp(sz, "ab") == 0 && nOffset == 3, "string: terminated read");
	Check(!Sec_ReadConnectionlessString(data, sizeof(data), nOffset, sz, sizeof(sz)), "string: unterminated read fails");
	Check(Sec_ConnectionlessType(data, 4) == -1, "string: no type byte in a 4-byte packet");
}

static netadr_t NetAdr(netadrtype_t type, std::initializer_list<uint8> address, uint16 nPortHost)
{
	netadr_t adr = {};
	adr.type = type;
	size_t i = 0;
	for (uint8 b : address)
		adr.ip[i++] = b;
	uint8* const pPort = reinterpret_cast<uint8*>(&adr.port);
	pPort[0] = static_cast<uint8>(nPortHost >> 8);
	pPort[1] = static_cast<uint8>(nPortHost & 0xFF);
	return adr;
}

static void Connectionless_TestSourceAddresses()
{
	const auto ipv6Local = NetAdr(NA_IP, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 }, 38990);
	const auto ipv4Local = NetAdr(NA_IP, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 127, 0, 0, 1 }, 38990);
	const auto ipv4LocalOtherPort = NetAdr(NA_IP, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 127, 0, 0, 1 }, 38991);
	const auto ipv4Remote = NetAdr(NA_IP, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 192, 168, 1, 20 }, 38990);
	const auto ipv4Third = NetAdr(NA_IP, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 127, 0, 0, 2 }, 38990);
	const auto queue = NetAdr(NA_LOOPBACK, {}, 0);

	// Listen server host: 'localhost:<port>' resolves to ::1, the answers come
	// through the in-process queue stamped type 1 (the 20:00 regression).
	Check(Sec_IsFromNetAdr(queue, ipv6Local), "source: listen host connects (queue packet, ::1 target)");
	Check(Sec_IsFromNetAdr(queue, ipv4Local), "source: queue packet, 127.0.0.1 target");
	Check(Sec_IsFromNetAdr(queue, queue), "source: queue packet, loopback target");
	Check(!Sec_IsFromNetAdr(queue, ipv4Remote), "source: queue packet does not stand for a remote server");

	Check(Sec_IsFromNetAdr(ipv4Remote, ipv4Remote), "source: same remote address and port");
	Check(Sec_IsFromNetAdr(ipv4Local, ipv6Local), "source: 127.0.0.1 and ::1 are the same machine");
	Check(!Sec_IsFromNetAdr(ipv4LocalOtherPort, ipv4Local), "source: other port refused");
	Check(!Sec_IsFromNetAdr(ipv4Third, ipv4Local), "source: 127.0.0.2 is not 127.0.0.1");
	Check(!Sec_IsFromNetAdr(ipv4Remote, queue), "source: socket packet does not match a loopback target");

	// The sv_limit_queries key fix applies to IPv4-mapped addresses only.
	Check(ipv4Local.IsIPv4Mapped() && ipv4Remote.IsIPv4Mapped(), "limiter key: IPv4-mapped recognised");
	Check(!ipv6Local.IsIPv4Mapped() && !queue.IsIPv4Mapped(), "limiter key: ::1 and queue are not IPv4-mapped");

	netadr_t keyOut = {};
	Check(Sec_NormalizeRateLimitKey(ipv4Remote, keyOut), "limiter key: IPv4-mapped rewritten");
	const uint8 expectedIpv4[4] = { 192, 168, 1, 20 };
	Check(memcmp(keyOut.ip, expectedIpv4, sizeof(expectedIpv4)) == 0, "limiter key: IPv4 bytes placed at +4");
	Check(keyOut.port == ipv4Remote.port, "limiter key: port preserved");
	Check(!Sec_NormalizeRateLimitKey(ipv6Local, keyOut), "limiter key: pure IPv6 unchanged");
	Check(memcmp(&keyOut, &ipv6Local, sizeof(keyOut)) == 0, "limiter key: pure IPv6 bytes copied intact");
	Check(!Sec_NormalizeRateLimitKey(queue, keyOut), "limiter key: loopback unchanged");

	Check(ipv4Remote.CompareAdr(ipv4Remote), "ack match: identical IPv4 address and port");
	Check(!ipv4Local.CompareAdr(ipv4LocalOtherPort), "ack match: different port refused");
	Check(!ipv4Local.CompareAdr(ipv6Local), "ack match: mapped IPv4 != IPv6 under strict engine compare");
	Check(queue.CompareAdr(queue), "ack match: loopback equals loopback");
	Check(!queue.CompareAdr(ipv4Local), "ack match: loopback != IP");
}

static void Connectionless_TestConnectDuplicateFilter()
{
	CSecConnectDuplicateFilter filter;
	const auto clientA = NetAdr(NA_IP, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 10, 0, 0, 5 }, 38990);
	const auto clientB = NetAdr(NA_IP, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 10, 0, 0, 6 }, 38990);
	const std::vector<uint8> pktA = Connectionless_Connect("PilotA", "", "9000000000000000001");
	const std::vector<uint8> pktB = Connectionless_Connect("PilotB", "", "9000000000000000001");

	Check(!filter.IsDuplicate(clientA, 12.5, pktA.data(), pktA.size()), "connect dup: first packet accepted");
	Check(filter.IsDuplicate(clientA, 12.5, pktA.data(), pktA.size()), "connect dup: exact same-tick duplicate dropped");
	Check(!filter.IsDuplicate(clientA, 12.6, pktA.data(), pktA.size()), "connect dup: later timestamp accepted");
	Check(filter.IsDuplicate(clientA, 12.6, pktA.data(), pktA.size()), "connect dup: repeat at new timestamp dropped");
	Check(!filter.IsDuplicate(clientB, 12.6, pktA.data(), pktA.size()), "connect dup: different sender accepted");
	Check(!filter.IsDuplicate(clientB, 12.6, pktB.data(), pktB.size()), "connect dup: different payload accepted");

	// Opaque native address bytes are not part of native sender identity.
	auto sameClient = clientB;
	memset(sameClient.m_Unknown0016, 0xA5, sizeof(sameClient.m_Unknown0016));
	Check(filter.IsDuplicate(sameClient, 12.6, pktB.data(), pktB.size()), "connect dup: native equality ignores opaque bytes");

	const std::vector<uint8> huge(CSecConnectDuplicateFilter::MAX_DATAGRAM_BYTES + 1, 0x41);
	Check(!filter.IsDuplicate(clientA, 15.0, huge.data(), huge.size()), "connect dup: oversize first accepted");
	Check(!filter.IsDuplicate(clientA, 15.0, huge.data(), huge.size()), "connect dup: oversize second not cached");
	Check(!filter.IsDuplicate(clientA, 20.0, pktA.data(), pktA.size()), "connect dup: fresh packet before reset");
	filter.Reset();
	Check(!filter.IsDuplicate(clientA, 20.0, pktA.data(), pktA.size()), "connect dup: same packet accepted after reset");
}

void Connectionless_RunTests()
{
	Connectionless_TestConnect();
	Connectionless_TestLevelNames();
	Connectionless_TestStrings();
	Connectionless_TestSourceAddresses();
	Connectionless_TestConnectDuplicateFilter();
}
