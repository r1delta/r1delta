// Pinned Titanfall Online 2017 native interface recovery.
// TFO-specific protocol: no equivalent Source 2013 declaration.
#ifndef TFOMSGHANDLER_H
#define TFOMSGHANDLER_H
#pragma once
#include "tier0/platform.h"

class TFOBasePacketHandler;

// Engine ITFOMsgHandler +55B148 and TFOMsgHandler +55B728 each have 56 slots.
// Semantic names are [INFERENCE] where original declarations are unavailable;
// payload identity comes from native header writes, calling UI RTTI and logs.
// All send entries receive mutable storage: native code writes the packet header.
class ITFOMsgHandler
{
protected:
	virtual ~ITFOMsgHandler() = default; // 0

public:
	virtual void Initialize() = 0;
	virtual void Shutdown() = 0;
	virtual bool Connect() = 0;
	virtual bool Disconnect() = 0;
	virtual bool ProcessPacket() = 0; // Drains the native transport's receive queue.
	virtual TFOBasePacketHandler* GetPacketHandler(uint16 opcode) = 0;
	virtual bool CheckPacketHandler(void* unused, uint16 opcode) = 0;
	virtual bool ConsumePacketHandler(void* unused, uint16 opcode) = 0;

	// [INFERENCE] Names from the adjacent packet-control family, NOT original
	// symbols. These are deliberately minimal callable no-argument contracts:
	// +130430 only clears EAX; +130440/+130450 only clear AL. No argument is
	// observed and original erased signatures/argument counts are unrecoverable.
	// The no-argument calls are safe because those native bodies read no input.
	virtual int GetPendingPacketCount() = 0; // 9
	virtual bool HasPendingPackets() = 0; // 10
	virtual bool HasPacketError() = 0; // 11

	virtual void MarkPacketReceived(int opcode) = 0;
	virtual void ResetError() = 0;
	virtual bool IsConnected() = 0;
	virtual uint8* GetMatchRecord() = 0;
	virtual void CacheMatchRecord(const uint8* record) = 0;
	virtual void ClearMatchRecord() = 0;
	virtual void SendMatchInfoRequest() = 0;

	// [INFERENCE] Host-control operation names: native opcode/size are proven,
	// semantic labels are best guesses when there is no named protocol caller.
	virtual void SendHostHeartbeat(uint8* packet) = 0; // 19: 1324 / 4
	virtual void SendHostPlayerEnter(uint8* packet) = 0; // 20: 1321 / 13
	virtual void SendHostMatchInfoRequest(uint8* packet) = 0; // 21: 1314 / 8
	virtual void SendClientReady(uint8* packet) = 0; // 22: 1306 / 8
	virtual void SendHostPlayerLeave(uint8* packet) = 0; // 23: 1304 / 17
	virtual void SendMatchRecord(uint8* packet) = 0; // 24: 1307 / 1021
	virtual void SendHostPlayerStatus(uint8* packet) = 0; // 25: 1313 / 17
	virtual void SendHostGameStarted(uint8* packet) = 0; // 26: 1305 / 13
	virtual void SendHostRegister(uint8* packet) = 0; // 27: 1301 / 12

	// Client-facing protocol names follow native log strings and requestor RTTI;
	// original C++ Send spelling remains [INFERENCE], not a claimed source name.
	virtual void SendQuickMatchPlayerReady(uint8* packet) = 0; // 28: 1409 / 24
	virtual void SendSellTitanItem(uint8* packet) = 0; // 29: 2009 / 12
	virtual void SendUpgradeTitan(uint8* packet) = 0; // 30: 2017 / 12
	virtual void SendUnlockTitan(uint8* packet) = 0; // 31: 2016 / 12
	virtual void SendChangeTitanName(uint8* packet) = 0; // 32: 2019 / 112
	virtual void SendChangePilotPresetName(uint8* packet) = 0; // 33: 2018 / 108
	virtual void SendEquipTitanItem(uint8* packet) = 0; // 34: 2013 / 20
	virtual void SendUnequipTitanItem(uint8* packet) = 0; // 35: 2011 / 21
	virtual void SendEquipPilotItem(uint8* packet) = 0; // 36: 2012 / 13
	virtual void SendUnequipPilotItem(uint8* packet) = 0; // 37: 2010 / 14
	virtual void SendWhisper(uint8* packet) = 0; // 38: 2026 / 644
	virtual void SendChat(uint8* packet) = 0; // 39: 2025 / 516
	virtual void SendCombatPractice(uint8* packet) = 0; // 40: 2024 / 8
	virtual void SendLogin(uint8* packet) = 0; // 41: 2006 / 4143
	virtual void SendGameLeave(uint8* packet) = 0; // 42: 1405 / 25
	virtual void SendQuickMatchCancel(uint8* packet) = 0; // 43: 1402 / 4
	virtual void SendQuickMatchAsk(uint8* packet) = 0; // 44: 1400 / 26
	virtual void SendTutorialCompleted(uint8* packet) = 0; // 45: 2005 / 13
	virtual void SendCheckTutorial(uint8* packet) = 0; // 46: 2004 / 12
	virtual void SendMakeCallsign(uint8* packet) = 0; // 47: 2003 / 140
	virtual void SendCheckTutorialNeeded(uint8* packet) = 0; // 48: 2002 / 16
	virtual void SendShowCreateRoom(uint8* packet) = 0; // 49: 2023 / 4
	virtual void SendQuitGame(uint8* packet) = 0; // 50: 2022 / 4
	virtual void SendPlayerStatus(uint8* packet) = 0; // 51: 2021 / 14
	virtual void SendUpdateRoom(uint8* packet) = 0; // 52: 1602 / 40
	virtual void SendEnterMatch(uint8* packet) = 0; // 53: 1606 / 25
	virtual void SendJoinMatch(uint8* packet) = 0; // 54: 1603 / 153
	virtual void SendOpenMatch(uint8* packet) = 0; // 55: 1600 / 151

protected:
	ITFOMsgHandler() = delete;
	ITFOMsgHandler(const ITFOMsgHandler&) = delete;
	ITFOMsgHandler& operator=(const ITFOMsgHandler&) = delete;
};

#endif // TFOMSGHANDLER_H
