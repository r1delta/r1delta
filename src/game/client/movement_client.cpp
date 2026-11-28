//=============================================================================//
//
// Purpose: The client half of the movement VM (client.dll): prediction with the
//          same program the server runs, the custom command input and the
//          presentation hand off. Until the module's hooks attach it is not
//          ready: programs register in the CLIENT VM, nothing predicts with
//          them and the client predicts with the native movement.
//
//          The server is always authoritative. A client whose program is
//          missing or differs from the server's, or that encounters transient
//          snapshot/prediction hiccups or script runtime errors, stays
//          connected and falls back cleanly to native movement prediction with
//          rate-limited diagnostics, resuming automatically on the next valid
//          snapshot or session generation.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/cvar.h"
#include "game/client/c_baseplayer.h"
#include "game/shared/gamemovement.h"
#include "game/client/prediction.h"
#include "public/globalvars_base.h"
#include "tier1/bitbuf.h"
#include "vphysics/physics_surfaceprops.h"
#include "engine/client/clientstate.h"
#include "game/shared/movement/movement_eval.h"
#include "game/shared/movement/movement_input.h"
#include "game/shared/movement/movement_message.h"
#include "game/shared/movement/movement_recovery.h"

#include <intrin.h>

static void(*v_MovementClient_Solve)(CGameMovement*);
static void(*v_MovementClient_Update)(CPrediction*, int, bool, bool, uint32, int);
static int(*v_MovementClient_Restore)(C_BaseEntity*, uintp, int, int);
static void(*v_MovementClient_RunCommand)(CPrediction*, C_BasePlayer*, CUserCmd*, IMoveHelper*);
static void(*v_MovementClient_PrepareMove)(CGameMovement*);
static void(*v_MovementClient_PostNetworkDataReceived)(CPrediction*, int, bool);
static void(*v_MovementClient_TraceHull)(const Vector*, const Vector*, const Vector*, const Vector*, uint32, const IHandleEntity*, int, CGameTrace*);
static int64(*v_MovementClient_BuildCommandTail)(uintp, int, uintp, uintp);
static int64(*v_MovementClient_WriteUsercmd)(uintp, uintp, uintp);
static bool(*v_MovementClient_WriteDeltaFloat)(uintp, uintp, float, float);

// Named (not anonymous): the unity build compiles this file together with the authority half.
namespace MovementClientImpl
{
constexpr size_t CLIENT = static_cast<size_t>(MovementDomain_t::CLIENT);

// client.dll and engine.dll facts (docs/re/movement_client.md).
static CGlobalVarsBase** s_ppClientGlobals = nullptr;
constexpr ptrdiff_t ENTITY_LIST_RVA = 0xC92750;          // CClientEntityList entries, 32 bytes each
constexpr size_t ENTITY_ENTRY_SIZE = 0x20;
constexpr ptrdiff_t ENTITY_ENTRY_ENTITY_OFFSET = 8;
constexpr ptrdiff_t ENTITY_ENTRY_SERIAL_OFFSET = 0x10;
constexpr ptrdiff_t SURFACE_PROPS_RVA = 0xC70B78;        // IPhysicsSurfaceProps*
constexpr ptrdiff_t PLAYER_PREDICTABLE_OFFSET = 0x570;   // byte



// usercmd: set once the command has been predicted.
constexpr ptrdiff_t USERCMD_HASBEENPREDICTED_OFFSET = 84;

// WriteUsercmd's six camera data calls return to these addresses (docs/re/movement_client.md section 6).
constexpr ptrdiff_t BUILD_TAIL_RETURN_RVA = 0x1FB8B7;
constexpr std::array<ptrdiff_t, 6> CAMERA_RETURN_RVAS = { 0x2A6F2C, 0x2A6F47, 0x2A6F62, 0x2A6F7D, 0x2A6F98, 0x2A6FB3 };

constexpr uint64 AUTHORITY_STALE_MILLISECONDS = 2000;
constexpr uint64 AUTHORITY_IDLE_CLEAR_MILLISECONDS = 5000;
constexpr unsigned PRESENTATION_QUEUE = MOVEMENT_EVENTS * MOVEMENT_COMMAND_WINDOW + 2;

bool s_bAttached = false;

inline uintp ClientBase() { return g_ClientDll.Offset(0).GetPtr(); }

//-----------------------------------------------------------------------------
// The session
//-----------------------------------------------------------------------------
struct NativeBaseline_t
{
	uint32 frame = 0, acknowledged = 0;
	bool valid = false;
};

struct PresentedCommand_t
{
	uint32 command = 0, mask = 0;
	bool valid = false;
};

struct PresentationEvent_t
{
	const MovementProgram_t* program = nullptr;
	uint32 command = 0;
	int event = 0;
	MoveVector_t value;
};

struct ClientMovement_t
{
	const MovementProgram_t* program = nullptr;
	uint32 generation = 0, handle = MOVEMENT_INVALID_HANDLE, baselineCommand = 0, previousAck = 0;
	MovementState_t baseline = {};
	MovementJumpState_t baselineJump;
	MovementAuthorityMessage_t acceptedAuthority;
	std::array<MovementCommandState_t, MOVEMENT_COMMAND_STORAGE> predictions = {};
	std::array<MovementAuthorityMessage_t, MOVEMENT_COMMAND_STORAGE> authorities = {};
	std::array<PresentedCommand_t, MOVEMENT_COMMAND_STORAGE> presented = {};
	std::array<PresentationEvent_t, PRESENTATION_QUEUE> events = {};
	unsigned eventCount = 0;
	bool receivedAuthority = false;
	bool baselineValid = false, ackValid = false, inUpdate = false, needsRestore = false, restored = false;
	bool inputCapable = false;
	uint32 mismatchReported = 0;
	uint32 disabledGeneration = 0;
	uint32 inputDisabledGeneration = 0;
	bool predicting = true, pendingWeaponRelease = false;
	uint32 pendingWeaponHandle = 0, pendingWeaponPlayerHandle = MOVEMENT_INVALID_HANDLE;
	uintp player = 0;
	uint64 waitingSince = 0;
};

ClientMovement_t s_Client;
NativeBaseline_t s_CommittedBaseline;
MovementPresentation_t s_Committed;
const ConVar* s_pPredictionControl = nullptr;
MovementPendingAuthorityQueue_t s_Pending;

MovementRateLimiter_t s_WarnAuthorityQueue;
MovementRateLimiter_t s_WarnEventOverflow;
MovementRateLimiter_t s_WarnTransient;
MovementRateLimiter_t s_WarnRestore;
MovementRateLimiter_t s_WarnBackwardsAck;

inline uint32 PlayerHandle(const uintp player)
{
	return Movement_NetworkHandle(Movement_NativeHandle(g_MovementClientNative, player));
}

inline MovementJumpState_t ReadJumpState(const uintp player)
{
	MovementJumpState_t jump;
	jump.remaining = Movement_PlayerField<int>(g_MovementClientNative, player, MovementPlayerField_t::JUMP_COUNT);
	jump.power = Movement_PlayerField<float>(g_MovementClientNative, player, MovementPlayerField_t::JUMP_POWER);
	return jump;
}

inline void RestoreJumpState(const uintp player, const MovementJumpState_t& jump)
{
	g_MovementClientNative.SetJumpState(player, jump.remaining, jump.power);
}

void WarnRateLimited(MovementRateLimiter_t& limiter, const char* const pszReason)
{
	uint32 nSuppressed = 0;

	if (!limiter.ShouldWarn(GetTickCount64(), MOVEMENT_WARN_INTERVAL_MS, nSuppressed))
		return;

	if (nSuppressed)
		Warning(eDLL_T::CLIENT, "Movement: %s (%u suppressed)\n", pszReason, nSuppressed);
	else
		Warning(eDLL_T::CLIENT, "Movement: %s\n", pszReason);
}

void InvalidatePredictions()
{
	for (MovementCommandState_t& state : s_Client.predictions)
		state.valid = false;
}

//-----------------------------------------------------------------------------
// The weapon the program holsters is given back from the next native solve
//-----------------------------------------------------------------------------
void QueueWeaponRelease(const uint32 nHandle)
{
	if (!MovementWeaponLock_HasHandle(nHandle) || !MovementWeaponLock_HasHandle(s_Client.handle))
		return;

	s_Client.pendingWeaponHandle = nHandle;
	s_Client.pendingWeaponPlayerHandle = s_Client.handle;
	s_Client.pendingWeaponRelease = true;
}

void ClearWeaponRelease()
{
	s_Client.pendingWeaponHandle = 0;
	s_Client.pendingWeaponPlayerHandle = MOVEMENT_INVALID_HANDLE;
	s_Client.pendingWeaponRelease = false;
}

void QueueReset(const MovementProgram_t* const pProgram, const uint32 nCommand)
{
	if (!pProgram || !pProgram->presentation[0])
		return;

	if (s_Client.eventCount < PRESENTATION_QUEUE)
		s_Client.events[s_Client.eventCount++] = { pProgram, nCommand, MOVEMENT_EVENT_RESET, {} };
}

void DispatchPresentation()
{
	const unsigned nCount = s_Client.eventCount;
	s_Client.eventCount = 0;

	for (unsigned i = 0; i < nCount; ++i)
	{
		const PresentationEvent_t& event = s_Client.events[i];
		Movement_DeliverPresentation(*event.program, event.command, event.event, event.value);
	}
}

void ReportProgramMismatch(const MovementAuthorityMessage_t& message, const MovementProgram_t* const pLocal)
{
	char szClient[160];

	if (pLocal)
		snprintf(szClient, sizeof(szClient), "slots %u, fingerprint %.16s", pLocal->slots, pLocal->fingerprint);
	else
		snprintf(szClient, sizeof(szClient), "not registered");

	Warning(eDLL_T::CLIENT, "Movement: this client's movement program \"%s\" differs from the server's (server: slots %u, fingerprint %.16s; client: %s). "
		"Falling back to native movement prediction; the server stays authoritative, but custom input and slide/grapple presentation are off. "
		"Make scripts/vscripts/movement/*.nut identical to the server's (line endings do not matter).\n",
		message.name, message.slots, message.fingerprint, szClient);
}

//-----------------------------------------------------------------------------
// Purpose: tears down the active client program cleanly and falls back to
//          native movement prediction without disconnecting. When bPinSession
//          is true, stays on native prediction for this session generation
//          until the server starts a new session.
//-----------------------------------------------------------------------------
void DegradeToNative(const char* const pszReason, const bool bPinSession)
{
	const MovementProgram_t* const pPrevious = s_Client.program;
	const uint32 nGeneration = s_Client.generation;

	if (bPinSession && nGeneration != 0)
	{
		if (s_Client.disabledGeneration != nGeneration)
		{
			s_Client.disabledGeneration = nGeneration;
			Warning(eDLL_T::CLIENT, "Movement: %s (program \"%s\", session %u); falling back to native movement prediction for this session\n",
				pszReason, pPrevious ? pPrevious->name : "<none>", nGeneration);
		}
	}
	else if (pszReason)
	{
		WarnRateLimited(s_WarnTransient, pszReason);
	}

	const uint32 nOwned = s_Committed.valid && s_Committed.session == nGeneration
		? s_Committed.state[MOVEMENT_WEAPON_LOCK_STATE_SLOT]
		: s_Client.baseline[MOVEMENT_WEAPON_LOCK_STATE_SLOT];
	QueueWeaponRelease(nOwned);

	if (nGeneration)
		MovementPresentation_ResetSession(nGeneration);

	QueueReset(pPrevious, s_Client.baselineCommand);
	s_Client.program = nullptr;
	s_Client.baselineValid = false;
	s_Committed = MovementPresentation_t();
	InvalidatePredictions();
}

const MovementProgram_t* ActiveProgram(const uintp player)
{
	return s_Client.player == player ? s_Client.program : nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: records the presentation events a command raised, once per command
//          (a replay of the same command presents nothing new)
//-----------------------------------------------------------------------------
void RecordEvents(const MovementEvaluation_t& sample, const bool bFirstPrediction)
{
	if (!bFirstPrediction || !sample.eventMask || !sample.program->presentation[0])
		return;

	PresentedCommand_t& ledger = s_Client.presented[sample.command % MOVEMENT_COMMAND_STORAGE];

	if (!ledger.valid || ledger.command != sample.command)
		ledger = { sample.command, 0, true };

	const uint32 nFresh = sample.eventMask & ~ledger.mask;

	for (unsigned i = 0; i < MOVEMENT_EVENTS; ++i)
	{
		if (!(nFresh & (1u << i)))
			continue;

		if (s_Client.eventCount == PRESENTATION_QUEUE)
		{
			WarnRateLimited(s_WarnEventOverflow, "presentation event queue full; dropping excess events");
			return;
		}

		s_Client.events[s_Client.eventCount++] = { sample.program, sample.command, static_cast<int>(i), sample.events[i] };
	}

	ledger.mask |= nFresh;
}

// What the evaluation needs to tell whether the session it started with is
// still current: native touch and think callbacks can change it during the solve.
struct SessionCheck_t
{
	const MovementProgram_t* program;
	uint32 generation;
};

bool SessionCurrent(const void* const pUser)
{
	const SessionCheck_t& check = *static_cast<const SessionCheck_t*>(pUser);
	return s_Client.program == check.program && s_Client.generation == check.generation;
}

//-----------------------------------------------------------------------------
// Purpose: the game's movement solve: runs the program around it for the
//          local player's replayed commands
//-----------------------------------------------------------------------------
void SolveImpl(const uintp movement)
{
	if (MovementEval_Current() || (!s_Client.program && !s_Client.pendingWeaponRelease))
		return v_MovementClient_Solve(reinterpret_cast<CGameMovement*>(movement));

	const uintp player = reinterpret_cast<uintp>(reinterpret_cast<CGameMovement*>(movement)->player);

	if (!player)
		return v_MovementClient_Solve(reinterpret_cast<CGameMovement*>(movement));

	const uintp command = g_MovementClientNative.CurrentCommand(player);

	if (!command)
		return v_MovementClient_Solve(reinterpret_cast<CGameMovement*>(movement));

	if (s_Client.pendingWeaponRelease)
	{
		if (!s_Client.predicting)
			return v_MovementClient_Solve(reinterpret_cast<CGameMovement*>(movement));

		if (PlayerHandle(player) != s_Client.pendingWeaponPlayerHandle)
			ClearWeaponRelease();
		else if (!MovementWeaponLock_Release(g_MovementClientNative, player, s_Client.pendingWeaponHandle, false))
			return v_MovementClient_Solve(reinterpret_cast<CGameMovement*>(movement));
		else
			ClearWeaponRelease();
	}

	if (!s_Client.program)
		return v_MovementClient_Solve(reinterpret_cast<CGameMovement*>(movement));

	if (player != s_Client.player || !s_Client.inUpdate)
		return v_MovementClient_Solve(reinterpret_cast<CGameMovement*>(movement));

	const uint32 nNumber = MovementEval_CommandNumber(command);

	if (!s_Client.baselineValid || (s_Client.needsRestore && !s_Client.restored))
	{
		WarnRateLimited(s_WarnTransient, "native prediction baseline not restored; using native movement for this command");
		return v_MovementClient_Solve(reinterpret_cast<CGameMovement*>(movement));
	}

	const MovementState_t* before = nullptr;
	const MovementJumpState_t* pUnusedJump = nullptr;

	if (!MovementSelectPredecessor(nNumber, s_Client.baselineValid, s_Client.baselineCommand, s_Client.baseline, s_Client.baselineJump,
		s_Client.predictions, before, pUnusedJump))
	{
		WarnRateLimited(s_WarnTransient, "command outside prediction window or missing predecessor; using native movement for this command");
		return v_MovementClient_Solve(reinterpret_cast<CGameMovement*>(movement));
	}

	const MovementProgram_t* const pProgram = s_Client.program;

	MovementRunContext_t context;
	context.domain = MovementDomain_t::CLIENT;
	context.movement = movement;
	context.player = player;
	context.command = command;
	context.program = pProgram;
	context.before = before;
	context.solve = v_MovementClient_Solve;
	const SessionCheck_t session = { pProgram, s_Client.generation };
	context.isCurrent = &SessionCurrent;
	context.user = &session;

	MovementEvaluation_t sample;

	switch (MovementEval_Run(context, sample))
	{
	case MovementOutcome_t::COMPLETED:
	{
		MovementCommandState_t& saved = s_Client.predictions[nNumber % MOVEMENT_COMMAND_STORAGE];
		saved.state = sample.state;
		saved.command = nNumber;
		saved.time = sample.time;
		saved.valid = true;
		RecordEvents(sample, MoveField<uint8>(command, USERCMD_HASBEENPREDICTED_OFFSET) == 0);
		return;
	}

	case MovementOutcome_t::STALE:
		return;

	case MovementOutcome_t::SETUP_FAILED:
		DegradeToNative("MOVE_SETUP callback failed; inspect the script console", true);
		return v_MovementClient_Solve(reinterpret_cast<CGameMovement*>(movement));

	case MovementOutcome_t::SIMULATE_FAILED:
		DegradeToNative("MOVE_SIMULATE callback failed; inspect the script console", true);
		return v_MovementClient_Solve(reinterpret_cast<CGameMovement*>(movement));

	case MovementOutcome_t::SCOPE_FAILED:
		DegradeToNative("native checkpoint scope is unavailable", true);
		return v_MovementClient_Solve(reinterpret_cast<CGameMovement*>(movement));

	case MovementOutcome_t::CHECKPOINT_FAILED:
		DegradeToNative("native checkpoint callback failed; inspect the script console", true);
		return;

	default:
		DegradeToNative("MOVE_FINISH callback failed; inspect the script console", true);
		return;
	}
}

//-----------------------------------------------------------------------------
// Purpose: the game's movement solve. With delta_movement_trace, logs the
//          origin and velocity after every solve of the local player's
//          commands (MOVTRACE_C: command, first prediction flag, origin,
//          velocity), to compare with the server's MOVTRACE line of the same
//          command.
//-----------------------------------------------------------------------------
}

void CGameMovement::PlayerMoveClient(CGameMovement* const pMovement)
{
	using namespace MovementClientImpl;
	const uintp movement = reinterpret_cast<uintp>(pMovement);
	SolveImpl(movement);

	static const ConVar* s_pTrace = nullptr;

	if (!s_pTrace && g_pCVar)
		s_pTrace = g_pCVar->FindVar("delta_movement_trace");

	if (s_pTrace && s_pTrace->GetBool() && !MovementEval_Current())
	{
		const uintp player = reinterpret_cast<uintp>(reinterpret_cast<CGameMovement*>(movement)->player);
		const uintp moveData = reinterpret_cast<uintp>(reinterpret_cast<CGameMovement*>(movement)->mv);
		const uintp command = player ? g_MovementClientNative.CurrentCommand(player) : 0;

		if (moveData && command && player == s_Client.player)
		{
			const MoveVector_t& origin = Movement_ReadVector(reinterpret_cast<CMoveData*>(moveData)->m_vecAbsOrigin);
			const MoveVector_t& velocity = Movement_ReadVector(reinterpret_cast<CMoveData*>(moveData)->m_vecVelocity);
			Warning(eDLL_T::CLIENT, "MOVTRACE_C %u %d %.3f %.3f %.3f %.3f %.3f %.3f\n", MovementEval_CommandNumber(command),
				MoveField<uint8>(command, USERCMD_HASBEENPREDICTED_OFFSET) ? 1 : 0, origin.x, origin.y, origin.z, velocity.x, velocity.y, velocity.z);
		}
	}

}

void CGameMovement::PrepareMoveClient(CGameMovement* const pMovement)
{
	const uintp movement = reinterpret_cast<uintp>(pMovement);
	v_MovementClient_PrepareMove(reinterpret_cast<CGameMovement*>(movement));
	MovementEval_ApplyPreparedCaps(movement);
}

namespace MovementClientImpl
{

//-----------------------------------------------------------------------------
// The authority state of the server's entity frames
//-----------------------------------------------------------------------------
void DrainAuthority()
{
	uint32 nMalformed = 0;
	uint32 nDropped = 0;

	s_Pending.Drain(
		[](const MovementAuthorityMessage_t& incoming)
		{
			s_Client.receivedAuthority = true;
			s_Client.authorities[incoming.frame % MOVEMENT_COMMAND_STORAGE] = incoming;
		},
		nMalformed, nDropped);

	if (nMalformed || nDropped)
	{
		uint32 nSuppressed = 0;

		if (s_WarnAuthorityQueue.ShouldWarn(GetTickCount64(), MOVEMENT_WARN_INTERVAL_MS, nSuppressed))
		{
			Warning(eDLL_T::CLIENT, "Movement: ignored %u malformed and %u overflowed authority snapshot(s); continuing with native fallback where needed (%u suppressed)\n",
				nMalformed, nDropped, nSuppressed);
		}
	}
}

//-----------------------------------------------------------------------------
// Purpose: handles a transient frame where authority or predictable player
//          state is not ready (e.g. killcam, spectator, respawn, packet loss,
//          map transition). Runs native prediction normally and tears down any
//          stale client presentation after AUTHORITY_STALE_MILLISECONDS.
//-----------------------------------------------------------------------------
void FallbackNativeUpdate(CPrediction* const prediction, const int nSlot, const bool bNewWorld, const bool bValidFrame,
	const uint32 nAcknowledged, const int nOutgoing)
{
	const uint64 nNow = GetTickCount64();

	if (!s_Client.waitingSince)
		s_Client.waitingSince = nNow;

	s_Committed.valid = false;
	InvalidatePredictions();

	const uint64 nElapsed = nNow - s_Client.waitingSince;

	if (s_Client.program && nElapsed >= AUTHORITY_STALE_MILLISECONDS)
	{
		DegradeToNative("authority snapshot paused or player not predictable; suspending script prediction until resync", false);
		DispatchPresentation();
	}
	else if (!s_Client.program && s_Client.receivedAuthority && nElapsed >= AUTHORITY_IDLE_CLEAR_MILLISECONDS)
	{
		s_Client.receivedAuthority = false;
		s_Client.waitingSince = 0;
	}

	v_MovementClient_Update(prediction, nSlot, bNewWorld, bValidFrame, nAcknowledged, nOutgoing);
}

//-----------------------------------------------------------------------------
// Purpose: after the engine applied a packet's entities: remembers the entity
//          frame and the command acknowledgement the native prediction
//          restarts from. Only this completed callback follows entity
//          application, the original prediction buffer's publication and the
//          promotion of the native acknowledgement.
//-----------------------------------------------------------------------------
} // namespace MovementClientImpl

void CPrediction::PostNetworkDataReceived(CPrediction* const prediction, const int nAcknowledgedCommands, const bool bChangedEntities)
{
	using namespace MovementClientImpl;
	v_MovementClient_PostNetworkDataReceived(prediction, nAcknowledgedCommands, bChangedEntities);

	const CClientState* const pState = static_cast<const CClientState*>(g_pClientState);
	const Snapshot* const frame = pState ? pState->m_pPredictionFrame : nullptr;

	if (frame)
	{
		s_CommittedBaseline.frame = static_cast<uint32>(frame->m_nTickCount);
		s_CommittedBaseline.acknowledged = pState->m_nLastCommandAck;
		s_CommittedBaseline.valid = true;
	}
	else
	{
		s_CommittedBaseline = NativeBaseline_t();
	}
}


int C_BaseEntity::RestoreData(C_BaseEntity* const pPlayer, const uintp nUnused, const int nRelativeCommand, const int nKind)
{
	using namespace MovementClientImpl;
	const uintp player = reinterpret_cast<uintp>(pPlayer);
	const int nResult = v_MovementClient_Restore(pPlayer, nUnused, nRelativeCommand, nKind);

	if (s_Client.inUpdate && player == s_Client.player && nRelativeCommand == -1 && nKind == 2)
	{
		if (!s_CommittedBaseline.valid || s_CommittedBaseline.frame != s_Client.acceptedAuthority.frame
			|| s_CommittedBaseline.acknowledged != s_Client.baselineCommand)
		{
			WarnRateLimited(s_WarnRestore, "native restore saw a different completed entity baseline; deferring script prediction to next frame");
		}
		else
		{
			RestoreJumpState(player, s_Client.baselineJump);
			s_Client.restored = true;
		}
	}

	return nResult;
}

void CPrediction::RunCommand(CPrediction* const prediction, C_BasePlayer* const pPlayer, CUserCmd* const pCommand, IMoveHelper* const helper)
{
	using namespace MovementClientImpl;
	const uintp player = reinterpret_cast<uintp>(pPlayer);
	const uintp command = reinterpret_cast<uintp>(pCommand);
	if (!s_Client.program || !s_Client.inUpdate || player != s_Client.player)
	{
		v_MovementClient_RunCommand(prediction, pPlayer, pCommand, helper);
		return;
	}

	const uint32 nNumber = MovementEval_CommandNumber(command);
	const MovementState_t* pUnusedState = nullptr;
	const MovementJumpState_t* pPredecessorJump = nullptr;

	if (MovementSelectPredecessor(nNumber, s_Client.baselineValid, s_Client.baselineCommand, s_Client.baseline, s_Client.baselineJump,
		s_Client.predictions, pUnusedState, pPredecessorJump))
	{
		RestoreJumpState(player, *pPredecessorJump);
	}
	else
	{
		WarnRateLimited(s_WarnTransient, "native-input predecessor snapshot unavailable; running native command input");
	}

	v_MovementClient_RunCommand(prediction, pPlayer, pCommand, helper);

	MovementCommandState_t& saved = s_Client.predictions[nNumber % MOVEMENT_COMMAND_STORAGE];

	if (saved.valid && saved.command == nNumber)
		saved.jump = ReadJumpState(player);
}

namespace MovementClientImpl
{

inline uintp LocalPlayer(const int nSlot)
{
	return reinterpret_cast<uintp>(C_BasePlayer::GetCommandPlayer(nSlot));
}

//-----------------------------------------------------------------------------
// Purpose: the client's prediction pass: restores the program's state to the
//          server's at the accepted entity frame, then replays the commands
//          with the program
//-----------------------------------------------------------------------------
} // namespace MovementClientImpl

void CPrediction::Update(CPrediction* const prediction, const int nSlot, bool bNewWorld, const bool bValidFrame,
	const uint32 nAcknowledged, const int nOutgoing)
{
	using namespace MovementClientImpl;
	if (nSlot != 0 || s_Client.inUpdate)
	{
		v_MovementClient_Update(prediction, nSlot, bNewWorld, bValidFrame, nAcknowledged, nOutgoing);
		return;
	}

	DrainAuthority();

	if ((!s_Client.program && !s_Client.receivedAuthority) || !bValidFrame)
	{
		v_MovementClient_Update(prediction, nSlot, bNewWorld, bValidFrame, nAcknowledged, nOutgoing);
		return;
	}

	// The live selected frame can already name the next world while this pass
	// still predicts the previous one: admit only the completed baseline,
	// paired with its actual native acknowledgement.
	const NativeBaseline_t baseline = s_CommittedBaseline;

	if (!baseline.valid || baseline.acknowledged != nAcknowledged)
	{
		FallbackNativeUpdate(prediction, nSlot, bNewWorld, bValidFrame, nAcknowledged, nOutgoing);
		return;
	}

	const uint32 nFrame = baseline.frame;
	const MovementAuthorityMessage_t& staged = s_Client.authorities[nFrame % MOVEMENT_COMMAND_STORAGE];
	const MovementAuthorityMessage_t& message = staged.valid && staged.frame == nFrame ? staged : s_Client.acceptedAuthority;

	if (!message.valid || message.frame != nFrame)
	{
		FallbackNativeUpdate(prediction, nSlot, bNewWorld, bValidFrame, nAcknowledged, nOutgoing);
		return;
	}

	if (!s_pPredictionControl && g_pCVar)
		s_pPredictionControl = g_pCVar->FindVar("cl_predict");

	const bool bPredicting = s_pPredictionControl ? (s_pPredictionControl->GetInt() != 0) : true;
	const bool bChangedPrediction = s_Client.predicting != bPredicting;
	const uintp player = LocalPlayer(nSlot);

	if (!player || PlayerHandle(player) != message.handle || (bPredicting && !MoveField<uint8>(player, PLAYER_PREDICTABLE_OFFSET)))
	{
		FallbackNativeUpdate(prediction, nSlot, bNewWorld, bValidFrame, nAcknowledged, nOutgoing);
		return;
	}

	s_Client.waitingSince = 0;
	s_Client.player = player;

	// If command acknowledgement moved backwards (killcam, demo/full reset, reconnect),
	// clear stale prediction history and re-anchor cleanly instead of disconnecting.
	if (MovementCheckBackwardsAck(s_Client.ackValid, s_Client.previousAck, nAcknowledged))
	{
		WarnRateLimited(s_WarnBackwardsAck, "command acknowledgement moved backwards; resetting client prediction history");
		InvalidatePredictions();
		s_Client.baselineValid = false;
		s_Client.ackValid = false;
		s_Client.acceptedAuthority = MovementAuthorityMessage_t();
	}

	// A completed baseline may legitimately revisit an older cached frame. A
	// changed world invalidates script history in either direction; only the
	// presentation ledger survives while the program and session stay the same.
	const bool bChangedBaselineFrame = s_Client.acceptedAuthority.valid && s_Client.acceptedAuthority.frame != nFrame;

	const MovementProgram_t* pLocalProgram = message.enabled ? Movement_FindProgram(MovementDomain_t::CLIENT, message.name) : nullptr;
	bool bReportMismatch = false;
	const MovementProgramResolution_t resolution = MovementResolveClientProgram(
		message, pLocalProgram, s_Client.disabledGeneration, s_Client.mismatchReported, bReportMismatch);

	if (bReportMismatch)
		ReportProgramMismatch(message, pLocalProgram);

	const MovementProgram_t* const pProgram = resolution == MovementProgramResolution_t::ACTIVE ? pLocalProgram : nullptr;

	if (pProgram)
		s_Client.inputCapable = true;

	const bool bChangedSession = s_Client.generation != message.generation || s_Client.handle != message.handle || s_Client.program != pProgram;

	if (bChangedSession)
	{
		if (pProgram && MovementWeaponLock_HasHandle(message.state[MOVEMENT_WEAPON_LOCK_STATE_SLOT]))
		{
			ClearWeaponRelease();
		}
		else
		{
			const uint32 nOwned = s_Committed.valid && s_Committed.session == s_Client.generation
				? s_Committed.state[MOVEMENT_WEAPON_LOCK_STATE_SLOT]
				: s_Client.baseline[MOVEMENT_WEAPON_LOCK_STATE_SLOT];
			QueueWeaponRelease(nOwned);
		}

		if (s_Client.generation)
			MovementPresentation_ResetSession(s_Client.generation);

		QueueReset(s_Client.program, nAcknowledged);
		s_Client.program = pProgram;
		s_Client.generation = message.generation;
		s_Client.handle = message.handle;
		s_Committed = MovementPresentation_t();
		s_Client.baselineValid = false;
		InvalidatePredictions();

		for (PresentedCommand_t& event : s_Client.presented)
			event.valid = false;
	}

	s_Client.acceptedAuthority = message;
	const MovementCommandState_t& predicted = s_Client.predictions[nAcknowledged % MOVEMENT_COMMAND_STORAGE];
	const bool bMatchingPrediction = predicted.valid && predicted.command == nAcknowledged && predicted.state == message.state && predicted.jump == message.jump;
	const bool bRepeatedBaseline = s_Client.baselineValid && s_Client.baselineCommand == nAcknowledged
		&& s_Client.baseline == message.state && s_Client.baselineJump == message.jump;

	s_Client.needsRestore = pProgram != nullptr && bPredicting
		&& (bChangedSession || bChangedPrediction || bChangedBaselineFrame || (!bMatchingPrediction && !bRepeatedBaseline));
	s_Client.restored = false;
	s_Client.baseline = message.state;
	s_Client.baselineJump = message.jump;
	s_Client.baselineCommand = nAcknowledged;
	s_Client.baselineValid = true;
	s_Client.previousAck = nAcknowledged;
	s_Client.ackValid = true;

	if (bChangedPrediction)
		InvalidatePredictions();

	s_Client.predicting = bPredicting;

	if (!pProgram)
	{
		v_MovementClient_Update(prediction, nSlot, bNewWorld, bValidFrame, nAcknowledged, nOutgoing);
		DispatchPresentation();
		return;
	}

	if (s_Client.needsRestore)
	{
		// Both native command skip paths must be invalidated. The native pass
		// restores this accepted frame's entity state, then replays from its own
		// acknowledgement index. A retransmitted full frame may have an older
		// simulated command; its frozen custom state must travel with its pose.
		prediction->ForceReprediction(nSlot);
		bNewWorld = true;
		InvalidatePredictions();
	}

	s_Client.inUpdate = bPredicting;
	v_MovementClient_Update(prediction, nSlot, bNewWorld, bValidFrame, nAcknowledged, nOutgoing);
	s_Client.inUpdate = false;

	if (s_Client.needsRestore && !s_Client.restored)
	{
		InvalidatePredictions();
		s_Client.baselineValid = false;

		if (bPredicting && static_cast<uint32>(nOutgoing) != nAcknowledged)
			WarnRateLimited(s_WarnRestore, "native entity rewind was not observed; using native movement until next baseline");
	}

	s_Committed.valid = false;
	const uint32 nFinalCommand = bPredicting ? static_cast<uint32>(nOutgoing) : nAcknowledged;
	const MovementCommandState_t& final = s_Client.predictions[nFinalCommand % MOVEMENT_COMMAND_STORAGE];

	if (s_Client.program && (nFinalCommand == nAcknowledged || (final.valid && final.command == nFinalCommand)))
	{
		s_Committed.program = s_Client.program;
		s_Committed.session = message.generation;
		s_Committed.command = nFinalCommand;
		s_Committed.player = player;
		s_Committed.time = nFinalCommand == nAcknowledged ? message.time : final.time;
		s_Committed.state = nFinalCommand == nAcknowledged ? message.state : final.state;
		s_Committed.valid = true;
	}

	DispatchPresentation();
}

namespace MovementClientImpl
{

//-----------------------------------------------------------------------------
// Custom command input: the program's button word rides in the six camera
// words of the usercmd (movement_input.h)
//-----------------------------------------------------------------------------
std::atomic<bool> s_bInputReady{ false };
thread_local bool s_bWritingCustomInput = false;

//-----------------------------------------------------------------------------
// Purpose: after the game built a usercmd: sets or clears the custom input.
//          This precedes the game's seed, storage, verified copy and CRC, which
//          all keep the six words and the presence byte.
//-----------------------------------------------------------------------------
int64 MovementClient_BuildTail_Hook(const uintp input, const int nSlot, const uintp command, const uintp previous)
{
	const uintp caller = reinterpret_cast<uintp>(_ReturnAddress());
	const int64 nResult = v_MovementClient_BuildCommandTail(input, nSlot, command, previous);

	if (nSlot != 0 || !command || !s_bInputReady.load(std::memory_order_acquire)
		|| caller != ClientBase() + BUILD_TAIL_RETURN_RVA || !s_Client.inputCapable)
		return nResult;

	// Split screen mirroring can copy an earlier command at this seam. Presence
	// belongs to this build, not to the copied baseline.
	const MovementCommandInput_t empty;
	memcpy(reinterpret_cast<void*>(command + MOVEMENT_INPUT_OFFSET), &empty, sizeof(empty));
	MoveField<uint8>(command, MOVEMENT_INPUT_PRESENCE_OFFSET) = 0;

	const uintp player = LocalPlayer(nSlot);
	const MovementProgram_t* const pProgram = player ? ActiveProgram(player) : nullptr;

	if (!pProgram || !pProgram->inputCallback[0])
		return nResult;

	if (s_Client.inputDisabledGeneration != 0 && s_Client.inputDisabledGeneration == s_Client.generation)
		return nResult;

	uint32 nButtons = 0;

	if (!Movement_DispatchInput(*pProgram, MovementEval_CommandNumber(command), nButtons))
	{
		s_Client.inputDisabledGeneration = s_Client.generation;
		Warning(eDLL_T::CLIENT, "Movement: input callback '%s' failed (session %u); disabling custom movement input for this session\n",
			pProgram->inputCallback, s_Client.generation);
		return nResult;
	}

	const MovementCommandInput_t payload = { nButtons, {} };
	memcpy(reinterpret_cast<void*>(command + MOVEMENT_INPUT_OFFSET), &payload, sizeof(payload));
	MoveField<uint8>(command, MOVEMENT_INPUT_PRESENCE_OFFSET) = 1;
	return nResult;
}

int64 MovementClient_WriteUsercmd_Hook(const uintp writer, const uintp to, const uintp from)
{
	const bool bPrevious = s_bWritingCustomInput;
	s_bWritingCustomInput = to != 0 && s_bInputReady.load(std::memory_order_acquire) && s_Client.inputCapable
		&& MoveField<uint8>(to, MOVEMENT_INPUT_PRESENCE_OFFSET) != 0;
	const int64 nResult = v_MovementClient_WriteUsercmd(writer, to, from);
	s_bWritingCustomInput = bPrevious;
	return nResult;
}

//-----------------------------------------------------------------------------
// Purpose: the game writes a float as a change bit and 32 raw bits. At the six
//          camera data calls of a command with custom input the same words are
//          written as integers (identical wire bits), so every bit of the
//          program's button word survives, including NaN patterns.
//-----------------------------------------------------------------------------
bool MovementClient_WriteDeltaFloat_Hook(const uintp writer, const uintp nUnused, const float flFrom, const float flTo)
{
	if (s_bWritingCustomInput)
	{
		const uintp caller = reinterpret_cast<uintp>(_ReturnAddress());

		for (const ptrdiff_t nReturn : CAMERA_RETURN_RVAS)
		{
			if (caller != ClientBase() + nReturn)
				continue;

			uint32 nFromBits = 0, nToBits = 0;
			memcpy(&nFromBits, &flFrom, sizeof(nFromBits));
			memcpy(&nToBits, &flTo, sizeof(nToBits));

			const bool bChanged = nFromBits != nToBits;
			reinterpret_cast<bf_write*>(writer)->WriteUBitLong(bChanged ? 1 : 0, 1);

			if (bChanged)
				reinterpret_cast<bf_write*>(writer)->WriteUBitLong(nToBits, 32);

			return bChanged;
		}
	}

	return v_MovementClient_WriteDeltaFloat(writer, nUnused, flFrom, flTo);
}

//-----------------------------------------------------------------------------
// The native table of the client module
//-----------------------------------------------------------------------------
void* Native_PlayerField(const uintp player, const MovementPlayerField_t field)
{
	return Movement_NativePlayerField(reinterpret_cast<C_BasePlayer*>(player), field);
}
MoveVector_t Native_PlayerVector(const uintp player, const MovementPlayerField_t field)
{
	C_BasePlayer* const pPlayer = reinterpret_cast<C_BasePlayer*>(player);
	const Vector& value = field == MovementPlayerField_t::GRAVITY_UP ? pPlayer->GetMovementGravityUp() : pPlayer->GetMovementWallNormal();
	return { value.x, value.y, value.z };
}
uintp Native_CurrentCommand(const uintp player) { return reinterpret_cast<uintp>(reinterpret_cast<C_BasePlayer*>(player)->GetMovementCurrentCommand()); }
uint32 Native_Handle(const uintp entity) { return reinterpret_cast<C_BaseEntity*>(entity)->GetRefEHandle().ToInt(); }
uint32 Native_Flags(const uintp player) { return reinterpret_cast<C_BasePlayer*>(player)->GetFlags(); }
uint8 Native_MoveType(const uintp player) { return reinterpret_cast<C_BasePlayer*>(player)->GetMoveType(); }
void* Native_ScriptInstance(const uintp player) { return reinterpret_cast<C_BasePlayer*>(player)->GetScriptInstance(); }
uintp Native_ActiveWeapon(const uintp player) { return reinterpret_cast<uintp>(reinterpret_cast<C_BasePlayer*>(player)->GetActiveWeapon()); }
void Native_WeaponTransition(const uintp player, const MovementWeaponTransition_t transition)
{
	C_BasePlayer* const pPlayer = reinterpret_cast<C_BasePlayer*>(player);
	switch (transition)
	{
	case MovementWeaponTransition_t::HOLSTER: pPlayer->Weapon_Disable_Script(); break;
	case MovementWeaponTransition_t::DEPLOY: pPlayer->Weapon_Enable_Script(); break;
	case MovementWeaponTransition_t::ENABLE: pPlayer->Weapon_EnableWithSlowDeploy_Script(); break;
	}
}
void Native_SetJumpState(const uintp player, const int nCount, const float flPower)
{
	C_BasePlayer* const pPlayer = reinterpret_cast<C_BasePlayer*>(player);
	pPlayer->SetMovementJumpCount(nCount);
	pPlayer->SetMovementJumpPower(flPower);
}
bool Native_IsAlive(const uintp player) { return reinterpret_cast<C_BasePlayer*>(player)->IsAlive(); }
bool Native_IsTitan(const uintp player) { return reinterpret_cast<C_BasePlayer*>(player)->IsTitan(); }

bool Native_IsOnGround(const uintp player) { return g_MovementGroundGetter[CLIENT](player) != 0; }
bool Native_IsWallRunning(const uintp player) { return reinterpret_cast<C_BasePlayer*>(player)->IsWallRunning(); }
bool Native_IsZiplining(const uintp player) { return reinterpret_cast<C_BasePlayer*>(player)->IsZiplining(); }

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
	C_BasePlayer* const pPlayer = reinterpret_cast<C_BasePlayer*>(player);
	const Vector eye = pPlayer->EyePosition();
	const Vector& origin = pPlayer->GetAbsOrigin();
	offset = { eye.x - origin.x, eye.y - origin.y, eye.z - origin.z };
}

bool Native_ReadEntityOrigin(const uintp entity, MoveVector_t& origin)
{
	const Vector& vecOrigin = reinterpret_cast<C_BaseEntity*>(entity)->GetAbsOrigin();
	origin = { vecOrigin.x, vecOrigin.y, vecOrigin.z };
	return Movement_IsFinite(origin);
}

uintp Native_ResolveEntity(const uint32 nHandle)
{
	const uint32 nIndex = nHandle & 0xFFFFu;

	if (nHandle == MOVEMENT_INVALID_HANDLE || nHandle != Movement_NetworkHandle(nHandle))
		return 0;

	const uintp entry = ClientBase() + ENTITY_LIST_RVA + nIndex * ENTITY_ENTRY_SIZE;

	if ((MoveField<uint32>(entry, ENTITY_ENTRY_SERIAL_OFFSET) & MOVEMENT_NETWORK_SERIAL_MASK) != (nHandle >> MOVEMENT_ENTITY_ENTRY_BITS))
		return 0;

	return MoveField<uintp>(entry, ENTITY_ENTRY_ENTITY_OFFSET);
}

void Native_ReadTimes(float& flTime, float& flFrameTime)
{
	const CGlobalVarsBase* const globals = s_ppClientGlobals ? *s_ppClientGlobals : nullptr;

	if (!globals)
	{
		flTime = 0.0f;
		flFrameTime = -1.0f;
		return;
	}

	flTime = globals->curtime;
	flFrameTime = globals->frametime;
}

void Native_TraceHull(const MoveVector_t& start, const MoveVector_t& end, const MoveVector_t& mins, const MoveVector_t& maxs,
	const uint32 nMask, const uintp player, const int nCollisionGroup, CGameTrace* const pTrace)
{
	const Vector nativeStart(start.x, start.y, start.z), nativeEnd(end.x, end.y, end.z);
	const Vector nativeMins(mins.x, mins.y, mins.z), nativeMaxs(maxs.x, maxs.y, maxs.z);
	v_MovementClient_TraceHull(&nativeStart, &nativeEnd, &nativeMins, &nativeMaxs,
		nMask, reinterpret_cast<C_BasePlayer*>(player), nCollisionGroup, pTrace);
}

const char* Native_SurfaceName(int nIndex)
{
	IPhysicsSurfaceProps* const pProps = *g_ClientDll.Offset(SURFACE_PROPS_RVA).RCast<IPhysicsSurfaceProps**>();
	if (!pProps)
		return nullptr;
	nIndex = std::max(nIndex, 0);
	return nIndex < pProps->SurfacePropCount() ? pProps->GetPropName(nIndex) : nullptr;
}

bool Native_Ready() { return s_bAttached; }
}

const MovementNative_t g_MovementClientNative =
{
	MovementDomain_t::CLIENT, "client",
	&MovementClientImpl::Native_PlayerField, &MovementClientImpl::Native_PlayerVector, &MovementClientImpl::Native_CurrentCommand,
	&MovementClientImpl::Native_Handle, &MovementClientImpl::Native_Flags, &MovementClientImpl::Native_MoveType,
	&MovementClientImpl::Native_ScriptInstance, &MovementClientImpl::Native_ActiveWeapon, &MovementClientImpl::Native_WeaponTransition, &MovementClientImpl::Native_SetJumpState,
	&MovementClientImpl::Native_IsAlive, &MovementClientImpl::Native_IsTitan, &MovementClientImpl::Native_IsOnGround, &MovementClientImpl::Native_IsWallRunning, &MovementClientImpl::Native_IsZiplining,
	&MovementClientImpl::Native_ReadHull, &MovementClientImpl::Native_ReadEyeOffset, &MovementClientImpl::Native_ReadEntityOrigin, &MovementClientImpl::Native_ResolveEntity, &MovementClientImpl::Native_ReadTimes,
	&MovementClientImpl::Native_TraceHull, &MovementClientImpl::Native_SurfaceName, &MovementClientImpl::Native_Ready
};

DECLARE_HOOK(MovementClientSolve, "client.dll + 0x3BEC30 : 48 8B C4 55 41 56 41 57 48 8D 68 A1 48 81 EC B0",
	&v_MovementClient_Solve, &CGameMovement::PlayerMoveClient);
DECLARE_HOOK(MovementClientPrepareMove, "client.dll + 0x1D66E0 : 40 53 48 83 EC 20 80 B9 48 03 00 00 00 48 8B D9",
	&v_MovementClient_PrepareMove, &CGameMovement::PrepareMoveClient);
DECLARE_HOOK(MovementClientUpdate, "client.dll + 0x259AD0 : 48 8B C4 44 88 40 18 57 41 54 41 55 41 56 41 57",
	&v_MovementClient_Update, static_cast<decltype(v_MovementClient_Update)>(&CPrediction::Update));
DECLARE_HOOK(MovementClientRestore, "client.dll + 0x382750 : 48 8B C4 57 41 56 41 57 48 81 EC A0 00 00 00 48",
	&v_MovementClient_Restore, static_cast<decltype(v_MovementClient_Restore)>(&C_BaseEntity::RestoreData));
DECLARE_HOOK(MovementClientRunCommand, "client.dll + 0x257860 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57",
	&v_MovementClient_RunCommand, static_cast<decltype(v_MovementClient_RunCommand)>(&CPrediction::RunCommand));
DECLARE_HOOK(MovementClientPostNetworkDataReceived, "client.dll + 0x256910 : 44 88 44 24 18 89 54 24 10 55 53 56 57 41 54 41",
	&v_MovementClient_PostNetworkDataReceived, static_cast<decltype(v_MovementClient_PostNetworkDataReceived)>(&CPrediction::PostNetworkDataReceived));
DECLARE_HOOK(MovementClientBuildCommandTail, "client.dll + 0x1FB920 : 4C 8B DC 53 57 48 81 EC 98 00 00 00 48 8B 05 DD",
	&v_MovementClient_BuildCommandTail, &MovementClientImpl::MovementClient_BuildTail_Hook);
DECLARE_HOOK(MovementClientWriteUsercmd, "client.dll + 0x2A68E0 : 4C 89 44 24 18 48 89 54 24 10 53 55 56 57 41 54",
	&v_MovementClient_WriteUsercmd, &MovementClientImpl::MovementClient_WriteUsercmd_Hook);
DECLARE_HOOK(MovementClientWriteDeltaFloat, "client.dll + 0x2A2D60 : 48 83 EC 28 0F 2E D3 4C 63 49 10 4C 8B C1 41 8D",
	&v_MovementClient_WriteDeltaFloat, &MovementClientImpl::MovementClient_WriteDeltaFloat_Hook);

ON_DLL_LOAD_CLIENT_RELIESON("client.dll", MovementClientNative,
	(HookBinding_MovementCheckpointClientFriction, HookBinding_MovementCheckpointClientDuck,
	HookBinding_MovementCheckpointClientJump, HookBinding_MovementCheckpointClientGround,
	HookBinding_MovementCheckpointClientWalk, HookBinding_MovementCheckpointClientPlayerScale,
	HookBinding_MovementCheckpointClientCanSprint, HookBinding_MovementCheckpointClientDuckRequest,
	HookBinding_MovementCheckpointClientDuckDuration, HookBinding_MovementCheckpointClientDuckReverseUp,
	HookBinding_MovementCheckpointClientDuckReverseDown, HookBinding_MovementCheckpointClientJumpHeight,
	HookBinding_MovementCheckpointClientAcceleration, HookBinding_MovementCheckpointClientDeceleration,
	HookBinding_MovementCheckpointClientGroundPublish, HookBinding_MovementCheckpointClientStartGravity,
	HookBinding_MovementCheckpointClientFinishGravity, HookBinding_MovementCheckpointClientDuckFraction), [](CModule& module)
{
	using namespace MovementClientImpl;
	s_ppClientGlobals = module.Offset(0xB55170).RCast<CGlobalVarsBase**>();
	Module_CheckedRVA(module, 0xFAD10, "48 89 5C 24 08 57 48 81 EC A0 00 00 00 4C 89 4C").GetPtr(v_MovementClient_TraceHull);
	g_MovementGroundGetter[CLIENT] = Module_CheckedRVA(module, 0x23B070, "8B 81 BC 01 00 00 83 F8 FF 74 24 0F B7 C8 81 F9").RCast<uintp(*)(uintp)>();
	g_MovementDecelerationGetter[CLIENT] = Module_CheckedRVA(module, 0x1CC9A0, "40 53 48 83 EC 20 48 8B 41 08 48 8B D9 83 B8 C0").RCast<float(*)(uintp)>();
	s_bInputReady.store(true, std::memory_order_release);
	s_bAttached = true;
	Movement_AddScriptRegistration();
});

ON_DLL_UNLOAD_CLIENT("client.dll", MovementClientShutdown, [](CModule&)
{
	MovementClientImpl::s_bInputReady.store(false, std::memory_order_release);
	MovementClientImpl::s_bAttached = false;
	Movement_ResetConnection();
	MovementClientImpl::s_ppClientGlobals = nullptr;
});


//-----------------------------------------------------------------------------
// Purpose: a server's string command that carries the authority state
// Output : true when the command was one (it must not reach the console)
//-----------------------------------------------------------------------------
bool Movement_ConsumeAuthorityCommand(const char* const pszCommand)
{
	constexpr size_t nLength = sizeof(MOVEMENT_AUTHORITY_COMMAND) - 1;

	if (!pszCommand || strncmp(pszCommand, MOVEMENT_AUTHORITY_COMMAND, nLength) != 0 || (pszCommand[nLength] != '\0' && pszCommand[nLength] != ' '))
		return false;

	// The state is dropped while this half is not ready.
	if (!MovementClientImpl::s_bAttached)
		return true;

	MovementClientImpl::s_Pending.PushCommand(pszCommand);
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: forgets the connection's session (a new signon or a new CLIENT VM)
//-----------------------------------------------------------------------------
void Movement_ResetConnection()
{
	MovementPresentation_Reset();
	MovementClientImpl::s_Committed = MovementPresentation_t();
	MovementClientImpl::s_Client.inputCapable = false;
	MovementClientImpl::QueueReset(MovementClientImpl::s_Client.program, MovementClientImpl::s_Client.baselineCommand);
	MovementClientImpl::DispatchPresentation();
	MovementClientImpl::s_CommittedBaseline = MovementClientImpl::NativeBaseline_t();
	MovementClientImpl::s_Client.program = nullptr;
	MovementClientImpl::ClearWeaponRelease();
	MovementClientImpl::s_Client.generation = 0;
	MovementClientImpl::s_Client.handle = MOVEMENT_INVALID_HANDLE;
	MovementClientImpl::s_Client.baselineCommand = MovementClientImpl::s_Client.previousAck = 0;
	MovementClientImpl::s_Client.baseline = {};
	MovementClientImpl::s_Client.baselineJump = MovementJumpState_t();
	MovementClientImpl::s_Client.acceptedAuthority = MovementAuthorityMessage_t();
	MovementClientImpl::InvalidatePredictions();

	for (MovementAuthorityMessage_t& value : MovementClientImpl::s_Client.authorities)
		value.valid = false;

	for (MovementClientImpl::PresentedCommand_t& value : MovementClientImpl::s_Client.presented)
		value.valid = false;

	MovementClientImpl::s_Client.eventCount = 0;
	MovementClientImpl::s_Client.receivedAuthority = MovementClientImpl::s_Client.baselineValid = MovementClientImpl::s_Client.ackValid = false;
	MovementClientImpl::s_Client.mismatchReported = 0;
	MovementClientImpl::s_Client.disabledGeneration = 0;
	MovementClientImpl::s_Client.inputDisabledGeneration = 0;
	MovementClientImpl::s_Client.inUpdate = MovementClientImpl::s_Client.needsRestore = MovementClientImpl::s_Client.restored = false;
	MovementClientImpl::s_Client.predicting = true;
	MovementClientImpl::s_Client.player = 0;
	MovementClientImpl::s_Client.waitingSince = 0;

	MovementClientImpl::s_WarnAuthorityQueue.Reset();
	MovementClientImpl::s_WarnEventOverflow.Reset();
	MovementClientImpl::s_WarnTransient.Reset();
	MovementClientImpl::s_WarnRestore.Reset();
	MovementClientImpl::s_WarnBackwardsAck.Reset();
	MovementClientImpl::s_Pending.Clear();
}

//-----------------------------------------------------------------------------
// Purpose: the committed program state the presentation script reads; null
//          while prediction runs or nothing is committed
//-----------------------------------------------------------------------------
const MovementPresentation_t* Movement_ReadPresentation()
{
	return !MovementClientImpl::s_Client.inUpdate && MovementClientImpl::s_Committed.valid ? &MovementClientImpl::s_Committed : nullptr;
}

const MovementProgram_t* MovementClient_ActiveProgram(const uintp player)
{
	return MovementClientImpl::ActiveProgram(player);
}

//-----------------------------------------------------------------------------
// Purpose: the session of the presentation overrides of the local player (zero
//          when there is none)
//-----------------------------------------------------------------------------
uint32 MovementClient_ViewSession(const uintp player)
{
	return MovementClientImpl::ActiveProgram(player) ? MovementClientImpl::s_Client.generation : 0;
}
