//=============================================================================//
//
// Purpose: SDK datagram framing, source validation and bounded split reassembly; engine-free.
//
//=============================================================================//
#include "core/stdafx.h"
#include "security/datagram_policy.h"
#include "security/bounded_lzss.h"
#include "tier1/net_compress.h"

//-----------------------------------------------------------------------------
// Purpose: the type byte, -1 when there is none
//-----------------------------------------------------------------------------
int Sec_ConnectionlessType(const uint8* const pData, const size_t nSize)
{
	if (!pData || nSize <= CONNECTIONLESS_HEADER_SIZE)
		return -1;

	return pData[CONNECTIONLESS_HEADER_SIZE];
}

//-----------------------------------------------------------------------------
// Purpose: reads a terminated string, truncated like bf_read::ReadString
//-----------------------------------------------------------------------------
bool Sec_ReadConnectionlessString(const uint8* const pData, const size_t nSize, size_t& nOffset, char* const pszOut, const size_t nOutSize)
{
	size_t nLength = 0;

	while (nOffset < nSize)
	{
		const char c = static_cast<char>(pData[nOffset++]);
		if (c == '\0')
		{
			if (nOutSize)
				pszOut[nLength] = '\0';
			return true;
		}

		if (nLength + 1 < nOutSize)
			pszOut[nLength++] = c;
	}

	if (nOutSize)
		pszOut[nLength] = '\0';
	return false;
}

//-----------------------------------------------------------------------------
// Purpose: the platform user id text of a C2S_CONNECT
//-----------------------------------------------------------------------------
bool Sec_ReadConnectPlatformUserId(const uint8* const pData, const size_t nSize, char* const pszOut, const size_t nOutSize)
{
	size_t nOffset = CONNECTIONLESS_HEADER_SIZE + CONNECT_FIXED_FIELDS_SIZE;
	if (nOffset > nSize)
		return false;

	char szSkipped[CONNECT_STRING_BUFFER];
	for (int i = 0; i < CONNECT_PLATFORM_ID_STRING_INDEX; i++)
	{
		if (!Sec_ReadConnectionlessString(pData, nSize, nOffset, szSkipped, sizeof(szSkipped)))
			return false;
	}

	return Sec_ReadConnectionlessString(pData, nSize, nOffset, pszOut, nOutSize);
}

//-----------------------------------------------------------------------------
// Purpose: optional leading '-' followed by 1..20 decimal digits within 64 bits
//          (exact boundary std::stoull at engine.dll+0x135C69 accepts without
//          throwing, including negative derived account-hold ids)
//-----------------------------------------------------------------------------
bool Sec_IsValidPlatformUserId(const char* const pszId)
{
	if (!pszId)
		return false;

	const char* pDigits = pszId;
	if (*pDigits == '-')
		++pDigits;

	const size_t nDigits = strlen(pDigits);
	if (nDigits == 0 || nDigits > PLATFORM_USER_ID_MAX_DIGITS)
		return false;

	for (size_t i = 0; i < nDigits; i++)
	{
		if (pDigits[i] < '0' || pDigits[i] > '9')
			return false;
	}

	errno = 0;
	char* pszEnd = nullptr;
	strtoull(pszId, &pszEnd, 10);
	return errno != ERANGE && pszEnd == pDigits + nDigits;
}

//-----------------------------------------------------------------------------
// Purpose: a level name without path parts
//-----------------------------------------------------------------------------
bool Sec_IsPlainLevelName(const char* const pszName)
{
	const size_t nLength = strlen(pszName);
	if (nLength == 0 || nLength > CONNACCEPT_LEVEL_NAME_MAX)
		return false;

	for (size_t i = 0; i < nLength; i++)
	{
		const char c = pszName[i];
		const bool bAllowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
		if (!bAllowed)
			return false;

		if (c == '.' && i + 1 < nLength && pszName[i + 1] == '.')
			return false;
	}

	return true;
}

bool Sec_IsFromNetAdr(const netadr_t& from, const netadr_t& target)
{
	if (from.IsLoopback())
		return target.IsLoopback() || target.IsLocalhost();

	if (from.GetType() != NA_IP || target.GetType() != NA_IP)
		return false;

	if (from.GetPort() != target.GetPort())
		return false;

	if (from.IsLocalhost() && target.IsLocalhost())
		return true;

	return memcmp(from.ip, target.ip, sizeof(from.ip)) == 0;
}

bool Sec_NormalizeRateLimitKey(const netadr_t& from, netadr_t& out)
{
	out = from;
	if (!from.IsIPv4Mapped())
		return false;

	constexpr size_t IPV4_TAIL_OFFSET = sizeof(from.ip) - sizeof(uint32);
	memmove(out.ip, from.ip + IPV4_TAIL_OFFSET, sizeof(uint32));
	return true;
}

bool CSecConnectDuplicateFilter::IsDuplicate(const netadr_t& from, const double flReceived,
	const void* const pData, const size_t nLength)
{
	if (!pData)
		return false;

	if (m_bValid && flReceived == m_flReceived && nLength == m_nLength
		&& from.CompareAdr(m_From) && memcmp(pData, m_Data, nLength) == 0)
		return true;

	m_bValid = nLength <= MAX_DATAGRAM_BYTES;
	if (m_bValid)
	{
		m_From = from;
		m_flReceived = flReceived;
		m_nLength = nLength;
		memcpy(m_Data, pData, nLength);
	}
	return false;
}

// The wire header has its own asserted layout in common/protocol.h.
constexpr int SPLIT_NUMBER_SHIFT = 8;
constexpr int SPLIT_COUNT_MASK = 0xFF;

static int32 NetFraming_ReadInt32(const uint8* const pData)
{
	int32 nValue;
	memcpy(&nValue, pData, sizeof(nValue));
	return nValue;
}

static int16 NetFraming_ReadInt16(const uint8* const pData)
{
	int16 nValue;
	memcpy(&nValue, pData, sizeof(nValue));
	return nValue;
}

//-----------------------------------------------------------------------------
// Purpose: reads a split packet header; false for fields no sender writes
//-----------------------------------------------------------------------------
bool Sec_ParseSplitHeader(const uint8* const pData, const size_t nSize, NetSplitHeader_t& header)
{
	if (nSize <= NET_SPLIT_HEADER_SIZE || NetFraming_ReadInt32(pData) != NET_HEADER_SPLITPACKET)
		return false;

	const int nNumberCount = NetFraming_ReadInt16(pData + offsetof(SplitPacketWireHeader_t, m_nNumberAndCount));

	header.m_nSequence = NetFraming_ReadInt32(pData + offsetof(SplitPacketWireHeader_t, m_nSequence));
	header.m_nPacketNumber = nNumberCount >> SPLIT_NUMBER_SHIFT; // signed, as the engine reads it
	header.m_nPacketCount = nNumberCount & SPLIT_COUNT_MASK;
	header.m_nSplitSize = NetFraming_ReadInt16(pData + offsetof(SplitPacketWireHeader_t, m_nSplitSize));
	header.m_nPayloadSize = static_cast<int>(nSize - NET_SPLIT_HEADER_SIZE);

	if (header.m_nSplitSize < NET_SPLIT_MIN_SIZE || header.m_nSplitSize > NET_SPLIT_MAX_SIZE)
		return false;

	if (header.m_nPacketCount <= 0 || header.m_nPacketCount > NET_SPLIT_MAX_PACKETS)
		return false;

	if (header.m_nPacketNumber < 0 || header.m_nPacketNumber >= header.m_nPacketCount)
		return false;

	// NET_SendLong cuts the payload into split-size pieces; only the last one
	// is shorter.
	if (header.m_nPayloadSize > header.m_nSplitSize)
		return false;

	if (header.m_nPacketNumber != header.m_nPacketCount - 1 && header.m_nPayloadSize != header.m_nSplitSize)
		return false;

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: checks one datagram's framing
//-----------------------------------------------------------------------------
ENetFramingVerdict Sec_CheckDatagramFraming(const uint8* const pData, const size_t nSize, const bool bEncrypted, uint8* const pScratch)
{
	if (bEncrypted)
		return nSize < NET_ENCRYPTION_OVERHEAD ? ENetFramingVerdict::ENCRYPTED_TOO_SHORT : ENetFramingVerdict::ACCEPT;

	if (nSize < NET_MIN_DATAGRAM_SIZE)
		return ENetFramingVerdict::TOO_SHORT;

	const int32 nHeader = NetFraming_ReadInt32(pData);

	if (nHeader == NET_HEADER_SPLITPACKET)
	{
		NetSplitHeader_t header;
		return Sec_ParseSplitHeader(pData, nSize, header) ? ENetFramingVerdict::ACCEPT : ENetFramingVerdict::SPLIT_BAD_HEADER;
	}

	if (nHeader != NET_HEADER_COMPRESSEDPACKET)
		return ENetFramingVerdict::ACCEPT;

	const uint8* const pStream = pData + NET_COMPRESSED_HEADER_SIZE;
	const size_t nStreamSize = nSize - NET_COMPRESSED_HEADER_SIZE;

	if (nStreamSize < NET_COMPRESS_HEADER_SIZE)
		return ENetFramingVerdict::COMPRESSED_BAD_ID;

	const int32 nStreamId = NetFraming_ReadInt32(pStream);
	// All peers on this protocol emit Zstd exclusively (engine.dll+0x20068E
	// rejects LZSS and breaks out of NET_ReceiveDatagram's loop). Refuse LZSS
	// here so a spoofed LZSS datagram cannot abort a tick's receive loop.
	if (static_cast<uint32>(nStreamId) != NET_COMPRESS_ZSTD_ID)
		return ENetFramingVerdict::COMPRESSED_BAD_ID;

	if (nStreamSize < NET_ZSTD_PREFIX_SIZE)
		return ENetFramingVerdict::COMPRESSED_BAD_ID;

	const int32 nDeclared = NetFraming_ReadInt32(pStream + sizeof(int32));
	if (nDeclared <= 0 || nDeclared > static_cast<int32>(NET_MAX_DECOMPRESSED_SIZE))
		return ENetFramingVerdict::COMPRESSED_BAD_SIZE;

	// The engine decompresses into a buffer of exactly the declared size and
	// requires that size back.
	const uint32 nDecoded = NetCompress_DecodeZstd(pStream, nStreamSize, pScratch, static_cast<uint32>(nDeclared));
	if (nDecoded != static_cast<uint32>(nDeclared))
		return ENetFramingVerdict::COMPRESSED_BAD_BODY;

	return ENetFramingVerdict::ACCEPT;
}

//-----------------------------------------------------------------------------
// Purpose: verdict name for logs and tests
//-----------------------------------------------------------------------------
const char* Sec_NetFramingVerdictName(const ENetFramingVerdict eVerdict)
{
	switch (eVerdict)
	{
	case ENetFramingVerdict::ACCEPT: return "accept";
	case ENetFramingVerdict::TOO_SHORT: return "shorter than a header";
	case ENetFramingVerdict::COMPRESSED_BAD_ID: return "compressed header without ZSTD id";
	case ENetFramingVerdict::COMPRESSED_BAD_SIZE: return "compressed size outside 1..0x40000";
	case ENetFramingVerdict::COMPRESSED_BAD_BODY: return "compressed body does not decode to its size";
	case ENetFramingVerdict::SPLIT_BAD_HEADER: return "split packet header no sender writes";
	case ENetFramingVerdict::ENCRYPTED_TOO_SHORT: return "encrypted datagram shorter than nonce and tag";
	}

	return "unknown";
}

//-----------------------------------------------------------------------------
// Purpose: the sender's entry; a new sender takes a free slot or the least
//          recently used one
//-----------------------------------------------------------------------------
CSecSplitReassembler::Entry_t& CSecSplitReassembler::FindOrCreate(const SplitSender_t& sender, const double flNow)
{
	size_t nOldest = 0;

	for (size_t i = 0; i < m_Entries.size(); i++)
	{
		if (m_Entries[i].m_Sender == sender)
			return m_Entries[i];

		if (m_Entries[i].m_flLastTime < m_Entries[nOldest].m_flLastTime)
			nOldest = i;
	}

	Entry_t* pEntry;
	if (m_Entries.size() < SPLIT_MAX_SENDERS)
	{
		pEntry = &m_Entries.emplace_back();
	}
	else
	{
		pEntry = &m_Entries[nOldest];
	}

	pEntry->m_Sender = sender;
	pEntry->m_flLastTime = flNow;
	pEntry->m_nSequence = 0;
	pEntry->m_nPacketCount = 0; // no sequence yet
	pEntry->m_nSplitSize = 0;
	pEntry->m_nReceived = 0;
	pEntry->m_nTotalSize = 0;
	pEntry->m_Received.reset();
	pEntry->m_Buffer.clear();
	pEntry->m_Buffer.shrink_to_fit();
	return *pEntry;
}

//-----------------------------------------------------------------------------
// Purpose: adds one fragment; copies the packet out when it completes
//-----------------------------------------------------------------------------
ESplitResult CSecSplitReassembler::Add(const SplitSender_t& sender, const uint8* const pData, const size_t nSize, const double flNow,
	uint8* const pOutput, const size_t nOutputCapacity, size_t& nOutputSize)
{
	nOutputSize = 0;

	NetSplitHeader_t header;
	if (!Sec_ParseSplitHeader(pData, nSize, header))
		return ESplitResult::REJECTED;

	Entry_t& entry = FindOrCreate(sender, flNow);

	const bool bStale = flNow - entry.m_flLastTime > SPLIT_STALE_SECONDS;
	bool bNewPacket = entry.m_nPacketCount == 0 || entry.m_nSequence != header.m_nSequence || bStale;

	entry.m_flLastTime = flNow;

	const size_t nNumber = static_cast<size_t>(header.m_nPacketNumber);
	const size_t nPayloadSize = static_cast<size_t>(header.m_nPayloadSize);
	const uint8* const pPayload = pData + NET_SPLIT_HEADER_SIZE;

	if (!bNewPacket)
	{
		if (entry.m_nPacketCount != header.m_nPacketCount || entry.m_nSplitSize != header.m_nSplitSize)
		{
			// Same sequence, different shape: no sender does that.
			entry.m_nPacketCount = 0;
			entry.m_Buffer.clear();
			return ESplitResult::REJECTED;
		}

		if (entry.m_Received.test(nNumber))
		{
			const size_t nStoredOffset = nNumber * static_cast<size_t>(entry.m_nSplitSize);
			const size_t nStoredSize = header.m_nPacketNumber == entry.m_nPacketCount - 1
				? entry.m_nTotalSize - nStoredOffset : static_cast<size_t>(entry.m_nSplitSize);

			if (nStoredSize == nPayloadSize && memcmp(entry.m_Buffer.data() + nStoredOffset, pPayload, nPayloadSize) == 0)
				return ESplitResult::INCOMPLETE; // duplicate

			// Other bytes under a number this sequence already has: the
			// sender began another packet with the same sequence. A client
			// that reconnects does: the signon reply it was sending on the
			// old connection and the first one on the new connection are
			// both sequence 2 and the same shape. Completing one packet
			// from both hands the new connection the old one's packet
			// header, and with it a sequence number that makes the channel
			// drop everything the client sends afterwards.
			bNewPacket = true;
		}
	}

	if (bNewPacket)
	{
		entry.m_nSequence = header.m_nSequence;
		entry.m_nPacketCount = header.m_nPacketCount;
		entry.m_nSplitSize = header.m_nSplitSize;
		entry.m_nReceived = 0;
		entry.m_nTotalSize = 0;
		entry.m_Received.reset();
		entry.m_Buffer.assign(static_cast<size_t>(header.m_nPacketCount) * static_cast<size_t>(header.m_nSplitSize), 0);
	}

	const size_t nOffset = nNumber * static_cast<size_t>(entry.m_nSplitSize);
	memcpy(entry.m_Buffer.data() + nOffset, pPayload, nPayloadSize);

	entry.m_Received.set(nNumber);
	entry.m_nReceived++;

	if (header.m_nPacketNumber == entry.m_nPacketCount - 1)
		entry.m_nTotalSize = nOffset + nPayloadSize;

	if (entry.m_nReceived < entry.m_nPacketCount)
		return ESplitResult::INCOMPLETE;

	const size_t nTotal = entry.m_nTotalSize;
	const bool bFits = nTotal <= nOutputCapacity && nTotal <= SPLIT_MAX_PACKET_SIZE;

	if (bFits)
	{
		memcpy(pOutput, entry.m_Buffer.data(), nTotal);
		nOutputSize = nTotal;
	}

	// The sequence is done either way; the next one starts fresh.
	entry.m_nPacketCount = 0;
	entry.m_Received.reset();
	entry.m_Buffer.clear();
	entry.m_Buffer.shrink_to_fit();

	return bFits ? ESplitResult::COMPLETE : ESplitResult::REJECTED;
}

//-----------------------------------------------------------------------------
// Purpose: bytes held by partial packets
//-----------------------------------------------------------------------------
size_t CSecSplitReassembler::GetBufferedBytes(void) const
{
	size_t nBytes = 0;
	for (const Entry_t& entry : m_Entries)
		nBytes += entry.m_Buffer.capacity();

	return nBytes;
}

static constexpr int IPV4_PARTS = 4;
static constexpr unsigned int IPV4_PART_MAX = 255;
static constexpr int IPV4_PART_MAX_DIGITS = 3;
static constexpr int BITS_PER_BYTE = 8;

bool SecUpnp_ParseIpv4(const char* pszHost, uint32& nIp)
{
	nIp = 0;

	for (int nPart = 0; nPart < IPV4_PARTS; nPart++)
	{
		if (nPart > 0)
		{
			if (*pszHost != '.')
				return false;
			pszHost++;
		}

		unsigned int nValue = 0;
		int nDigits = 0;

		while (*pszHost >= '0' && *pszHost <= '9')
		{
			if (++nDigits > IPV4_PART_MAX_DIGITS)
				return false;
			nValue = nValue * 10 + static_cast<unsigned int>(*pszHost - '0');
			pszHost++;
		}

		// No empty parts, no leading zeros (octal in some parsers).
		if (nDigits == 0 || nValue > IPV4_PART_MAX || (nDigits > 1 && pszHost[-nDigits] == '0'))
			return false;

		nIp = (nIp << BITS_PER_BYTE) | nValue;
	}

	return *pszHost == '\0';
}

bool SecUpnp_AcceptReply(const uint32 nSourceIp, const uint32 nGatewayIp, const char* const pszHost)
{
	uint32 nHostIp;
	return nGatewayIp != 0 && nSourceIp == nGatewayIp && pszHost
		&& SecUpnp_ParseIpv4(pszHost, nHostIp) && nHostIp == nGatewayIp;
}
