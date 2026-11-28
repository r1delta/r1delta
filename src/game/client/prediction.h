//=============================================================================//
//
// Purpose: Native-owned Titanfall Online client prediction system.
//
//=============================================================================//
#ifndef PREDICTION_H
#define PREDICTION_H
#ifdef _WIN32
#pragma once
#endif

#include "tier0/platform.h"
#include "mathlib/vector.h"

class C_BasePlayer;
class CUserCmd;
class CMoveData;
class IMoveHelper;
struct PredictionError_t;

// Native RTTI proves CPrediction derives from IPrediction at +0. Its base
// vftable +0x89A480 contains a destructor and 20 purecall entries, ending at
// +0x89A528 (the complete-object locator for CPrediction).
class IPrediction
{
protected:
	virtual ~IPrediction();

public:
	virtual void Init() = 0;
	virtual void Shutdown() = 0;
	virtual void Update(int startFrame, bool validFrame, uint32 incomingAcknowledged,
		int outgoingCommand) = 0;
	virtual void PreEntityPacketReceived(int commandsAcknowledged,
		int currentWorldUpdatePacket, int serverTicksElapsed) = 0;
	virtual void PostEntityPacketReceived() = 0;
	virtual void PostNetworkDataReceived(int commandsAcknowledged,
		bool receivedEntityUpdates) = 0;
	virtual void OnReceivedUncompressedPacket() = 0;
	virtual void Native_256FC0(int slot, float time) = 0;
	virtual void GetViewOrigin(Vector& origin) = 0;
	virtual void SetViewOrigin(Vector& origin) = 0;
	virtual void GetViewAngles(QAngle& angles) = 0;
	virtual void SetViewAngles(QAngle& angles) = 0;
	virtual void GetLocalViewAngles(QAngle& angles) = 0;
	virtual void SetLocalViewAngles(QAngle& angles) = 0;
	virtual void ResetPredictionCounters() = 0;
	virtual void ShutdownPredictables() = 0;
	virtual void ShutdownPredictableEntity(int entityIndex) = 0;
	virtual bool IsPredictableEntity(int entityIndex) = 0;
	virtual int Native_2554E0(PredictionError_t** errors) = 0;
	virtual int CollectPredictableEntityIndices(int** entityIndices) = 0;
};

// client.dll timestamp 0x58E93EDE: complete 32-entry primary vftable +0x89A530.
// This is an engine-owned view, not a constructible SDK prediction implementation.
// In particular, no Source/r5 data tail or sizeof(CPrediction) is an ABI claim.
class CPrediction : public IPrediction
{
protected:
	// 0: +0x2556B0 is a scalar deleting destructor (calls +0x255750 and,
	// when dl & 1, sized delete with 0x1A0). It is NOT an Init entry.
	virtual ~CPrediction();

public:
	virtual void Init();                                                        // 1: 255800
	virtual void Shutdown();                                                    // 2: 255870
	virtual void Update(int startFrame, bool validFrame, uint32 incomingAcknowledged,
		int outgoingCommand);                                                   // 3: 2597B0
	virtual void PreEntityPacketReceived(int commandsAcknowledged,
		int currentWorldUpdatePacket, int serverTicksElapsed);                   // 4: 255CA0
	virtual void PostEntityPacketReceived();                                    // 5: 2561B0
	virtual void PostNetworkDataReceived(int commandsAcknowledged,
		bool receivedEntityUpdates);                                            // 6: 256910
	virtual void OnReceivedUncompressedPacket();                                // 7: 255C80
	// Original name is not recovered. The native body consumes edx and xmm2,
	// storing time at this + 0x104 + 0x58 * slot; it has no stack arguments.
	virtual void Native_256FC0(int slot, float time);                            // 8: 256FC0
	virtual void GetViewOrigin(Vector& origin);                                 // 9: 259FE0
	virtual void SetViewOrigin(Vector& origin);                                 // 10: 25A090
	virtual void GetViewAngles(QAngle& angles);                                 // 11: 25A190
	virtual void SetViewAngles(QAngle& angles);                                 // 12: 25A240
	virtual void GetLocalViewAngles(QAngle& angles);                            // 13: 25A2F0
	virtual void SetLocalViewAngles(QAngle& angles);                            // 14: 25A3A0
	virtual void ResetPredictionCounters();                                     // 15: 255FC0
	virtual void ShutdownPredictables();                                        // 16: 256040
	virtual void ShutdownPredictableEntity(int entityIndex);                    // 17: 255FD0
	virtual bool IsPredictableEntity(int entityIndex);                          // 18: 259F80
	// engine.dll +0xAB99E consumes an output pointer to 8-byte error records,
	// and an int count in eax. Keep the record opaque, not an invented layout.
	virtual int Native_2554E0(PredictionError_t** errors);                       // 19: 2554E0
	virtual int CollectPredictableEntityIndices(int** entityIndices);           // 20: 259E20
	virtual bool InPrediction() const;                                         // 21: 25A460
	virtual bool IsFirstTimePredicted() const;                                 // 22: 259DB0
	virtual int GetLastAcknowledgedCommandNumber() const;                       // 23: 259DE0
	virtual int GetIncomingPacketNumber() const;                               // 24: 25A450
	virtual void CheckMovingGround(C_BasePlayer* player, double frameTime);      // 25: 2576E0
	virtual void RunCommand(C_BasePlayer* player, CUserCmd* cmd,
		IMoveHelper* helper);                                                    // 26: 257860
	virtual void SetupMove(C_BasePlayer* player, CUserCmd* cmd,
		IMoveHelper* helper, CMoveData* move);                                    // 27: 256FE0
	virtual void FinishMove(C_BasePlayer* player, CUserCmd* cmd, CMoveData* move);// 28: 257570
	virtual void SetIdealPitch(int slot, C_BasePlayer* player,
		const Vector& origin, const QAngle& angles, const Vector& viewHeight);    // 29: 257D10
	virtual void CheckError(int slot, C_BasePlayer* player,
		int commandsAcknowledged);                                              // 30: 255880
	virtual void _Update(int slot, bool receivedNewWorld, bool validFrame,
		uint32 incomingAcknowledged, int outgoingCommand);                       // 31: 259AD0

	// Explicit-receiver replacement bodies live in movement_client.cpp. These
	// follow the ENTIRE native sequence so MSVC overload grouping cannot move
	// the native Update/RunCommand/PostNetworkDataReceived virtual entries.
	static void Update(CPrediction* prediction, int slot, bool receivedNewWorld,
		bool validFrame, uint32 acknowledged, int outgoing);
	static void RunCommand(CPrediction* prediction, C_BasePlayer* player,
		CUserCmd* cmd, IMoveHelper* helper);
	static void PostNetworkDataReceived(CPrediction* prediction,
		int commandsAcknowledged, bool receivedEntityUpdates);

	static constexpr size_t PrimaryVirtualCount = 32;

	// ComputeFirstCommandToExecute (+0x258B80) consumes both of these flags.
	// Preserve the int error flag and byte full-reprediction flag separately.
	void ForceReprediction(int slot)
	{
		byte* const split = reinterpret_cast<byte*>(this) + 88 * slot;
		*reinterpret_cast<int*>(split + 208) = 1;
		*(split + 256) = 1;
	}

	CPrediction() = delete;
	CPrediction(const CPrediction&) = delete;
	CPrediction& operator=(const CPrediction&) = delete;
};

#endif // PREDICTION_H
