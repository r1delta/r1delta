//=============================================================================//
//
// Purpose: Engine and gear sounds of driveable vehicles: the looping half of
//          the SDK 2007 vehicle sound state machine, which TFO dropped.
//
// A vehicle script's "vehicle_sounds" block names a sound for each engine
// state (start, idle, each gear, slowdown, turbo, reverse). SDK 2007's
// CBaseServerVehicle played the current state's sound as a looping sound patch
// and stopped it when the state changed. TFO kept the state machine and its
// one-shot sounds (shutdown, start and stall in water) but removed the sound
// patches, so a running engine was silent. Each state's sound is played here
// with the vehicle's EmitSound, which loops when the alias has the "loop" flag,
// and stopped with StopSound. The SDK faded the old sound out over 0.25 s;
// StopSound cuts it.
//
// HL2's vehicle sounds are a one-shot intro followed by a loop, which TFO's
// mixer cannot play from one file (it loops a whole sound only); the addon
// ships them split. When alias X has an alias
// X_intro, X_intro is emitted at once and X, the loop, is emitted in the same
// frame with a start delay of the intro's play time: every client starts it by
// its own clock, so the seam holds whatever the network does, and a state
// change stops both (StopSound also drops a start that is still pending).
// docs/re/server_features.md, "Vehicle engine sounds".
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/vehicle_engine_sounds.h"
#include "game/server/vehicle_sound_log.h"
#include "game/server/vehicle_sound_state.h"
#include "game/server/baseentity.h"

class CBaseServerVehicle;
#include "engine/host.h"
#include "engine/audio/sound_main_server.h"
#include "tier1/convar.h"

// sound_states of SDK 2007 (vehicle_sounds.h); TFO's state machine uses the
// same values.
enum class VehicleSoundState : int
{
	None = 0,
	Shutdown,
	ShutdownWater,
	StartWater,
	StartIdle,
	Idle,
	Gear0,
	Gear1,
	Gear2,
	Gear3,
	Gear4,
	Slowdown,
	SlowdownHighSpeed,
	Gear0Resume,
	Gear1Resume,
	Gear2Resume,
	Gear3Resume,
	Gear4Resume,
	Turbo,
	Reverse,
	Count
};

// CBaseServerVehicle: m_pVehicle, m_vehicleSounds.iszStateSounds[SS_NUM_STATES]
// (const char*), m_iSoundGear and m_soundState.
constexpr ptrdiff_t SERVERVEHICLE_VEHICLE_OFFSET = 0x48;
constexpr ptrdiff_t SERVERVEHICLE_STATE_SOUNDS_OFFSET = 0x160;
constexpr ptrdiff_t SERVERVEHICLE_SOUND_GEAR_OFFSET = 0x254;
constexpr ptrdiff_t SERVERVEHICLE_SOUND_STATE_OFFSET = 0x25C;

// Slowing down from this sound gear up plays the high-speed slowdown sound.
constexpr int SLOWDOWN_HIGHSPEED_MIN_GEAR = 2;

// The alias played once before loop alias X is X + this.
constexpr char VEHICLE_INTRO_SUFFIX[] = "_intro";

constexpr double SECONDS_TO_MS = 1000.0;

// Server main thread only; cleared on server level shutdown.
static CVehicleSoundTracker s_Tracker;

static double VehicleSounds_Time()
{
	static double(*const s_pfnPlatFloatTime)() = g_Tier0Dll.GetExportedSymbol("Plat_FloatTime").RCast<double(*)()>();

	if (!s_pfnPlatFloatTime)
		Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "tier0 does not export Plat_FloatTime\n");

	return s_pfnPlatFloatTime();
}

static bool VehicleSounds_Debug()
{
	return g_pVehicleSoundDebugConVar && g_pVehicleSoundDebugConVar->GetInt() > 0;
}

template <typename T>
static T VehicleSounds_Field(const void* const pServerVehicle, const ptrdiff_t nOffset)
{
	return *reinterpret_cast<const T*>(static_cast<const uint8*>(pServerVehicle) + nOffset);
}

static const char* VehicleSounds_StateAlias(const void* const pServerVehicle, const VehicleSoundState state)
{
	const char* const* const ppszStateSounds = reinterpret_cast<const char* const*>(
		static_cast<const uint8*>(pServerVehicle) + SERVERVEHICLE_STATE_SOUNDS_OFFSET);
	const char* const pszAlias = ppszStateSounds[static_cast<int>(state)];
	return pszAlias && pszAlias[0] ? pszAlias : nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: the sound the state loops (SoundState_OnNewState of SDK 2007);
//          null for the states that play a one-shot sound or none
//-----------------------------------------------------------------------------
static const char* VehicleSounds_LoopAlias(const void* const pServerVehicle)
{
	const int nState = VehicleSounds_Field<int>(pServerVehicle, SERVERVEHICLE_SOUND_STATE_OFFSET);
	if (nState < 0 || nState >= static_cast<int>(VehicleSoundState::Count))
		Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "Vehicle sound state %d of %p is not one of the %d states\n", nState, pServerVehicle, static_cast<int>(VehicleSoundState::Count));

	const VehicleSoundState state = static_cast<VehicleSoundState>(nState);
	switch (state)
	{
	case VehicleSoundState::None:
	case VehicleSoundState::Shutdown:
	case VehicleSoundState::ShutdownWater:
	case VehicleSoundState::StartWater:
		return nullptr;
	case VehicleSoundState::Slowdown:
	case VehicleSoundState::SlowdownHighSpeed:
		return VehicleSounds_StateAlias(pServerVehicle,
			VehicleSounds_Field<int>(pServerVehicle, SERVERVEHICLE_SOUND_GEAR_OFFSET) < SLOWDOWN_HIGHSPEED_MIN_GEAR
				? VehicleSoundState::Slowdown : VehicleSoundState::SlowdownHighSpeed);
	default:
		return VehicleSounds_StateAlias(pServerVehicle, state);
	}
}

//-----------------------------------------------------------------------------
// Purpose: stops what the vehicle plays for its state: the intro, and the loop
//          even when it has not started yet
//-----------------------------------------------------------------------------
static void VehicleSounds_StopLoop(void* const pServerVehicle)
{
	const VehicleSoundStop_t stopped = s_Tracker.Stop(pServerVehicle);
	if (!stopped.m_bHadSound)
		return;

	CBaseEntity* const pVehicle = VehicleSounds_Field<CBaseEntity*>(pServerVehicle, SERVERVEHICLE_VEHICLE_OFFSET);

	if (VehicleSounds_Debug() && !stopped.m_svIntro.empty())
	{
		const double flElapsed = VehicleSounds_Time() - stopped.m_flIntroStart;

		if (flElapsed < stopped.m_flIntroLength)
		{
			Msg(eDLL_T::SERVER, "Vehicle %p stops %s %.0f ms into its %.0f ms intro %s: the loop never starts\n", pServerVehicle,
				stopped.m_svLoop.c_str(), flElapsed * SECONDS_TO_MS, stopped.m_flIntroLength * SECONDS_TO_MS, stopped.m_svIntro.c_str());
		}
	}

	if (!pVehicle)
		return;

	pVehicle->StopSound(stopped.m_svLoop.c_str());

	if (!stopped.m_svIntro.empty())
		pVehicle->StopSound(stopped.m_svIntro.c_str());

	VehicleSoundLog_OnLoopStop(pVehicle, stopped.m_svLoop.c_str(), stopped.m_svIntro.empty() ? nullptr : stopped.m_svIntro.c_str());
}

//-----------------------------------------------------------------------------
// Purpose: the loop a vehicle entity plays for its sound state, or null
//-----------------------------------------------------------------------------
const char* VehicleSounds_GetPlayingLoop(const void* const pVehicle)
{
	return s_Tracker.GetPlayingLoop(pVehicle);
}

//-----------------------------------------------------------------------------
// Purpose: forgets all tracked vehicle loops at level shutdown
//-----------------------------------------------------------------------------
void VehicleSounds_OnLevelShutdown()
{
	s_Tracker.Clear();
}

//-----------------------------------------------------------------------------
// Purpose: plays the state's loop, behind its intro when the alias has one
//-----------------------------------------------------------------------------
static void VehicleSounds_StartLoop(void* const pServerVehicle, const char* const pszLoop)
{
	CBaseEntity* const pVehicle = VehicleSounds_Field<CBaseEntity*>(pServerVehicle, SERVERVEHICLE_VEHICLE_OFFSET);
	if (!pVehicle || !pszLoop || !pszLoop[0])
		return;

	// SoundAlias_GetPlayTime warns when the intro alias exists but its file
	// cannot be read; the loop then plays alone.
	const std::string svIntro = std::string(pszLoop) + VEHICLE_INTRO_SUFFIX;
	float flIntroLength = 0.0f;

	if (SoundAlias_GetPlayTime(svIntro.c_str(), flIntroLength) != SoundAliasTime_t::OK || flIntroLength <= 0.0f)
	{
		s_Tracker.RecordStart(pServerVehicle, pVehicle, pszLoop, "", 0.0, 0.0);
		pVehicle->ScriptEmitSound(pszLoop);
		VehicleSoundLog_OnLoopStart(pVehicle, pszLoop, nullptr, 0.0f);

		if (VehicleSounds_Debug())
			Msg(eDLL_T::SERVER, "Vehicle %p loop %s starts\n", pServerVehicle, pszLoop);

		return;
	}

	s_Tracker.RecordStart(pServerVehicle, pVehicle, pszLoop, svIntro, VehicleSounds_Time(), flIntroLength);

	pVehicle->ScriptEmitSound(svIntro.c_str());

	SoundAlias_SetEmitDelay(flIntroLength);
	pVehicle->ScriptEmitSound(pszLoop);
	SoundAlias_SetEmitDelay(0.0f);
	VehicleSoundLog_OnLoopStart(pVehicle, pszLoop, svIntro.c_str(), flIntroLength);

	if (VehicleSounds_Debug())
	{
		Msg(eDLL_T::SERVER, "Vehicle %p intro %s starts, %.0f ms; loop %s follows\n", pServerVehicle,
			svIntro.c_str(), flIntroLength * SECONDS_TO_MS, pszLoop);
	}
}

//-----------------------------------------------------------------------------
// Purpose: with g_debug_vehiclesound, reports when each loop that waited for
//          its intro is due to start
//-----------------------------------------------------------------------------
static void VehicleSounds_Frame(const double flRealTime)
{
	if (s_Tracker.Empty() || !VehicleSounds_Debug())
		return;

	for (auto& [pServerVehicle, sound] : s_Tracker.Entries())
	{
		if (sound.m_bLoopLogged || sound.m_svIntro.empty() || flRealTime < sound.m_flIntroStart + sound.m_flIntroLength)
			continue;

		sound.m_bLoopLogged = true;
		Msg(eDLL_T::SERVER, "Vehicle %p loop %s starts, %.0f ms after its intro (intro %.0f ms)\n", pServerVehicle, sound.m_svLoop.c_str(),
			(flRealTime - sound.m_flIntroStart) * SECONDS_TO_MS, sound.m_flIntroLength * SECONDS_TO_MS);
	}
}

//-----------------------------------------------------------------------------
// Purpose: switches the looping sound to the new state's, keeping it when the
//          state loops the same alias, then plays the stock one-shot sounds
//-----------------------------------------------------------------------------
DECLARE_HOOK(VehicleSoundStateOnNewState,
	"server_local.dll + 0x271A40 : 40 53 48 83 EC 20 48 8B D9 48 63 89 5C 02 00 00 8D 41 FF 83 F8 12",
	[](auto& hook, CBaseServerVehicle* const thisptr) -> void
{
	const char* const pszLoop = VehicleSounds_LoopAlias(thisptr);
	const VehicleSoundEntry_t* const pPlaying = s_Tracker.Find(thisptr);
	const bool bSameLoop = s_Tracker.IsSameLoop(thisptr, pszLoop);

	if (VehicleSounds_Debug())
	{
		Msg(eDLL_T::SERVER, "Vehicle %p sound state %d: loop %s -> %s\n", thisptr,
			VehicleSounds_Field<int>(thisptr, SERVERVEHICLE_SOUND_STATE_OFFSET),
			pPlaying ? pPlaying->m_svLoop.c_str() : "none", pszLoop ? pszLoop : "none");
	}

	if (!bSameLoop)
	{
		VehicleSounds_StopLoop(thisptr);

		if (pszLoop)
			VehicleSounds_StartLoop(thisptr, pszLoop);
	}

	hook.Original(thisptr);
});

//-----------------------------------------------------------------------------
// Purpose: stops any leftover loop before SoundStart resets m_soundState to 0
//          so re-entering without an intervening SoundShutdown restarts cleanly
//-----------------------------------------------------------------------------
DECLARE_HOOK(VehicleSoundStart,
	"server_local.dll + 0x271AE0 : 40 53 48 83 EC 40 48 8B 01 48 8B D9 48 8B 90 80 02 00 00",
	[](auto& hook, CBaseServerVehicle* const thisptr) -> void
{
	VehicleSounds_StopLoop(thisptr);
	hook.Original(thisptr);
});

//-----------------------------------------------------------------------------
// Purpose: SoundStartDisabled resets m_soundState to 0 and plays the water
//          start one-shot without calling SoundState_OnNewState or SoundShutdown
//-----------------------------------------------------------------------------
DECLARE_HOOK(VehicleSoundStartDisabled,
	"server_local.dll + 0x271B80 : 40 53 48 83 EC 40 48 8B 05 ?? ?? ?? ?? 48 8B D9",
	[](auto& hook, CBaseServerVehicle* const thisptr) -> void
{
	VehicleSounds_StopLoop(thisptr);
	hook.Original(thisptr);
});

DECLARE_HOOK(VehicleSoundShutdown,
	"server_local.dll + 0x271C10 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8B 01",
	[](auto& hook, CBaseServerVehicle* const thisptr) -> void
{
	hook.Original(thisptr);
	VehicleSounds_StopLoop(thisptr);
});

ON_DLL_LOAD("server_local.dll", VehicleEngineSounds, [](CModule&)
{
	g_pVehicleSoundDebugConVar = g_ServerDll.Offset(0xB3B750).RCast<ConVar*>();
	Host_AddFrameCallback(&VehicleSounds_Frame);
});
