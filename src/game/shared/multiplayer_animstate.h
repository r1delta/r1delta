//=============================================================================//
//
// Purpose: Native multiplayer animation state. Source owns this class in
//          game/shared/Multiplayer; this view describes the pinned TFO client.
//          RTTI: client.dll+0xA4FC18, sole base descriptor names this class.
//          Complete vftable: +0x8DABC8..+0x8DAC88 (25 entries), followed by
//          another class's complete-object locator. There is no virtual dtor.
//
//=============================================================================//
#ifndef MULTIPLAYER_ANIMSTATE_H
#define MULTIPLAYER_ANIMSTATE_H

#include "tier0/platform.h"

class C_BaseEntity;
class C_BasePlayer;
class CStudioHdr;

class CMultiPlayerAnimState
{
public:
	CMultiPlayerAnimState() = delete;
	CMultiPlayerAnimState(const CMultiPlayerAnimState&) = delete;
	CMultiPlayerAnimState& operator=(const CMultiPlayerAnimState&) = delete;

	static constexpr size_t PrimaryVirtualCount = 25;

	virtual void ClearAnimationState();                         // 00: 3AA720
	virtual void DoAnimationEvent(int event, int data = 0);      // 01: 3AA770
	virtual int CalcMainActivity();                             // 02: 3AC290
	virtual void Update(float eyeYaw, float eyePitch);           // 03: 3AD1D0
	virtual void Release();                                     // 04: 3AE910
	virtual int TranslateActivity(int desiredActivity);          // 05: 3AC550
	// [INFERENCE] Source names/order and float parameters; the three native
	// setters are separate argument-insensitive ret leaves in this build.
	virtual void SetRunSpeed(float speed);                       // 06: 3AA2C0
	virtual void SetWalkSpeed(float speed);                      // 07: 3AA2D0
	virtual void SetSprintSpeed(float speed);                    // 08: 3AA2E0
	virtual void ShowDebugInfo();                                // 09: 3AB4B0
	virtual void DebugShowAnimState(int startLine);              // 10: 3AEFA0
	virtual void RestartMainSequence();                         // 11: 3AB710
	virtual bool HandleJumping(int& idealActivity);              // 12: 3ABA80
	virtual bool HandleDucking(int& idealActivity);              // 13: 3ABBE0
	virtual bool HandleMoving(int& idealActivity);               // 14: 3AC000
	virtual bool HandleSwimming(int& idealActivity);             // 15: 3ABC40
	virtual bool HandleDying(int& idealActivity);                // 16: 3ABC50
	// Unlike Source's bool* variant, TFO's body uses only this. Its caller at
	// 3AD89A supplies only RCX and consumes the float result in XMM0.
	virtual float CalcMovementPlaybackRate();                   // 17: 3AC630
	virtual bool SetupPoseParameters(CStudioHdr* studio);        // 18: 3ADE50
	virtual void ComputePoseParam_MoveYaw(CStudioHdr* studio);   // 19: 3ADEF0
	virtual void ComputePoseParam_AimPitch(CStudioHdr* studio);  // 20: 3AE010
	virtual void ComputePoseParam_AimYaw(CStudioHdr* studio);    // 21: 3AE090
	virtual void EstimateYaw();                                 // 22: 3ADF00
	virtual float GetCurrentMaxGroundSpeed();                   // 23: 3AC5D0
	virtual void ComputeSequences(CStudioHdr* studio);           // 24: 3AC730

	// Keep the static detour overload after the native virtual sequence: MSVC
	// groups same-name overloads at their first declaration.
	static int CalcMainActivity(CMultiPlayerAnimState* state);

	bool HandleLocalPlayerActivity(int& idealActivity);
	bool HandleWallRunActivity(int& idealActivity);
	bool HandleLanding(int& idealActivity);
	bool IsGroundedForAnim();
	bool HandleSwimmingActivity(int& idealActivity);

	C_BasePlayer* GetBasePlayer() const
	{
		return *reinterpret_cast<C_BasePlayer* const*>(reinterpret_cast<const byte*>(this) + 368);
	}
	C_BaseEntity* GetAnimatingEntity() const
	{
		return *reinterpret_cast<C_BaseEntity* const*>(reinterpret_cast<const byte*>(this) + 376);
	}
	C_BaseEntity* GetTitan() const
	{
		return *reinterpret_cast<C_BaseEntity* const*>(reinterpret_cast<const byte*>(this) + 456);
	}
	bool& GetForceAimYaw()
	{
		return *reinterpret_cast<bool*>(reinterpret_cast<byte*>(this) + 9);
	}
	bool IsWallRunning() const
	{
		return *(reinterpret_cast<const byte*>(this) + 248) != 0;
	}
	void ClearTraversalLandingFlag()
	{
		// CalcMainActivity's traversal branch clears this byte before reading
		// the player's traversal activity. Semantic field name is [INFERENCE].
		*(reinterpret_cast<byte*>(this) + 385) = 0;
	}
	bool HasTitanActivitySuppression() const;

private:
	// Native-owned: prohibit SDK destruction without inventing a virtual slot
	// or declaring an object-size/storage mirror for the opaque state tail.
	~CMultiPlayerAnimState() = delete;
};

#endif // MULTIPLAYER_ANIMSTATE_H
