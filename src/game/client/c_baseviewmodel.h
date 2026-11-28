//=============================================================================//
//
// Purpose: Native-owned TFO client viewmodel entity.
//
//=============================================================================//
#ifndef C_BASEVIEWMODEL_H
#define C_BASEVIEWMODEL_H
#ifdef _WIN32
#pragma once
#endif

#include "tier0/platform.h"
#include "c_baseanimatingoverlay.h"

// Pinned client.dll RTTI proves this complete inheritance chain, including the
// overlay base. The primary table at +0x82D9D8 has 261 entries: the complete 254
// base entries followed by the seven declarations below. Secondary tables are
// IClientRenderable +8/+0x82E658 (33), IClientNetworkable +16/+0x82D940 (18),
// IClientThinkable +24/+0x82E768 (5), IClientModelRenderable +32/+0x82E798 (1).
class C_BaseViewModel : public C_BaseAnimatingOverlay
{
public:
	C_BaseViewModel() = delete;
	C_BaseViewModel(const C_BaseViewModel&) = delete;
	C_BaseViewModel& operator=(const C_BaseViewModel&) = delete;

	static constexpr size_t PrimaryVirtualCount = 261;

	virtual void SendViewModelMatchingSequence(int sequence); // 254: +0xC5220
	virtual void SetWeaponModel(const char* modelName, C_BaseCombatWeapon* weapon); // 255: +0xC4B00
	virtual void AddEffects(int effects); // 256: +0xC4A20 -> +0xABFE0
	virtual void RemoveEffects(int effects); // 257: +0xC4A30

	// [INFERENCE] Respawn's ClearViewModelFX name; +0xC4E10 stops all effects
	// through the entity's particle property and clears +0x2458. Its callers
	// consume no result and the body reads only this: this is the evidenced
	// callable subset, not a claim about erased unused native parameters.
	virtual void ClearViewModelFX(); // 258: +0xC4E10

	virtual int DrawOverriddenViewmodel(C_BaseViewModel* viewModel, const RenderViewSetup* view, int flags, const RenderableInstance_t& instance); // 259: +0x124A00

	// [INFERENCE] Original Source ShouldFlipModel name. The target is the
	// argument-insensitive false leaf (32 C0 C3); no unused arity is inferred.
	virtual bool ShouldFlipModel(); // 260: +0xC4370

	// +0xC5270 is a direct, nonvirtual native method, called by +0xBC710 with
	// this, owner, eye position, eye angles in RCX/RDX/R8/R9 respectively.
	// Keep the replacement static and explicit-receiver, after the native
	// virtual sequence; its implementation belongs to movement presentation.
	static void CalcViewModelView(C_BaseViewModel* viewModel, C_BasePlayer* owner, const Vector* eyePosition, const QAngle* eyeAngles);

	// Native attachment lifecycle, with authored team model/skin selection.
	void UpdateArmsModel();
	void UpdateArmsModelIfNeeded();
	C_BaseAnimating* GetArmsModel();

protected:
	// The existing inherited destructor slot is retained, with SDK deletion
	// prohibited. The unrecovered native data tail is deliberately not mirrored.
	~C_BaseViewModel() override;
};

#endif // C_BASEVIEWMODEL_H
