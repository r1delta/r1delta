//=============================================================================//
// Purpose: TFO connectionless data-block receiver storage.
//=============================================================================//
#ifndef NET_DATABLOCK_H
#define NET_DATABLOCK_H
#pragma once
#include "tier0/platform.h"

class NetDataBlockReceiver
{
public:
	NetDataBlockReceiver() = delete;
protected:
	virtual ~NetDataBlockReceiver(); // native scalar deleting destructor, slot 0
public:
	// Concrete client override +0x632D0 writes opcode 78.
	virtual void SendAcks(uint8 blockId, uint8 cancelId, uint8 fragmentId) = 0;
	NetDataBlockReceiver(const NetDataBlockReceiver&) = delete;
	NetDataBlockReceiver& operator=(const NetDataBlockReceiver&) = delete;

	bool IsReceiving() const { return m_receiving; }
	bool IsBlockReady() const { return m_blockReady; }
	int GetBlockSize() const { return m_blockSize; }

	void* m_context;
	bool m_receiving;
	bool m_blockReady;
	uint8 m_blockId;
	uint8 m_cancelId;
	int m_blockSize;
	int m_numFragments;
	int m_numReceivedFragments;
	double m_receiveStartTime;
	uint8* m_receivedFragments;
	uint8* m_blockData;
};
static_assert(offsetof(NetDataBlockReceiver, m_context) == 0x08);
static_assert(offsetof(NetDataBlockReceiver, m_receiving) == 0x10);
static_assert(offsetof(NetDataBlockReceiver, m_blockReady) == 0x11);
static_assert(offsetof(NetDataBlockReceiver, m_blockId) == 0x12);
static_assert(offsetof(NetDataBlockReceiver, m_cancelId) == 0x13);
static_assert(offsetof(NetDataBlockReceiver, m_blockSize) == 0x14);
static_assert(offsetof(NetDataBlockReceiver, m_numFragments) == 0x18);
static_assert(offsetof(NetDataBlockReceiver, m_numReceivedFragments) == 0x1C);
static_assert(offsetof(NetDataBlockReceiver, m_receiveStartTime) == 0x20);
static_assert(offsetof(NetDataBlockReceiver, m_receivedFragments) == 0x28);
static_assert(offsetof(NetDataBlockReceiver, m_blockData) == 0x30);
static_assert(sizeof(NetDataBlockReceiver) == 0x38);

// Native client-state member: RTTI/table +0x531B70 proves this zero-offset
// concrete subclass, not an embedded instance of the abstract receiver base.
class ClientDataBlockReceiver : public NetDataBlockReceiver
{
public:
	ClientDataBlockReceiver() = delete;
protected:
	~ClientDataBlockReceiver() override;
public:
	void SendAcks(uint8 blockId, uint8 cancelId, uint8 fragmentId) override;
	ClientDataBlockReceiver(const ClientDataBlockReceiver&) = delete;
	ClientDataBlockReceiver& operator=(const ClientDataBlockReceiver&) = delete;
};
static_assert(sizeof(ClientDataBlockReceiver) == 0x38);

class NetDataBlockSender
{
public:
	NetDataBlockSender() = delete;
protected:
	virtual ~NetDataBlockSender(); // native scalar deleting destructor, slot 0
public:
	virtual void SendFragment(uint8 blockId, int blockSize, uint8 cancelId,
		uint8 fragmentId, const uint8* data, int length) = 0;
	NetDataBlockSender(const NetDataBlockSender&) = delete;
	NetDataBlockSender& operator=(const NetDataBlockSender&) = delete;

	void* m_context;
	bool m_sending;
	bool m_badMode;
	uint8 m_blockId;
	uint8 m_cancelId;
	int m_blockSize;
	int m_numFragments;
	int m_numAckedFragments;
	double m_sendBudget;
	double m_currentTime;
	double m_sendStartTime;
	double m_lastAckTime;
	double* m_lastFragmentSendTime;
	uint8* m_ackedFragments;
	uint8* m_blockData;
};

// Raw target RTTI proves the zero-offset base; no derived storage is added.
class ServerDataBlockSender : public NetDataBlockSender
{
public:
	ServerDataBlockSender() = delete;
protected:
	~ServerDataBlockSender() override;
public:
	void SendFragment(uint8 blockId, int blockSize, uint8 cancelId,
		uint8 fragmentId, const uint8* data, int length) override;
	ServerDataBlockSender(const ServerDataBlockSender&) = delete;
	ServerDataBlockSender& operator=(const ServerDataBlockSender&) = delete;
};
static_assert(sizeof(NetDataBlockSender) == 0x58);
static_assert(sizeof(ServerDataBlockSender) == 0x58);
static_assert(offsetof(NetDataBlockSender, m_context) == 0x08);
static_assert(offsetof(NetDataBlockSender, m_sending) == 0x10);
static_assert(offsetof(NetDataBlockSender, m_blockId) == 0x12);
static_assert(offsetof(NetDataBlockSender, m_blockSize) == 0x14);
static_assert(offsetof(NetDataBlockSender, m_numFragments) == 0x18);
static_assert(offsetof(NetDataBlockSender, m_numAckedFragments) == 0x1C);
static_assert(offsetof(NetDataBlockSender, m_sendBudget) == 0x20);
static_assert(offsetof(NetDataBlockSender, m_currentTime) == 0x28);
static_assert(offsetof(NetDataBlockSender, m_sendStartTime) == 0x30);
static_assert(offsetof(NetDataBlockSender, m_lastAckTime) == 0x38);
static_assert(offsetof(NetDataBlockSender, m_lastFragmentSendTime) == 0x40);
static_assert(offsetof(NetDataBlockSender, m_ackedFragments) == 0x48);
static_assert(offsetof(NetDataBlockSender, m_blockData) == 0x50);
#endif // NET_DATABLOCK_H
