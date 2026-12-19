//===========================================================================//
//
// Purpose: Tests of the datagram framing filter (engine/sec_netframing.cpp)
//          and the split packet reassembler (engine/sec_splitpacket.cpp).
//
//===========================================================================//
#include "tier0/platform.h"
#include "core/stdafx.h"
#include "security/bounded_lzss.h"
#include "security/datagram_policy.h"
#include "tier1/net_compress.h"
#include "security_tests.h"
#include "lzss_encoder.h"

static std::vector<uint8> s_Scratch(NET_MAX_DECOMPRESSED_SIZE);

static void PutInt32(std::vector<uint8>& out, int32 nValue)
{
	out.insert(out.end(), reinterpret_cast<const uint8*>(&nValue), reinterpret_cast<const uint8*>(&nValue) + sizeof(nValue));
}

static void PutInt16(std::vector<uint8>& out, int16 nValue)
{
	out.insert(out.end(), reinterpret_cast<const uint8*>(&nValue), reinterpret_cast<const uint8*>(&nValue) + sizeof(nValue));
}

static ENetFramingVerdict Verdict(const std::vector<uint8>& datagram, bool bEncrypted = false)
{
	return Sec_CheckDatagramFraming(datagram.data(), datagram.size(), bEncrypted, s_Scratch.data());
}

static std::vector<uint8> Compressed(const std::vector<uint8>& payload)
{
	std::vector<uint8> datagram;
	PutInt32(datagram, NET_HEADER_COMPRESSEDPACKET);
	const std::vector<uint8> stream = Test_LzssEncode(payload);
	datagram.insert(datagram.end(), stream.begin(), stream.end());
	return datagram;
}

static std::vector<uint8> ZstdCompressed(const std::vector<uint8>& payload)
{
	std::vector<uint8> stream(payload.size());
	size_t nOut = 0;
	Check(NetCompress_EncodeZstd(payload.data(), payload.size(), stream.data(), stream.size(), &nOut), "zstd: encode succeeds");
	stream.resize(nOut);

	std::vector<uint8> datagram;
	PutInt32(datagram, NET_HEADER_COMPRESSEDPACKET);
	datagram.insert(datagram.end(), stream.begin(), stream.end());
	return datagram;
}

static std::vector<uint8> Split(int32 nSequence, int nNumber, int nCount, int nSplitSize, const uint8* pPayload, size_t nPayload)
{
	std::vector<uint8> datagram;
	PutInt32(datagram, NET_HEADER_SPLITPACKET);
	PutInt32(datagram, nSequence);
	PutInt16(datagram, static_cast<int16>((nNumber << 8) | (nCount & 0xFF)));
	PutInt16(datagram, static_cast<int16>(nSplitSize));
	datagram.insert(datagram.end(), pPayload, pPayload + nPayload);
	return datagram;
}

//-----------------------------------------------------------------------------
// Purpose: the datagrams that end NET_ReceiveDatagram's loop are refused;
//          everything a legitimate sender writes passes
//-----------------------------------------------------------------------------
static void NetFraming_TestDatagrams()
{
	const std::vector<uint8> connectionless = { 0xFF, 0xFF, 0xFF, 0xFF, 'H', 'c', 'o', 'n', 0 };
	Check(Verdict(connectionless) == ENetFramingVerdict::ACCEPT, "framing: connectionless passes");

	const std::vector<uint8> netchan = { 0x10, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x00 };
	Check(Verdict(netchan) == ENetFramingVerdict::ACCEPT, "framing: net channel packet passes");

	Check(Verdict({ 0xFD, 0xFF }) == ENetFramingVerdict::TOO_SHORT, "framing: 2-byte datagram refused");

	// The 8-byte datagram of the receive-abort defect: header, no LZSS id.
	const std::vector<uint8> noId = { 0xFD, 0xFF, 0xFF, 0xFF, 'X', 'Y', 'Z', 'W' };
	Check(Verdict(noId) == ENetFramingVerdict::COMPRESSED_BAD_ID, "framing: compressed without LZSS id refused");

	std::vector<uint8> payload(600);
	for (size_t i = 0; i < payload.size(); i++)
		payload[i] = static_cast<uint8>(i % 7);

	const std::vector<uint8> good = Compressed(payload);
	Check(Verdict(good) == ENetFramingVerdict::ACCEPT, "framing: valid compressed datagram passes");

	std::vector<uint8> bigSize = good;
	const int32 nTooBig = static_cast<int32>(NET_MAX_DECOMPRESSED_SIZE + 1);
	memcpy(bigSize.data() + 8, &nTooBig, sizeof(nTooBig));
	Check(Verdict(bigSize) == ENetFramingVerdict::COMPRESSED_BAD_SIZE, "framing: size above 0x40000 refused");

	std::vector<uint8> negative = good;
	const int32 nNegative = -5;
	memcpy(negative.data() + 8, &nNegative, sizeof(nNegative));
	Check(Verdict(negative) == ENetFramingVerdict::COMPRESSED_BAD_SIZE, "framing: negative size refused");

	std::vector<uint8> wrongSize = good;
	const int32 nWrong = 601;
	memcpy(wrongSize.data() + 8, &nWrong, sizeof(nWrong));
	Check(Verdict(wrongSize) == ENetFramingVerdict::COMPRESSED_BAD_BODY, "framing: body not decoding to its size refused");

	std::vector<uint8> truncated = good;
	truncated.resize(truncated.size() - 4);
	Check(Verdict(truncated) == ENetFramingVerdict::COMPRESSED_BAD_BODY, "framing: truncated body refused");

	Check(Verdict(noId, true) == ENetFramingVerdict::ENCRYPTED_TOO_SHORT, "framing: encrypted datagram under 28 bytes refused");
	Check(Verdict(good, true) == ENetFramingVerdict::ACCEPT, "framing: encrypted datagram only length-checked");

	const std::vector<uint8> zstd = ZstdCompressed(payload);
	Check(Verdict(zstd) == ENetFramingVerdict::ACCEPT, "framing: valid Zstd compressed datagram passes");

	std::vector<uint8> zstdWrong = zstd;
	const int32 nWrongZstd = 601;
	memcpy(zstdWrong.data() + 8, &nWrongZstd, sizeof(nWrongZstd));
	Check(Verdict(zstdWrong) == ENetFramingVerdict::COMPRESSED_BAD_BODY, "framing: Zstd body not decoding to its size refused");

	std::vector<uint8> zstdTruncated = zstd;
	zstdTruncated.resize(zstdTruncated.size() - 4);
	Check(Verdict(zstdTruncated) == ENetFramingVerdict::COMPRESSED_BAD_BODY, "framing: truncated Zstd body refused");

	std::vector<uint8> zstdBadId = zstd;
	const int32 nBadId = 0x12345678;
	memcpy(zstdBadId.data() + 4, &nBadId, sizeof(nBadId));
	Check(Verdict(zstdBadId) == ENetFramingVerdict::COMPRESSED_BAD_ID, "framing: compressed with unknown id refused");

	const std::vector<uint8> zstdStream(zstd.begin() + 4, zstd.end());
	std::vector<uint8> decoded(payload.size());
	Check(NetCompress_DecodeZstd(zstdStream.data(), zstdStream.size(), decoded.data(), static_cast<uint32>(decoded.size())) == payload.size()
		&& decoded == payload, "zstd: round trip restores the payload");
	Check(NetCompress_DecodeZstd(zstdStream.data(), zstdStream.size(), decoded.data(), static_cast<uint32>(decoded.size() - 1)) == 0,
		"zstd: output smaller than the declared size refused");
}

//-----------------------------------------------------------------------------
// Purpose: split header fields
//-----------------------------------------------------------------------------
static void NetFraming_TestSplitHeaders()
{
	std::vector<uint8> payload(1188, static_cast<uint8>(0xAB));
	NetSplitHeader_t header;

	std::vector<uint8> first = Split(7, 0, 2, 1188, payload.data(), 1188);
	Check(Sec_ParseSplitHeader(first.data(), first.size(), header) && header.m_nPacketCount == 2, "split: legitimate first fragment parses");
	Check(Verdict(first) == ENetFramingVerdict::ACCEPT, "split: legitimate first fragment passes the filter");

	std::vector<uint8> last = Split(7, 1, 2, 1188, payload.data(), 100);
	Check(Sec_ParseSplitHeader(last.data(), last.size(), header), "split: shorter last fragment parses");

	std::vector<uint8> shortMiddle = Split(7, 0, 2, 1188, payload.data(), 100);
	Check(!Sec_ParseSplitHeader(shortMiddle.data(), shortMiddle.size(), header), "split: short non-last fragment refused");

	std::vector<uint8> numberPastCount = Split(7, 5, 2, 1188, payload.data(), 100);
	Check(!Sec_ParseSplitHeader(numberPastCount.data(), numberPastCount.size(), header), "split: number >= count refused");

	std::vector<uint8> countZero = Split(7, 0, 0, 1188, payload.data(), 100);
	Check(!Sec_ParseSplitHeader(countZero.data(), countZero.size(), header), "split: count 0 refused");

	std::vector<uint8> sizeLow = Split(7, 0, 1, 500, payload.data(), 100);
	Check(!Sec_ParseSplitHeader(sizeLow.data(), sizeLow.size(), header), "split: split size below 564 refused");

	std::vector<uint8> negativeNumber = Split(7, -1, 1, 600, payload.data(), 100);
	Check(!Sec_ParseSplitHeader(negativeNumber.data(), negativeNumber.size(), header), "split: negative number refused");

	std::vector<uint8> headerOnly = Split(7, 0, 1, 600, payload.data(), 0);
	Check(!Sec_ParseSplitHeader(headerOnly.data(), headerOnly.size(), header), "split: header without payload refused");
	Check(Verdict(headerOnly) == ENetFramingVerdict::SPLIT_BAD_HEADER, "split: filter refuses header without payload");
}

//-----------------------------------------------------------------------------
// Purpose: reassembly, sequencing and the bounded sender state
//-----------------------------------------------------------------------------
static void NetFraming_TestReassembly()
{
	CSecSplitReassembler reassembler;
	std::vector<uint8> out(SPLIT_MAX_PACKET_SIZE);
	size_t nOut = 0;

	SplitSender_t sender = {};
	sender.m_nSocket = 1;
	sender.m_Address.type = NA_IP;

	std::vector<uint8> packet(2000);
	for (size_t i = 0; i < packet.size(); i++)
		packet[i] = static_cast<uint8>(i * 13);

	const int nSize = 1188;
	std::vector<uint8> part0 = Split(100, 0, 2, nSize, packet.data(), nSize);
	std::vector<uint8> part1 = Split(100, 1, 2, nSize, packet.data() + nSize, packet.size() - nSize);

	Check(reassembler.Add(sender, part1.data(), part1.size(), 1.0, out.data(), out.size(), nOut) == ESplitResult::INCOMPLETE, "reassembly: last first stays incomplete");
	Check(reassembler.Add(sender, part1.data(), part1.size(), 1.0, out.data(), out.size(), nOut) == ESplitResult::INCOMPLETE, "reassembly: duplicate ignored");
	Check(reassembler.Add(sender, part0.data(), part0.size(), 1.1, out.data(), out.size(), nOut) == ESplitResult::COMPLETE, "reassembly: completes out of order");
	Check(nOut == packet.size() && memcmp(out.data(), packet.data(), packet.size()) == 0, "reassembly: bytes and size");

	// PR 32 item A: a new sequence whose last fragment is missing must not
	// complete with the previous sequence's size and bytes.
	std::vector<uint8> next0 = Split(101, 0, 2, nSize, packet.data(), nSize);
	Check(reassembler.Add(sender, next0.data(), next0.size(), 1.2, out.data(), out.size(), nOut) == ESplitResult::INCOMPLETE, "reassembly: new sequence without its last fragment stays incomplete");

	// A sequence interleaved with another one starts over.
	std::vector<uint8> other1 = Split(102, 1, 2, nSize, packet.data() + nSize, packet.size() - nSize);
	Check(reassembler.Add(sender, other1.data(), other1.size(), 1.3, out.data(), out.size(), nOut) == ESplitResult::INCOMPLETE, "reassembly: switching sequence resets");
	Check(reassembler.Add(sender, next0.data(), next0.size(), 1.3, out.data(), out.size(), nOut) == ESplitResult::INCOMPLETE, "reassembly: stale half of an old sequence does not complete");

	// Staleness: a fragment after more than 2 s starts a new sequence.
	std::vector<uint8> stale0 = Split(200, 0, 2, nSize, packet.data(), nSize);
	std::vector<uint8> stale1 = Split(200, 1, 2, nSize, packet.data() + nSize, packet.size() - nSize);
	reassembler.Add(sender, stale0.data(), stale0.size(), 10.0, out.data(), out.size(), nOut);
	Check(reassembler.Add(sender, stale1.data(), stale1.size(), 12.5, out.data(), out.size(), nOut) == ESplitResult::INCOMPLETE, "reassembly: fragment after 2 s does not complete a stale packet");

	// Same sequence, different shape.
	std::vector<uint8> shape0 = Split(300, 0, 3, nSize, packet.data(), nSize);
	std::vector<uint8> shape1 = Split(300, 1, 2, nSize, packet.data(), nSize);
	reassembler.Add(sender, shape0.data(), shape0.size(), 20.0, out.data(), out.size(), nOut);
	Check(reassembler.Add(sender, shape1.data(), shape1.size(), 20.0, out.data(), out.size(), nOut) == ESplitResult::REJECTED, "reassembly: changed count within a sequence refused");

	// A client that reconnects sends its first split packet with the sequence
	// and shape of the one it was sending before: the old connection's
	// fragments must not complete a packet with the new connection's.
	std::vector<uint8> before(3 * nSize - 40), after(3 * nSize - 40);
	for (size_t i = 0; i < before.size(); i++)
	{
		before[i] = static_cast<uint8>(i * 7);
		after[i] = static_cast<uint8>(i * 11 + 1);
	}
	const size_t nTail = before.size() - 2 * nSize;
	std::vector<uint8> before0 = Split(2, 0, 3, nSize, before.data(), nSize);
	std::vector<uint8> before1 = Split(2, 1, 3, nSize, before.data() + nSize, nSize);
	std::vector<uint8> after0 = Split(2, 0, 3, nSize, after.data(), nSize);
	std::vector<uint8> after1 = Split(2, 1, 3, nSize, after.data() + nSize, nSize);
	std::vector<uint8> after2 = Split(2, 2, 3, nSize, after.data() + 2 * nSize, nTail);
	reassembler.Add(sender, before0.data(), before0.size(), 25.0, out.data(), out.size(), nOut);
	reassembler.Add(sender, before1.data(), before1.size(), 25.0, out.data(), out.size(), nOut);
	reassembler.Add(sender, after0.data(), after0.size(), 25.3, out.data(), out.size(), nOut);
	reassembler.Add(sender, after1.data(), after1.size(), 25.3, out.data(), out.size(), nOut);
	Check(reassembler.Add(sender, after2.data(), after2.size(), 25.6, out.data(), out.size(), nOut) == ESplitResult::COMPLETE
		&& nOut == after.size() && memcmp(out.data(), after.data(), after.size()) == 0, "reassembly: reused sequence delivers the second packet only");

	// The same when the fragment that differs is a shorter last one.
	std::vector<uint8> before2 = Split(3, 2, 3, nSize, before.data() + 2 * nSize, nTail);
	std::vector<uint8> short0 = Split(3, 0, 3, nSize, after.data(), nSize);
	std::vector<uint8> short1 = Split(3, 1, 3, nSize, after.data() + nSize, nSize);
	std::vector<uint8> short2 = Split(3, 2, 3, nSize, before.data() + 2 * nSize, nTail - 1);
	reassembler.Add(sender, before2.data(), before2.size(), 26.0, out.data(), out.size(), nOut);
	reassembler.Add(sender, short2.data(), short2.size(), 26.1, out.data(), out.size(), nOut);
	reassembler.Add(sender, short0.data(), short0.size(), 26.1, out.data(), out.size(), nOut);
	Check(reassembler.Add(sender, short1.data(), short1.size(), 26.1, out.data(), out.size(), nOut) == ESplitResult::COMPLETE
		&& nOut == after.size() - 1, "reassembly: reused sequence with a shorter last fragment takes its size");

	// 128 fragments of 1188 bytes: the largest legitimate packet.
	std::vector<uint8> big(128 * 1188 - 5);
	for (size_t i = 0; i < big.size(); i++)
		big[i] = static_cast<uint8>(i * 31);
	ESplitResult eLast = ESplitResult::REJECTED;
	for (int i = 0; i < 128; i++)
	{
		const size_t nOffset = static_cast<size_t>(i) * 1188;
		const size_t nLength = std::min<size_t>(1188, big.size() - nOffset);
		std::vector<uint8> part = Split(400, i, 128, 1188, big.data() + nOffset, nLength);
		eLast = reassembler.Add(sender, part.data(), part.size(), 30.0, out.data(), out.size(), nOut);
	}
	Check(eLast == ESplitResult::COMPLETE && nOut == big.size() && memcmp(out.data(), big.data(), big.size()) == 0, "reassembly: 128-fragment packet");

	// Sender cap: 10,000 senders (distinct ports) each opening a 128-fragment
	// packet. The stock table would hold 10,000 x 264,060 bytes; this one
	// holds at most 256 senders.
	CSecSplitReassembler flooded;
	std::vector<uint8> open = Split(1, 0, 128, 1188, packet.data(), 1188);
	for (int i = 0; i < 10000; i++)
	{
		SplitSender_t spoofed = {};
		spoofed.m_nSocket = 1;
		spoofed.m_Address.type = NA_IP;
		memcpy(&spoofed.m_Address.port, &i, sizeof(uint16));
		spoofed.m_Address.m_Unknown0016[0] = static_cast<uint8>(i >> 16);
		flooded.Add(spoofed, open.data(), open.size(), 40.0 + i * 0.0001, out.data(), out.size(), nOut);
	}
	Check(flooded.GetSenderCount() == SPLIT_MAX_SENDERS, "reassembly: sender count capped at 256");
	Check(flooded.GetBufferedBytes() <= SPLIT_MAX_SENDERS * 128 * 1188, "reassembly: buffered bytes bounded");
	printf("reassembly: 10,000 senders -> %zu tracked, %zu bytes buffered (stock: 10,000 entries x 264,060 bytes = %llu bytes)\n",
		flooded.GetSenderCount(), flooded.GetBufferedBytes(), 10000ull * 264060ull);
}

void NetFraming_RunTests()
{
	NetFraming_TestDatagrams();
	NetFraming_TestSplitHeaders();
	NetFraming_TestReassembly();
}
