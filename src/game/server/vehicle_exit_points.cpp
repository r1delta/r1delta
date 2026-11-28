//=============================================================================//
//
// Purpose: Driveable vehicle exit points: the end of each exit animation is
//          read from the pose of that animation alone, and the driver gets
//          out standing on the ground below it.
//
// CBaseServerVehicle caches, for each exit animation, where the driver's eyes
// are at its end (CacheEntryExitPoints, on the first entry). The exit picks
// the animation whose cached point is clear and leaves the driver there
// (GetExitAnimToUse, HandleEntryExitFinish). The cache reads the attachment
// after switching the vehicle to that sequence at cycle 1.0, as SDK 2007 did.
// TFO's server bone setup, unlike SDK 2007's, blends sequence changes: it
// keeps the previous sequence as a transition layer that fades out over the
// sequences' fade time, starting at full weight. So the query saw the idle
// pose, and every exit point was the seat: the exit view went out with the
// animation, then the driver was put back in the seat, inside the vehicle.
// The query runs with interpolation off, which bone setup takes as a
// sequence change without a transition, and the vehicle's transition state
// is put back afterwards, so the query leaves no trace in its animation.
//
// GetExitAnimToUse sweeps the player hull down through each exit point, from
// vehicle_exit_groundDist above it to as far below, skips points where it
// starts in solid, and checks a line from the eyes to where the sweep ended.
// SDK 2007 swept from 64 above and left the driver where the sweep ended.
// TFO sweeps from 256 above, so an overhang above an open exit rejects it
// and a ledge beside the vehicle takes the driver on top, and it keeps the
// point the sweep started from (the animation's eye point less the view
// offset), which on rising ground is inside the ground and leaves the driver
// stuck there. The default is SDK 2007's 64 and the trace end is kept again.
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/baseanimating.h"
#include "const.h"

class CBaseServerVehicle;

#include <cstring>

// SDK 2007's exit ground sweep distance, padded to the four bytes the
// convar's initializer copies from its default string.
static const char s_szExitGroundDistDefault[4] = "64";

// CBaseServerVehicle::m_pVehicle (the vehicle entity).
constexpr ptrdiff_t SERVERVEHICLE_VEHICLE_ENTITY_OFFSET = 0x48;

// CBaseEntity::m_fEffects; bone setup interpolates sequence changes unless
// EF_NOINTERP is set.
constexpr ptrdiff_t ENTITY_EFFECTS_OFFSET = 0xD0;

// CBaseAnimating's sequence transitioner (current sequence, cycle and time,
// up to three fading transition layers and their count), and the new
// sequence parity pair bone setup consumes.
constexpr ptrdiff_t ANIMATING_SEQUENCE_TRANSITIONER_OFFSET = 0x680;
constexpr size_t ANIMATING_SEQUENCE_TRANSITIONER_SIZE = 0x178;
constexpr ptrdiff_t ANIMATING_PREV_NEW_SEQUENCE_PARITY_OFFSET = 0x880;

//-----------------------------------------------------------------------------
// Purpose: the attachment at the end of the queried sequence, without the
//          transition from the vehicle's current sequence
//-----------------------------------------------------------------------------
DECLARE_HOOK(VehicleGetLocalAttachmentAtTime,
	"server_local.dll + 0x26EA70 : 48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 70 48 8B 49 48 41 8B F8 8B F2",
	[](auto& hook, CBaseServerVehicle* thisptr, int nQuerySequence, int nAttachmentIndex, float flCyclePoint,
		Vector* pOriginOut, QAngle* pAnglesOut) -> bool
{
	CBaseEntity* const pVehicle = *reinterpret_cast<CBaseEntity**>(reinterpret_cast<uint8*>(thisptr) + SERVERVEHICLE_VEHICLE_ENTITY_OFFSET);
	uint8* const pAnimating = pVehicle ? reinterpret_cast<uint8*>(pVehicle->GetBaseAnimating()) : nullptr;
	if (!pAnimating)
		return hook.Original(thisptr, nQuerySequence, nAttachmentIndex, flCyclePoint, pOriginOut, pAnglesOut);

	uint8 savedTransitioner[ANIMATING_SEQUENCE_TRANSITIONER_SIZE];
	memcpy(savedTransitioner, pAnimating + ANIMATING_SEQUENCE_TRANSITIONER_OFFSET, sizeof(savedTransitioner));
	int* const pPrevNewSequenceParity = reinterpret_cast<int*>(pAnimating + ANIMATING_PREV_NEW_SEQUENCE_PARITY_OFFSET);
	const int nSavedPrevNewSequenceParity = *pPrevNewSequenceParity;
	int* const pEffects = reinterpret_cast<int*>(pAnimating + ENTITY_EFFECTS_OFFSET);
	const int nSavedEffects = *pEffects;

	*pEffects = nSavedEffects | EF_NOINTERP;
	const bool bResult = hook.Original(thisptr, nQuerySequence, nAttachmentIndex, flCyclePoint, pOriginOut, pAnglesOut);
	*pEffects = nSavedEffects;

	*pPrevNewSequenceParity = nSavedPrevNewSequenceParity;
	memcpy(pAnimating + ANIMATING_SEQUENCE_TRANSITIONER_OFFSET, savedTransitioner, sizeof(savedTransitioner));
	return bResult;
});

ON_DLL_LOAD("server_local.dll", VehicleExitPoints, [](CModule&)
{
	const CMemory traceEndCopy = Module_CheckedRVA(g_ServerDll, 0x27057F,
		"F3 0F 10 85 A0 00 00 00 F3 0F 11 45 A8 F3 0F 10 8D A4 00 00 00 F3 0F 11 4D AC F3 0F 10 85 A8 00 00 00 F3 0F 11 45 B0");
	const CMemory stockDefault = Module_CheckedRVA(g_ServerDll, 0x7D9CEC, "32 35 36 00");
		// The exit point loop holds the point in xmm7, xmm8 and xmm10 and
		// copies it to the best exit when the checks pass; the trace end
		// position is only copied to the line-of-sight locals (x, y, z with
		// xmm0 and xmm1, which are dead after). Copy it to those locals
		// through xmm7, xmm8 and xmm10 instead, so the best exit is the trace
		// end. Iterations reload the three registers before using them.
		traceEndCopy.Patch({
			0xF2, 0x0F, 0x10, 0xBD, 0xA0, 0x00, 0x00, 0x00,       // movsd  xmm7, [rbp+0A0h]  (end x, y)
			0xF2, 0x0F, 0x11, 0x7D, 0xA8,                         // movsd  [rbp-58h], xmm7
			0x66, 0x44, 0x0F, 0x70, 0xC7, 0x55,                   // pshufd xmm8, xmm7, 55h   (end y)
			0xF3, 0x44, 0x0F, 0x10, 0x95, 0xA8, 0x00, 0x00, 0x00, // movss  xmm10, [rbp+0A8h] (end z)
			0xF3, 0x44, 0x0F, 0x11, 0x55, 0xB0,                   // movss  [rbp-50h], xmm10
			0x0F, 0x1F, 0x44, 0x00, 0x00                          // nop
		});

		// The convar is registered after the configs ran (it is not known
		// at Host_Init's end either), so its default is what applies.
		const char** const ppszDefault = g_ServerDll.Offset(0xB3B6F8).RCast<const char**>();
		if (reinterpret_cast<uintp>(*ppszDefault) != stockDefault.GetPtr())
			Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "vehicle_exit_groundDist: default string pointer at %p is %p, expected %p\n",
				ppszDefault, *ppszDefault, reinterpret_cast<void*>(stockDefault.GetPtr()));
		*ppszDefault = s_szExitGroundDistDefault;
});
