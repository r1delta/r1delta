//=============================================================================//
//
// Purpose: STUN (RFC 5389) / TURN (RFC 5766) message codec and its hashes.
//
//=============================================================================//
#ifndef NETWORKSYSTEM_P2P_STUN_H
#define NETWORKSYSTEM_P2P_STUN_H

// Minimal STUN (RFC 5389) / TURN (RFC 5766) message codec, including the
// hashing it needs (MD5 for long-term credential keys, HMAC-SHA1 for
// MESSAGE-INTEGRITY and CRC-32 for FINGERPRINT). Portable, no sockets.

#include <array>
#include "tier0/platform.h"
#include <string>
#include <vector>

#include "networksystem/p2p/p2p_protocol.h"

namespace p2p::stun
{

constexpr uint32 kMagicCookie = 0x2112A442;
constexpr size_t kHeaderSize = 20;

enum Method : uint16
{
	kBinding = 0x001,
	kAllocate = 0x003,
	kRefresh = 0x004,
	kSend = 0x006,
	kData = 0x007,
	kCreatePermission = 0x008,
	kChannelBind = 0x009,
};

enum Class : uint16
{
	kRequest = 0x0000,
	kIndication = 0x0010,
	kSuccess = 0x0100,
	kError = 0x0110,
};

enum Attr : uint16
{
	kMappedAddress = 0x0001,
	kUsername = 0x0006,
	kMessageIntegrity = 0x0008,
	kErrorCode = 0x0009,
	kChannelNumber = 0x000C,
	kLifetime = 0x000D,
	kXorPeerAddress = 0x0012,
	kDataAttr = 0x0013,
	kRealm = 0x0014,
	kNonce = 0x0015,
	kXorRelayedAddress = 0x0016,
	kRequestedTransport = 0x0019,
	kXorMappedAddress = 0x0020,
	kSoftware = 0x8022,
	kFingerprint = 0x8028,
};

using TxId = std::array<uint8, 12>;

// --- hashing ---------------------------------------------------------------
std::array<uint8, 16> Md5(const uint8* data, size_t size);
std::array<uint8, 20> Sha1(const uint8* data, size_t size);
std::array<uint8, 20> HmacSha1(const uint8* key, size_t keySize, const uint8* data, size_t size);
uint32 Crc32(const uint8* data, size_t size);

// MD5(username ":" realm ":" password), the TURN long-term credential key.
std::vector<uint8> LongTermKey(const std::string& username, const std::string& realm, const std::string& password);

// --- building --------------------------------------------------------------
class MessageBuilder
{
public:
	MessageBuilder(uint16 method, uint16 messageClass, const TxId& tx);

	void AddAttr(uint16 type, const uint8* data, size_t size);
	void AddString(uint16 type, const std::string& value);
	void AddU32(uint16 type, uint32 value);
	void AddXorAddress(uint16 type, const Ipv4Endpoint& endpoint);
	void AddRequestedTransportUdp();
	void AddChannelNumber(uint16 channel);
	// Must be added after every other attribute except FINGERPRINT.
	void AddIntegrity(const std::vector<uint8>& key);
	void AddFingerprint();

	const std::vector<uint8>& Bytes() const { return m_buf; }

private:
	void SetLength(size_t attributeBytes);

	std::vector<uint8> m_buf;
};

// --- parsing ---------------------------------------------------------------
struct Attribute
{
	uint16 type = 0;
	size_t offset = 0; // offset of the attribute header inside the message
	size_t size = 0;   // value size (without padding)
};

class Message
{
public:
	bool Parse(const uint8* data, size_t size);

	uint16 GetMethod() const { return m_method; }
	uint16 GetClass() const { return m_class; }
	const TxId& GetTx() const { return m_tx; }

	const Attribute* Find(uint16 type) const;
	const uint8* Value(const Attribute& attr) const { return m_bytes.data() + attr.offset + 4; }

	bool GetXorAddress(uint16 type, Ipv4Endpoint& out) const;
	bool GetString(uint16 type, std::string& out) const;
	bool GetU32(uint16 type, uint32& out) const;
	bool GetErrorCode(int& code, std::string& reason) const;
	bool GetData(const uint8*& data, size_t& size) const;

	bool VerifyIntegrity(const std::vector<uint8>& key) const;
	bool VerifyFingerprint() const;

private:
	std::vector<uint8> m_bytes;
	std::vector<Attribute> m_attrs;
	uint16 m_method = 0;
	uint16 m_class = 0;
	TxId m_tx{};
};

// First two bits zero + magic cookie.
bool LooksLikeStun(const uint8* data, size_t size);

// --- ChannelData -----------------------------------------------------------
constexpr uint16 kMinChannel = 0x4000;
constexpr uint16 kMaxChannel = 0x7FFE;

bool LooksLikeChannelData(const uint8* data, size_t size);
std::vector<uint8> BuildChannelData(uint16 channel, const uint8* data, size_t size);
bool ParseChannelData(const uint8* data, size_t size, uint16& channel, const uint8*& payload, size_t& payloadSize);

} // namespace p2p::stun

#endif // NETWORKSYSTEM_P2P_STUN_H
