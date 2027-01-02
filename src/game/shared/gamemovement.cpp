//=============================================================================//
//
// Purpose: Titanfall 2 wall test while wallrunning (shared by the client and
//          server hook contexts)
//
// R2 server.dll sub_180186840 (the sweep) and sub_180186D60 (the per tick
// update that calls it with height 16), reproduced on the TFO engine trace:
//
//   k   = height + allowed + W * 0.2929
//   box = cube of half extent W centred on pos, swept horizontally to
//         pos - k * (normal.x, normal.y, 0)
//   no hit, NOCLIMB contents, a player or an NPC -> no wall
//   d = fraction * k; when d > allowed and the hit plane faces up (n.z > 0):
//       d = ((1 / clamp(hit.xy . wall.xy, 0, 1)) - 1) * W + d - hit.z / clamp(...) * height
//   wall when d <= allowed
//
// Origin: R1Delta engine/r2port/wallrun/r2_wallrun.cpp (same project).
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/convar.h"
#include "game/shared/gamemovement.h"
#include "game/client/c_baseplayer.h"
#include "game/server/player.h"
#include "game/server/maxplayers_server.h"
#include "game/shared/imovehelper.h"
#include "basehandle.h"
#include "gametrace.h"
#include "game/shared/maxplayers_pointcontents_cache.h"
#include "public/eiface.h"
#include "public/cdll_int.h"

static int(*CGameMovement__CheckStuck)(CGameMovement* thisptr);
static void(*v_CreateStuckTable)(void);
static CGameMovement* g_pGameMovementA;
static CGameMovement* g_pGameMovementB;
static const float* g_pflStuckTable;
static const uint8* g_pTraceInitSurface;
static ConVar* g_pCheckStuckNonWorldConVar;
static IMoveHelper** g_ppMoveHelperServer;

static ConVar r2port_wallrun_r2("r2port_wallrun_r2", "1", FCVAR_REPLICATED,
	"1 = Titanfall 2 wall check while wallrunning (one box sweep at origin + 16 must find a wall within "
	"r2port_wallrun_allowed_wall_dist of the hull), 0 = stock (two 36 unit line rays, detach when both miss). "
	"Env R2PORT_WALLRUN_R2=0 keeps the hooks out entirely.");
static ConVar r2port_wallrun_allowed_wall_dist("r2port_wallrun_allowed_wall_dist", "13", FCVAR_REPLICATED,
	"Titanfall 2 wallrun_allowed_wall_dist: how far (units) the wall may be from the hull side before the wallrun ends.");

// dword_18089F320 of R2 server.dll: the hull half width times this extends the sweep.
constexpr float R2_WALLRUN_BOX_FUDGE = 0.2929f;
// Height above the origin of the second post latch call, where R2 sweeps.
constexpr float R2_WALLRUN_POST_LATCH_HEIGHT = 16.0f;
constexpr uint32 CONTENTS_NOCLIMB = 0x100000;
// The collision group the stock helper traces with.
constexpr int WALLRUN_TRACE_COLLISION_GROUP = 8;

constexpr uint32 ENTITY_HANDLE_INVALID = 0xFFFFFFFF;
constexpr uint32 ENTITY_HANDLE_INDEX_MASK = 0xFFFF;
constexpr uint32 ENTITY_HANDLE_SERIAL_SHIFT = 16;
constexpr uint32 MAX_ENTITIES = 0x4000;

//-----------------------------------------------------------------------------
// Purpose: env R2PORT_WALLRUN_R2=0 keeps the stock rays
//-----------------------------------------------------------------------------
bool R2Wallrun_IsOptedOut(void)
{
	char szValue[8]{};
	return GetEnvironmentVariableA("R2PORT_WALLRUN_R2", szValue, sizeof(szValue)) && strcmp(szValue, "0") == 0;
}

// A wallrun start origin sits at the player hull side, within ~16-20 units of
// the wall plane. Parallel walls farther than this are a different wall.
constexpr float R2_WALLRUN_SAME_WALL_PLANE_TOLERANCE = 40.0f;
constexpr ptrdiff_t R2_GAMEMOVEMENT_PLAYER_OFFSET = 0x8;

static R2WallrunWallHistory_t s_ClientWallHistory;
static R2WallrunWallHistory_t s_ServerWallHistory;

const R2WallrunWallHistory_t& R2Wallrun_ClientWallHistory()
{
	return s_ClientWallHistory;
}

const R2WallrunWallHistory_t& R2Wallrun_ServerWallHistory()
{
	return s_ServerWallHistory;
}

int R2Wallrun_SuppressSameWallForOtherWall(const R2WallrunWallHistory_t& history, void* pMovement, const void* pTrace)
{
	if (!pMovement || !pTrace || !history.pSameWallDot)
		return 0;

	uint8* const pPlayer = *reinterpret_cast<uint8**>(static_cast<uint8*>(pMovement) + R2_GAMEMOVEMENT_PLAYER_OFFSET);
	if (!pPlayer)
		return 0;

	int* const pCount = reinterpret_cast<int*>(pPlayer + history.normalCountOffset);
	const int nCount = *pCount;
	if (nCount <= 0)
		return 0;

	const CGameTrace* const pGameTrace = static_cast<const CGameTrace*>(pTrace);
	const Vector& normal = pGameTrace->plane.normal;
	const float flPlaneDist = pGameTrace->plane.dist;
	const float flDotThreshold = *reinterpret_cast<const float*>(
		static_cast<const uint8*>(history.pSameWallDot) + 0x60);
	const Vector* const pLastStart = reinterpret_cast<const Vector*>(pPlayer + history.lastStartPosOffset);

	// Match native WallrunMove (client.dll+0x1D1E80 / server_local.dll+0x1532A0):
	// compare normalized 2D horizontal wall normals (z = 0) against wallrun_sameWallDot.
	const float flCandLen2D = sqrtf(normal.x * normal.x + normal.y * normal.y);
	const float flCandNx = (flCandLen2D > 1e-6f) ? (normal.x / flCandLen2D) : 0.0f;
	const float flCandNy = (flCandLen2D > 1e-6f) ? (normal.y / flCandLen2D) : 0.0f;

	for (int i = 0; i < nCount; ++i)
	{
		const float* const pStored = reinterpret_cast<const float*>(
			pPlayer + history.lastNormalOffset + static_cast<ptrdiff_t>(i) * 12);

		const float flStoredLen2D = sqrtf(pStored[0] * pStored[0] + pStored[1] * pStored[1]);
		if (flStoredLen2D <= 1e-6f)
			continue;

		const float flDot = (pStored[0] / flStoredLen2D) * flCandNx + (pStored[1] / flStoredLen2D) * flCandNy;
		if (flDot <= flDotThreshold)
			continue;

		const float flPlaneToStart = normal.x * pLastStart->x + normal.y * pLastStart->y
			+ normal.z * pLastStart->z - flPlaneDist;
		if (fabsf(flPlaneToStart) <= R2_WALLRUN_SAME_WALL_PLANE_TOLERANCE)
			return 0; // Same wall: let the native cooldown decide.
	}

	// Unrelated wall with a similar normal: skip the native same-wall gate.
	*pCount = 0;
	return nCount;
}

void R2Wallrun_RestoreWallHistory(const R2WallrunWallHistory_t& history, void* pMovement, const int nSavedCount)
{
	if (nSavedCount <= 0 || !pMovement)
		return;

	uint8* const pPlayer = *reinterpret_cast<uint8**>(static_cast<uint8*>(pMovement) + R2_GAMEMOVEMENT_PLAYER_OFFSET);
	if (!pPlayer)
		return;

	// WallrunMove itself only reads the stored wall state, but a trace-filter
	// callback during the call could have written a new count; only undo our
	// own clamp-to-zero in that case.
	int* const pCount = reinterpret_cast<int*>(pPlayer + history.normalCountOffset);
	if (*pCount == 0)
		*pCount = nSavedCount;
}


static void* R2Wallrun_EntityFromHandle(const R2WallrunModule_t& module, const uint32 nHandle)
{
	if (nHandle == ENTITY_HANDLE_INVALID)
		return nullptr;

	const uint32 nIndex = nHandle & ENTITY_HANDLE_INDEX_MASK;
	if (nIndex >= MAX_ENTITIES)
		return nullptr;

	const auto* const pEntry = reinterpret_cast<const CEntInfo*>(
		reinterpret_cast<uintp>(module.pEntityList) + static_cast<size_t>(nIndex) * module.nEntityEntrySize);
	if (pEntry->m_SerialNumber != (nHandle >> ENTITY_HANDLE_SERIAL_SHIFT))
		return nullptr;

	return pEntry->m_pEntity;
}


//-----------------------------------------------------------------------------
// Purpose: R2's box sweep: true when a wall is within reach
//-----------------------------------------------------------------------------
template <typename TraceFilter>
static bool R2Wallrun_Sweep(const R2WallrunModule_t& module, void* const pContext, const float* const vecPos,
	const float flHeight, const float* const vecNormal, const float flHalfWidth, const float flAllowed)
{
	const CGameMovement* const pMovement = static_cast<const CGameMovement*>(pContext);
	const void* const pPlayer = pMovement->player;
	const CMoveData* const pMove = pMovement->mv;
	IEngineTrace* const pTrace = *module.ppEngineTrace;

	if (!pPlayer || !pMove || !pTrace || !(flHalfWidth > 0.0f))
		return false;

	const float k = (flHeight + flAllowed) + flHalfWidth * R2_WALLRUN_BOX_FUDGE;
	const float vecDelta[3] = { -(k * vecNormal[0]), -(k * vecNormal[1]), 0.0f };

	Ray_t ray{};
	ray.m_Start.Init(vecPos[0], vecPos[1], vecPos[2]);
	ray.m_Delta.Init(vecDelta[0], vecDelta[1], 0.0f);
	ray.m_StartOffset.Init(0.0f, 0.0f, 0.0f);
	ray.m_Extents.Init(flHalfWidth, flHalfWidth, flHalfWidth);
	ray.m_pWorldAxisTransform = nullptr;
	ray.m_IsRay = false;
	ray.m_IsSwept = vecDelta[0] != 0.0f || vecDelta[1] != 0.0f;

	const auto* const pPassEntity = static_cast<const IHandleEntity*>(
		R2Wallrun_EntityFromHandle(module, pMove->m_nPlayerHandle));
	const uint32 nMask = module.pfnPhysicsSolidMaskForEntity(pPlayer);

	TraceFilter filter(pPassEntity, WALLRUN_TRACE_COLLISION_GROUP);

	CGameTrace trace{};
	pTrace->TraceRay(ray, nMask, &filter, 0, &trace);

	const float flFraction = trace.fraction;
	if (flFraction == 1.0f || (trace.contents & CONTENTS_NOCLIMB) != 0)
		return false;

	const void* const pHit = trace.m_pEnt;
	if (pHit && (module.pfnIsPlayer(pHit) || module.pfnIsNPC(pHit)))
		return false;

	const Vector& vecHitNormal = trace.plane.normal;
	float d = flFraction * k;
	if (d > flAllowed && vecHitNormal.z > 0.0f)
	{
		const float flDot = fminf(fmaxf(vecHitNormal.y * vecNormal[1] + vecHitNormal.x * vecNormal[0], 0.0f), 1.0f);
		const float flInv = 1.0f / flDot;
		d = (((flInv - 1.0f) * flHalfWidth) + d) - ((vecHitNormal.z * flInv) * flHeight);
	}
	return d <= flAllowed;
}

//-----------------------------------------------------------------------------
// Purpose: the first post latch call answers "no wall" without tracing, so
//          the second call (exactly at origin + 16) decides with R2's sweep
//-----------------------------------------------------------------------------
template <typename TraceFilter>
static bool R2Wallrun_Decide(const R2WallrunModule_t& module, const uintp nReturnAddress, void* pContext,
	const float* vecPos, const float* vecNormal, const float flHalfWidth, bool& bResult)
{
	if (!r2port_wallrun_r2.GetBool())
		return false;

	if (nReturnAddress == module.nSite1Return)
	{
		bResult = false;
		return true;
	}
	if (nReturnAddress == module.nSite2Return)
	{
		bResult = R2Wallrun_Sweep<TraceFilter>(module, pContext, vecPos, R2_WALLRUN_POST_LATCH_HEIGHT, vecNormal, flHalfWidth,
			r2port_wallrun_allowed_wall_dist.GetFloat());
		return true;
	}
	return false;
}

// The native movement code is compiled into both game DLLs. Keep each side's
// bindings here with the shared sweep, rather than in converted-map wrappers.
constexpr size_t CLIENT_ENTITY_ENTRY_SIZE = 32;
constexpr size_t SERVER_ENTITY_ENTRY_SIZE = 48;
constexpr size_t X86_CALL_REL32_SIZE = 5;

static R2WallrunModule_t s_ClientWallrun;
static R2WallrunModule_t s_ServerWallrun;
static CMemory g_pClientWallrunSite1Call;
static CMemory g_pClientWallrunSite2Call;
static IEngineTrace** g_ppClientEngineTrace;
static const CEntInfo* g_pClientWallrunEntityList;
static CMemory g_pServerWallrunSite1Call;
static CMemory g_pServerWallrunSite2Call;
static IEngineTrace** g_ppServerEngineTrace;
static const CEntInfo* g_pServerWallrunEntityList;

// TFO client latch predicates: client.dll+0x1D201A / +0x1D202B.
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(Client_WallRayHelper, "client.dll + 0x1D24E0 : 48 89 5C 24 08 55 48 8D 6C 24 B0 48 81 EC 50 01 00 00",
	[](auto& hook, void* pContext, float* vecPos, float* vecNormal, float flHalfWidth) -> bool
{
	bool bResult;
	if (R2Wallrun_Decide<C_TraceFilterSimple>(s_ClientWallrun, reinterpret_cast<uintp>(hook.ReturnAddress()), pContext, vecPos, vecNormal,
		flHalfWidth, bResult))
		return bResult;

	return hook.Original(pContext, vecPos, vecNormal, flHalfWidth);
}, [] { return !R2Wallrun_IsOptedOut(); });

ON_DLL_LOAD_CLIENT("client.dll", VR2MapsClientBindings, [](CModule&)
{
	// 'call sub_1801D24E0' (E8 rel32 = 0x93C / 0x907 to the helper).
	g_pClientWallrunSite1Call = Module_CheckedRVA(g_ClientDll, 0x1D1B9F, "E8 3C 09 00 00 48 8B BC 24 38 01 00 00 84 C0");
	g_pClientWallrunSite2Call = Module_CheckedRVA(g_ClientDll, 0x1D1BD4, "E8 07 09 00 00 84 C0 74 09");
	g_ppClientEngineTrace = g_ClientDll.Offset(0xC702A0).RCast<IEngineTrace**>();
	g_pClientWallrunEntityList = g_ClientDll.Offset(0xC92758).RCast<const CEntInfo*>();
	s_ClientWallHistory.lastNormalOffset = 10808;      // 0x2A38
	s_ClientWallHistory.normalCountOffset = 10836;     // 0x2A54
	s_ClientWallHistory.lastStartPosOffset = 11728;    // 0x2DD0
	s_ClientWallHistory.pSameWallDot = *g_ClientDll.Offset(0xB72DC0).RCast<const void* const*>();
	LogVarAdr("g_ppClientEngineTrace", g_ppClientEngineTrace);
});

// client.dll: the same candidate test as server_local.dll+0x1532A0.
// Unconditional so client prediction always matches server WallrunMove even
// when R2PORT_WALLRUN_R2=0 opts out of the R2 wall-ray sweep.
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(Client_WallrunMove, "client.dll + 0x1D1E80 : 40 55 56 57 41 55 48 8D 6C 24 C1 48 81 EC B8 00 00 00",
	[](auto& hook, void* pMove, void* pTrace, void* a3) -> bool
	{
		const int nSaved = R2Wallrun_SuppressSameWallForOtherWall(s_ClientWallHistory, pMove, pTrace);
		const bool bResult = hook.Original(pMove, pTrace, a3);
		R2Wallrun_RestoreWallHistory(s_ClientWallHistory, pMove, nSaved);
		return bResult;
	}, [] { return !IsDedicated(); });

ON_DLL_LOAD_CLIENT_RELIESON("client.dll", VR2MapsClientPatches, VR2MapsClientBindings, [](CModule&)
{
	if (R2Wallrun_IsOptedOut())
	{
		Msg(eDLL_T::CLIENT, "R2PORT_WALLRUN_R2=0: client.dll keeps the stock wall rays\n");
		return;
	}

	s_ClientWallrun.pszModule = "client.dll";
	s_ClientWallrun.nSite1Return = g_pClientWallrunSite1Call.GetPtr() + X86_CALL_REL32_SIZE;
	s_ClientWallrun.nSite2Return = g_pClientWallrunSite2Call.GetPtr() + X86_CALL_REL32_SIZE;
	s_ClientWallrun.ppEngineTrace = g_ppClientEngineTrace;
	s_ClientWallrun.pEntityList = g_pClientWallrunEntityList;
	s_ClientWallrun.nEntityEntrySize = CLIENT_ENTITY_ENTRY_SIZE;
	s_ClientWallrun.pfnPhysicsSolidMaskForEntity = [](const void* player)
	{
		return static_cast<const C_BasePlayer*>(player)->PhysicsSolidMaskForEntity();
	};
	s_ClientWallrun.pfnIsPlayer = [](const void* entity) { return static_cast<const C_BaseEntity*>(entity)->IsPlayer(); };
	s_ClientWallrun.pfnIsNPC = [](const void* entity) { return static_cast<const C_BaseEntity*>(entity)->IsNPC(); };
});

// TFO server latch predicates: server_local.dll+0x15343C / +0x15344D.
// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(Server_WallRayHelper, "server_local.dll + 0x153900 : 48 89 5C 24 08 55 48 8D 6C 24 D0 48 81 EC 30 01 00 00",
	[](auto& hook, void* pContext, float* vecPos, float* vecNormal, float flHalfWidth) -> bool
{
	bool bResult;
	if (R2Wallrun_Decide<CTraceFilterSimple>(s_ServerWallrun, reinterpret_cast<uintp>(hook.ReturnAddress()), pContext, vecPos, vecNormal,
		flHalfWidth, bResult))
		return bResult;

	return hook.Original(pContext, vecPos, vecNormal, flHalfWidth);
}, [] { return !R2Wallrun_IsOptedOut(); });

ON_DLL_LOAD("server_local.dll", VR2MapsServer, [](CModule&)
{
	// 'call sub_180153900' (E8 rel32 = 0x975 / 0x948 to the helper).
	g_pServerWallrunSite1Call = Module_CheckedRVA(g_ServerDll, 0x152F86, "E8 75 09 00 00 84 C0 75 2D");
	g_pServerWallrunSite2Call = Module_CheckedRVA(g_ServerDll, 0x152FB3, "E8 48 09 00 00 84 C0 74 09");
	g_ppServerEngineTrace = g_ServerDll.Offset(0xC31110).RCast<IEngineTrace**>();
	g_pServerWallrunEntityList = g_ServerDll.Offset(0xD425C8).RCast<const CEntInfo*>();
	s_ServerWallHistory.lastNormalOffset = 4332;      // 0x10EC
	s_ServerWallHistory.normalCountOffset = 4360;     // 0x1108
	s_ServerWallHistory.lastStartPosOffset = 6720;    // 0x1A40
	s_ServerWallHistory.pSameWallDot = *g_ServerDll.Offset(0xB32790).RCast<const void* const*>();
	LogVarAdr("g_ppServerEngineTrace", g_ppServerEngineTrace);
});

ON_DLL_LOAD_RELIESON("server_local.dll", VR2MapsServerInit, VR2MapsServer, [](CModule&)
{
	if (R2Wallrun_IsOptedOut())
	{
		Msg(eDLL_T::SERVER, "R2PORT_WALLRUN_R2=0: server_local.dll keeps the stock wall rays\n");
		return;
	}

	s_ServerWallrun.pszModule = "server_local.dll";
	s_ServerWallrun.nSite1Return = g_pServerWallrunSite1Call.GetPtr() + X86_CALL_REL32_SIZE;
	s_ServerWallrun.nSite2Return = g_pServerWallrunSite2Call.GetPtr() + X86_CALL_REL32_SIZE;
	s_ServerWallrun.ppEngineTrace = g_ppServerEngineTrace;
	s_ServerWallrun.pEntityList = g_pServerWallrunEntityList;
	s_ServerWallrun.nEntityEntrySize = SERVER_ENTITY_ENTRY_SIZE;
	s_ServerWallrun.pfnPhysicsSolidMaskForEntity = [](const void* player)
	{
		return static_cast<const CBasePlayer*>(player)->PhysicsSolidMaskForEntity();
	};
	s_ServerWallrun.pfnIsPlayer = [](const void* entity) { return static_cast<const CBaseEntity*>(entity)->IsPlayer(); };
	s_ServerWallrun.pfnIsNPC = [](const void* entity) { return static_cast<const CBaseEntity*>(entity)->IsNPC(); };
});
// Stock storage: 'float m_flStuckCheckTime[MAX_PLAYER_ARRAY_STOCK][2]' at
// +0x34C, element [index][0] read and written. The initializers zero it with
// 'mov r8d,88h' before the memset call.
constexpr ptrdiff_t GAMEMOVEMENT_STUCK_TIME_OFFSET = 0x34C;
constexpr size_t GAMEMOVEMENT_STUCK_TIME_STRIDE = 2 * sizeof(float);
static constexpr SvMaxPlayersSite_t s_StuckTimeClearA =
	{ 0x5160D, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x88, 0x00, 0x00, 0x00 } };
static constexpr SvMaxPlayersSite_t s_StuckTimeClearB =
	{ 0x5169D, 6, 2, SV_OPERAND_S32, { 0x41, 0xB8, 0x88, 0x00, 0x00, 0x00 } };
// The two accesses in CheckStuck: 'movss xmm1,[rbx+rax*8+34Ch]' and
// 'movss [rbx+rax*8+34Ch],xmm2'.
static constexpr SvMaxPlayersSite_t s_StuckTimeRead =
	{ 0x156924, 9, 5, SV_OPERAND_S32, { 0xF3, 0x0F, 0x10, 0x8C, 0xC3, 0x4C, 0x03, 0x00, 0x00 } };
static constexpr SvMaxPlayersSite_t s_StuckTimeWrite =
	{ 0x156972, 9, 5, SV_OPERAND_S32, { 0xF3, 0x0F, 0x11, 0x94, 0xC3, 0x4C, 0x03, 0x00, 0x00 } };

static_assert(SvMaxPlayers_ReadOperand(s_StuckTimeClearA) == static_cast<int64>(MAX_PLAYER_ARRAY_STOCK * GAMEMOVEMENT_STUCK_TIME_STRIDE));
static_assert(SvMaxPlayers_ReadOperand(s_StuckTimeClearB) == static_cast<int64>(MAX_PLAYER_ARRAY_STOCK * GAMEMOVEMENT_STUCK_TIME_STRIDE));
static_assert(SvMaxPlayers_ReadOperand(s_StuckTimeRead) == GAMEMOVEMENT_STUCK_TIME_OFFSET);
static_assert(SvMaxPlayers_ReadOperand(s_StuckTimeWrite) == GAMEMOVEMENT_STUCK_TIME_OFFSET);

// CGameMovement members.
constexpr ptrdiff_t GAMEMOVEMENT_PLAYER_OFFSET = 0x8;          // CBasePlayer*
constexpr ptrdiff_t GAMEMOVEMENT_MOVEDATA_OFFSET = 0x10;       // CMoveData*
constexpr ptrdiff_t GAMEMOVEMENT_IN_STUCK_TEST_OFFSET = 0x34A; // bool
// CMoveData members.
constexpr ptrdiff_t MOVEDATA_IMPACT_VELOCITY_OFFSET = 0x80;    // Vector, passed to AddToTouched
constexpr ptrdiff_t MOVEDATA_ORIGIN_OFFSET = 0xC0;             // Vector
// CBasePlayer: index into the stuck table (int).
constexpr ptrdiff_t PLAYER_STUCK_LAST_OFFSET = 0xD70;

// CheckStuck starts a canonical 0x70-byte trace with the "**empty**" surface.
static_assert(sizeof(CGameTrace) == 0x70);
constexpr size_t TRACE_SURFACE_SIZE = 16;

// Stuck table: 54 offsets (rgv3tStuckTable, filled by 0x1564E0).
constexpr int STUCK_TABLE_SIZE = 54;
constexpr int STUCK_TABLE_COMPONENTS = 3;
// A player is tested again once this much time has passed (double at 0x9EA130).
constexpr double STUCK_CHECK_INTERVAL = 0.05;

// Stuck check time per movement object and entity index (any client slot).
constexpr int GAMEMOVEMENT_OBJECT_COUNT = 2;
constexpr int STUCK_TIME_ENTRIES = MAX_CLIENTS_SDK + 1;
static float s_flStuckCheckTime[GAMEMOVEMENT_OBJECT_COUNT][STUCK_TIME_ENTRIES];
static CGameMovementPointContentsCache s_PointContentsCache[GAMEMOVEMENT_OBJECT_COUNT];
static CGameMovementPointContentsCache s_ClientPointContentsCache[GAMEMOVEMENT_OBJECT_COUNT];
static CGameMovement* g_pClientGameMovementA;
static CGameMovement* g_pClientGameMovementB;
static IVEngineServer** g_ppPointContentsEngineServer;
static IVEngineClient** g_ppClientPointContentsEngine;
static void(*CGameMovement__ProcessMovement)(CGameMovement*, CBasePlayer*, CMoveData*);
static void(*CClientGameMovement__ProcessMovement)(CGameMovement*, C_BasePlayer*, CMoveData*);
static int(*CGameMovement__GetPointContentsCached)(CGameMovement*, const Vector*, int);
static int(*CClientGameMovement__GetPointContentsCached)(CGameMovement*, const Vector*, int);

static int GameMovement_EvalPointContents(const Vector& point, bool client)
{
	IEngineTrace* const trace = client ? *g_ppClientEngineTrace : *g_ppServerEngineTrace;
	if (!trace)
		return 0;
	if (client)
	{
		IVEngineClient* const engine = *g_ppClientPointContentsEngine;
		if (!engine || !engine->DoesLevelContainWater())
			return 0;
	}
	else
	{
		IVEngineServer* const engine = *g_ppPointContentsEngineServer;
		if (!engine || !engine->LevelHasWater())
			return 0;
	}
	return trace->GetPointContents_WorldOnly(point, GAMEMOVEMENT_PC_MASK_WATER);
}

int CGameMovement::GetPointContentsCached(CGameMovement* movement, const Vector* point, int slot)
{
	if (!point)
		return 0;
	const int object = movement == g_pGameMovementA ? 0 : movement == g_pGameMovementB ? 1 : -1;
	if (object < 0 || !movement || !movement->player)
		return GameMovement_EvalPointContents(*point, false);
	const int player = movement->player->entindex() - 1;
	return s_PointContentsCache[object].GetOrCompute(player, slot, point->Base(),
		[point]() { return GameMovement_EvalPointContents(*point, false); });
}

int CGameMovement::GetPointContentsCachedClient(CGameMovement* movement, const Vector* point, int slot)
{
	if (!point)
		return 0;
	const int object = movement == g_pClientGameMovementA ? 0 : movement == g_pClientGameMovementB ? 1 : -1;
	if (object < 0 || !movement || !movement->player)
		return GameMovement_EvalPointContents(*point, true);
	const int player = reinterpret_cast<C_BasePlayer*>(movement->player)->entindex() - 1;
	return s_ClientPointContentsCache[object].GetOrCompute(player, slot, point->Base(),
		[point]() { return GameMovement_EvalPointContents(*point, true); });
}

void CGameMovement::ProcessMovement(CGameMovement* movement, CBasePlayer* player, CMoveData* move)
{
	const int object = movement == g_pGameMovementA ? 0 : movement == g_pGameMovementB ? 1 : -1;
	if (object >= 0)
		s_PointContentsCache[object].InvalidateAll();
	CGameMovement__ProcessMovement(movement, player, move);
}

void CGameMovement::ProcessMovementClient(CGameMovement* movement, C_BasePlayer* player, CMoveData* move)
{
	const int object = movement == g_pClientGameMovementA ? 0 : movement == g_pClientGameMovementB ? 1 : -1;
	if (object >= 0)
		s_ClientPointContentsCache[object].InvalidateAll();
	CClientGameMovement__ProcessMovement(movement, player, move);
}

ON_DLL_LOAD_CLIENT("client.dll", VClientPointContentsStorage, [](CModule&)
{
	g_pClientGameMovementA = g_ClientDll.Offset(0x17B8DB0).RCast<CGameMovement*>();
	g_pClientGameMovementB = g_ClientDll.Offset(0x17B9260).RCast<CGameMovement*>();
	g_ppClientPointContentsEngine = g_ClientDll.Offset(0xC702D8).RCast<IVEngineClient**>();
	Module_CheckedRVA(g_ClientDll, 0x3B2CD3, "B9 10 00 00 00");
	Module_CheckedRVA(g_ClientDll, 0x1D4F8B, "81 3C BB F1 D8 FF FF");
});

DECLARE_HOOK(VServerPointContentsCached,
	"server_local.dll + 0x156AA0 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 56 41 57 48 83 EC 20",
	&CGameMovement__GetPointContentsCached,
	static_cast<int(*)(CGameMovement*, const Vector*, int)>(&CGameMovement::GetPointContentsCached));
DECLARE_HOOK(VServerPointContentsProcess,
	"server_local.dll + 0x52DA90 : 48 8B C4 48 89 58 10 48 89 68 18 56 57 41 56 48 81 EC 00 01 00 00",
	&CGameMovement__ProcessMovement,
	static_cast<void(*)(CGameMovement*, CBasePlayer*, CMoveData*)>(&CGameMovement::ProcessMovement));
DECLARE_HOOK(VClientPointContentsCached,
	"client.dll + 0x1D4F30 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56",
	&CClientGameMovement__GetPointContentsCached, &CGameMovement::GetPointContentsCachedClient);
DECLARE_HOOK(VClientPointContentsProcess,
	"client.dll + 0x3B2C00 : 48 8B C4 48 89 58 10 48 89 70 18 57 48 81 EC 00 01 00 00 0F 29 70 E8",
	&CClientGameMovement__ProcessMovement, &CGameMovement::ProcessMovementClient);

template<typename T>
static T& GameMovement_At(void* const pBase, const ptrdiff_t nOffset)
{
	return *reinterpret_cast<T*>(static_cast<uint8*>(pBase) + nOffset);
}

//-----------------------------------------------------------------------------
// Purpose: the stuck check time of a player for one of the two movement
//          objects (fatal for anything else)
//-----------------------------------------------------------------------------
static float& GameMovement_StuckCheckTime(CGameMovement* const pMovement, const int nIndex)
{
	int nObject;

	if (pMovement == g_pGameMovementA)
		nObject = 0;
	else if (pMovement == g_pGameMovementB)
		nObject = 1;
	else
		nObject = -1;

	if (nObject < 0 || nIndex < 0 || nIndex >= STUCK_TIME_ENTRIES)
	{
		Error(eDLL_T::SERVER, SDK_FATAL_EXIT_CODE, "CGameMovement::CheckStuck: no stuck time slot for movement %p, entity index %d\n",
			static_cast<void*>(pMovement), nIndex);
	}

	return s_flStuckCheckTime[nObject][nIndex];
}


//-----------------------------------------------------------------------------
// Purpose: replaces CGameMovement::CheckStuck
// Output : 1 while the player stays stuck, 0 otherwise
//-----------------------------------------------------------------------------
int CGameMovement::CheckStuck(CGameMovement* const thisptr)
{
	static double(*const s_pfnPlatFloatTime)() = g_Tier0Dll.GetExportedSymbol("Plat_FloatTime").RCast<double(*)()>();

	CBaseHandle hitHandle;
	v_CreateStuckTable();

	GameMovement_At<bool>(thisptr, GAMEMOVEMENT_IN_STUCK_TEST_OFFSET) = true;

	CGameTrace trace = {};
	trace.fraction = 1.0f;
	trace.fractionleftsolid = 0.0f;
	memcpy(&trace.surface, g_pTraceInitSurface, TRACE_SURFACE_SIZE);

	uint8* const pMoveData = GameMovement_At<uint8*>(thisptr, GAMEMOVEMENT_MOVEDATA_OFFSET);
	float* const pvecOrigin = reinterpret_cast<float*>(pMoveData + MOVEDATA_ORIGIN_OFFSET);

	hitHandle = thisptr->TestPlayerPosition(*reinterpret_cast<const Vector*>(pvecOrigin), trace);
	GameMovement_At<bool>(thisptr, GAMEMOVEMENT_IN_STUCK_TEST_OFFSET) = false;

	if (!hitHandle.IsValid()
		|| (g_pCheckStuckNonWorldConVar->GetInt() == 0
			&& !(*g_ppMoveHelperServer)->IsWorldEntity(hitHandle)))
	{
		uint8* const pPlayer = GameMovement_At<uint8*>(thisptr, GAMEMOVEMENT_PLAYER_OFFSET);
		GameMovement_At<int>(pPlayer, PLAYER_STUCK_LAST_OFFSET) = 0;
		return 0;
	}

	const float vecBase[STUCK_TABLE_COMPONENTS] = { pvecOrigin[0], pvecOrigin[1], pvecOrigin[2] };
	const float flNow = static_cast<float>(s_pfnPlatFloatTime());

	uint8* const pPlayer = GameMovement_At<uint8*>(thisptr, GAMEMOVEMENT_PLAYER_OFFSET);
	const int nIndex = SvMaxPlayers_IndexOfEdict(GameMovement_At<edict_t*>(pPlayer, SV_ENTITY_EDICT_OFFSET));
	float& flStuckCheckTime = GameMovement_StuckCheckTime(thisptr, nIndex);

	// Too soon to test again.
	if (static_cast<double>(flStuckCheckTime) >= static_cast<double>(flNow) - STUCK_CHECK_INTERVAL)
		return 1;

	flStuckCheckTime = flNow;
	(*g_ppMoveHelperServer)->AddToTouched(trace,
		*reinterpret_cast<const Vector*>(pMoveData + MOVEDATA_IMPACT_VELOCITY_OFFSET));

	GameMovement_At<bool>(thisptr, GAMEMOVEMENT_IN_STUCK_TEST_OFFSET) = true;

	int& nStuckLast = GameMovement_At<int>(pPlayer, PLAYER_STUCK_LAST_OFFSET);
	const int nOffset = nStuckLast++ % STUCK_TABLE_SIZE;
	const float* const pvecOffset = g_pflStuckTable + nOffset * STUCK_TABLE_COMPONENTS;

	const float vecTest[STUCK_TABLE_COMPONENTS] =
		{ pvecOffset[0] + vecBase[0], pvecOffset[1] + vecBase[1], pvecOffset[2] + vecBase[2] };

	if (!thisptr->TestPlayerPosition(*reinterpret_cast<const Vector*>(vecTest), trace).IsValid())
	{
		// The offset position is free: move there.
		nStuckLast = 0;

		uint8* const pMoveDataNow = GameMovement_At<uint8*>(thisptr, GAMEMOVEMENT_MOVEDATA_OFFSET);
		float* const pvecOriginNow = reinterpret_cast<float*>(pMoveDataNow + MOVEDATA_ORIGIN_OFFSET);
		pvecOriginNow[0] = vecTest[0];
		pvecOriginNow[1] = vecTest[1];
		pvecOriginNow[2] = vecTest[2];
		return 0;
	}

	GameMovement_At<bool>(thisptr, GAMEMOVEMENT_IN_STUCK_TEST_OFFSET) = false;
	return 1;
}

///////////////////////////////////////////////////////////////////////////////
ON_DLL_LOAD("server_local.dll", VServerMaxPlayersGameMovement, [](CModule&)
{
	Module_CheckedRVA(g_ServerDll, 0x1564E0, "48 83 EC 38 83 3D D5 36 A3 00 00 0F 84 79 02 00 00").GetPtr(v_CreateStuckTable);
	g_pGameMovementA = g_ServerDll.Offset(0xE56EA0).RCast<CGameMovement*>();
	g_pGameMovementB = g_ServerDll.Offset(0xE57360).RCast<CGameMovement*>();
	g_pflStuckTable = g_ServerDll.Offset(0xC48780).RCast<const float*>();
	g_pTraceInitSurface = g_ServerDll.Offset(0x7AB020).RCast<const uint8*>();
	g_pCheckStuckNonWorldConVar = g_ServerDll.Offset(0xB316C0).RCast<ConVar*>();
	g_ppMoveHelperServer = g_ServerDll.Offset(0xC31188).RCast<IMoveHelper**>();
	g_ppPointContentsEngineServer = g_ServerDll.Offset(0xC31018).RCast<IVEngineServer**>();
	LogFunAdr("CreateStuckTable", v_CreateStuckTable);
	LogVarAdr("g_GameMovement (A)", g_pGameMovementA);
	LogVarAdr("g_GameMovement (B)", g_pGameMovementB);
	LogVarAdr("rgv3tStuckTable", g_pflStuckTable);
	LogVarAdr("checkstuck_nonworld", g_pCheckStuckNonWorldConVar);
	LogVarAdr("g_pMoveHelper", g_ppMoveHelperServer);
});

ON_DLL_LOAD("server_local.dll", VServerMaxPlayersGameMovementChecks, [](CModule&)
{
	SvMaxPlayers_CheckSite(s_StuckTimeClearA, "g_GameMovement (A) stuck time clear");
	SvMaxPlayers_CheckSite(s_StuckTimeClearB, "g_GameMovement (B) stuck time clear");
	SvMaxPlayers_CheckSite(s_StuckTimeRead, "CheckStuck stuck time read");
	SvMaxPlayers_CheckSite(s_StuckTimeWrite, "CheckStuck stuck time write");
	Module_CheckedRVA(g_ServerDll, 0x52DB55, "B9 10 00 00 00");
	Module_CheckedRVA(g_ServerDll, 0x156B0D, "81 3C BB F1 D8 FF FF");
});

// Unconditional: the tables cover every client slot in either mode.
DECLARE_HOOK(VServerMaxPlayersCheckStuck, "server_local.dll + 0x1567D0 : 40 53 48 81 EC D0 00 00 00 48 8B D9 C7 84 24 E0 00 00 00 FF FF FF FF", &CGameMovement__CheckStuck,
	static_cast<int(*)(CGameMovement*)>(&CGameMovement::CheckStuck));
