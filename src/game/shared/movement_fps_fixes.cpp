//=============================================================================//
//
// Purpose: FPS-independent movement/particle time handling.
//   - client.dll+0x186006/+0x337ABB skipped particle updates whenever
//     frametime <= 0.001 s, which froze them above 1000 FPS.
//   - client.dll+0x1CBD00 and server_local.dll+0x14C240 decremented the integer
//     duck timers by (int)(frametime * 1000), losing the fractional
//     millisecond every command; crouch transitions ran slower at high FPS.
//
//=============================================================================//
#include "core/stdafx.h"

namespace
{
constexpr ptrdiff_t CLIENT_GLOBALS_RVA = 0xB55170;
constexpr ptrdiff_t SERVER_GLOBALS_RVA = 0xC310C0;
constexpr ptrdiff_t GLOBALS_FRAMETIME_OFFSET = 0x1C;

constexpr ptrdiff_t MOVEMENT_PLAYER_OFFSET = 0x8;

// C_BasePlayer / CBasePlayer local player timers (integer milliseconds).
constexpr ptrdiff_t CLIENT_DUCK_TIMER_OFFSET = 0x26E4;       // 9956
constexpr ptrdiff_t CLIENT_DUCK_JUMP_TIMER_OFFSET = 0x26F0;  // 9960
constexpr ptrdiff_t CLIENT_SWIM_SOUND_TIMER_OFFSET = 0x2D30; // 11568 float
constexpr ptrdiff_t SERVER_DUCK_TIMER_OFFSET = 0xD9C;        // 3484
constexpr ptrdiff_t SERVER_DUCK_JUMP_TIMER_OFFSET = 0xDA0;   // 3488
constexpr ptrdiff_t SERVER_SWIM_SOUND_TIMER_OFFSET = 0x1B64; // 7012 float

// The server notifies the player's local network state that these fields changed.
constexpr ptrdiff_t SERVER_LOCAL_DATA_OFFSET = 0xD78;        // 3448

constexpr size_t DUCK_STATE_SLOTS = 128;

struct DuckTimerCarry_t
{
	int expected = 0;
	float fraction = 0.0f;
};

struct DuckPlayerState_t
{
	const void* pPlayer = nullptr;
	DuckTimerCarry_t transition;
	DuckTimerCarry_t jumpFinish;
};

static const uint8* const* g_ppClientGlobals;
static const uint8* const* g_ppServerGlobals;
static DuckPlayerState_t s_ClientStates[DUCK_STATE_SLOTS];
static DuckPlayerState_t s_ServerStates[DUCK_STATE_SLOTS];
static uint32 s_ClientStateCursor;
static uint32 s_ServerStateCursor;

DuckPlayerState_t& FindDuckState(DuckPlayerState_t* const states, uint32& cursor, const void* const pPlayer)
{
	for (size_t i = 0; i < DUCK_STATE_SLOTS; ++i)
	{
		if (states[i].pPlayer == pPlayer)
			return states[i];
	}

	for (size_t i = 0; i < DUCK_STATE_SLOTS; ++i)
	{
		if (!states[i].pPlayer)
		{
			states[i] = {};
			states[i].pPlayer = pPlayer;
			return states[i];
		}
	}

	DuckPlayerState_t& state = states[cursor++ % DUCK_STATE_SLOTS];
	state = {};
	state.pPlayer = pPlayer;
	return state;
}

// Consumes elapsed milliseconds, carrying the fractional millisecond into the
// next command so the timer tracks real elapsed time at any FPS. Any external
// write (a reset, reversal or prediction snapshot restore) restarts the carry.
void StepDuckTimer(int& timer, DuckTimerCarry_t& carry, const float flElapsedMs)
{
	if (timer <= 0)
	{
		carry = {};
		carry.expected = timer;
		return;
	}

	if (timer != carry.expected)
		carry.fraction = 0.0f;

	const float flTotal = flElapsedMs + carry.fraction;
	int nWhole = static_cast<int>(flTotal);
	if (nWhole < 0)
		nWhole = 0;
	carry.fraction = flTotal - static_cast<float>(nWhole);

	timer -= nWhole;
	if (timer < 0)
		timer = 0;
	carry.expected = timer;
}

float ReadFrameTimeMs(const uint8* const* const ppGlobals)
{
	const uint8* const pGlobals = ppGlobals ? *ppGlobals : nullptr;
	if (!pGlobals)
		return 0.0f;
	return *reinterpret_cast<const float*>(pGlobals + GLOBALS_FRAMETIME_OFFSET) * 1000.0f;
}

uint8* MovementPlayer(void* const pMovement)
{
	return pMovement ? *reinterpret_cast<uint8**>(static_cast<uint8*>(pMovement) + MOVEMENT_PLAYER_OFFSET) : nullptr;
}

void ServerNotifyPlayerField(uint8* const pPlayer, void* const pField)
{
	uint8* const pLocal = pPlayer + SERVER_LOCAL_DATA_OFFSET;
	void** const ppVtable = *reinterpret_cast<void***>(pLocal);
	if (!ppVtable)
		return;

	using NotifyFn = void(*)(void*, void*);
	reinterpret_cast<NotifyFn>(ppVtable[2])(pLocal, pField);
}
}

//-----------------------------------------------------------------------------
// client.dll: the 1 ms floor in the two client frame paths
//-----------------------------------------------------------------------------
ON_DLL_LOAD_CLIENT("client.dll", VClientParticleFrameGates, [](CModule& module)
{
	// Both sites load 0.001f into xmm0 and compare it against gpGlobals->frametime
	// (comiss xmm0, [rax+1Ch]); jnb skips the particle/frame update. Replace the
	// constant load with xmm0 = 0 so only a zero/negative frame is skipped.
	Module_CheckedRVA(module, 0x186006, "F3 0F 10 05 ?? ?? ?? ?? 48 8B 05").Patch(
		{ 0x0F, 0x57, 0xC0, 0x0F, 0x1F, 0x44, 0x00, 0x00 });
	Module_CheckedRVA(module, 0x337ABB, "F3 0F 10 05 ?? ?? ?? ?? 0F 2F 40 1C").Patch(
		{ 0x0F, 0x57, 0xC0, 0x0F, 0x1F, 0x44, 0x00, 0x00 });

	g_ppClientGlobals = module.Offset(CLIENT_GLOBALS_RVA).RCast<const uint8* const*>();
	LogVarAdr("g_ppClientGlobals", g_ppClientGlobals);
});

ON_DLL_LOAD("server_local.dll", VServerMovementTimeBindings, [](CModule& module)
{
	g_ppServerGlobals = module.Offset(SERVER_GLOBALS_RVA).RCast<const uint8* const*>();
	LogVarAdr("g_ppServerGlobals", g_ppServerGlobals);
});

//-----------------------------------------------------------------------------
// client.dll+0x1CBD00: decrement the duck transition/jump timers per command
//-----------------------------------------------------------------------------
DECLARE_HOOK(Client_DuckTimers, "client.dll + 0x1CBD00 : 48 8B 05 ?? ?? ?? ?? 45 33 C9 48 8B 51 08",
	[](auto& hook, void* pMovement) -> void
{
	uint8* const pPlayer = MovementPlayer(pMovement);
	if (!pPlayer)
		return;

	const float flElapsedMs = ReadFrameTimeMs(g_ppClientGlobals);
	DuckPlayerState_t& state = FindDuckState(s_ClientStates, s_ClientStateCursor, pPlayer);

	StepDuckTimer(*reinterpret_cast<int*>(pPlayer + CLIENT_DUCK_TIMER_OFFSET), state.transition, flElapsedMs);
	StepDuckTimer(*reinterpret_cast<int*>(pPlayer + CLIENT_DUCK_JUMP_TIMER_OFFSET), state.jumpFinish, flElapsedMs);

	float* const pSwimSound = reinterpret_cast<float*>(pPlayer + CLIENT_SWIM_SOUND_TIMER_OFFSET);
	if (*pSwimSound > 0.0f)
	{
		*pSwimSound -= flElapsedMs;
		if (*pSwimSound < 0.0f)
			*pSwimSound = 0.0f;
	}
}, [] { return true; });

//-----------------------------------------------------------------------------
// server_local.dll+0x14C240: the same timers, with network change notifications
//-----------------------------------------------------------------------------
DECLARE_HOOK(Server_DuckTimers, "server_local.dll + 0x14C240 : 40 57 48 83 EC 30 48 8B 05 ?? ?? ?? ?? 48 8B F9",
	[](auto& hook, void* pMovement) -> void
{
	uint8* const pPlayer = MovementPlayer(pMovement);
	if (!pPlayer)
		return;

	const float flElapsedMs = ReadFrameTimeMs(g_ppServerGlobals);
	DuckPlayerState_t& state = FindDuckState(s_ServerStates, s_ServerStateCursor, pPlayer);

	auto StepServerTimer = [&](const ptrdiff_t nOffset, DuckTimerCarry_t& carry)
	{
		int* const pTimer = reinterpret_cast<int*>(pPlayer + nOffset);
		const int nOld = *pTimer;
		if (nOld <= 0)
		{
			carry = {};
			carry.expected = nOld;
			return;
		}

		if (nOld != carry.expected)
			carry.fraction = 0.0f;

		const float flTotal = flElapsedMs + carry.fraction;
		int nWhole = static_cast<int>(flTotal);
		if (nWhole < 0)
			nWhole = 0;
		carry.fraction = flTotal - static_cast<float>(nWhole);

		const int nNew = nOld - nWhole;
		if (nOld != nNew)
		{
			ServerNotifyPlayerField(pPlayer, pTimer);
			*pTimer = nNew;
		}
		if (*pTimer < 0)
		{
			ServerNotifyPlayerField(pPlayer, pTimer);
			*pTimer = 0;
		}
		carry.expected = *pTimer;
	};

	StepServerTimer(SERVER_DUCK_TIMER_OFFSET, state.transition);
	StepServerTimer(SERVER_DUCK_JUMP_TIMER_OFFSET, state.jumpFinish);

	float* const pSwimSound = reinterpret_cast<float*>(pPlayer + SERVER_SWIM_SOUND_TIMER_OFFSET);
	if (*pSwimSound > 0.0f)
	{
		*pSwimSound -= flElapsedMs;
		if (*pSwimSound < 0.0f)
			*pSwimSound = 0.0f;
	}
}, [] { return true; });
