//=============================================================================//
//
// Purpose: The authority half of the movement VM (server_local.dll): which
//          players run which program, the evaluation of their commands around
//          the game's movement solve, and the state that goes into the entity
//          snapshots. The native table of the module is here too.
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/shared/gamemovement.h"
#include "game/server/player.h"
#include "vphysics/physics_surfaceprops.h"
#include "game/shared/movement/movement_eval.h"
#include "game/shared/movement/movement_message.h"
#include "game/shared/movement/movement_recovery.h"
#include "game/shared/movement/movement_slide_pose.h"
#include "engine/server/vengineserver_impl.h"
#include "public/edict.h"

#include "tier1/convar.h"

#include <shared_mutex>

static void(*v_MovementAuthority_Solve)(CGameMovement*);
static void(*v_MovementAuthority_PrepareMove)(CGameMovement*);
static void(*v_MovementAuthority_TraceHull)(const Vector*, const Vector*, const Vector*, const Vector*,
	uint32, const IHandleEntity*, int, CGameTrace*);

// Logs the position and velocity after each command a movement program ran
// (developers compare slides tick by tick with it).
static ConVar delta_movement_trace("delta_movement_trace", "0", FCVAR_GAMEDLL | FCVAR_RELEASE,
	"Log the origin and velocity of every player command the movement program ran (server side).", true, 0.0f, true, 1.0f);

namespace
{
constexpr size_t AUTHORITY = static_cast<size_t>(MovementDomain_t::AUTHORITY);

// server_local.dll facts (docs/re/movement.md).
constexpr ptrdiff_t ENTITY_LIST_RVA = 0xD425C8;          // entity registry, 0x30 byte entries
constexpr size_t ENTITY_ENTRY_SIZE = 0x30;
constexpr ptrdiff_t ENTITY_ENTRY_SERIAL_OFFSET = 8;
constexpr unsigned ENTITY_LIST_INDEX_LIMIT = 0x4000;     // 14 bit entity index
constexpr ptrdiff_t SURFACE_PROPS_RVA = 0xC31A38;        // IPhysicsSurfaceProps*

bool s_bAttached = false;

//-----------------------------------------------------------------------------
// The sessions: one slot per player slot
//-----------------------------------------------------------------------------
struct FrozenFrame_t
{
	char command[MOVEMENT_AUTHORITY_BYTES] = {};
	uint32 tick = 0;
	uint16 length = 0;
	bool valid = false;
};
typedef std::array<FrozenFrame_t, MOVEMENT_COMMAND_STORAGE> FrameHistory_t;

struct AuthorityPlayer_t
{
	uintp player = 0;
	const MovementProgram_t* program = nullptr;
	MovementState_t state = {};
	uint32 handle = MOVEMENT_INVALID_HANDLE, generation = 0, command = 0;
	uint32 publishedCommand = 0, pendingWeaponHandle = 0;
	float time = 0.0f, publishedTime = 0.0f;
	MovementState_t publishedState = {};
	std::unique_ptr<FrameHistory_t> frames;
	MovementRateLimiter_t failureWarn;
	bool pendingWeaponRelease = false, statePending = false, everEnabled = false, hasPublishedState = false;
};

std::array<AuthorityPlayer_t, MOVEMENT_MAX_PLAYERS> s_Players;
std::atomic<unsigned> s_nEnabledPlayers{ 0 };
std::atomic<unsigned> s_nSessions{ 0 };        // players that were ever enabled and still have an entry
std::atomic<unsigned> s_nPendingReleases{ 0 };
std::shared_mutex s_FrameMutex;
uint32 s_nNextGeneration = 0;
MovementRateLimiter_t s_SanitizeWarn;

//-----------------------------------------------------------------------------
// Purpose: the player slot of a player entity, from its edict (zero based,
//          -1 when the entity is not in a player edict)
//-----------------------------------------------------------------------------
int PlayerSlot(const uintp player)
{
	if (!s_bAttached || !player || !g_ServerGlobalVariables)
		return -1;

	const uintp edicts = reinterpret_cast<uintp>(g_ServerGlobalVariables->pEdicts);
	const uintp edict = reinterpret_cast<uintp>(reinterpret_cast<CBasePlayer*>(player)->edict());
	const int nClients = g_ServerGlobalVariables->maxClients;

	if (!edicts || edict <= edicts || (edict - edicts) % sizeof(edict_t) || nClients < 1 || nClients > static_cast<int>(MOVEMENT_MAX_PLAYERS))
		return -1;

	const size_t nIndex = (edict - edicts) / sizeof(edict_t);
	return nIndex <= static_cast<size_t>(nClients) ? static_cast<int>(nIndex) - 1 : -1;
}

inline uint32 PlayerHandle(const uintp player)
{
	return Movement_NativeHandle(g_MovementAuthorityNative, player);
}

//-----------------------------------------------------------------------------
// Purpose: releases the weapon lock a stopped session still owns, in the next
//          native solve of the player (the weapon can only be given back from
//          there). Caller holds s_FrameMutex exclusively.
//-----------------------------------------------------------------------------
void StopPlayer(AuthorityPlayer_t& entry)
{
	if (!entry.pendingWeaponRelease && entry.player)
	{
		const uint32 nOwned = entry.state[MOVEMENT_WEAPON_LOCK_STATE_SLOT];

		if (MovementWeaponLock_HasHandle(nOwned))
		{
			entry.pendingWeaponHandle = nOwned;
			entry.pendingWeaponRelease = true;
			++s_nPendingReleases;
		}
	}

	if (!entry.pendingWeaponRelease)
		entry.pendingWeaponHandle = 0;

	if (entry.program)
	{
		entry.program = nullptr;
		--s_nEnabledPlayers;
	}

	entry.state = {};
	entry.publishedState = {};
	entry.publishedCommand = entry.command;
	entry.statePending = false;
	entry.hasPublishedState = false;
}

const char* OutcomeName(const MovementOutcome_t outcome)
{
	switch (outcome)
	{
	case MovementOutcome_t::SETUP_FAILED:      return "MOVE_SETUP";
	case MovementOutcome_t::SIMULATE_FAILED:   return "MOVE_SIMULATE";
	case MovementOutcome_t::SCOPE_FAILED:      return "checkpoint scope";
	case MovementOutcome_t::CHECKPOINT_FAILED: return "checkpoint callback";
	case MovementOutcome_t::FINISH_FAILED:     return "MOVE_FINISH";
	default:                                   return "evaluation";
	}
}

// Isolate a runtime failure to the affected player instead of aborting the
// program for every other player on the server.
void DisablePlayerOnFailure(const int nSlot, const MovementProgram_t& program, const MovementOutcome_t outcome)
{
	std::unique_lock<std::shared_mutex> lock(s_FrameMutex);
	AuthorityPlayer_t& entry = s_Players[nSlot];

	if (entry.program == &program)
		StopPlayer(entry);

	uint32 nSuppressed = 0;

	if (entry.failureWarn.ShouldWarn(GetTickCount64(), MOVEMENT_WARN_INTERVAL_MS, nSuppressed))
	{
		if (nSuppressed)
		{
			Warning(eDLL_T::SERVER, "Movement: program '%s' failed in %s for player slot %d; falling back to native movement (%u suppressed)\n",
				program.name, OutcomeName(outcome), nSlot, nSuppressed);
		}
		else
		{
			Warning(eDLL_T::SERVER, "Movement: program '%s' failed in %s for player slot %d; falling back to native movement\n",
				program.name, OutcomeName(outcome), nSlot);
		}
	}
}

//-----------------------------------------------------------------------------
// What the evaluation needs to tell whether the opt in it started with is
// still the player's: native touch and think callbacks can change it during
// the solve
//-----------------------------------------------------------------------------
struct SessionCheck_t
{
	const AuthorityPlayer_t* entry;
	const MovementProgram_t* program;
	uint32 generation;
};

bool SessionCurrent(const void* const pUser)
{
	const SessionCheck_t& check = *static_cast<const SessionCheck_t*>(pUser);
	return check.entry->program == check.program && check.entry->generation == check.generation;
}

//-----------------------------------------------------------------------------
// Purpose: the game's movement solve: runs the player's program around it
//-----------------------------------------------------------------------------
void MovementAuthority_SolveImpl(const uintp movement)
{
	if (MovementEval_Current() || (!s_nEnabledPlayers.load(std::memory_order_relaxed) && !s_nPendingReleases.load(std::memory_order_relaxed)))
		return v_MovementAuthority_Solve(reinterpret_cast<CGameMovement*>(movement));

	const uintp player = reinterpret_cast<uintp>(reinterpret_cast<CGameMovement*>(movement)->player);

	if (!player)
		return v_MovementAuthority_Solve(reinterpret_cast<CGameMovement*>(movement));

	const uintp command = g_MovementAuthorityNative.CurrentCommand(player);

	if (!command)
		return v_MovementAuthority_Solve(reinterpret_cast<CGameMovement*>(movement));

	const int nSlot = PlayerSlot(player);

	if (nSlot < 0)
		return v_MovementAuthority_Solve(reinterpret_cast<CGameMovement*>(movement));

	AuthorityPlayer_t& entry = s_Players[nSlot];

	if (entry.player != player || entry.handle != PlayerHandle(player))
	{
		if (entry.pendingWeaponRelease)
		{
			entry.pendingWeaponRelease = false;
			entry.pendingWeaponHandle = 0;
			--s_nPendingReleases;
		}

		return v_MovementAuthority_Solve(reinterpret_cast<CGameMovement*>(movement));
	}

	if (entry.pendingWeaponRelease)
	{
		if (!MovementWeaponLock_Release(g_MovementAuthorityNative, player, entry.pendingWeaponHandle, false))
			return v_MovementAuthority_Solve(reinterpret_cast<CGameMovement*>(movement));

		entry.pendingWeaponRelease = false;
		entry.pendingWeaponHandle = 0;
		--s_nPendingReleases;
	}

	if (!entry.program)
		return v_MovementAuthority_Solve(reinterpret_cast<CGameMovement*>(movement));

	// Native loss recovery can synthesize steps by advancing only the tick count
	// of its last usercmd. Follow every real authority solve, including those
	// repeated command numbers; the entity frame snapshot owns reconciliation.
	const MovementProgram_t* const pProgram = entry.program;
	const SessionCheck_t session = { &entry, pProgram, entry.generation };

	MovementRunContext_t context;
	context.domain = MovementDomain_t::AUTHORITY;
	context.movement = movement;
	context.player = player;
	context.command = command;
	context.program = pProgram;
	context.before = &entry.state;
	context.solve = v_MovementAuthority_Solve;
	context.isCurrent = &SessionCurrent;
	context.user = &session;

	MovementEvaluation_t sample;

	const MovementOutcome_t outcome = MovementEval_Run(context, sample);

	switch (outcome)
	{
	case MovementOutcome_t::COMPLETED:
		entry.state = sample.state;
		entry.command = MovementEval_CommandNumber(command);
		entry.time = sample.time;
		entry.statePending = true;

		// Dummy bots run PlayerRunCommand directly outside CBasePlayer::PhysicsSimulate,
		// so flush their published movement state immediately so server/client presentation
		// (e.g. pilotMovementSlide and slide body poses) observes them.
		if (reinterpret_cast<CBasePlayer*>(player)->IsFakeClient())
			Movement_FlushAuthorityForPlayer(player);

		return;

	case MovementOutcome_t::STALE:
		return;

	case MovementOutcome_t::SETUP_FAILED:
	case MovementOutcome_t::SIMULATE_FAILED:
	case MovementOutcome_t::SCOPE_FAILED:
		DisablePlayerOnFailure(nSlot, *pProgram, outcome);
		return v_MovementAuthority_Solve(reinterpret_cast<CGameMovement*>(movement));

	default: // a checkpoint or the finish phase failed after the solve ran
		DisablePlayerOnFailure(nSlot, *pProgram, outcome);
		return;
	}
}

//-----------------------------------------------------------------------------
// Purpose: the game's movement solve
//-----------------------------------------------------------------------------
}

void CGameMovement::PlayerMoveAuthority(CGameMovement* const pMovement)
{
	const uintp movement = reinterpret_cast<uintp>(pMovement);
	MovementAuthority_SolveImpl(movement);

	if (delta_movement_trace.GetBool() && !MovementEval_Current() && g_ServerGlobalVariables)
	{
		const uintp player = reinterpret_cast<uintp>(reinterpret_cast<CGameMovement*>(movement)->player);
		const uintp moveData = reinterpret_cast<uintp>(reinterpret_cast<CGameMovement*>(movement)->mv);
		const uintp command = player ? g_MovementAuthorityNative.CurrentCommand(player) : 0;

		if (moveData && command)
		{
			const MoveVector_t& origin = Movement_ReadVector(reinterpret_cast<CMoveData*>(moveData)->m_vecAbsOrigin);
			const MoveVector_t& velocity = Movement_ReadVector(reinterpret_cast<CMoveData*>(moveData)->m_vecVelocity);
			Warning(eDLL_T::SERVER, "MOVTRACE %u %.4f %.3f %.3f %.3f %.3f %.3f %.3f %.3f max=%.2f fwd=%.1f btn=%x pbtn=%x/%x sprint=%d\n", MovementEval_CommandNumber(command),
				g_ServerGlobalVariables->curtime, origin.x, origin.y, origin.z, velocity.x, velocity.y, velocity.z, sqrtf(velocity.x * velocity.x + velocity.y * velocity.y),
				reinterpret_cast<CMoveData*>(moveData)->m_flMaxSpeed, reinterpret_cast<CMoveData*>(moveData)->m_flForwardMove,
				reinterpret_cast<CMoveData*>(moveData)->m_nButtons, MoveField<uint32>(player, 5276), MoveField<uint32>(player, 5280),
				MoveField<uint8>(player, 7800));
		}
	}

}

void CGameMovement::PrepareMoveAuthority(CGameMovement* const pMovement)
{
	const uintp movement = reinterpret_cast<uintp>(pMovement);
	v_MovementAuthority_PrepareMove(reinterpret_cast<CGameMovement*>(movement));
	MovementEval_ApplyPreparedCaps(movement);
}

namespace
{
//-----------------------------------------------------------------------------
// The native table of the server module
//-----------------------------------------------------------------------------
void* Native_PlayerField(const uintp player, const MovementPlayerField_t field)
{
	return Movement_NativePlayerField(reinterpret_cast<CBasePlayer*>(player), field);
}

MoveVector_t Native_PlayerVector(const uintp player, const MovementPlayerField_t field)
{
	CBasePlayer* const pPlayer = reinterpret_cast<CBasePlayer*>(player);
	const Vector& value = field == MovementPlayerField_t::GRAVITY_UP ? pPlayer->GetMovementGravityUp() : pPlayer->GetMovementWallNormal();
	return { value.x, value.y, value.z };
}
uintp Native_CurrentCommand(const uintp player) { return reinterpret_cast<uintp>(reinterpret_cast<CBasePlayer*>(player)->GetMovementCurrentCommand()); }

uint32 Native_Handle(const uintp entity) { return reinterpret_cast<CBaseEntity*>(entity)->GetRefEHandle().ToInt(); }
uint32 Native_Flags(const uintp player) { return reinterpret_cast<CBasePlayer*>(player)->GetFlags(); }
uint8 Native_MoveType(const uintp player) { return static_cast<uint8>(reinterpret_cast<CBasePlayer*>(player)->GetMoveType()); }
void* Native_ScriptInstance(const uintp player) { return reinterpret_cast<CBasePlayer*>(player)->GetScriptInstance(); }
uintp Native_ActiveWeapon(const uintp player) { return reinterpret_cast<uintp>(reinterpret_cast<CBasePlayer*>(player)->GetActiveWeapon()); }
void Native_WeaponTransition(const uintp player, const MovementWeaponTransition_t transition)
{
	CBasePlayer* const pPlayer = reinterpret_cast<CBasePlayer*>(player);
	switch (transition)
	{
	case MovementWeaponTransition_t::HOLSTER: pPlayer->Weapon_Disable_Script(); break;
	case MovementWeaponTransition_t::DEPLOY: pPlayer->Weapon_Enable_Script(); break;
	case MovementWeaponTransition_t::ENABLE: pPlayer->Weapon_EnableWithSlowDeploy_Script(); break;
	}
}
void Native_SetJumpState(const uintp player, const int nCount, const float flPower)
{
	CBasePlayer* const pPlayer = reinterpret_cast<CBasePlayer*>(player);
	pPlayer->SetMovementJumpCount(nCount);
	pPlayer->SetMovementJumpPower(flPower);
}
bool Native_IsAlive(const uintp player) { return reinterpret_cast<CBasePlayer*>(player)->IsAlive(); }
bool Native_IsTitan(const uintp player) { return reinterpret_cast<CBasePlayer*>(player)->IsTitan(); }

bool Native_IsOnGround(const uintp player) { return reinterpret_cast<CBasePlayer*>(player)->IsOnGround(); }
bool Native_IsWallRunning(const uintp player) { return reinterpret_cast<CBasePlayer*>(player)->IsWallRunning(); }
bool Native_IsZiplining(const uintp player) { return reinterpret_cast<CBasePlayer*>(player)->IsZiplining(); }

void Native_ReadHull(const uintp movement, const uintp /*player*/, MoveVector_t& mins, MoveVector_t& maxs)
{
	const CGameMovement* const pMovement = reinterpret_cast<const CGameMovement*>(movement);
	const Vector& vecMins = pMovement->GetPlayerMinsCurrent();
	const Vector& vecMaxs = pMovement->GetPlayerMaxsCurrent();
	mins = { vecMins.x, vecMins.y, vecMins.z };
	maxs = { vecMaxs.x, vecMaxs.y, vecMaxs.z };
}

void Native_ReadEyeOffset(const uintp player, MoveVector_t& offset)
{
	CBasePlayer* const pPlayer = reinterpret_cast<CBasePlayer*>(player);
	const Vector eye = pPlayer->EyePosition();
	const Vector& origin = pPlayer->GetAbsOrigin();
	offset = { eye.x - origin.x, eye.y - origin.y, eye.z - origin.z };
}

bool Native_ReadEntityOrigin(const uintp entity, MoveVector_t& origin)
{
	const Vector& vecOrigin = reinterpret_cast<CBaseEntity*>(entity)->GetAbsOrigin();
	origin = { vecOrigin.x, vecOrigin.y, vecOrigin.z };
	return Movement_IsFinite(origin);
}

uintp Native_ResolveEntity(const uint32 nHandle)
{
	const uint32 nIndex = nHandle & 0xFFFFu;

	if (nHandle == MOVEMENT_INVALID_HANDLE || nHandle != Movement_NetworkHandle(nHandle))
		return 0;

	const uintp entry = g_ServerDll.Offset(0).GetPtr() + ENTITY_LIST_RVA + nIndex * ENTITY_ENTRY_SIZE;

	if ((MoveField<uint32>(entry, ENTITY_ENTRY_SERIAL_OFFSET) & MOVEMENT_NETWORK_SERIAL_MASK) != (nHandle >> MOVEMENT_ENTITY_ENTRY_BITS))
		return 0;

	return MoveField<uintp>(entry, 0);
}

void Native_ReadTimes(float& flTime, float& flFrameTime)
{
	if (!g_ServerGlobalVariables)
	{
		flTime = 0.0f;
		flFrameTime = -1.0f;
		return;
	}

	flTime = g_ServerGlobalVariables->curtime;
	flFrameTime = g_ServerGlobalVariables->frametime;
}

void Native_TraceHull(const MoveVector_t& start, const MoveVector_t& end, const MoveVector_t& mins, const MoveVector_t& maxs,
	const uint32 nMask, const uintp player, const int nCollisionGroup, CGameTrace* const pTrace)
{
	const Vector nativeStart(start.x, start.y, start.z), nativeEnd(end.x, end.y, end.z);
	const Vector nativeMins(mins.x, mins.y, mins.z), nativeMaxs(maxs.x, maxs.y, maxs.z);
	v_MovementAuthority_TraceHull(&nativeStart, &nativeEnd, &nativeMins, &nativeMaxs,
		nMask, reinterpret_cast<CBasePlayer*>(player), nCollisionGroup, pTrace);
}

const char* Native_SurfaceName(int nIndex)
{
	IPhysicsSurfaceProps* const pProps = *g_ServerDll.Offset(SURFACE_PROPS_RVA).RCast<IPhysicsSurfaceProps**>();
	if (!pProps)
		return nullptr;
	nIndex = std::max(nIndex, 0);
	return nIndex < pProps->SurfacePropCount() ? pProps->GetPropName(nIndex) : nullptr;
}

bool Native_Ready() { return s_bAttached; }
}

const MovementNative_t g_MovementAuthorityNative =
{
	MovementDomain_t::AUTHORITY, "authority",
	&Native_PlayerField, &Native_PlayerVector, &Native_CurrentCommand, &Native_Handle, &Native_Flags, &Native_MoveType, &Native_ScriptInstance,
	&Native_ActiveWeapon, &Native_WeaponTransition, &Native_SetJumpState,
	&Native_IsAlive, &Native_IsTitan, &Native_IsOnGround, &Native_IsWallRunning, &Native_IsZiplining,
	&Native_ReadHull, &Native_ReadEyeOffset, &Native_ReadEntityOrigin, &Native_ResolveEntity, &Native_ReadTimes,
	&Native_TraceHull, &Native_SurfaceName, &Native_Ready
};

DECLARE_HOOK(MovementAuthoritySolve, "server_local.dll + 0x53A880 : 48 8B C4 55 41 54 41 55 41 56 41 57 48 8D 68 A1",
	&v_MovementAuthority_Solve, &CGameMovement::PlayerMoveAuthority);
DECLARE_HOOK(MovementAuthorityPrepareMove, "server_local.dll + 0x1584C0 : 40 53 48 83 EC 20 80 B9 48 03 00 00 00 48 8B D9",
	&v_MovementAuthority_PrepareMove, &CGameMovement::PrepareMoveAuthority);

ON_DLL_LOAD_RELIESON("server_local.dll", MovementAuthorityNative,
	(HookBinding_MovementCheckpointAuthorityFriction, HookBinding_MovementCheckpointAuthorityDuck,
	HookBinding_MovementCheckpointAuthorityJump, HookBinding_MovementCheckpointAuthorityGround,
	HookBinding_MovementCheckpointAuthorityWalk, HookBinding_MovementCheckpointAuthorityPlayerScale,
	HookBinding_MovementCheckpointAuthorityCanSprint, HookBinding_MovementCheckpointAuthorityDuckRequest,
	HookBinding_MovementCheckpointAuthorityDuckDuration, HookBinding_MovementCheckpointAuthorityDuckReverseUp,
	HookBinding_MovementCheckpointAuthorityDuckReverseDown, HookBinding_MovementCheckpointAuthorityJumpHeight,
	HookBinding_MovementCheckpointAuthorityAcceleration, HookBinding_MovementCheckpointAuthorityDeceleration,
	HookBinding_MovementCheckpointAuthorityGroundPublish, HookBinding_MovementCheckpointAuthorityStartGravity,
	HookBinding_MovementCheckpointAuthorityFinishGravity, HookBinding_MovementCheckpointAuthorityDuckFraction), [](CModule& module)
{
	Module_CheckedRVA(module, 0xB4D90, "48 89 5C 24 08 57 48 81 EC A0 00 00 00 4C 89 4C").GetPtr(v_MovementAuthority_TraceHull);
	g_MovementGroundGetter[AUTHORITY] = Module_CheckedRVA(module, 0x4AAA70, "8B 91 68 02 00 00 83 FA FF 74 26 0F B7 C2 3D 00").RCast<uintp(*)(uintp)>();
	g_MovementDecelerationGetter[AUTHORITY] = Module_CheckedRVA(module, 0x14CFE0, "40 53 48 83 EC 20 48 8B 41 08 48 8B D9 83 B8 34").RCast<float(*)(uintp)>();
	s_bAttached = true;
	Movement_AddScriptRegistration();
});

ON_DLL_UNLOAD("server_local.dll", MovementAuthorityShutdown, [](CModule&)
{
	s_bAttached = false;
	Movement_ResetAuthorityLevel();
});


//-----------------------------------------------------------------------------
// Purpose: opts a player into a program: a new session with fresh state
//-----------------------------------------------------------------------------
bool Movement_EnableForPlayer(const uintp player, const MovementProgram_t& program)
{
	if (!Movement_DomainReady(MovementDomain_t::AUTHORITY) || !Movement_IsSnapshotTransportReady())
		return false;

	const int nSlot = PlayerSlot(player);

	if (nSlot < 0)
		return false;

	std::unique_lock<std::shared_mutex> lock(s_FrameMutex);
	AuthorityPlayer_t& entry = s_Players[nSlot];
	const uint32 nHandle = PlayerHandle(player);

	if (nHandle == MOVEMENT_INVALID_HANDLE)
		return false;

	if (entry.player == player && entry.handle == nHandle && entry.program == &program)
		return true;

	std::unique_ptr<FrameHistory_t> frames = std::move(entry.frames);

	if (!frames)
	{
		frames.reset(new (std::nothrow) FrameHistory_t);

		if (!frames)
			return false;
	}
	else
	{
		for (FrozenFrame_t& frame : *frames)
			frame.valid = false;
	}

	// Preserve warning rate-limit state across rapid re-enable loops for the same player.
	const MovementRateLimiter_t savedFailureWarn = (entry.player == player && entry.handle == nHandle)
		? entry.failureWarn : MovementRateLimiter_t{};

	// A weapon the previous session of this player still holds is given back in the next solve.
	const bool bSamePlayer = entry.player == player && entry.handle == nHandle;
	const bool bHadPendingRelease = entry.pendingWeaponRelease;
	bool bPendingRelease = bHadPendingRelease && bSamePlayer && MovementWeaponLock_HasHandle(entry.pendingWeaponHandle);
	uint32 nPendingHandle = bPendingRelease ? entry.pendingWeaponHandle : 0;

	if (bHadPendingRelease && !bPendingRelease)
		--s_nPendingReleases;

	if (!bPendingRelease && bSamePlayer)
	{
		const uint32 nOwned = entry.state[MOVEMENT_WEAPON_LOCK_STATE_SLOT];

		if (MovementWeaponLock_HasHandle(nOwned))
		{
			bPendingRelease = true;
			nPendingHandle = nOwned;
			++s_nPendingReleases;
		}
	}

	if (!entry.everEnabled)
		++s_nSessions;

	if (entry.program)
		--s_nEnabledPlayers;

	entry = AuthorityPlayer_t();
	entry.frames = std::move(frames);
	entry.failureWarn = savedFailureWarn;
	entry.player = player;
	entry.handle = nHandle;
	entry.generation = ++s_nNextGeneration;

	if (!entry.generation)
		entry.generation = ++s_nNextGeneration;

	entry.program = &program;
	entry.pendingWeaponRelease = bPendingRelease;
	entry.pendingWeaponHandle = nPendingHandle;
	entry.everEnabled = true;
	++s_nEnabledPlayers;
	return true;
}

bool Movement_DisableForPlayer(const uintp player)
{
	const int nSlot = PlayerSlot(player);

	if (nSlot < 0)
		return false;

	std::unique_lock<std::shared_mutex> lock(s_FrameMutex);
	AuthorityPlayer_t& entry = s_Players[nSlot];

	if (!entry.everEnabled || entry.player != player || entry.handle != PlayerHandle(player))
		return true;

	StopPlayer(entry);
	return true;
}

bool Movement_IsEnabledForPlayer(const uintp player, const char* const pszName)
{
	const int nSlot = PlayerSlot(player);

	if (nSlot < 0 || !pszName)
		return false;

	std::shared_lock<std::shared_mutex> lock(s_FrameMutex);
	const AuthorityPlayer_t& entry = s_Players[nSlot];

	return entry.player == player && entry.handle == PlayerHandle(player)
		&& entry.program && (!*pszName || strcmp(entry.program->name, pszName) == 0);
}

bool Movement_ReadAuthorityState(const uintp player, const char* const pszName, const int nIndex,
	uint32& nWord, uint32& nCommand, uint32& nSession, float& flTime)
{
	const int nSlot = PlayerSlot(player);

	if (nSlot < 0 || !pszName || nIndex < -1)
		return false;

	std::shared_lock<std::shared_mutex> lock(s_FrameMutex);
	const AuthorityPlayer_t& entry = s_Players[nSlot];

	if (entry.player != player || entry.handle != PlayerHandle(player) || !entry.program || !entry.hasPublishedState
		|| strcmp(entry.program->name, pszName) || (nIndex >= 0 && static_cast<unsigned>(nIndex) >= entry.program->slots))
		return false;

	if (nIndex >= 0)
		nWord = entry.publishedState[static_cast<unsigned>(nIndex)];

	nCommand = entry.publishedCommand;
	nSession = entry.generation;
	flTime = entry.publishedTime;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: publishes the state of the final command of a player's batch
//-----------------------------------------------------------------------------
void Movement_FlushAuthorityForPlayer(const uintp player)
{
	if (!s_nEnabledPlayers.load(std::memory_order_relaxed))
		return;

	const int nSlot = PlayerSlot(player);

	if (nSlot < 0)
		return;

	std::unique_lock<std::shared_mutex> lock(s_FrameMutex);
	AuthorityPlayer_t& entry = s_Players[nSlot];

	if (!entry.program || !entry.statePending || entry.player != player || entry.handle != PlayerHandle(player))
		return;

	entry.publishedCommand = entry.command;
	entry.publishedState = entry.state;
	entry.publishedTime = entry.time;
	entry.statePending = false;
	entry.hasPublishedState = true;
}

//-----------------------------------------------------------------------------
// Purpose: freezes the published state under the tick of an entity frame, at
//          the engine's capture of the frame (before asynchronous encoding)
//-----------------------------------------------------------------------------
void Movement_CaptureAuthorityForSnapshot(const int nPlayerSlot, const uint32 nFrameTick)
{
	if (!s_nSessions.load(std::memory_order_relaxed) || nPlayerSlot < 0 || nPlayerSlot >= static_cast<int>(MOVEMENT_MAX_PLAYERS))
		return;

	std::unique_lock<std::shared_mutex> lock(s_FrameMutex);
	AuthorityPlayer_t& entry = s_Players[nPlayerSlot];

	if (!entry.everEnabled)
		return;

	// Validate the serial in the native entity registry before dereferencing an
	// old player pointer. A recycled connection slot never inherits an opt in.
	const uint32 nIndex = entry.handle & 0xFFFFu;
	const uintp registry = g_ServerDll.Offset(0).GetPtr() + ENTITY_LIST_RVA + nIndex * ENTITY_ENTRY_SIZE;

	if (nIndex >= ENTITY_LIST_INDEX_LIMIT || MoveField<uint32>(registry, ENTITY_ENTRY_SERIAL_OFFSET) != (entry.handle >> MOVEMENT_ENTITY_ENTRY_BITS)
		|| MoveField<uintp>(registry, 0) != entry.player)
	{
		if (entry.program)
			--s_nEnabledPlayers;

		if (entry.pendingWeaponRelease)
			--s_nPendingReleases;

		--s_nSessions;
		entry = AuthorityPlayer_t();
		return;
	}

	FrozenFrame_t& frame = (*entry.frames)[nFrameTick % MOVEMENT_COMMAND_STORAGE];

	if (frame.valid && frame.tick == nFrameTick)
		return;

	frame.valid = false;
	frame.tick = nFrameTick;

	MovementJumpState_t jump;
	jump.remaining = Movement_PlayerField<int>(g_MovementAuthorityNative, entry.player, MovementPlayerField_t::JUMP_COUNT);
	jump.power = Movement_PlayerField<float>(g_MovementAuthorityNative, entry.player, MovementPlayerField_t::JUMP_POWER);

	float flPublishedTime = entry.publishedTime;

	if (!std::isfinite(jump.power) || !std::isfinite(flPublishedTime))
	{
		uint32 nSuppressed = 0;

		if (s_SanitizeWarn.ShouldWarn(GetTickCount64(), MOVEMENT_WARN_INTERVAL_MS, nSuppressed))
			Warning(eDLL_T::SERVER, "Movement: sanitized non-finite authority state for slot %d tick %u\n", nPlayerSlot, nFrameTick);

		if (!std::isfinite(jump.power))
			jump.power = 0.0f;

		if (!std::isfinite(flPublishedTime))
			flPublishedTime = 0.0f;
	}

	const size_t nLength = MovementMessage_Format(*reinterpret_cast<char(*)[MOVEMENT_AUTHORITY_BYTES]>(frame.command), entry.program, entry.publishedState,
		jump, entry.generation, Movement_NetworkHandle(entry.handle), entry.publishedCommand, nFrameTick, flPublishedTime);

	if (!nLength)
		return;

	frame.length = static_cast<uint16>(nLength);
	frame.valid = true;
}

//-----------------------------------------------------------------------------
// Purpose: the frozen command of an entity frame
// Output : 0 when the player has no opt in, SIZE_MAX when the frame is missing
//-----------------------------------------------------------------------------
size_t Movement_CopyAuthorityCommand(const int nPlayerSlot, const uint32 nFrameTick, char* const pszOutput, const size_t nCapacity)
{
	if (nPlayerSlot < 0 || nPlayerSlot >= static_cast<int>(MOVEMENT_MAX_PLAYERS) || !s_nSessions.load(std::memory_order_relaxed))
		return 0;

	if (!pszOutput || nCapacity < MOVEMENT_AUTHORITY_BYTES)
		return SIZE_MAX;

	std::shared_lock<std::shared_mutex> lock(s_FrameMutex);
	const AuthorityPlayer_t& entry = s_Players[nPlayerSlot];

	if (!entry.everEnabled)
		return 0;

	const FrozenFrame_t& frame = (*entry.frames)[nFrameTick % MOVEMENT_COMMAND_STORAGE];

	if (!frame.valid || frame.tick != nFrameTick)
		return SIZE_MAX;

	memcpy(pszOutput, frame.command, frame.length + 1);
	return frame.length;
}

//-----------------------------------------------------------------------------
// Purpose: forgets every session (a new level)
//-----------------------------------------------------------------------------
void Movement_ResetAuthorityLevel()
{
	std::unique_lock<std::shared_mutex> lock(s_FrameMutex);

	for (AuthorityPlayer_t& entry : s_Players)
		entry = AuthorityPlayer_t();

	s_nEnabledPlayers = 0;
	s_nSessions = 0;
	s_nPendingReleases = 0;

	MovementSlidePose_Reset(MovementDomain_t::AUTHORITY);
}
