//=============================================================================//
//
// Purpose: Player progression: rank, level, xp and generation of the player entity
//
//=============================================================================//
#include "core/stdafx.h"
#include <algorithm>
#include <charconv>
#include <climits>
#include "game/server/player.h"
#include "game/shared/persistentdata.h"
#include "game/server/server_usercmd.h"
#include "engine/server/vengineserver_impl.h"
#include <cmath>
#include "core/init.h"
#include "game/server/util_server.h"
#include "game/server/ffa_targeting_server.h"
#include "game/shared/ffa_targeting.h"
#include "game/shared/movement/movement_runtime.h"
#include "game/server/playerlocaldata.h"
#include "game/server/vehicle_base.h"
#include "engine/staticclasssystem.h"

static CBaseEntity*(*v_CBasePlayer__GetPartyLeader)(CBasePlayer* pPlayer);
static void(*CBasePlayer__PhysicsSimulate)(CBasePlayer* thisptr);
static unsigned int(*CBasePlayer__DetermineSimulationTicks)(CBasePlayer* thisptr, void* pCommandContext);
static void(*CBasePlayer__Precache)(void* thisptr);
static bool(*CBasePlayer__IsOnGround)(const CBasePlayer*);
static bool(*CBasePlayer__IsWallRunning)(const CBasePlayer*);
static bool(*CBasePlayer__IsZiplining)(const CBasePlayer*);
static bool(*CBasePlayer__UsingStandardWeaponsInVehicle)(CBasePlayer*);
static int64(*CBasePlayer__Event_Killed)(CBasePlayer*, const CTakeDamageInfo&);
static void(*CBasePlayer__Event_Dying)(CBasePlayer*);
static int(*CBasePlayer__GetPlayerModelSkinIndex)(const CBasePlayer*);

bool CBasePlayer::IsOnGround() const { return CBasePlayer__IsOnGround(this); }
bool CBasePlayer::IsWallRunning() const { return CBasePlayer__IsWallRunning(this); }
bool CBasePlayer::IsZiplining() const { return CBasePlayer__IsZiplining(this); }

int CBasePlayer::GetPlayerModelSkinIndex() const
{
	const byte* const player = reinterpret_cast<const byte*>(this);
	if (*reinterpret_cast<const int*>(player + 0x47C) == 3) // TEAM_MILITIA
	{
		int index = *reinterpret_cast<const int*>(player + 0x1380);
		if (index < 0)
			index = *reinterpret_cast<const int*>(player + 0x1370);
		if (index >= 0 && index < static_cast<int>(STATIC_CLASS_RECORD_COUNT))
		{
			const StaticClassModel_t& model = StaticClassSystem_GetDeltaModels(index).m_BodyModelMilitia;
			if (!model.m_Name.IsEmpty())
				return model.m_nSkin;
		}
	}
	return CBasePlayer__GetPlayerModelSkinIndex(this);
}

DECLARE_HOOK(VPlayerTeamModelSkin,
	"server_local.dll + 0x4DFF20 : 48 83 EC 28 8B 91 80 13 00 00 85 D2 79 06",
	&CBasePlayer__GetPlayerModelSkinIndex, &CBasePlayer::GetPlayerModelSkinIndex);

bool CBasePlayer::UsingStandardWeaponsInVehicle()
{
	IServerVehicle* const vehicle = GetVehicle();
	if (CPropVehicleDriveable::IsFourWheelVehicle(vehicle))
		return true;
	return CBasePlayer__UsingStandardWeaponsInVehicle(this);
}

static void Player_ExitDriveableVehicle(CBasePlayer* player)
{
	if (!player)
		return;
	const Vector point(0, 0, 0);
	const QAngle angles(0, 0, 0);
	CPropVehicleDriveable::ExitPassenger(player->GetVehicleEntity(), player, &point, &angles);
}

int64 CBasePlayer::Event_Killed(CBasePlayer* player, const CTakeDamageInfo& info)
{
	Player_ExitDriveableVehicle(player);
	return CBasePlayer__Event_Killed(player, info);
}

void CBasePlayer::Event_Dying(CBasePlayer* player)
{
	// TFO asks the player for GetServerVehicle(), a shared NULL leaf. Leave
	// at the owning death boundary instead of detouring that unrelated stub.
	Player_ExitDriveableVehicle(player);
	CBasePlayer__Event_Dying(player);
}

DECLARE_HOOK(VPlayerVehicleDeath,
	"server_local.dll + 0x4F8760 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 56 41 57 48 83 EC 70",
	&CBasePlayer__Event_Killed,
	static_cast<int64(*)(CBasePlayer*, const CTakeDamageInfo&)>(&CBasePlayer::Event_Killed));
DECLARE_HOOK(VPlayerVehicleDying,
	"server_local.dll + 0x4F8CA0 : 48 89 5C 24 08 48 89 74 24 10 57 48 81 EC B0 00 00 00",
	&CBasePlayer__Event_Dying,
	static_cast<void(*)(CBasePlayer*)>(&CBasePlayer::Event_Dying));
DECLARE_HOOK(VPlayerVehicleStandardWeapons,
	"server_local.dll + 0x4D5170 : 48 89 5C 24 08 57 48 83 EC 20 48 8B 01 48 8B D9",
	&CBasePlayer__UsingStandardWeaponsInVehicle, &CBasePlayer::UsingStandardWeaponsInVehicle);

ON_DLL_LOAD("server_local.dll", VPlayerMovementQueries, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x3CC950, "8B 91 68 02 00 00 83 FA FF 74 2C 0F B7 C2 3D 00").GetPtr(CBasePlayer__IsOnGround);
	Module_CheckedRVA(g_ServerDll, 0x4DFF80, "F3 0F 10 05 1C A1 50 00 0F 2F 81 2C 1A 00 00 0F").GetPtr(CBasePlayer__IsWallRunning);
	Module_CheckedRVA(g_ServerDll, 0x4E1C50, "8B 91 C8 1A 00 00 83 FA FF 74 2C 0F B7 C2 3D 00").GetPtr(CBasePlayer__IsZiplining);
});
static bool(*v_CBasePlayer__ClientCommand)(CBaseEntity* pPlayer, const CCommand* pArgs);

constexpr size_t USERCMD_SIZE = 308;
constexpr ptrdiff_t COMMAND_CONTEXT_COMMANDS_OFFSET = 0;
constexpr ptrdiff_t COMMAND_CONTEXT_COUNT_OFFSET = 24;
constexpr int MAX_USERCMDS_PER_BATCH = 62;
constexpr size_t ENGINESERVER_ONECMDPERCLIENTFRAME_VTABLE_OFFSET = 0x630;

void CBasePlayer::PhysicsSimulate(CBasePlayer* thisptr)
{
	UserCmd_GrantForPlayerTick(thisptr);
	CBasePlayer__PhysicsSimulate(thisptr);
	Movement_FlushAuthorityForPlayer(reinterpret_cast<uintp>(thisptr));
}


// CBasePlayer fields. All of them except the ranked flag are networked in
// DT_BasePlayer (ServerClassInit<DT_BasePlayer>, server_local.dll 0x507560).
constexpr ptrdiff_t PLAYER_RANK_OFFSET = 0x15A0;              // SendProp "m_iBonusProgress"; the client reads it as the rank
constexpr ptrdiff_t PLAYER_PLATFORM_USER_ID_OFFSET = 0x1448;  // uint64
constexpr ptrdiff_t PLAYER_XP_OFFSET = 0x1834;                // SendProp "m_xp"
constexpr ptrdiff_t PLAYER_GENERATION_OFFSET = 0x183C;        // SendProp "m_generation"
constexpr ptrdiff_t PLAYER_RANKED_OFFSET = 0x1844;            // bool
constexpr ptrdiff_t PLAYER_BURN_CARD_INDEX_OFFSET = 0x1A14;   // SendProp "m_ladderSurfaceProps"; the client reads it as the active burn card

constexpr int PLAYER_MAX_RANK = 100;
constexpr int PLAYER_MIN_GENERATION = 0;
constexpr int PLAYER_MAX_GENERATION = 9;

template<typename T>
static T& PlayerField(CBaseEntity* const pPlayer, const ptrdiff_t nOffset)
{
	return *reinterpret_cast<T*>(reinterpret_cast<uint8*>(pPlayer) + nOffset);
}
int& CBasePlayer::GetMovementJumpCount() { return PlayerField<int>(this, 0xDA4); }
float& CBasePlayer::GetMovementJumpPower() { return PlayerField<float>(this, 0xDAC); }
int& CBasePlayer::GetMovementDuckState() { return PlayerField<int>(this, 0x1A10); }
int& CBasePlayer::GetMovementDuckTimer() { return PlayerField<int>(this, 0xD9C); }
byte& CBasePlayer::GetMovementCrouchToggle() { return PlayerField<byte>(this, 0xD90); }
int& CBasePlayer::GetMovementStance() { return PlayerField<int>(this, 0xD94); }
Vector& CBasePlayer::GetMovementGravityUp() { return PlayerField<Vector>(this, 0x1A24); }
float& CBasePlayer::GetMovementSurfaceFriction() { return PlayerField<float>(this, 0x1E40); }
Vector& CBasePlayer::GetMovementWallNormal() { return PlayerField<Vector>(this, 0x1B2C); }
float& CBasePlayer::GetMovementWaterJump() { return PlayerField<float>(this, 0x1B50); }
CUserCmd*& CBasePlayer::GetMovementCurrentCommand() { return PlayerField<CUserCmd*>(this, 0x1998); }
uint32& CBasePlayer::GetMovementWeaponPermission() { return PlayerField<uint32>(this, 2988); }

void CBasePlayer::SetMovementJumpCount(int count)
{
	int& current = GetMovementJumpCount();
	if (current != count)
	{
		reinterpret_cast<CPlayerLocalData*>(reinterpret_cast<byte*>(this) + 0xD78)->NetworkStateChangedPredicted(&current);
		current = count;
	}
}

void CBasePlayer::SetMovementJumpPower(float power)
{
	float& current = GetMovementJumpPower();
	if (current != power)
	{
		reinterpret_cast<CPlayerLocalData*>(reinterpret_cast<byte*>(this) + 0xD78)->NetworkStateChanged(&current);
		current = power;
	}
}


//-----------------------------------------------------------------------------
// Purpose: updates the player's progression state without script marshalling
//-----------------------------------------------------------------------------
void CBasePlayer::SetGeneration(int nGen)
{
	UTIL_NetworkStateChanged(this);
	PlayerField<int>(this, PLAYER_GENERATION_OFFSET) = std::clamp(nGen, PLAYER_MIN_GENERATION, PLAYER_MAX_GENERATION);
}

void CBasePlayer::SetIsPlayingRanked(bool bRanked)
{
	UTIL_NetworkStateChanged(this);
	PlayerField<bool>(this, PLAYER_RANKED_OFFSET) = bRanked;
}

void CBasePlayer::SetActiveBurnCardIndex(int nIndex)
{
	UTIL_NetworkStateChanged(this);
	PlayerField<int>(this, PLAYER_BURN_CARD_INDEX_OFFSET) = nIndex;
}

int CBasePlayer::GetActiveBurnCardIndex()
{
	return PlayerField<int>(this, PLAYER_BURN_CARD_INDEX_OFFSET);
}

unsigned long long CBasePlayer::GetPlatformUserId()
{
	return PlayerField<unsigned long long>(this, PLAYER_PLATFORM_USER_ID_OFFSET);
}


//-----------------------------------------------------------------------------
// Purpose: replaces CBasePlayer::GetRank, which reads a field nothing networks
//-----------------------------------------------------------------------------
int CBasePlayer::GetRank()
{
	auto* const thisptr = this;
	return PlayerField<int>(thisptr, PLAYER_RANK_OFFSET);
}

//-----------------------------------------------------------------------------
// Purpose: replaces CBasePlayer::SetRank; ranks above the maximum are ignored
//-----------------------------------------------------------------------------
void CBasePlayer::SetRank(int nRank)
{
	auto* const thisptr = this;
	if (nRank > PLAYER_MAX_RANK)
		return;

	UTIL_NetworkStateChanged(thisptr);
	PlayerField<int>(thisptr, PLAYER_RANK_OFFSET) = nRank;
}

//-----------------------------------------------------------------------------
// Purpose: replaces CBasePlayer::GetLevel, which reads the level field the game
//          never sets; the level follows from the xp
//-----------------------------------------------------------------------------
int CBasePlayer::GetLevel()
{
	auto* const thisptr = this;
	return v_GetLevelFromXP(PlayerField<int>(thisptr, PLAYER_XP_OFFSET));
}

//-----------------------------------------------------------------------------
// Purpose: replaces CBasePlayer::AddXP, which is an empty function in this build
//-----------------------------------------------------------------------------
void CBasePlayer::AddXP(int nXP)
{
	auto* const thisptr = this;
	UTIL_NetworkStateChanged(thisptr);
	PlayerField<int>(thisptr, PLAYER_XP_OFFSET) = nXP;
}

//-----------------------------------------------------------------------------
// Purpose: sets a networked int of a player from its persistent data
// Input  : pszKey - persistent data key
//          nOffset - field offset
//          nMin, nMax - range the value is clamped to
//-----------------------------------------------------------------------------
static void Player_ApplyPersistentInt(CBaseEntity* const pPlayer, const char* const pszKey,
	const ptrdiff_t nOffset, const int nMin, const int nMax)
{
	const int nSlot = UTIL_GetPlayerSlot(pPlayer);

	if (nSlot < 0)
		return;

	string svValue;

	if (!PData_ServerGetValue(nSlot, pszKey, svValue) || svValue.empty())
		return;

	int nValue = 0;
	const char* const pszEnd = svValue.data() + svValue.size();
	const std::from_chars_result result = std::from_chars(svValue.data(), pszEnd, nValue);

	if (result.ec != std::errc() || result.ptr != pszEnd)
		return;

	UTIL_NetworkStateChanged(pPlayer);
	PlayerField<int>(pPlayer, nOffset) = std::clamp(nValue, nMin, nMax);
}

//-----------------------------------------------------------------------------
// Purpose: replaces CBasePlayer::Script_XPChanged (marks the edict changed and clears
//          the xp): the networked xp follows the player's persistent "xp"
//-----------------------------------------------------------------------------
void CBasePlayer::Script_XPChanged()
{
	auto* const thisptr = this;
	Player_ApplyPersistentInt(thisptr, "xp", PLAYER_XP_OFFSET, INT_MIN, INT_MAX);
}

//-----------------------------------------------------------------------------
// Purpose: replaces CBasePlayer::Script_GenChanged (same as XPChanged): the networked
//          generation follows the player's persistent "gen"
//-----------------------------------------------------------------------------
void CBasePlayer::Script_GenChanged()
{
	auto* const thisptr = this;
	Player_ApplyPersistentInt(thisptr, "gen", PLAYER_GENERATION_OFFSET, PLAYER_MIN_GENERATION, PLAYER_MAX_GENERATION);
}


ON_DLL_LOAD("server_local.dll", VPlayer, [](CModule&)
{
	// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
	Module_CheckedRVA(g_ServerDll, 0x28E740, "48 83 EC 28 8B D1 85 C9 79 16 48 8D 0D").GetPtr(v_GetLevelFromXP);
	LogFunAdr("GetLevelFromXP", v_GetLevelFromXP);
});


DECLARE_HOOK(VPlayerGetRank, "server_local.dll + 0x21B6B0 : 8B 81 04 18 00 00 C3 CC CC CC", &CBasePlayer__GetRank, &CBasePlayer::GetRank);
DECLARE_HOOK(VPlayerSetRank, "server_local.dll + 0x50B8B0 : 89 91 04 18 00 00 C3 CC CC CC", &CBasePlayer__SetRank, &CBasePlayer::SetRank);
DECLARE_HOOK(VPlayerGetLevel, "server_local.dll + 0x4E2F30 : 8B 81 38 18 00 00 C3 CC CC CC", &CBasePlayer__GetLevel, &CBasePlayer::GetLevel);
DECLARE_HOOK(VPlayerAddXP, "server_local.dll + 0x50EA30 : C2 00 00 CC CC CC CC CC CC CC", &CBasePlayer__AddXP, &CBasePlayer::AddXP);
DECLARE_HOOK(VPlayerScriptXPChanged, "server_local.dll + 0x50E740 : 40 53 48 83 EC 20 83 B9 34 18 00 00 00 48 8B D9", &CBasePlayer__Script_XPChanged, &CBasePlayer::Script_XPChanged);
DECLARE_HOOK(VPlayerScriptGenChanged, "server_local.dll + 0x50E7A0 : 40 53 48 83 EC 20 83 B9 3C 18 00 00 00 48 8B D9", &CBasePlayer__Script_GenChanged, &CBasePlayer::Script_GenChanged);
constexpr unsigned int SimulationTimeToTicks(const float flSimulationTime, const float flIntervalPerTick)
{
	return flSimulationTime > 0.0f && flIntervalPerTick > 0.0f
		? static_cast<unsigned int>((flSimulationTime / flIntervalPerTick) + 0.5f)
		: 0;
}

constexpr bool ValidateQueuedSimulationTime()
{
	float flSimulationTime = 0.0f;

	for (int i = 0; i < 17; ++i)
		flSimulationTime += 0.001f;

	return SimulationTimeToTicks(flSimulationTime, 1.0f / 60.0f) == 1;
}
static_assert(ValidateQueuedSimulationTime());
//-----------------------------------------------------------------------------
// Purpose: whether the engine runs commands with their own frame time
//-----------------------------------------------------------------------------
static bool UserCmd_UsesCommandFrameTime()
{
	IVEngineServer* const pEngine = *g_ppUserCmdEngineServer;

	if (!pEngine)
		return false;

	// Preserve the optional native-entry guard; dispatch uses the recovered interface.
	typedef bool(*IsOneCmdPerClientFrameFn)(IVEngineServer* thisptr);
	const IsOneCmdPerClientFrameFn pfnUses = *reinterpret_cast<const IsOneCmdPerClientFrameFn*>(
		*reinterpret_cast<const uint8* const*>(pEngine) + ENGINESERVER_ONECMDPERCLIENTFRAME_VTABLE_OFFSET);

	return pfnUses && pEngine->IsOneCmdPerClientFrame();
}

//-----------------------------------------------------------------------------
// Purpose: ticks a batch of commands advances the player's tick base by: the
//          sum of their declared frame times instead of one tick each
//-----------------------------------------------------------------------------
unsigned int CBasePlayer::DetermineSimulationTicks(void* pCommandContext)
{
	auto* const thisptr = this;
	if (!pCommandContext || !g_ServerGlobalVariables || !UserCmd_UsesCommandFrameTime())
		return CBasePlayer__DetermineSimulationTicks(thisptr, pCommandContext);

	const uint8* const pContext = static_cast<const uint8*>(pCommandContext);
	const int nCommandCount = *reinterpret_cast<const int*>(pContext + COMMAND_CONTEXT_COUNT_OFFSET);
	const uint8* const pCommands = *reinterpret_cast<const uint8* const*>(pContext + COMMAND_CONTEXT_COMMANDS_OFFSET);
	const float flIntervalPerTick = g_ServerGlobalVariables->interval_per_tick;

	if (!pCommands || nCommandCount <= 0 || nCommandCount > MAX_USERCMDS_PER_BATCH ||
		!std::isfinite(flIntervalPerTick) || flIntervalPerTick <= 0.0f)
	{
		return CBasePlayer__DetermineSimulationTicks(thisptr, pCommandContext);
	}

	float flSimulationTime = 0.0f;

	for (int i = 0; i < nCommandCount; ++i)
	{
		const float flCommandFrameTime = *reinterpret_cast<const float*>(
			pCommands + static_cast<size_t>(i) * USERCMD_SIZE + USERCMD_FRAMETIME_OFFSET);

		if (!std::isfinite(flCommandFrameTime) || flCommandFrameTime < 0.0f)
			return CBasePlayer__DetermineSimulationTicks(thisptr, pCommandContext);

		flSimulationTime += flCommandFrameTime;

		if (!std::isfinite(flSimulationTime))
			return CBasePlayer__DetermineSimulationTicks(thisptr, pCommandContext);
	}

	return SimulationTimeToTicks(flSimulationTime, flIntervalPerTick);
}
DECLARE_HOOK(VServerPhysicsSimulate, "server_local.dll + 0x4FABF0 : 48 8B C4 57 41 54 41 55 41 56 41 57 48 83 EC 70", &CBasePlayer__PhysicsSimulate, static_cast<decltype(CBasePlayer__PhysicsSimulate)>(&CBasePlayer::PhysicsSimulate));
DECLARE_HOOK(VServerDetermineSimulationTicks, "server_local.dll + 0x4FA6D0 : 48 89 5C 24 08 57 48 83 EC 20 48 8B D9 48 8B FA", &CBasePlayer__DetermineSimulationTicks, static_cast<unsigned int (CBasePlayer::*)(void*)>(&CBasePlayer::DetermineSimulationTicks));
bool CBasePlayer::ClientCommand(const CCommand& args)
{
	return v_CBasePlayer__ClientCommand(this, &args);
}
void CBasePlayer::Precache()
{
	CBasePlayer__Precache(this);
}

ON_DLL_LOAD("server_local.dll", VPlayerNativeBindings, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x5014F0, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 56 41 57 48 83 EC 20").GetPtr(v_CBasePlayer__ClientCommand);
	Module_CheckedRVA(g_ServerDll, 0x4FE8B0, "40 53 48 83 EC 30 48 8B D9 E8 ?? ?? ?? ?? 48 8B 0D").GetPtr(CBasePlayer__Precache);
	LogFunAdr("CBasePlayer::ClientCommand", v_CBasePlayer__ClientCommand);
	LogFunAdr("CBasePlayer::Precache", CBasePlayer__Precache);
});
//-----------------------------------------------------------------------------
// Purpose: every player's party leader is the listen server's host
// Input  : *pPlayer - unused
//-----------------------------------------------------------------------------
CBaseEntity* CBasePlayer::GetPartyLeader()
{
	return UTIL_GetListenServerHost();
}
DECLARE_HOOK(VPartyGetLeader, "server_local.dll + 0x510010 : 40 53 48 83 EC 20 8B 91 3C 14 00 00 83 FA FF 74 43 0F B7 C2 3D 00 40 00", &v_CBasePlayer__GetPartyLeader, &CBasePlayer::GetPartyLeader, [] { return !IsDedicated(); });
constexpr ptrdiff_t SERVER_OBSERVER_TARGET_HANDLE_OFFSET = 0x1624; // CBasePlayer, EHANDLE
constexpr ptrdiff_t SERVER_EDICT_OFFSET = 0x40;

static CBaseEntity*(*CBasePlayer__FindInitialObserverTarget)(CBasePlayer* thisptr, bool bReverse);
static CBaseEntity*(*CBasePlayer__FindNextObserverTarget)(CBasePlayer* thisptr, bool bReverse, bool* pbWrapped);
//-----------------------------------------------------------------------------
// Purpose: the player in a player slot (entity index), or null
//-----------------------------------------------------------------------------
static CBaseEntity* Server_PlayerByIndex(const int nIndex)
{
	CBaseEntity* const pUnknown = UTIL_GetEntityByIndex(nIndex);

	if (!pUnknown)
		return nullptr;

	return pUnknown->GetBaseEntity();
}

//-----------------------------------------------------------------------------
// Purpose: first player an observer may watch; the game's version in FFA
//          modes, where every player is a valid target
//-----------------------------------------------------------------------------
CBaseEntity* CBasePlayer::FindInitialObserverTarget(bool bReverse)
{
	auto* const thisptr = this;
	if (!FFA_IsServerFfaBased() || !g_ServerGlobalVariables)
		return CBasePlayer__FindInitialObserverTarget(thisptr, bReverse);

	const int nMaxClients = g_ServerGlobalVariables->maxClients;
	const int nStep = bReverse ? -1 : 1;
	int nIndex = bReverse ? nMaxClients : 1;

	for (int nCount = 0; nCount < nMaxClients; ++nCount, nIndex += nStep)
	{
		CBaseEntity* const pCandidate = Server_PlayerByIndex(nIndex);

		if (pCandidate && Server_IsObserverTarget(thisptr, pCandidate))
			return pCandidate;
	}

	return nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: next player after the current observer target, wrapping around;
//          the game's version in FFA modes
//-----------------------------------------------------------------------------
CBaseEntity* CBasePlayer::FindNextObserverTarget(bool bReverse, bool* pbWrapped)
{
	auto* const thisptr = this;
	if (!FFA_IsServerFfaBased() || !g_ServerGlobalVariables)
		return CBasePlayer__FindNextObserverTarget(thisptr, bReverse, pbWrapped);

	*pbWrapped = false;

	const uint8* const pTarget = static_cast<const uint8*>(Server_EntityFromHandle(*reinterpret_cast<const uint32*>(
		reinterpret_cast<const uint8*>(thisptr) + SERVER_OBSERVER_TARGET_HANDLE_OFFSET)));

	if (!pTarget)
		return FindInitialObserverTarget(bReverse);

	const uint8* const pTargetEdict = *reinterpret_cast<const uint8* const*>(pTarget + SERVER_EDICT_OFFSET);
	const int nCurrent = pTargetEdict
		? static_cast<int>((pTargetEdict - static_cast<const uint8*>(g_ServerGlobalVariables->pEdicts)) / static_cast<ptrdiff_t>(sizeof(edict_t)))
		: 0;

	const int nStep = bReverse ? -1 : 1;
	int nMaxClients = g_ServerGlobalVariables->maxClients;
	int nIndex = nCurrent + nStep;

	if (nIndex > nMaxClients)
	{
		*pbWrapped = true;
		nIndex = 1;
	}
	else if (nIndex < 1)
	{
		*pbWrapped = true;
		nIndex = nMaxClients;
	}

	for (;;)
	{
		CBaseEntity* const pCandidate = Server_PlayerByIndex(nIndex);

		if (pCandidate && Server_IsObserverTarget(thisptr, pCandidate))
			return pCandidate;

		nMaxClients = g_ServerGlobalVariables->maxClients;
		nIndex += nStep;

		if (nIndex > nMaxClients)
		{
			*pbWrapped = true;
			nIndex = 1;
		}
		else if (nIndex < 1)
		{
			*pbWrapped = true;
			nIndex = nMaxClients;
		}

		if (nIndex == nCurrent)
			return nullptr;
	}
}
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(VFfaTargetingInitialObserver, "server_local.dll + 0x4FA140 : 40 55 57 41 54 41 57 48 83 EC 28 4C 8B 05", &CBasePlayer__FindInitialObserverTarget, &CBasePlayer::FindInitialObserverTarget);
DECLARE_HOOK(VFfaTargetingNextObserver, "server_local.dll + 0x4FA290 : 40 56 41 56 41 57 48 83 EC 20 44 8B 89 24 16 00 00", &CBasePlayer__FindNextObserverTarget, &CBasePlayer::FindNextObserverTarget);
