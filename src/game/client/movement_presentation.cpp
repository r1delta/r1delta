//=============================================================================//
//
// Purpose: Client presentation of the movement VM: the field of view scale and
//          viewmodel transform of the local player, the main activity override
//          of the animation state and the visibility of the grapple rope for
//          the player who owns it. Overrides are keyed by player, entity handle
//          and session; the session ends with the program that set them
//          (movement_client.cpp), so a stale override cannot outlive it.
//
//          The slide body animation (Movement_SetSlideActivity) delegates to
//          movement_slide_pose.cpp, which retargets models/anim/pilot_slide_source.mdl
//          onto stock pilot skeletons at the pre-gesture pose boundary.
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/c_baseplayer.h"
#include "game/client/c_baseviewmodel.h"
#include "game/client/c_rope.h"
#include "game/shared/multiplayer_animstate.h"
#include "game/shared/movement/movement_runtime.h"
#include "game/shared/movement/movement_native.h"
#include "game/shared/movement/movement_slide_pose.h"
#include "public/studio.h"
#include "tier0/hooks.h"
#include "tier0/callbacks.h"

#include <array>
#include <atomic>
#include <cmath>

static void(*s_CalcPlayerView)(C_BasePlayer*, Vector*, QAngle*, float*);
static void(*s_CalcViewModelView)(C_BaseViewModel*, C_BasePlayer*, const Vector*, const QAngle*);
static int(*s_CalcMainActivity)(CMultiPlayerAnimState*);
static int(*s_RopeDrawModel)(IClientRenderable*, const RenderViewSetup*, int, const RenderableInstance_t&);

// Named (not anonymous): the unity build compiles this file together with the movement client.
namespace MovementPresentationImpl
{
constexpr size_t RECORDS = 128;
constexpr uint8 FEATURE_VIEWMODEL = 1u << 0;
constexpr uint8 FEATURE_FOV = 1u << 1;
constexpr uint8 FEATURE_ACTIVITY = 1u << 2;

// client.dll facts (docs/re/movement_client.md sections 4, 7 and 9).
constexpr ptrdiff_t ROPE_VTABLE_RVA = 0x86D140;
constexpr ptrdiff_t ENTITY_LIST_RVA = 0xC92750;         // CClientEntityList entries, 32 bytes each
constexpr size_t ENTITY_ENTRY_SIZE = 0x20;
constexpr ptrdiff_t ENTITY_ENTRY_ENTITY_OFFSET = 8;
constexpr ptrdiff_t ENTITY_ENTRY_SERIAL_OFFSET = 0x10;
constexpr unsigned ENTITY_INDEX_LIMIT = 0x4000;
constexpr uint32 ANCHOR_VISIBLE_TO_OWNER_ONLY = 6;
constexpr unsigned ROPE_POINT_LIMIT = 6;                // a routed grapple has at most four corners: six point entities
constexpr uint32 INVALID_HANDLE = 0xFFFFFFFFu;

constexpr uint8 MOVETYPE_TRAVERSE = 13;
constexpr int TRAVERSAL_ACTIVITY_BASE = 576;
constexpr int ACTIVITY_DEFAULT = 501;

struct ModelIdentity_t
{
	CStudioHdr* studio = nullptr;
	const studiohdr_t* header = nullptr;
	virtualmodel_t* virtualModel = nullptr;
};

struct Record_t
{
	uintp player = 0;
	uint32 handle = INVALID_HANDLE;
	uint32 session = 0;
	float viewModel[6] = {};
	float fovScale = 1.0f;
	int activity = 0;
	ModelIdentity_t activityModel;
	uint8 enabled = 0;
};

std::array<Record_t, RECORDS> s_Records;
SRWLOCK s_Lock = SRWLOCK_INIT;
std::atomic<bool> s_bAttached{ false };
std::atomic<bool> s_bViewPresent{ false };
std::atomic<bool> s_bActivityPresent{ false };
const void* s_pRopeVTable = nullptr;

inline uintp ClientBase() { return g_ClientDll.Offset(0).GetPtr(); }

inline uint32 PlayerHandle(const uintp player)
{
	return player ? Movement_NativeHandle(g_MovementClientNative, player) : INVALID_HANDLE;
}

void ClearRecord(Record_t& record)
{
	record = Record_t();
}

void RefreshFlags()
{
	bool bView = false, bActivity = false;

	for (const Record_t& record : s_Records)
	{
		if (!record.player)
			continue;

		bView |= (record.enabled & (FEATURE_VIEWMODEL | FEATURE_FOV)) != 0;
		bActivity |= (record.enabled & FEATURE_ACTIVITY) != 0;
	}

	s_bViewPresent.store(bView, std::memory_order_release);
	s_bActivityPresent.store(bActivity, std::memory_order_release);
}

Record_t* FindRecord(const uintp player, const uint32 handle, const uint32 session)
{
	for (Record_t& record : s_Records)
	{
		if (record.player == player && record.handle == handle && record.session == session)
			return &record;
	}

	return nullptr;
}

// A record of another entity handle or session at the same address is stale: it is replaced.
Record_t* WritableRecord(const uintp player, const uint32 handle, const uint32 session)
{
	Record_t* pEmpty = nullptr;

	for (Record_t& record : s_Records)
	{
		if (record.player == player)
		{
			if (record.handle != handle || record.session != session)
			{
				ClearRecord(record);
				record.player = player;
				record.handle = handle;
				record.session = session;
			}

			return &record;
		}

		if (!record.player && !pEmpty)
			pEmpty = &record;
	}

	if (pEmpty)
	{
		pEmpty->player = player;
		pEmpty->handle = handle;
		pEmpty->session = session;
	}

	return pEmpty;
}

bool CopyRecord(const uintp player, const uint32 handle, const uint32 session, Record_t& output)
{
	AcquireSRWLockShared(&s_Lock);
	const Record_t* const pRecord = FindRecord(player, handle, session);
	const bool bFound = pRecord != nullptr;

	if (bFound)
		output = *pRecord;

	ReleaseSRWLockShared(&s_Lock);
	return bFound;
}

// The record of a player with an activity override (any session: the animation state does not know the session).
bool CopyActivityRecord(const uintp player, const uint32 handle, Record_t& output)
{
	AcquireSRWLockShared(&s_Lock);
	bool bFound = false;

	for (const Record_t& record : s_Records)
	{
		if (record.player == player && record.handle == handle)
		{
			bFound = (record.enabled & FEATURE_ACTIVITY) != 0;

			if (bFound)
				output = record;

			break;
		}
	}

	ReleaseSRWLockShared(&s_Lock);
	return bFound;
}

bool SetFeature(const uintp player, const uint32 session, const uint8 feature, const float* const pValues, const float flScalar)
{
	if (!s_bAttached.load(std::memory_order_acquire) || !player)
		return false;

	const uint32 handle = PlayerHandle(player);

	if (handle == INVALID_HANDLE)
		return false;

	AcquireSRWLockExclusive(&s_Lock);
	Record_t* const pRecord = WritableRecord(player, handle, session);

	if (!pRecord)
	{
		ReleaseSRWLockExclusive(&s_Lock);
		return false;
	}

	if (feature == FEATURE_VIEWMODEL)
		memcpy(pRecord->viewModel, pValues, sizeof(pRecord->viewModel));
	else
		pRecord->fovScale = flScalar;

	pRecord->enabled |= feature;
	RefreshFlags();
	ReleaseSRWLockExclusive(&s_Lock);
	return true;
}

void ClearFeature(const uintp player, const uint32 session, const uint8 feature)
{
	if (!s_bAttached.load(std::memory_order_acquire) || !player)
		return;

	const uint32 handle = PlayerHandle(player);

	if (handle == INVALID_HANDLE)
		return;

	AcquireSRWLockExclusive(&s_Lock);

	if (Record_t* const pRecord = FindRecord(player, handle, session))
	{
		pRecord->enabled &= static_cast<uint8>(~feature);

		if (!pRecord->enabled)
			ClearRecord(*pRecord);

		RefreshFlags();
	}

	ReleaseSRWLockExclusive(&s_Lock);
}

//-----------------------------------------------------------------------------
// Activity validation
//-----------------------------------------------------------------------------
ModelIdentity_t CurrentModel(const uintp player)
{
	ModelIdentity_t model;
	model.studio = reinterpret_cast<C_BasePlayer*>(player)->GetModelPtr();

	if (model.studio)
	{
		model.header = model.studio->GetRenderHdr();
		model.virtualModel = model.studio->GetVirtualModel();
	}

	return model;
}

bool SameModel(const ModelIdentity_t& left, const ModelIdentity_t& right)
{
	return left.studio == right.studio && left.header == right.header && left.virtualModel == right.virtualModel;
}

int SequenceActivity(const uintp player, const int nSequence)
{
	return nSequence == -1 ? -1 : reinterpret_cast<C_BasePlayer*>(player)->GetModelPtr()->GetSequenceActivity(nSequence);
}

// The model must hold a sequence of the activity: it round trips through the model's own tables.
bool ResolveActivityForModel(const uintp player, const int nActivity, ModelIdentity_t& model)
{
	const ModelIdentity_t initial = CurrentModel(player);

	if (!initial.studio || !initial.header)
		return false;

	const int nSequence = initial.studio->SelectWeightedSequence(nActivity, 0, nullptr, 0);

	if (nSequence < 0 || SequenceActivity(player, nSequence) != nActivity)
		return false;

	model = CurrentModel(player);
	return model.studio && model.header;
}

//-----------------------------------------------------------------------------
// Purpose: the animation state's own bookkeeping up to the point where the
//          native function would select the vehicle, ordinary or falling
//          activity, then the override. The death, traversal and wall run exits
//          of the native function still win, as does a titan's.
//-----------------------------------------------------------------------------
int SelectWithOverride(CMultiPlayerAnimState* const state, C_BasePlayer* const player, const int nOverride)
{
	if (state->HasTitanActivitySuppression())
		return -1;

	int nCandidate = ACTIVITY_DEFAULT;

	if (state->HandleLocalPlayerActivity(nCandidate))
		return nCandidate;

	if (player->GetMoveType() == MOVETYPE_TRAVERSE)
	{
		state->ClearTraversalLandingFlag();
		const int nTraversal = player->GetTraversalActivity();

		if (nTraversal)
			return nTraversal + TRAVERSAL_ACTIVITY_BASE;
	}

	if (state->HandleWallRunActivity(nCandidate))
		return nCandidate;

	state->HandleJumping(nCandidate);
	state->HandleDucking(nCandidate);
	state->HandleSwimmingActivity(nCandidate);
	state->HandleDying(nCandidate);
	state->HandleLanding(nCandidate);
	return nOverride;
}

//-----------------------------------------------------------------------------
// Hooks
//-----------------------------------------------------------------------------
} // namespace MovementPresentationImpl

void C_BasePlayer::CalcPlayerView(C_BasePlayer* const pPlayer, Vector* const pEyeOrigin, QAngle* const pEyeAngles, float* const pFov)
{
	using namespace MovementPresentationImpl;
	const uintp player = reinterpret_cast<uintp>(pPlayer);
	s_CalcPlayerView(pPlayer, pEyeOrigin, pEyeAngles, pFov);

	if (!s_bViewPresent.load(std::memory_order_acquire) || !pFov || !std::isfinite(*pFov))
		return;

	const uint32 session = MovementClient_ViewSession(player);
	const uint32 handle = MovementPresentationImpl::PlayerHandle(player);
	Record_t record;

	if (!session || handle == INVALID_HANDLE || !CopyRecord(player, handle, session, record) || !(record.enabled & FEATURE_FOV))
		return;

	const float flScaled = *pFov * record.fovScale;

	if (std::isfinite(flScaled))
		*pFov = *pFov > 0.0f ? std::clamp(flScaled, 1.0f, 179.0f) : flScaled;

}

namespace MovementPresentationImpl
{

// The offsets are local Source viewmodel offsets (forward, right, up, pitch, yaw, roll) composed onto the eye before the
// native weapon bob and lag.
bool ApplyViewModelTransform(const Record_t& record, float (&origin)[3], float (&angles)[3])
{
	constexpr float DEGREES_TO_RADIANS = 0.01745329251994329577f;
	const float sp = std::sin(angles[0] * DEGREES_TO_RADIANS), cp = std::cos(angles[0] * DEGREES_TO_RADIANS);
	const float sy = std::sin(angles[1] * DEGREES_TO_RADIANS), cy = std::cos(angles[1] * DEGREES_TO_RADIANS);
	const float sr = std::sin(angles[2] * DEGREES_TO_RADIANS), cr = std::cos(angles[2] * DEGREES_TO_RADIANS);
	const float forward[3] = { cp * cy, cp * sy, -sp };
	const float right[3] = { -sr * sp * cy + cr * sy, -sr * sp * sy - cr * cy, -sr * cp };
	const float up[3] = { cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp };
	float nextOrigin[3], nextAngles[3];

	for (unsigned i = 0; i != 3; ++i)
	{
		nextOrigin[i] = origin[i] + record.viewModel[0] * forward[i] + record.viewModel[1] * right[i] + record.viewModel[2] * up[i];
		nextAngles[i] = angles[i] + record.viewModel[3 + i];

		if (!std::isfinite(nextOrigin[i]) || !std::isfinite(nextAngles[i]))
			return false;
	}

	memcpy(origin, nextOrigin, sizeof(origin));
	memcpy(angles, nextAngles, sizeof(angles));
	return true;
}

} // namespace MovementPresentationImpl

void C_BaseViewModel::CalcViewModelView(C_BaseViewModel* const viewModel, C_BasePlayer* const pPlayer, const Vector* const pEyeOrigin, const QAngle* const pEyeAngles)
{
	using namespace MovementPresentationImpl;
	const uintp player = reinterpret_cast<uintp>(pPlayer);
	if (s_bViewPresent.load(std::memory_order_acquire) && pEyeOrigin && pEyeAngles)
	{
		const uint32 session = MovementClient_ViewSession(player);
		const uint32 handle = MovementPresentationImpl::PlayerHandle(player);
		Record_t record;

		if (session && handle != INVALID_HANDLE && CopyRecord(player, handle, session, record) && (record.enabled & FEATURE_VIEWMODEL))
		{
			float origin[3] = { pEyeOrigin->x, pEyeOrigin->y, pEyeOrigin->z };
			float angles[3] = { pEyeAngles->x, pEyeAngles->y, pEyeAngles->z };

			if (std::isfinite(origin[0]) && std::isfinite(origin[1]) && std::isfinite(origin[2]) && std::isfinite(angles[0])
				&& std::isfinite(angles[1]) && std::isfinite(angles[2]) && ApplyViewModelTransform(record, origin, angles))
			{
				const Vector transformedOrigin(origin[0], origin[1], origin[2]);
				const QAngle transformedAngles(angles[0], angles[1], angles[2]);
				s_CalcViewModelView(viewModel, pPlayer, &transformedOrigin, &transformedAngles);
				return;
			}
		}
	}

	s_CalcViewModelView(viewModel, pPlayer, pEyeOrigin, pEyeAngles);
}

int CMultiPlayerAnimState::CalcMainActivity(CMultiPlayerAnimState* const state)
{
	using namespace MovementPresentationImpl;
	if (!s_bActivityPresent.load(std::memory_order_acquire) || !state)
		return s_CalcMainActivity(state);

	C_BasePlayer* const pPlayer = state->GetBasePlayer();
	const uintp player = reinterpret_cast<uintp>(pPlayer);
	const uint32 handle = MovementPresentationImpl::PlayerHandle(player);
	Record_t record;

	if (!player || handle == INVALID_HANDLE || !CopyActivityRecord(player, handle, record))
		return s_CalcMainActivity(state);

	// A new model (a class change) must still hold a sequence of the activity: otherwise the override ends.
	if (!SameModel(CurrentModel(player), record.activityModel))
	{
		ModelIdentity_t validated;
		const bool bResolved = ResolveActivityForModel(player, record.activity, validated);

		AcquireSRWLockExclusive(&s_Lock);
		Record_t* const pRecord = FindRecord(player, handle, record.session);

		if (pRecord && pRecord->activity == record.activity && (pRecord->enabled & FEATURE_ACTIVITY))
		{
			if (bResolved)
				pRecord->activityModel = validated;
			else
			{
				pRecord->enabled &= static_cast<uint8>(~FEATURE_ACTIVITY);

				if (!pRecord->enabled)
					ClearRecord(*pRecord);

				RefreshFlags();
			}
		}

		ReleaseSRWLockExclusive(&s_Lock);

		if (!bResolved)
			return s_CalcMainActivity(state);
	}

	return SelectWithOverride(state, pPlayer, record.activity);
}

namespace MovementPresentationImpl
{

//-----------------------------------------------------------------------------
// The rope of a grapple is hidden from the player who owns it (the script gives it the owner only visibility and the
// owner's own view shows the claw in the viewmodel).
//-----------------------------------------------------------------------------
C_BaseEntity* ResolveClientEntity(const uint32 handle)
{
	const uint32 nIndex = handle & 0xFFFFu;

	if (handle == INVALID_HANDLE || nIndex >= ENTITY_INDEX_LIMIT)
		return nullptr;

	const uintp entry = ClientBase() + ENTITY_LIST_RVA + nIndex * ENTITY_ENTRY_SIZE;
	return MoveField<uint32>(entry, ENTITY_ENTRY_SERIAL_OFFSET) == (handle >> 16)
		? reinterpret_cast<C_BaseEntity*>(MoveField<uintp>(entry, ENTITY_ENTRY_ENTITY_OFFSET)) : nullptr;
}

bool RopeOwnedByLocalPlayer(C_BaseEntity* rope)
{
	const MovementPresentation_t* const pSnapshot = Movement_ReadPresentation();

	if (!pSnapshot)
		return false;

	C_BasePlayer* const viewPlayer = C_BasePlayer::GetLocalPlayer(0);

	if (!viewPlayer || reinterpret_cast<uintp>(viewPlayer) != pSnapshot->player)
		return false;

	// Follow the real endpoint chain of the rope: every point is checked by its serial qualified handle, never by a cache.
	for (unsigned point = 0; point < ROPE_POINT_LIMIT; ++point)
	{
		if (!C_RopeKeyframe::IsInstance(rope))
			return false;

		const C_RopeKeyframe* const pRope = static_cast<C_RopeKeyframe*>(rope);
		const C_BaseEntity* const anchor = ResolveClientEntity(pRope->GetMoveParentHandle());

		if (anchor && anchor->GetVisibilityFlags() == ANCHOR_VISIBLE_TO_OWNER_ONLY && anchor->GetOwnerEntity() == viewPlayer)
			return true;

		C_BaseEntity* const next = ResolveClientEntity(pRope->GetEndPointHandle());

		if (next == rope)
			return false;

		rope = next;
	}

	return false;
}

} // namespace MovementPresentationImpl

bool C_RopeKeyframe::IsInstance(const C_BaseEntity* const entity)
{
	return entity && *reinterpret_cast<const void* const*>(entity) == MovementPresentationImpl::s_pRopeVTable;
}

int C_RopeKeyframe::DrawModel(IClientRenderable* const renderable, const RenderViewSetup* const pView, const int nFlags, const RenderableInstance_t& instance)
{
	using namespace MovementPresentationImpl;
	if (MovementPresentationImpl::s_bAttached.load(std::memory_order_acquire) && RopeOwnedByLocalPlayer(static_cast<C_RopeKeyframe*>(renderable)))
		return 0;

	return s_RopeDrawModel(renderable, pView, nFlags, instance);
}

DECLARE_HOOK(MovementPresentationPlayerView, "client.dll + 0x3A9300 : 48 89 5C 24 18 48 89 74 24 20 57 41 56 41 57 48 83 EC 70 80 B9 70 05 00",
	&s_CalcPlayerView, &C_BasePlayer::CalcPlayerView);
DECLARE_HOOK(MovementPresentationViewModel, "client.dll + 0xC5270 : 48 8B C4 55 56 57 41 56 41 57 48 8D 6C 24 A0 48 81 EC 60 01 00 00",
	&s_CalcViewModelView, &C_BaseViewModel::CalcViewModelView);
DECLARE_HOOK(MovementPresentationMainActivity, "client.dll + 0x3AC290 : 40 53 48 83 EC 40 48 8B 81 C8 01 00 00 48 8B D9",
	&s_CalcMainActivity, static_cast<decltype(s_CalcMainActivity)>(&CMultiPlayerAnimState::CalcMainActivity));
DECLARE_HOOK(MovementPresentationRope, "client.dll + 0x1633C0 : 48 89 74 24 20 57 48 83 EC 20 48 8B F1 48 83 C1",
	&s_RopeDrawModel, static_cast<decltype(s_RopeDrawModel)>(&C_RopeKeyframe::DrawModel));

ON_DLL_LOAD_CLIENT_RELIESON("client.dll", VMovementPresentation,
	(HookBinding_MovementPresentationPlayerView, HookBinding_MovementPresentationViewModel,
	HookBinding_MovementPresentationMainActivity, HookBinding_MovementPresentationRope,
	VMultiPlayerAnimStateBindings, VClientBaseAnimatingModelBindings, VClientStudioActivityBindings), [](CModule& module)
{
	MovementPresentationImpl::s_pRopeVTable = module.Offset(MovementPresentationImpl::ROPE_VTABLE_RVA).RCast<const void*>();
	MovementPresentation_Reset();
	MovementPresentationImpl::s_bAttached.store(true, std::memory_order_release);
});

ON_DLL_UNLOAD_CLIENT("client.dll", VMovementPresentationShutdown, [](CModule&)
{
	MovementPresentationImpl::s_bAttached.store(false, std::memory_order_release);
	MovementPresentation_Reset();
	MovementPresentationImpl::s_pRopeVTable = nullptr;
});

//-----------------------------------------------------------------------------
// The runtime interface (movement_runtime.h)
//-----------------------------------------------------------------------------
bool MovementPresentation_SetView(const uintp player, const uint32 nSession, const float flFov, const float (&transform)[6])
{
	for (unsigned i = 0; i != 6; ++i)
	{
		if (!std::isfinite(transform[i]))
			return false;
	}

	if (!std::isfinite(flFov) || flFov <= 0.0f)
		return false;

	// Both features commit together: a failure of the second leaves none.
	if (!MovementPresentationImpl::SetFeature(player, nSession, MovementPresentationImpl::FEATURE_VIEWMODEL, transform, 1.0f))
		return false;

	if (!MovementPresentationImpl::SetFeature(player, nSession, MovementPresentationImpl::FEATURE_FOV, nullptr, flFov))
	{
		MovementPresentationImpl::ClearFeature(player, nSession, MovementPresentationImpl::FEATURE_VIEWMODEL);
		return false;
	}

	return true;
}

void MovementPresentation_ClearView(const uintp player, const uint32 nSession)
{
	MovementPresentationImpl::ClearFeature(player, nSession, MovementPresentationImpl::FEATURE_VIEWMODEL);
	MovementPresentationImpl::ClearFeature(player, nSession, MovementPresentationImpl::FEATURE_FOV);
}

bool MovementPresentation_SetMainActivity(const uintp player, const uint32 nSession, const int nActivity)
{
	using namespace MovementPresentationImpl;

	if (!MovementPresentationImpl::s_bAttached.load(std::memory_order_acquire) || !player)
		return false;

	const uint32 handle = MovementPresentationImpl::PlayerHandle(player);

	if (handle == INVALID_HANDLE)
		return false;

	ModelIdentity_t model = CurrentModel(player);

	AcquireSRWLockShared(&s_Lock);
	const Record_t* const pExisting = FindRecord(player, handle, nSession);
	const bool bCached = pExisting && (pExisting->enabled & FEATURE_ACTIVITY) && pExisting->activity == nActivity && SameModel(pExisting->activityModel, model);
	ReleaseSRWLockShared(&s_Lock);

	if (bCached)
		return true;

	if (!ResolveActivityForModel(player, nActivity, model))
	{
		ClearFeature(player, nSession, FEATURE_ACTIVITY);
		return false;
	}

	AcquireSRWLockExclusive(&s_Lock);
	Record_t* const pRecord = WritableRecord(player, handle, nSession);

	if (!pRecord)
	{
		ReleaseSRWLockExclusive(&s_Lock);
		return false;
	}

	pRecord->activity = nActivity;
	pRecord->activityModel = model;
	pRecord->enabled |= FEATURE_ACTIVITY;
	RefreshFlags();
	ReleaseSRWLockExclusive(&s_Lock);
	return true;
}

void MovementPresentation_ClearMainActivity(const uintp player, const uint32 nSession)
{
	MovementPresentationImpl::ClearFeature(player, nSession, MovementPresentationImpl::FEATURE_ACTIVITY);
}

//-----------------------------------------------------------------------------
// Purpose: delegates third-person slide body state to movement_slide_pose.cpp
//          without disturbing first-person viewmodel/FOV or main-activity state
//-----------------------------------------------------------------------------
bool MovementPresentation_SetSlideActivity(const MovementDomain_t domain, const uintp player, const int nSession, const bool bActive)
{
	return MovementSlidePose_SetActivity(domain, player, nSession, bActive);
}

void MovementPresentation_Reset()
{
	AcquireSRWLockExclusive(&MovementPresentationImpl::s_Lock);

	for (MovementPresentationImpl::Record_t& record : MovementPresentationImpl::s_Records)
		MovementPresentationImpl::ClearRecord(record);

	MovementPresentationImpl::RefreshFlags();
	ReleaseSRWLockExclusive(&MovementPresentationImpl::s_Lock);

	MovementSlidePose_Reset(MovementDomain_t::CLIENT);
}

void MovementPresentation_ResetSession(const uint32 nSession)
{
	AcquireSRWLockExclusive(&MovementPresentationImpl::s_Lock);

	for (MovementPresentationImpl::Record_t& record : MovementPresentationImpl::s_Records)
	{
		if (record.player && record.session == nSession)
			MovementPresentationImpl::ClearRecord(record);
	}

	MovementPresentationImpl::RefreshFlags();
	ReleaseSRWLockExclusive(&MovementPresentationImpl::s_Lock);

	MovementSlidePose_ResetSession(MovementDomain_t::CLIENT, nSession);
}
