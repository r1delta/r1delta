//=============================================================================//
//
// Purpose: Third-person pilot slide body animation via runtime bone-name
//          retargeting from models/anim/pilot_slide_source.mdl onto stock
//          TFO pilot skeletons (73/105/110-bone models, no replacement pilot
//          MDLs required). Runs on both client.dll (StandardBlendingRules /
//          AccumulateLayers) and server_local.dll (GetSkeleton /
//          BlendSequenceTransitions) at the pre-gesture pose boundary.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/server/vengineserver_impl.h"
#include "filesystem/basefilesystem.h"
#include "game/client/c_baseplayer.h"
#include "game/server/player.h"
#include "game/shared/movement/movement_native.h"
#include "game/shared/movement/movement_runtime.h"
#include "game/shared/movement/movement_slide_pose.h"
#include "game/shared/multiplayer_animstate.h"
#include "public/globalvars_base.h"
#include "public/studio.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

//-----------------------------------------------------------------------------
// Studio52 and slide source asset constants
//-----------------------------------------------------------------------------
static constexpr char SLIDE_POSE_SOURCE_PATH[] = "models/anim/pilot_slide_source.mdl";
static constexpr uint64 SLIDE_POSE_RETRY_COOLDOWN_MS = 5000;
static constexpr size_t SLIDE_POSE_MAX_RECORDS = 128;
static constexpr size_t SLIDE_POSE_MAX_RIG_CACHE = 64;
static constexpr int SLIDE_POSE_MAX_BONES = 256;
static constexpr int SLIDE_POSE_SOURCE_BONE_COUNT = 190;
static constexpr int SLIDE_POSE_SOURCE_ANIM_COUNT = 22;
static constexpr int SLIDE_POSE_SOURCE_SEQ_COUNT = 8;
static constexpr int SLIDE_POSE_MAX_POSE_PARAMS = 24;
static constexpr uint32 SLIDE_POSE_STUDIO_ID = 0x54534449u; // "IDST"
static constexpr int32 SLIDE_POSE_STUDIO_VERSION = 52;
static constexpr int64 SLIDE_POSE_MAX_FILE_BYTES = 4 * 1024 * 1024;

// Studio52 binary header & bone layout offsets (verified on TFO pilot MDLs and pilot_slide_source.mdl).
static constexpr ptrdiff_t SLIDE_HDR_ID_OFFSET = 0;
static constexpr ptrdiff_t SLIDE_HDR_VERSION_OFFSET = 4;
static constexpr ptrdiff_t SLIDE_HDR_CHECKSUM_OFFSET = 8;
static constexpr ptrdiff_t SLIDE_HDR_LENGTH_OFFSET = 76;
static constexpr ptrdiff_t SLIDE_HDR_NUMBONES_OFFSET = 156;
static constexpr ptrdiff_t SLIDE_HDR_BONEINDEX_OFFSET = 160;
static constexpr ptrdiff_t SLIDE_HDR_NUMLOCALANIM_OFFSET = 180;
static constexpr ptrdiff_t SLIDE_HDR_NUMLOCALSEQ_OFFSET = 188;
static constexpr ptrdiff_t SLIDE_HDR_NUMLOCALPOSE_OFFSET = 300;
static constexpr ptrdiff_t SLIDE_HDR_NUMINCLUDEMODELS_OFFSET = 336;
static constexpr size_t SLIDE_BONE_STRIDE = 216;
static constexpr ptrdiff_t SLIDE_BONE_NAMEINDEX_OFFSET = 0;
static constexpr ptrdiff_t SLIDE_BONE_PARENT_OFFSET = 4;
static constexpr ptrdiff_t SLIDE_BONE_POS_OFFSET = 32;
static constexpr ptrdiff_t SLIDE_BONE_QUAT_OFFSET = 44;

// Expected SHA-256 of models/anim/pilot_slide_source.mdl (266,812 bytes).
static constexpr byte SLIDE_POSE_SOURCE_SHA256[32] =
{
	0x00, 0x9b, 0x36, 0xd8, 0x4c, 0xfa, 0xb7, 0xde,
	0x54, 0x33, 0x6e, 0x3d, 0x41, 0x37, 0x98, 0x2d,
	0x05, 0xb6, 0x49, 0xc4, 0x26, 0x8d, 0x13, 0x4b,
	0x6e, 0x00, 0x62, 0x70, 0xe1, 0x0a, 0xd2, 0xdf
};

// Sequence indices and durations inside pilot_slide_source.mdl.
static constexpr int SLIDE_SEQ_END_BACK_RIGHT = 0;
static constexpr int SLIDE_SEQ_END_BACK_LEFT = 2;
static constexpr int SLIDE_SEQ_END_RIGHT = 3;
static constexpr int SLIDE_SEQ_END_LEFT = 4;
static constexpr int SLIDE_SEQ_END_FORWARD = 5;
static constexpr int SLIDE_SEQ_AIR = 6;
static constexpr int SLIDE_SEQ_GROUND = 7;

static constexpr float SLIDE_GROUND_DURATION_SEC = 3.267f;
static constexpr float SLIDE_AIR_DURATION_SEC = 1.867f;
static constexpr float SLIDE_END_DURATION_SEC = 0.400f;
static constexpr float SLIDE_BLEND_IN_SEC = 0.12f;
static constexpr float SLIDE_BLEND_OUT_SEC = 0.12f;
static constexpr float SLIDE_END_FADE_OUT_SEC = 0.15f;
static constexpr float SLIDE_SEQ_CROSSFADE_SEC = 0.12f;
static constexpr float SLIDE_END_WINDOW_SEC = 0.10f;

// Verified TFO client.dll & server_local.dll offsets and boundary return RVAs.
static constexpr ptrdiff_t SLIDE_CLIENT_GLOBALS_RVA = 0xB55170;
static constexpr ptrdiff_t SLIDE_CLIENT_ENTITY_LIST_RVA = 0xC92750;
static constexpr size_t SLIDE_CLIENT_ENTITY_ENTRY_SIZE = 0x20;
static constexpr ptrdiff_t SLIDE_CLIENT_ENTITY_PTR_OFFSET = 8;
static constexpr ptrdiff_t SLIDE_CLIENT_ENTITY_SERIAL_OFFSET = 0x10;
static constexpr uint32 SLIDE_CLIENT_ENTITY_LIMIT = 0x4000u;
static constexpr ptrdiff_t SLIDE_CLIENT_BOUNDARY_RETURN_RVA = 0x0DFD21;
static constexpr ptrdiff_t SLIDE_CLIENT_POSE_PARAMS_OFFSET = 0x1FDC;
static constexpr ptrdiff_t SLIDE_CLIENT_VEHICLE_HANDLE_OFFSET = 0x2ED8;
static constexpr ptrdiff_t SLIDE_CLIENT_ANIMSTATE_OFFSET = 0x3530;
static constexpr ptrdiff_t SLIDE_CLIENT_ANIMSTATE_YAW_OFFSET = 0x8C;
static constexpr ptrdiff_t SLIDE_CLIENT_ANIMSTATE_JUMPING_OFFSET = 0xC8;

static constexpr ptrdiff_t SLIDE_SERVER_BOUNDARY_RETURN_RVA = 0x09AA03;
static constexpr ptrdiff_t SLIDE_SERVER_POSE_PARAMS_OFFSET = 0x83C;
static constexpr ptrdiff_t SLIDE_SERVER_ANIMSTATE_OFFSET = 0x2410;
static constexpr ptrdiff_t SLIDE_SERVER_ANIMSTATE_YAW_OFFSET = 0x80;
static constexpr ptrdiff_t SLIDE_SERVER_ANIMSTATE_JUMPING_OFFSET = 0xBC;

// Native CStudioHdr layout (shared by TFO client.dll and server_local.dll).
static constexpr size_t SLIDE_STUDIOHDR_SIZE = 200;
static constexpr ptrdiff_t SLIDE_STUDIOHDR_RAW_OFFSET = 8;
static constexpr ptrdiff_t SLIDE_STUDIOHDR_VMODEL_OFFSET = 16;

//-----------------------------------------------------------------------------
// Native engine ABI structs (identical on TFO client.dll and server_local.dll)
//-----------------------------------------------------------------------------
struct SlidePose_BoneList_t
{
	uint8 indices[SLIDE_POSE_MAX_BONES];
	uint32 count;
	uint32 membership[8];
};
static_assert(sizeof(SlidePose_BoneList_t) == 292);

struct SlidePose_NativeSetup_t
{
	uintp header;
	const SlidePose_BoneList_t* bones;
	byte cache[1280];
	int32 cacheCount;
	uint32 padding;
	float* poses;
	void* observer;
	uint8 face;
	uint8 skip;
	byte tail[6];
};
static_assert(offsetof(SlidePose_NativeSetup_t, cacheCount) == 1296);
static_assert(offsetof(SlidePose_NativeSetup_t, poses) == 1304);
static_assert(offsetof(SlidePose_NativeSetup_t, observer) == 1312);
static_assert(offsetof(SlidePose_NativeSetup_t, face) == 1320);
static_assert(sizeof(SlidePose_NativeSetup_t) == 1328);

struct SlidePose_PoseParamDesc_t
{
	int32 sznameindex;
	int32 flags;
	float start;
	float end;
	float loop;

	const char* pszName() const
	{
		return reinterpret_cast<const char*>(this) + sznameindex;
	}
};
static_assert(sizeof(SlidePose_PoseParamDesc_t) == 20);

//-----------------------------------------------------------------------------
// Compact 3x4 affine transform math for skeleton retargeting
//-----------------------------------------------------------------------------
struct SlidePose_Mat3x4_t
{
	float m[3][4];
};

static inline bool SlidePose_IsFiniteVec(const Vector& v)
{
	return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

static inline bool SlidePose_IsFiniteQuat(const Quaternion& q)
{
	return std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z) && std::isfinite(q.w);
}

static inline Quaternion SlidePose_NormalizeQuat(const Quaternion& q)
{
	const float flLenSq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
	if (!std::isfinite(flLenSq) || flLenSq <= 1e-12f)
		return Quaternion(0.0f, 0.0f, 0.0f, 1.0f);

	const float flInv = 1.0f / std::sqrt(flLenSq);
	return Quaternion(q.x * flInv, q.y * flInv, q.z * flInv, q.w * flInv);
}

static inline SlidePose_Mat3x4_t SlidePose_MatIdentity()
{
	SlidePose_Mat3x4_t out = {};
	out.m[0][0] = 1.0f;
	out.m[1][1] = 1.0f;
	out.m[2][2] = 1.0f;
	return out;
}

static inline SlidePose_Mat3x4_t SlidePose_MatFromTRS(const Vector& pos, const Quaternion& quat, const Vector& scale)
{
	const Quaternion q = SlidePose_NormalizeQuat(quat);
	const float xx = q.x * q.x;
	const float yy = q.y * q.y;
	const float zz = q.z * q.z;
	const float xy = q.x * q.y;
	const float xz = q.x * q.z;
	const float yz = q.y * q.z;
	const float wx = q.w * q.x;
	const float wy = q.w * q.y;
	const float wz = q.w * q.z;

	SlidePose_Mat3x4_t out;
	out.m[0][0] = (1.0f - 2.0f * (yy + zz)) * scale.x;
	out.m[0][1] = (2.0f * (xy - wz)) * scale.y;
	out.m[0][2] = (2.0f * (xz + wy)) * scale.z;
	out.m[0][3] = pos.x;

	out.m[1][0] = (2.0f * (xy + wz)) * scale.x;
	out.m[1][1] = (1.0f - 2.0f * (xx + zz)) * scale.y;
	out.m[1][2] = (2.0f * (yz - wx)) * scale.z;
	out.m[1][3] = pos.y;

	out.m[2][0] = (2.0f * (xz - wy)) * scale.x;
	out.m[2][1] = (2.0f * (yz + wx)) * scale.y;
	out.m[2][2] = (1.0f - 2.0f * (xx + yy)) * scale.z;
	out.m[2][3] = pos.z;
	return out;
}

static inline SlidePose_Mat3x4_t SlidePose_MatMultiply(const SlidePose_Mat3x4_t& a, const SlidePose_Mat3x4_t& b)
{
	SlidePose_Mat3x4_t out;
	for (int r = 0; r < 3; ++r)
	{
		for (int c = 0; c < 3; ++c)
		{
			out.m[r][c] = a.m[r][0] * b.m[0][c] + a.m[r][1] * b.m[1][c] + a.m[r][2] * b.m[2][c];
		}
		out.m[r][3] = a.m[r][0] * b.m[0][3] + a.m[r][1] * b.m[1][3] + a.m[r][2] * b.m[2][3] + a.m[r][3];
	}
	return out;
}

static bool SlidePose_MatInvert(const SlidePose_Mat3x4_t& a, SlidePose_Mat3x4_t& out)
{
	const float a00 = a.m[0][0], a01 = a.m[0][1], a02 = a.m[0][2];
	const float a10 = a.m[1][0], a11 = a.m[1][1], a12 = a.m[1][2];
	const float a20 = a.m[2][0], a21 = a.m[2][1], a22 = a.m[2][2];

	const float c00 = a11 * a22 - a12 * a21;
	const float c01 = -(a10 * a22 - a12 * a20);
	const float c02 = a10 * a21 - a11 * a20;

	const float flDet = a00 * c00 + a01 * c01 + a02 * c02;
	if (!std::isfinite(flDet) || std::fabs(flDet) < 1e-12f)
		return false;

	const float flInvDet = 1.0f / flDet;
	out.m[0][0] = c00 * flInvDet;
	out.m[0][1] = -(a01 * a22 - a02 * a21) * flInvDet;
	out.m[0][2] = (a01 * a12 - a02 * a11) * flInvDet;

	out.m[1][0] = c01 * flInvDet;
	out.m[1][1] = (a00 * a22 - a02 * a20) * flInvDet;
	out.m[1][2] = -(a00 * a12 - a02 * a10) * flInvDet;

	out.m[2][0] = c02 * flInvDet;
	out.m[2][1] = -(a00 * a21 - a01 * a20) * flInvDet;
	out.m[2][2] = (a00 * a11 - a01 * a10) * flInvDet;

	const float tx = a.m[0][3], ty = a.m[1][3], tz = a.m[2][3];
	out.m[0][3] = -(out.m[0][0] * tx + out.m[0][1] * ty + out.m[0][2] * tz);
	out.m[1][3] = -(out.m[1][0] * tx + out.m[1][1] * ty + out.m[1][2] * tz);
	out.m[2][3] = -(out.m[2][0] * tx + out.m[2][1] * ty + out.m[2][2] * tz);
	return true;
}

static bool SlidePose_MatDecompose(const SlidePose_Mat3x4_t& mat, Vector& outPos, Quaternion& outQuat, Vector& outScale)
{
	outPos.x = mat.m[0][3];
	outPos.y = mat.m[1][3];
	outPos.z = mat.m[2][3];

	float c0x = mat.m[0][0], c0y = mat.m[1][0], c0z = mat.m[2][0];
	float c1x = mat.m[0][1], c1y = mat.m[1][1], c1z = mat.m[2][1];
	float c2x = mat.m[0][2], c2y = mat.m[1][2], c2z = mat.m[2][2];

	float sx = std::sqrt(c0x * c0x + c0y * c0y + c0z * c0z);
	float sy = std::sqrt(c1x * c1x + c1y * c1y + c1z * c1z);
	float sz = std::sqrt(c2x * c2x + c2y * c2y + c2z * c2z);
	if (!std::isfinite(sx) || !std::isfinite(sy) || !std::isfinite(sz) || sx < 1e-6f || sy < 1e-6f || sz < 1e-6f)
		return false;

	const float flDet = c0x * (c1y * c2z - c1z * c2y)
		- c0y * (c1x * c2z - c1z * c2x)
		+ c0z * (c1x * c2y - c1y * c2x);
	if (flDet < 0.0f)
		sz = -sz;

	outScale.x = sx;
	outScale.y = sy;
	outScale.z = sz;

	const float r00 = c0x / sx, r01 = c1x / sy, r02 = c2x / sz;
	const float r10 = c0y / sx, r11 = c1y / sy, r12 = c2y / sz;
	const float r20 = c0z / sx, r21 = c1z / sy, r22 = c2z / sz;

	const float flTrace = r00 + r11 + r22;
	Quaternion q;
	if (flTrace > 0.0f)
	{
		const float s = std::sqrt(flTrace + 1.0f) * 2.0f;
		q.w = 0.25f * s;
		q.x = (r21 - r12) / s;
		q.y = (r02 - r20) / s;
		q.z = (r10 - r01) / s;
	}
	else if (r00 > r11 && r00 > r22)
	{
		const float s = std::sqrt((std::max)(1.0f + r00 - r11 - r22, 1e-12f)) * 2.0f;
		q.w = (r21 - r12) / s;
		q.x = 0.25f * s;
		q.y = (r01 + r10) / s;
		q.z = (r02 + r20) / s;
	}
	else if (r11 > r22)
	{
		const float s = std::sqrt((std::max)(1.0f + r11 - r00 - r22, 1e-12f)) * 2.0f;
		q.w = (r02 - r20) / s;
		q.x = (r01 + r10) / s;
		q.y = 0.25f * s;
		q.z = (r12 + r21) / s;
	}
	else
	{
		const float s = std::sqrt((std::max)(1.0f + r22 - r00 - r11, 1e-12f)) * 2.0f;
		q.w = (r10 - r01) / s;
		q.x = (r02 + r20) / s;
		q.y = (r12 + r21) / s;
		q.z = 0.25f * s;
	}

	outQuat = SlidePose_NormalizeQuat(q);
	return SlidePose_IsFiniteVec(outPos) && SlidePose_IsFiniteQuat(outQuat) && SlidePose_IsFiniteVec(outScale);
}

static inline Vector SlidePose_LerpVec(const Vector& a, const Vector& b, const float t)
{
	return Vector(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t);
}

static Quaternion SlidePose_SlerpQuat(const Quaternion& aIn, const Quaternion& bIn, const float t)
{
	const Quaternion a = SlidePose_NormalizeQuat(aIn);
	Quaternion b = SlidePose_NormalizeQuat(bIn);

	float flDot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
	if (flDot < 0.0f)
	{
		b.x = -b.x;
		b.y = -b.y;
		b.z = -b.z;
		b.w = -b.w;
		flDot = -flDot;
	}

	if (flDot > 0.9995f)
	{
		return SlidePose_NormalizeQuat(Quaternion(
			a.x + (b.x - a.x) * t,
			a.y + (b.y - a.y) * t,
			a.z + (b.z - a.z) * t,
			a.w + (b.w - a.w) * t));
	}

	flDot = std::clamp(flDot, -1.0f, 1.0f);
	const float flTheta = std::acos(flDot);
	const float flSinTheta = std::sin(flTheta);
	if (flSinTheta < 1e-6f)
		return a;

	const float flWeightA = std::sin((1.0f - t) * flTheta) / flSinTheta;
	const float flWeightB = std::sin(t * flTheta) / flSinTheta;
	return SlidePose_NormalizeQuat(Quaternion(
		flWeightA * a.x + flWeightB * b.x,
		flWeightA * a.y + flWeightB * b.y,
		flWeightA * a.z + flWeightB * b.z,
		flWeightA * a.w + flWeightB * b.w));
}

static inline float SlidePose_AngleDifference(const float flCurrentYaw, const float flSlideYaw)
{
	float flDiff = std::fmod(flCurrentYaw - flSlideYaw + 180.0f, 360.0f);
	if (flDiff < 0.0f)
		flDiff += 360.0f;
	return flDiff - 180.0f;
}

static int SlidePose_SelectEndSequence(const float flCurrentYaw, const float flSlideYaw)
{
	const float flDiff = SlidePose_AngleDifference(flCurrentYaw, flSlideYaw);
	if (flDiff < -135.0f)
		return SLIDE_SEQ_END_BACK_RIGHT;
	if (flDiff < -45.0f)
		return SLIDE_SEQ_END_RIGHT;
	if (flDiff < 45.0f)
		return SLIDE_SEQ_END_FORWARD;
	if (flDiff < 135.0f)
		return SLIDE_SEQ_END_LEFT;
	return SLIDE_SEQ_END_BACK_LEFT;
}

static float SlidePose_SequenceDuration(const int nSequence)
{
	if (nSequence == SLIDE_SEQ_GROUND)
		return SLIDE_GROUND_DURATION_SEC;
	if (nSequence == SLIDE_SEQ_AIR)
		return SLIDE_AIR_DURATION_SEC;
	return SLIDE_END_DURATION_SEC;
}

static bool SlidePose_SequenceLoops(const int nSequence)
{
	return nSequence == SLIDE_SEQ_AIR;
}

static float SlidePose_ComputeCycle(const int nSequence, const float flNow, const float flStartTime)
{
	const float flDuration = SlidePose_SequenceDuration(nSequence);
	if (flDuration <= 1e-4f)
		return 0.0f;

	const float flElapsed = (std::max)(0.0f, flNow - flStartTime);
	const float flRaw = flElapsed / flDuration;
	if (SlidePose_SequenceLoops(nSequence))
	{
		float flCycle = std::fmod(flRaw, 1.0f);
		if (flCycle < 0.0f)
			flCycle += 1.0f;
		return flCycle;
	}

	return std::clamp(flRaw, 0.0f, 0.9999f);
}

static void SlidePose_BuildFullBoneList(SlidePose_BoneList_t& out, const int nCount)
{
	memset(&out, 0, sizeof(out));
	const int nClamped = std::clamp(nCount, 0, SLIDE_POSE_MAX_BONES);
	out.count = static_cast<uint32>(nClamped);
	for (int i = 0; i < nClamped; ++i)
	{
		out.indices[i] = static_cast<uint8>(i);
		out.membership[i >> 5] |= (1u << (i & 31));
	}
}

//-----------------------------------------------------------------------------
// Studio52 raw binary parser helpers
//-----------------------------------------------------------------------------
static inline int32 SlidePose_ReadI32(const byte* const pBase, const ptrdiff_t nOffset)
{
	int32 nValue = 0;
	memcpy(&nValue, pBase + nOffset, sizeof(nValue));
	return nValue;
}

static inline uint32 SlidePose_ReadU32(const byte* const pBase, const ptrdiff_t nOffset)
{
	uint32 nValue = 0;
	memcpy(&nValue, pBase + nOffset, sizeof(nValue));
	return nValue;
}

static inline Vector SlidePose_ReadVec3(const byte* const pBase, const ptrdiff_t nOffset)
{
	float f[3] = {};
	memcpy(f, pBase + nOffset, sizeof(f));
	return Vector(f[0], f[1], f[2]);
}

static inline Quaternion SlidePose_ReadQuat(const byte* const pBase, const ptrdiff_t nOffset)
{
	float f[4] = {};
	memcpy(f, pBase + nOffset, sizeof(f));
	return Quaternion(f[0], f[1], f[2], f[3]);
}

struct SlidePose_ParsedBone_t
{
	std::string name;
	int parent = -1;
	Vector pos = Vector(0.0f, 0.0f, 0.0f);
	Quaternion quat = Quaternion(0.0f, 0.0f, 0.0f, 1.0f);
};

static bool SlidePose_ParseStudioBones(const byte* const pHeader, const size_t nFileLen,
	std::vector<SlidePose_ParsedBone_t>& outBones)
{
	if (!pHeader || nFileLen < 368)
		return false;

	if (SlidePose_ReadU32(pHeader, SLIDE_HDR_ID_OFFSET) != SLIDE_POSE_STUDIO_ID)
		return false;

	if (SlidePose_ReadI32(pHeader, SLIDE_HDR_VERSION_OFFSET) != SLIDE_POSE_STUDIO_VERSION)
		return false;

	const int32 nHdrLength = SlidePose_ReadI32(pHeader, SLIDE_HDR_LENGTH_OFFSET);
	const int32 nNumBones = SlidePose_ReadI32(pHeader, SLIDE_HDR_NUMBONES_OFFSET);
	const int32 nBoneIndex = SlidePose_ReadI32(pHeader, SLIDE_HDR_BONEINDEX_OFFSET);

	if (nHdrLength <= 0 || static_cast<size_t>(nHdrLength) > nFileLen)
		return false;

	if (nNumBones <= 0 || nNumBones > SLIDE_POSE_MAX_BONES)
		return false;

	if (nBoneIndex <= 0 || static_cast<size_t>(nBoneIndex) + static_cast<size_t>(nNumBones) * SLIDE_BONE_STRIDE > static_cast<size_t>(nHdrLength))
		return false;

	outBones.clear();
	outBones.resize(static_cast<size_t>(nNumBones));

	for (int i = 0; i < nNumBones; ++i)
	{
		const size_t nBoneOffset = static_cast<size_t>(nBoneIndex) + static_cast<size_t>(i) * SLIDE_BONE_STRIDE;
		const byte* const pBone = pHeader + nBoneOffset;
		const int32 nNameIndex = SlidePose_ReadI32(pBone, SLIDE_BONE_NAMEINDEX_OFFSET);
		const int32 nParent = SlidePose_ReadI32(pBone, SLIDE_BONE_PARENT_OFFSET);

		if (nParent < -1 || nParent >= nNumBones || nParent == i)
			return false;

		if (nNameIndex <= 0 || nBoneOffset + static_cast<size_t>(nNameIndex) >= static_cast<size_t>(nHdrLength))
			return false;

		const char* const pszName = reinterpret_cast<const char*>(pBone + nNameIndex);
		const size_t nMaxNameLen = static_cast<size_t>(nHdrLength) - (nBoneOffset + static_cast<size_t>(nNameIndex));
		const void* const pNull = memchr(pszName, '\0', nMaxNameLen);
		if (!pNull)
			return false;

		const Vector vecPos = SlidePose_ReadVec3(pBone, SLIDE_BONE_POS_OFFSET);
		const Quaternion qRot = SlidePose_ReadQuat(pBone, SLIDE_BONE_QUAT_OFFSET);
		if (!SlidePose_IsFiniteVec(vecPos) || !SlidePose_IsFiniteQuat(qRot))
			return false;

		SlidePose_ParsedBone_t& bone = outBones[static_cast<size_t>(i)];
		bone.name.assign(pszName, static_cast<size_t>(static_cast<const char*>(pNull) - pszName));
		bone.parent = nParent;
		bone.pos = vecPos;
		bone.quat = SlidePose_NormalizeQuat(qRot);
	}

	return true;
}

static bool SlidePose_BuildTopologicalOrder(const int nNumBones, const int* const pParents, uint8* const pOrderOut)
{
	uint8 state[SLIDE_POSE_MAX_BONES] = {}; // 0 = unvisited, 1 = visiting, 2 = emitted
	int nWritten = 0;

	for (int i = 0; i < nNumBones; ++i)
	{
		if (state[i] == 2)
			continue;

		int chain[SLIDE_POSE_MAX_BONES];
		int nDepth = 0;
		int nCur = i;

		while (nCur >= 0 && state[nCur] != 2)
		{
			if (state[nCur] == 1 || nDepth >= SLIDE_POSE_MAX_BONES)
				return false;

			state[nCur] = 1;
			chain[nDepth++] = nCur;
			nCur = pParents[nCur];
		}

		for (int k = nDepth - 1; k >= 0; --k)
		{
			const int nBone = chain[k];
			state[nBone] = 2;
			pOrderOut[nWritten++] = static_cast<uint8>(nBone);
		}
	}

	return nWritten == nNumBones;
}

//-----------------------------------------------------------------------------
// SHA-256 verification via Windows BCrypt (bcrypt is linked by game)
//-----------------------------------------------------------------------------
static bool SlidePose_VerifySha256(const byte* const pData, const size_t nSize, const byte (&expected)[32])
{
	BCRYPT_ALG_HANDLE hAlg = nullptr;
	BCRYPT_HASH_HANDLE hHash = nullptr;
	byte digest[32] = {};
	bool bOk = false;

	if (BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0)))
	{
		if (BCRYPT_SUCCESS(BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0)))
		{
			if (BCRYPT_SUCCESS(BCryptHashData(hHash, const_cast<PUCHAR>(pData), static_cast<ULONG>(nSize), 0))
				&& BCRYPT_SUCCESS(BCryptFinishHash(hHash, digest, sizeof(digest), 0)))
			{
				bOk = memcmp(digest, expected, sizeof(digest)) == 0;
			}
			BCryptDestroyHash(hHash);
		}
		BCryptCloseAlgorithmProvider(hAlg, 0);
	}

	return bOk;
}

//-----------------------------------------------------------------------------
// Shared source rig (models/anim/pilot_slide_source.mdl)
//-----------------------------------------------------------------------------
struct SlidePose_SourceAsset_t
{
	std::vector<byte> bytes;
	int parents[SLIDE_POSE_SOURCE_BONE_COUNT] = {};
	uint8 topoOrder[SLIDE_POSE_SOURCE_BONE_COUNT] = {};
	SlidePose_Mat3x4_t bindWorldInv[SLIDE_POSE_SOURCE_BONE_COUNT] = {};
	SlidePose_BoneList_t fullBones = {};
	std::unordered_map<std::string, int> nameToIndex;
	std::atomic<bool> loaded{ false };
	bool warnedMissing = false;
	uint64 lastAttemptMs = 0;
};

static std::mutex s_SlidePoseAssetMutex;
static SlidePose_SourceAsset_t s_SlidePoseSource;

static bool SlidePose_EnsureSourceLoaded()
{
	if (s_SlidePoseSource.loaded.load(std::memory_order_acquire))
		return true;

	std::lock_guard<std::mutex> lock(s_SlidePoseAssetMutex);
	if (s_SlidePoseSource.loaded.load(std::memory_order_relaxed))
		return true;

	const uint64 nNowMs = GetTickCount64();
	if (s_SlidePoseSource.lastAttemptMs != 0 && (nNowMs - s_SlidePoseSource.lastAttemptMs) < SLIDE_POSE_RETRY_COOLDOWN_MS)
		return false;

	s_SlidePoseSource.lastAttemptMs = nNowMs;

	if (!g_pFullFileSystem)
		return false;

	IFileHandle* const pFile = g_pFullFileSystem->OpenEx(SLIDE_POSE_SOURCE_PATH, "rb", 0, "GAME", nullptr);
	if (!pFile)
	{
		if (!s_SlidePoseSource.warnedMissing)
		{
			s_SlidePoseSource.warnedMissing = true;
			Warning(eDLL_T::COMMON, "Movement slide pose: missing '%s' in GAME; third-person slide retargeting disabled until staged\n", SLIDE_POSE_SOURCE_PATH);
		}
		return false;
	}

	const int64 nSize = pFile->Size();
	std::vector<byte> rawBytes;
	bool bReadOk = nSize > 0 && nSize <= SLIDE_POSE_MAX_FILE_BYTES;
	if (bReadOk)
	{
		rawBytes.resize(static_cast<size_t>(nSize));
		bReadOk = pFile->Read(rawBytes.data(), nSize, nSize) == nSize;
	}
	g_pFullFileSystem->Close(pFile);

	if (!bReadOk)
	{
		if (!s_SlidePoseSource.warnedMissing)
		{
			s_SlidePoseSource.warnedMissing = true;
			Warning(eDLL_T::COMMON, "Movement slide pose: failed to read '%s'\n", SLIDE_POSE_SOURCE_PATH);
		}
		return false;
	}

	if (!SlidePose_VerifySha256(rawBytes.data(), rawBytes.size(), SLIDE_POSE_SOURCE_SHA256))
	{
		if (!s_SlidePoseSource.warnedMissing)
		{
			s_SlidePoseSource.warnedMissing = true;
			Warning(eDLL_T::COMMON, "Movement slide pose: SHA-256 mismatch for '%s'\n", SLIDE_POSE_SOURCE_PATH);
		}
		return false;
	}

	const byte* const pHdr = rawBytes.data();
	const int32 nHdrLength = SlidePose_ReadI32(pHdr, SLIDE_HDR_LENGTH_OFFSET);
	const int32 nNumBones = SlidePose_ReadI32(pHdr, SLIDE_HDR_NUMBONES_OFFSET);
	const int32 nNumAnims = SlidePose_ReadI32(pHdr, SLIDE_HDR_NUMLOCALANIM_OFFSET);
	const int32 nNumSeqs = SlidePose_ReadI32(pHdr, SLIDE_HDR_NUMLOCALSEQ_OFFSET);
	const int32 nNumPoses = SlidePose_ReadI32(pHdr, SLIDE_HDR_NUMLOCALPOSE_OFFSET);
	const int32 nNumIncludes = SlidePose_ReadI32(pHdr, SLIDE_HDR_NUMINCLUDEMODELS_OFFSET);

	std::vector<SlidePose_ParsedBone_t> parsedBones;
	if (static_cast<size_t>(nHdrLength) != rawBytes.size()
		|| nNumBones != SLIDE_POSE_SOURCE_BONE_COUNT
		|| nNumAnims != SLIDE_POSE_SOURCE_ANIM_COUNT
		|| nNumSeqs != SLIDE_POSE_SOURCE_SEQ_COUNT
		|| nNumPoses < 2
		|| nNumIncludes != 0
		|| !SlidePose_ParseStudioBones(pHdr, rawBytes.size(), parsedBones))
	{
		if (!s_SlidePoseSource.warnedMissing)
		{
			s_SlidePoseSource.warnedMissing = true;
			Warning(eDLL_T::COMMON, "Movement slide pose: invalid studio52 header/skeleton in '%s'\n", SLIDE_POSE_SOURCE_PATH);
		}
		return false;
	}

	for (int i = 0; i < SLIDE_POSE_SOURCE_BONE_COUNT; ++i)
		s_SlidePoseSource.parents[i] = parsedBones[static_cast<size_t>(i)].parent;

	if (!SlidePose_BuildTopologicalOrder(SLIDE_POSE_SOURCE_BONE_COUNT, s_SlidePoseSource.parents, s_SlidePoseSource.topoOrder))
		return false;

	SlidePose_Mat3x4_t bindWorld[SLIDE_POSE_SOURCE_BONE_COUNT];
	const Vector vecUnitScale(1.0f, 1.0f, 1.0f);
	for (int k = 0; k < SLIDE_POSE_SOURCE_BONE_COUNT; ++k)
	{
		const int i = s_SlidePoseSource.topoOrder[k];
		const SlidePose_ParsedBone_t& bone = parsedBones[static_cast<size_t>(i)];
		const SlidePose_Mat3x4_t localMat = SlidePose_MatFromTRS(bone.pos, bone.quat, vecUnitScale);
		bindWorld[i] = bone.parent >= 0 ? SlidePose_MatMultiply(bindWorld[bone.parent], localMat) : localMat;

		if (!SlidePose_MatInvert(bindWorld[i], s_SlidePoseSource.bindWorldInv[i]))
			return false;
	}

	s_SlidePoseSource.nameToIndex.clear();
	s_SlidePoseSource.nameToIndex.reserve(SLIDE_POSE_SOURCE_BONE_COUNT);
	for (int i = 0; i < SLIDE_POSE_SOURCE_BONE_COUNT; ++i)
		s_SlidePoseSource.nameToIndex.emplace(parsedBones[static_cast<size_t>(i)].name, i);

	SlidePose_BuildFullBoneList(s_SlidePoseSource.fullBones, SLIDE_POSE_SOURCE_BONE_COUNT);
	s_SlidePoseSource.bytes = std::move(rawBytes);
	s_SlidePoseSource.loaded.store(true, std::memory_order_release);
	Msg(eDLL_T::COMMON, "Movement slide pose: loaded '%s' (%zu bytes, %d bones)\n",
		SLIDE_POSE_SOURCE_PATH, s_SlidePoseSource.bytes.size(), SLIDE_POSE_SOURCE_BONE_COUNT);
	return true;
}

//-----------------------------------------------------------------------------
// Per-target-model retargeting rig cache
//-----------------------------------------------------------------------------
struct SlidePose_TargetRig_t
{
	const void* rawHeader = nullptr;
	const void* vmodel = nullptr;
	int32 checksum = 0;
	int32 length = 0;
	int numBones = 0;
	int matchedCount = 0;
	bool validPilot = false;
	int aimYawParam = -1;
	int aimPitchParam = -1;
	int parents[SLIDE_POSE_MAX_BONES] = {};
	int targetToSource[SLIDE_POSE_MAX_BONES] = {};
	uint8 topoOrder[SLIDE_POSE_MAX_BONES] = {};
	SlidePose_Mat3x4_t correction[SLIDE_POSE_MAX_BONES] = {};
	SlidePose_BoneList_t fullTarget = {};
};

//-----------------------------------------------------------------------------
// Per-player playback record
//-----------------------------------------------------------------------------
struct SlidePose_Record_t
{
	uintp player = 0;
	uint32 handle = MOVEMENT_INVALID_HANDLE;
	uint32 session = 0;
	bool active = false;
	bool playingEnd = false;
	int curSeq = -1;
	int prevSeq = -1;
	float curSeqStartTime = 0.0f;
	float prevSeqStartTime = 0.0f;
	float seqBlendStartTime = 0.0f;
	float lastSlideTime = 0.0f;
	float lastEvalTime = 0.0f;
	float endStartTime = 0.0f;
	float slidingYaw = 0.0f;
	float blendFrom = 0.0f;
	float blendTarget = 0.0f;
	float blendStartTime = 0.0f;
	float blendDuration = 0.0f;
};

//-----------------------------------------------------------------------------
// Thread-local evaluation scratch (avoids 40 KB stack frames on worker threads)
// Heap-allocated via std::make_unique (16-byte aligned on x64); srcQ/outQ sit
// at 16-byte-aligned offsets without triggering MSVC C4324 padding warnings.
//-----------------------------------------------------------------------------
struct SlidePose_EvalScratch_t
{
	Quaternion srcQ[SLIDE_POSE_SOURCE_BONE_COUNT];
	Quaternion outQ[SLIDE_POSE_MAX_BONES];
	Vector srcPos[SLIDE_POSE_SOURCE_BONE_COUNT];
	Vector srcScale[SLIDE_POSE_SOURCE_BONE_COUNT];
	SlidePose_Mat3x4_t srcWorld[SLIDE_POSE_SOURCE_BONE_COUNT];
	SlidePose_Mat3x4_t retargetWorld[SLIDE_POSE_MAX_BONES];
	Vector outPos[SLIDE_POSE_MAX_BONES];
	Vector outScale[SLIDE_POSE_MAX_BONES];
};
static_assert(offsetof(SlidePose_EvalScratch_t, srcQ) % 16 == 0);
static_assert(offsetof(SlidePose_EvalScratch_t, outQ) % 16 == 0);

static thread_local std::unique_ptr<SlidePose_EvalScratch_t> s_pSlidePoseScratch;

struct SlidePose_OuterFrame_t
{
	uintp entity = 0;
	CStudioHdr* studio = nullptr;
	std::shared_ptr<const SlidePose_TargetRig_t> rig;
	float currentTime = 0.0f;
	bool active = false;
};

static thread_local SlidePose_OuterFrame_t s_SlidePoseClientFrame;
static thread_local SlidePose_OuterFrame_t s_SlidePoseServerFrame;

//-----------------------------------------------------------------------------
// Per-side (client / server) native function table, CStudioHdr, rigs & records
//-----------------------------------------------------------------------------
typedef void(*SlidePose_InitPoseFn)(const void* pStudioHdr, Vector* pos, Quaternion* q, Vector* scale, const SlidePose_BoneList_t* pBones);
typedef void(*SlidePose_AccumulatePoseFn)(SlidePose_NativeSetup_t* pSetup, Vector* pos, Quaternion* q, Vector* scale,
	int nSeq, float flCycle, float flWeight, float flTime, void* pIK);
typedef void(*SlidePose_BoneSetupDtorFn)(SlidePose_NativeSetup_t* pSetup);
typedef void(*SlidePose_StudioHdrCtor0Fn)(void* pStudioHdr);
typedef void(*SlidePose_StudioHdrInitFn)(void* pStudioHdr, const void* pRawHdr, void* pMdlCache);
typedef void(*SlidePose_StudioHdrDtorFn)(void* pStudioHdr);
typedef int(*SlidePose_GetNumPoseParamsFn)(const void* pStudioHdr);
typedef const SlidePose_PoseParamDesc_t* (*SlidePose_GetPoseParamFn)(const void* pStudioHdr, int nIndex);
typedef float(*SlidePose_SetPoseParamFn)(const void* pStudioHdr, int nIndex, float flValue, float* pCtlOut);
typedef bool(*SlidePose_IsGroundedFn)(uintp pAnimState);
typedef bool(*SlidePose_HasVehicleFn)(uintp pPlayer);

struct SlidePose_SideState_t
{
	MovementDomain_t domain = MovementDomain_t::CLIENT;
	std::atomic<bool> attached{ false };
	std::atomic<bool> hasActive{ false };
	uintp moduleBase = 0;

	SlidePose_InitPoseFn fnInitPose = nullptr;
	SlidePose_AccumulatePoseFn fnAccumulatePose = nullptr;
	SlidePose_BoneSetupDtorFn fnBoneSetupDtor = nullptr;
	SlidePose_StudioHdrCtor0Fn fnStudioHdrCtor0 = nullptr;
	SlidePose_StudioHdrInitFn fnStudioHdrInit = nullptr;
	SlidePose_StudioHdrDtorFn fnStudioHdrDtor = nullptr;
	SlidePose_GetNumPoseParamsFn fnGetNumPoseParams = nullptr;
	SlidePose_GetPoseParamFn fnGetPoseParam = nullptr;
	SlidePose_SetPoseParamFn fnSetPoseParam = nullptr;
	SlidePose_IsGroundedFn fnServerIsGrounded = nullptr;
	SlidePose_HasVehicleFn fnServerHasVehicle = nullptr;
	CGlobalVarsBase** ppClientGlobals = nullptr;

	// Native CStudioHdr constructed once per side over s_SlidePoseSource.bytes.
	std::mutex studioMutex;
	uint64 sourceStudioStorage[SLIDE_STUDIOHDR_SIZE / sizeof(uint64)] = {};
	std::atomic<bool> sourceStudioInit{ false };
	int sourceNumPoseParams = 0;
	int sourceAimYawParam = -1;
	int sourceAimPitchParam = -1;

	// Target skeleton retargeting cache (immutable shared_ptr entries).
	SRWLOCK rigLock = SRWLOCK_INIT;
	std::array<std::shared_ptr<const SlidePose_TargetRig_t>, SLIDE_POSE_MAX_RIG_CACHE> rigs;
	size_t nextRigEvict = 0;

	// Per-player active slide records.
	SRWLOCK recordLock = SRWLOCK_INIT;
	std::array<SlidePose_Record_t, SLIDE_POSE_MAX_RECORDS> records;
};

static SlidePose_SideState_t s_SlidePoseClient;
static SlidePose_SideState_t s_SlidePoseServer;

static inline SlidePose_SideState_t& SlidePose_Side(const MovementDomain_t domain)
{
	return domain == MovementDomain_t::CLIENT ? s_SlidePoseClient : s_SlidePoseServer;
}

static inline float SlidePose_CurrentTime(const SlidePose_SideState_t& side)
{
	if (side.domain == MovementDomain_t::CLIENT)
	{
		const CGlobalVarsBase* const pGlobals = side.ppClientGlobals ? *side.ppClientGlobals : nullptr;
		return pGlobals ? pGlobals->curtime : 0.0f;
	}

	return g_ServerGlobalVariables ? g_ServerGlobalVariables->curtime : 0.0f;
}

static inline uint32 SlidePose_EntityHandle(const SlidePose_SideState_t& side, const uintp entity)
{
	return entity ? Movement_NativeHandle(Movement_Native(side.domain), entity) : MOVEMENT_INVALID_HANDLE;
}

static bool SlidePose_ClientHasVehicle(const uintp player)
{
	if (!player || !s_SlidePoseClient.moduleBase)
		return false;

	const uint32 nHandle = MoveField<uint32>(player, SLIDE_CLIENT_VEHICLE_HANDLE_OFFSET);
	const uint32 nIndex = nHandle & 0xFFFFu;
	if (nHandle == MOVEMENT_INVALID_HANDLE || nIndex >= SLIDE_CLIENT_ENTITY_LIMIT)
		return false;

	const uintp entry = s_SlidePoseClient.moduleBase + SLIDE_CLIENT_ENTITY_LIST_RVA + nIndex * SLIDE_CLIENT_ENTITY_ENTRY_SIZE;
	if (MoveField<uint32>(entry, SLIDE_CLIENT_ENTITY_SERIAL_OFFSET) != (nHandle >> 16))
		return false;

	return MoveField<uintp>(entry, SLIDE_CLIENT_ENTITY_PTR_OFFSET) != 0;
}

static bool SlidePose_ReadPlayerAnimInfo(const SlidePose_SideState_t& side, const uintp player,
	bool& bEligiblePilot, float& flYaw, bool& bGrounded, bool& bJumping)
{
	bEligiblePilot = false;
	flYaw = 0.0f;
	bGrounded = true;
	bJumping = false;

	if (!player)
		return false;

	if (side.domain == MovementDomain_t::CLIENT)
	{
		C_BaseEntity* const pEnt = reinterpret_cast<C_BaseEntity*>(player);
		if (!pEnt->IsPlayer() || pEnt->IsTitan() || !pEnt->IsAlive())
			return false;

		if (pEnt->GetMoveType() == MOVEMENT_MOVETYPE_TRAVERSE)
			return false;

		C_BasePlayer* const pPlayer = static_cast<C_BasePlayer*>(pEnt);
		if (pPlayer->IsWallRunning() || pPlayer->IsZiplining() || SlidePose_ClientHasVehicle(player))
			return false;

		CMultiPlayerAnimState* const pAnimState = MoveField<CMultiPlayerAnimState*>(player, SLIDE_CLIENT_ANIMSTATE_OFFSET);
		if (!pAnimState)
			return false;

		const uintp animPtr = reinterpret_cast<uintp>(pAnimState);
		flYaw = MoveField<float>(animPtr, SLIDE_CLIENT_ANIMSTATE_YAW_OFFSET);
		bJumping = MoveField<uint8>(animPtr, SLIDE_CLIENT_ANIMSTATE_JUMPING_OFFSET) != 0;
		bGrounded = pAnimState->IsGroundedForAnim();
		if (!std::isfinite(flYaw))
			flYaw = 0.0f;

		bEligiblePilot = true;
		return true;
	}

	CBaseEntity* const pEnt = reinterpret_cast<CBaseEntity*>(player);
	if (!pEnt->IsPlayer() || pEnt->IsTitan() || !pEnt->IsAlive())
		return false;

	if (static_cast<uint8>(pEnt->GetMoveType()) == MOVEMENT_MOVETYPE_TRAVERSE)
		return false;

	CBasePlayer* const pPlayer = static_cast<CBasePlayer*>(pEnt);
	if (pPlayer->IsWallRunning() || pPlayer->IsZiplining())
		return false;

	if (side.fnServerHasVehicle && side.fnServerHasVehicle(player))
		return false;

	const uintp animPtr = MoveField<uintp>(player, SLIDE_SERVER_ANIMSTATE_OFFSET);
	if (!animPtr)
		return false;

	flYaw = MoveField<float>(animPtr, SLIDE_SERVER_ANIMSTATE_YAW_OFFSET);
	bJumping = MoveField<uint8>(animPtr, SLIDE_SERVER_ANIMSTATE_JUMPING_OFFSET) != 0;
	bGrounded = side.fnServerIsGrounded ? side.fnServerIsGrounded(animPtr) : pPlayer->IsOnGround();
	if (!std::isfinite(flYaw))
		flYaw = 0.0f;

	bEligiblePilot = true;
	return true;
}

//-----------------------------------------------------------------------------
// Native source CStudioHdr lazy init & shutdown per side
//-----------------------------------------------------------------------------
static bool SlidePose_EnsureSideStudio(SlidePose_SideState_t& side)
{
	if (!side.attached.load(std::memory_order_acquire))
		return false;

	if (side.sourceStudioInit.load(std::memory_order_acquire))
		return true;

	if (!SlidePose_EnsureSourceLoaded())
		return false;

	std::lock_guard<std::mutex> lock(side.studioMutex);
	if (side.sourceStudioInit.load(std::memory_order_relaxed))
		return true;

	if (!side.fnStudioHdrCtor0 || !side.fnStudioHdrInit || !side.fnGetNumPoseParams || !side.fnGetPoseParam)
		return false;

	memset(side.sourceStudioStorage, 0, sizeof(side.sourceStudioStorage));
	side.fnStudioHdrCtor0(side.sourceStudioStorage);
	side.fnStudioHdrInit(side.sourceStudioStorage, s_SlidePoseSource.bytes.data(), nullptr);

	side.sourceNumPoseParams = std::clamp(side.fnGetNumPoseParams(side.sourceStudioStorage), 0, SLIDE_POSE_MAX_POSE_PARAMS);
	side.sourceAimYawParam = -1;
	side.sourceAimPitchParam = -1;

	for (int i = 0; i < side.sourceNumPoseParams; ++i)
	{
		const SlidePose_PoseParamDesc_t* const pDesc = side.fnGetPoseParam(side.sourceStudioStorage, i);
		if (!pDesc)
			continue;

		const char* const pszName = pDesc->pszName();
		if (strcmp(pszName, "aim_yaw") == 0)
			side.sourceAimYawParam = i;
		else if (strcmp(pszName, "aim_pitch") == 0)
			side.sourceAimPitchParam = i;
	}

	side.sourceStudioInit.store(true, std::memory_order_release);
	return true;
}

static void SlidePose_DestroySideStudio(SlidePose_SideState_t& side)
{
	std::lock_guard<std::mutex> lock(side.studioMutex);
	if (side.sourceStudioInit.load(std::memory_order_relaxed) && side.fnStudioHdrDtor)
		side.fnStudioHdrDtor(side.sourceStudioStorage);

	memset(side.sourceStudioStorage, 0, sizeof(side.sourceStudioStorage));
	side.sourceStudioInit.store(false, std::memory_order_release);
	side.sourceNumPoseParams = 0;
	side.sourceAimYawParam = -1;
	side.sourceAimPitchParam = -1;
}

static void SlidePose_ClearSideRigs(SlidePose_SideState_t& side)
{
	AcquireSRWLockExclusive(&side.rigLock);
	for (std::shared_ptr<const SlidePose_TargetRig_t>& pRig : side.rigs)
		pRig.reset();
	side.nextRigEvict = 0;
	ReleaseSRWLockExclusive(&side.rigLock);
}

//-----------------------------------------------------------------------------
// Dynamic target-skeleton rig resolution and caching
//-----------------------------------------------------------------------------
static std::shared_ptr<const SlidePose_TargetRig_t> SlidePose_BuildTargetRig(
	const SlidePose_SideState_t& side, const CStudioHdr* const pTargetStudio,
	const byte* const pRawHdr, const void* const pVModel, const int32 nChecksum, const int32 nLength)
{
	auto pRig = std::make_shared<SlidePose_TargetRig_t>();
	pRig->rawHeader = pRawHdr;
	pRig->vmodel = pVModel;
	pRig->checksum = nChecksum;
	pRig->length = nLength;
	pRig->validPilot = false;

	std::vector<SlidePose_ParsedBone_t> targetBones;
	if (!SlidePose_ParseStudioBones(pRawHdr, static_cast<size_t>(nLength), targetBones))
		return pRig;

	const int nTargetBones = static_cast<int>(targetBones.size());
	pRig->numBones = nTargetBones;
	SlidePose_BuildFullBoneList(pRig->fullTarget, nTargetBones);

	for (int i = 0; i < nTargetBones; ++i)
	{
		pRig->parents[i] = targetBones[static_cast<size_t>(i)].parent;
		pRig->targetToSource[i] = -1;
		pRig->correction[i] = SlidePose_MatIdentity();
	}

	if (!SlidePose_BuildTopologicalOrder(nTargetBones, pRig->parents, pRig->topoOrder))
		return pRig;

	bool bHasHip = false, bHasSpine = false;
	bool bHasLThigh = false, bHasRThigh = false;
	bool bHasLKnee = false, bHasRKnee = false;
	int nMatched = 0;

	for (int t = 0; t < nTargetBones; ++t)
	{
		const std::string& svName = targetBones[static_cast<size_t>(t)].name;
		const auto it = s_SlidePoseSource.nameToIndex.find(svName);
		if (it != s_SlidePoseSource.nameToIndex.end())
		{
			pRig->targetToSource[t] = it->second;
			++nMatched;

			if (svName == "def_c_hip")
				bHasHip = true;
			else if (svName == "def_c_spineA")
				bHasSpine = true;
			else if (svName == "def_l_thigh")
				bHasLThigh = true;
			else if (svName == "def_r_thigh")
				bHasRThigh = true;
			else if (svName == "def_l_knee")
				bHasLKnee = true;
			else if (svName == "def_r_knee")
				bHasRKnee = true;
		}
	}

	pRig->matchedCount = nMatched;
	if (!bHasHip || !bHasSpine || !bHasLThigh || !bHasRThigh || !bHasLKnee || !bHasRKnee)
		return pRig;

	SlidePose_Mat3x4_t targetBindWorld[SLIDE_POSE_MAX_BONES];
	const Vector vecUnitScale(1.0f, 1.0f, 1.0f);
	for (int k = 0; k < nTargetBones; ++k)
	{
		const int t = pRig->topoOrder[k];
		const SlidePose_ParsedBone_t& bone = targetBones[static_cast<size_t>(t)];
		const SlidePose_Mat3x4_t localMat = SlidePose_MatFromTRS(bone.pos, bone.quat, vecUnitScale);
		targetBindWorld[t] = bone.parent >= 0 ? SlidePose_MatMultiply(targetBindWorld[bone.parent], localMat) : localMat;

		const int s = pRig->targetToSource[t];
		if (s >= 0)
			pRig->correction[t] = SlidePose_MatMultiply(s_SlidePoseSource.bindWorldInv[s], targetBindWorld[t]);
	}

	if (side.fnGetNumPoseParams && side.fnGetPoseParam)
	{
		const int nPoseParams = std::clamp(side.fnGetNumPoseParams(pTargetStudio), 0, SLIDE_POSE_MAX_POSE_PARAMS);
		for (int i = 0; i < nPoseParams; ++i)
		{
			const SlidePose_PoseParamDesc_t* const pDesc = side.fnGetPoseParam(pTargetStudio, i);
			if (!pDesc)
				continue;

			const char* const pszName = pDesc->pszName();
			if (strcmp(pszName, "aim_yaw") == 0)
				pRig->aimYawParam = i;
			else if (strcmp(pszName, "aim_pitch") == 0)
				pRig->aimPitchParam = i;
		}
	}

	pRig->validPilot = true;
	return pRig;
}

static std::shared_ptr<const SlidePose_TargetRig_t> SlidePose_ResolveTargetRig(
	SlidePose_SideState_t& side, const CStudioHdr* const pTargetStudio)
{
	if (!pTargetStudio || !s_SlidePoseSource.loaded.load(std::memory_order_acquire))
		return nullptr;

	const uintp studioPtr = reinterpret_cast<uintp>(pTargetStudio);
	const byte* const pRawHdr = MoveField<const byte*>(studioPtr, SLIDE_STUDIOHDR_RAW_OFFSET);
	const void* const pVModel = MoveField<const void*>(studioPtr, SLIDE_STUDIOHDR_VMODEL_OFFSET);
	if (!pRawHdr)
		return nullptr;

	if (SlidePose_ReadU32(pRawHdr, SLIDE_HDR_ID_OFFSET) != SLIDE_POSE_STUDIO_ID
		|| SlidePose_ReadI32(pRawHdr, SLIDE_HDR_VERSION_OFFSET) != SLIDE_POSE_STUDIO_VERSION)
		return nullptr;

	const int32 nChecksum = SlidePose_ReadI32(pRawHdr, SLIDE_HDR_CHECKSUM_OFFSET);
	const int32 nLength = SlidePose_ReadI32(pRawHdr, SLIDE_HDR_LENGTH_OFFSET);
	if (nLength < 368)
		return nullptr;

	AcquireSRWLockShared(&side.rigLock);
	for (const std::shared_ptr<const SlidePose_TargetRig_t>& pCached : side.rigs)
	{
		if (pCached && pCached->rawHeader == pRawHdr && pCached->vmodel == pVModel
			&& pCached->checksum == nChecksum && pCached->length == nLength)
		{
			std::shared_ptr<const SlidePose_TargetRig_t> pHit = pCached;
			ReleaseSRWLockShared(&side.rigLock);
			return pHit->validPilot ? pHit : nullptr;
		}
	}
	ReleaseSRWLockShared(&side.rigLock);

	std::shared_ptr<const SlidePose_TargetRig_t> pBuilt = SlidePose_BuildTargetRig(
		side, pTargetStudio, pRawHdr, pVModel, nChecksum, nLength);

	AcquireSRWLockExclusive(&side.rigLock);
	for (const std::shared_ptr<const SlidePose_TargetRig_t>& pCached : side.rigs)
	{
		if (pCached && pCached->rawHeader == pRawHdr && pCached->vmodel == pVModel
			&& pCached->checksum == nChecksum && pCached->length == nLength)
		{
			std::shared_ptr<const SlidePose_TargetRig_t> pHit = pCached;
			ReleaseSRWLockExclusive(&side.rigLock);
			return pHit->validPilot ? pHit : nullptr;
		}
	}

	size_t nSlot = SLIDE_POSE_MAX_RIG_CACHE;
	for (size_t i = 0; i < SLIDE_POSE_MAX_RIG_CACHE; ++i)
	{
		if (!side.rigs[i])
		{
			nSlot = i;
			break;
		}
	}
	if (nSlot == SLIDE_POSE_MAX_RIG_CACHE)
	{
		nSlot = side.nextRigEvict;
		side.nextRigEvict = (side.nextRigEvict + 1) % SLIDE_POSE_MAX_RIG_CACHE;
	}
	side.rigs[nSlot] = pBuilt;
	ReleaseSRWLockExclusive(&side.rigLock);

	return pBuilt->validPilot ? pBuilt : nullptr;
}

//-----------------------------------------------------------------------------
// Record table helpers (caller holds side.recordLock exclusively)
//-----------------------------------------------------------------------------
static void SlidePose_RefreshActiveFlag(SlidePose_SideState_t& side)
{
	bool bAny = false;
	for (const SlidePose_Record_t& rec : side.records)
	{
		if (rec.player != 0)
		{
			bAny = true;
			break;
		}
	}
	side.hasActive.store(bAny, std::memory_order_release);
}

static float SlidePose_CurrentBlend(const SlidePose_Record_t& rec, const float flNow)
{
	if (rec.blendDuration <= 1e-4f)
		return rec.blendTarget;

	const float flT = std::clamp((flNow - rec.blendStartTime) / rec.blendDuration, 0.0f, 1.0f);
	return rec.blendFrom + (rec.blendTarget - rec.blendFrom) * flT;
}

static void SlidePose_StartBlend(SlidePose_Record_t& rec, const float flNow, const float flTarget, const float flDuration)
{
	const float flCurrent = SlidePose_CurrentBlend(rec, flNow);
	rec.blendFrom = flCurrent;
	rec.blendTarget = flTarget;
	rec.blendStartTime = flNow;
	rec.blendDuration = flDuration;
}

static void SlidePose_StartSequence(SlidePose_Record_t& rec, const int nNewSeq, const float flNow, const bool bCrossfade)
{
	if (bCrossfade && rec.curSeq >= 0 && rec.curSeq != nNewSeq)
	{
		rec.prevSeq = rec.curSeq;
		rec.prevSeqStartTime = rec.curSeqStartTime;
		rec.seqBlendStartTime = flNow;
	}
	else if (!bCrossfade)
	{
		rec.prevSeq = -1;
		rec.prevSeqStartTime = flNow;
		rec.seqBlendStartTime = flNow;
	}

	rec.curSeq = nNewSeq;
	rec.curSeqStartTime = flNow;
}

static void SlidePose_ClearPlayerLocked(SlidePose_SideState_t& side, const uintp player)
{
	bool bChanged = false;
	for (SlidePose_Record_t& rec : side.records)
	{
		if (rec.player == player)
		{
			rec = SlidePose_Record_t();
			bChanged = true;
		}
	}
	if (bChanged)
		SlidePose_RefreshActiveFlag(side);
}

static SlidePose_Record_t* SlidePose_FindRecordLocked(SlidePose_SideState_t& side, const uintp player, const uint32 nHandle)
{
	for (SlidePose_Record_t& rec : side.records)
	{
		if (rec.player == player && rec.handle == nHandle)
			return &rec;
	}
	return nullptr;
}

static bool SlidePose_HasRecord(SlidePose_SideState_t& side, const uintp player, const uint32 nHandle)
{
	AcquireSRWLockShared(&side.recordLock);
	const bool bFound = SlidePose_FindRecordLocked(side, player, nHandle) != nullptr;
	ReleaseSRWLockShared(&side.recordLock);
	return bFound;
}

//-----------------------------------------------------------------------------
// Playback state update & pose retargeting execution
//-----------------------------------------------------------------------------
struct SlidePose_EvalParams_t
{
	int curSeq = -1;
	float curCycle = 0.0f;
	int prevSeq = -1;
	float prevCycle = 0.0f;
	float crossfade = 1.0f;
	float blend = 0.0f;
	float evalTime = 0.0f;
};

static bool SlidePose_StepPlayback(SlidePose_SideState_t& side, const uintp player, const uint32 nHandle,
	const float flNow, const float flCurrentYaw, const bool bGrounded, const bool bJumping, SlidePose_EvalParams_t& out)
{
	AcquireSRWLockExclusive(&side.recordLock);
	SlidePose_Record_t* const pRec = SlidePose_FindRecordLocked(side, player, nHandle);
	if (!pRec)
	{
		ReleaseSRWLockExclusive(&side.recordLock);
		return false;
	}

	SlidePose_Record_t& rec = *pRec;

	// Time rewind guard (level restart or large clock discontinuity).
	if (rec.lastEvalTime > 0.0f && flNow + 2.0f < rec.lastEvalTime)
	{
		rec = SlidePose_Record_t();
		SlidePose_RefreshActiveFlag(side);
		ReleaseSRWLockExclusive(&side.recordLock);
		return false;
	}
	rec.lastEvalTime = flNow;

	if (rec.active)
	{
		rec.lastSlideTime = flNow;
		rec.playingEnd = false;
		if (bGrounded)
			rec.slidingYaw = flCurrentYaw;

		const int nDesiredSeq = bGrounded ? SLIDE_SEQ_GROUND : SLIDE_SEQ_AIR;
		if (rec.curSeq < 0)
			SlidePose_StartSequence(rec, nDesiredSeq, flNow, false);
		else if (rec.curSeq != nDesiredSeq)
			SlidePose_StartSequence(rec, nDesiredSeq, flNow, true);

		if (rec.blendTarget < 0.999f)
			SlidePose_StartBlend(rec, flNow, 1.0f, SLIDE_BLEND_IN_SEC);
	}
	else
	{
		if (!rec.playingEnd)
		{
			if (bGrounded && !bJumping && (flNow - rec.lastSlideTime) < SLIDE_END_WINDOW_SEC)
			{
				const int nEndSeq = SlidePose_SelectEndSequence(flCurrentYaw, rec.slidingYaw);
				SlidePose_StartSequence(rec, nEndSeq, flNow, true);
				rec.playingEnd = true;
				rec.endStartTime = flNow;
				if (rec.blendTarget < 0.999f)
					SlidePose_StartBlend(rec, flNow, 1.0f, 0.05f);
			}
			else if (rec.blendTarget > 0.001f)
			{
				SlidePose_StartBlend(rec, flNow, 0.0f, SLIDE_BLEND_OUT_SEC);
			}
		}

		if (rec.playingEnd)
		{
			if (!bGrounded || bJumping)
			{
				rec.playingEnd = false;
				SlidePose_StartBlend(rec, flNow, 0.0f, SLIDE_BLEND_OUT_SEC);
			}
			else
			{
				const float flEndElapsed = flNow - rec.endStartTime;
				if (flEndElapsed >= SLIDE_END_DURATION_SEC)
				{
					rec = SlidePose_Record_t();
					SlidePose_RefreshActiveFlag(side);
					ReleaseSRWLockExclusive(&side.recordLock);
					return false;
				}
			}
		}
	}

	float flBlend = SlidePose_CurrentBlend(rec, flNow);
	if (rec.playingEnd)
	{
		const float flRemaining = SLIDE_END_DURATION_SEC - (flNow - rec.endStartTime);
		if (flRemaining < SLIDE_END_FADE_OUT_SEC)
			flBlend *= std::clamp(flRemaining / SLIDE_END_FADE_OUT_SEC, 0.0f, 1.0f);
	}

	if (!rec.active && flBlend <= 0.001f)
	{
		rec = SlidePose_Record_t();
		SlidePose_RefreshActiveFlag(side);
		ReleaseSRWLockExclusive(&side.recordLock);
		return false;
	}

	if (rec.curSeq < 0)
	{
		ReleaseSRWLockExclusive(&side.recordLock);
		return false;
	}

	out.curSeq = rec.curSeq;
	out.curCycle = SlidePose_ComputeCycle(rec.curSeq, flNow, rec.curSeqStartTime);
	out.blend = std::clamp(flBlend, 0.0f, 1.0f);
	out.evalTime = flNow;

	if (rec.prevSeq >= 0)
	{
		const float flCross = std::clamp((flNow - rec.seqBlendStartTime) / SLIDE_SEQ_CROSSFADE_SEC, 0.0f, 1.0f);
		if (flCross < 0.999f)
		{
			out.prevSeq = rec.prevSeq;
			out.prevCycle = SlidePose_ComputeCycle(rec.prevSeq, flNow, rec.prevSeqStartTime);
			out.crossfade = flCross;
		}
		else
		{
			rec.prevSeq = -1;
			out.prevSeq = -1;
			out.crossfade = 1.0f;
		}
	}

	ReleaseSRWLockExclusive(&side.recordLock);
	return true;
}

static void SlidePose_TransferAimPoseParams(const SlidePose_SideState_t& side, const uintp player,
	const CStudioHdr* const pTargetStudio, const SlidePose_TargetRig_t& rig, float (&sourcePoses)[SLIDE_POSE_MAX_POSE_PARAMS])
{
	for (int i = 0; i < SLIDE_POSE_MAX_POSE_PARAMS; ++i)
		sourcePoses[i] = 0.0f;

	if (!side.fnSetPoseParam || !side.fnGetPoseParam)
		return;

	for (int i = 0; i < side.sourceNumPoseParams; ++i)
		side.fnSetPoseParam(side.sourceStudioStorage, i, 0.0f, &sourcePoses[i]);

	const ptrdiff_t nPoseOffset = side.domain == MovementDomain_t::CLIENT
		? SLIDE_CLIENT_POSE_PARAMS_OFFSET : SLIDE_SERVER_POSE_PARAMS_OFFSET;
	const float* const pTargetPoses = reinterpret_cast<const float*>(player + nPoseOffset);

	const auto transferOne = [&](const int nTargetIdx, const int nSourceIdx)
	{
		if (nTargetIdx < 0 || nTargetIdx >= SLIDE_POSE_MAX_POSE_PARAMS || nSourceIdx < 0 || nSourceIdx >= side.sourceNumPoseParams)
			return;

		const SlidePose_PoseParamDesc_t* const pDesc = side.fnGetPoseParam(pTargetStudio, nTargetIdx);
		if (!pDesc)
			return;

		const float flNorm = pTargetPoses[nTargetIdx];
		if (!std::isfinite(flNorm))
			return;

		const float flValue = pDesc->start + std::clamp(flNorm, 0.0f, 1.0f) * (pDesc->end - pDesc->start);
		if (std::isfinite(flValue))
			side.fnSetPoseParam(side.sourceStudioStorage, nSourceIdx, flValue, &sourcePoses[nSourceIdx]);
	};

	transferOne(rig.aimYawParam, side.sourceAimYawParam);
	transferOne(rig.aimPitchParam, side.sourceAimPitchParam);
}

static void SlidePose_ApplyRetargetedPose(SlidePose_SideState_t& side, const SlidePose_OuterFrame_t& frame,
	Vector* const pTargetPos, Quaternion* const pTargetQ, Vector* const pTargetScale)
{
	if (!frame.active || !frame.entity || !frame.studio || !frame.rig || !pTargetPos || !pTargetQ || !pTargetScale)
		return;

	if (!side.attached.load(std::memory_order_acquire) || !side.hasActive.load(std::memory_order_acquire))
		return;

	if (!Movement_IsSlideBodyEnabled())
	{
		AcquireSRWLockExclusive(&side.recordLock);
		SlidePose_ClearPlayerLocked(side, frame.entity);
		ReleaseSRWLockExclusive(&side.recordLock);
		return;
	}

	const uint32 nHandle = SlidePose_EntityHandle(side, frame.entity);
	if (nHandle == MOVEMENT_INVALID_HANDLE)
		return;

	bool bEligible = false;
	float flCurrentYaw = 0.0f;
	bool bGrounded = true;
	bool bJumping = false;
	if (!SlidePose_ReadPlayerAnimInfo(side, frame.entity, bEligible, flCurrentYaw, bGrounded, bJumping) || !bEligible)
	{
		AcquireSRWLockExclusive(&side.recordLock);
		SlidePose_ClearPlayerLocked(side, frame.entity);
		ReleaseSRWLockExclusive(&side.recordLock);
		return;
	}

	const float flSideNow = SlidePose_CurrentTime(side);
	const float flNow = std::isfinite(flSideNow) && flSideNow > 0.0f
		? flSideNow
		: (std::isfinite(frame.currentTime) && frame.currentTime > 0.0f ? frame.currentTime : 0.0f);

	SlidePose_EvalParams_t eval;
	if (!SlidePose_StepPlayback(side, frame.entity, nHandle, flNow, flCurrentYaw, bGrounded, bJumping, eval))
		return;

	if (!SlidePose_EnsureSideStudio(side) || !side.fnInitPose || !side.fnAccumulatePose || !side.fnBoneSetupDtor)
		return;

	if (!s_pSlidePoseScratch)
		s_pSlidePoseScratch = std::make_unique<SlidePose_EvalScratch_t>();

	SlidePose_EvalScratch_t& scratch = *s_pSlidePoseScratch;
	float sourcePoses[SLIDE_POSE_MAX_POSE_PARAMS];
	SlidePose_TransferAimPoseParams(side, frame.entity, frame.studio, *frame.rig, sourcePoses);

	SlidePose_NativeSetup_t setup = {};
	setup.header = reinterpret_cast<uintp>(side.sourceStudioStorage);
	setup.bones = &s_SlidePoseSource.fullBones;
	setup.poses = sourcePoses;
	setup.observer = nullptr;
	setup.face = 0;
	setup.skip = 0; // Keep autolayers enabled so pilot_slide_1 aim delta evaluates natively.

	struct BoneSetupGuard_t
	{
		SlidePose_BoneSetupDtorFn fnDtor;
		SlidePose_NativeSetup_t* pSetup;
		~BoneSetupGuard_t()
		{
			if (fnDtor && pSetup)
				fnDtor(pSetup);
		}
	};
	const BoneSetupGuard_t setupGuard{ side.fnBoneSetupDtor, &setup };

	side.fnInitPose(side.sourceStudioStorage, scratch.srcPos, scratch.srcQ, scratch.srcScale, &s_SlidePoseSource.fullBones);

	if (eval.prevSeq >= 0 && eval.crossfade > 0.001f && eval.crossfade < 0.999f)
	{
		side.fnAccumulatePose(&setup, scratch.srcPos, scratch.srcQ, scratch.srcScale, eval.prevSeq, eval.prevCycle, 1.0f, eval.evalTime, nullptr);
		side.fnAccumulatePose(&setup, scratch.srcPos, scratch.srcQ, scratch.srcScale, eval.curSeq, eval.curCycle, eval.crossfade, eval.evalTime, nullptr);
	}
	else
	{
		side.fnAccumulatePose(&setup, scratch.srcPos, scratch.srcQ, scratch.srcScale, eval.curSeq, eval.curCycle, 1.0f, eval.evalTime, nullptr);
	}

	// Build animated world matrices for all 190 source bones.
	for (int k = 0; k < SLIDE_POSE_SOURCE_BONE_COUNT; ++k)
	{
		const int s = s_SlidePoseSource.topoOrder[k];
		if (!SlidePose_IsFiniteVec(scratch.srcPos[s]) || !SlidePose_IsFiniteQuat(scratch.srcQ[s]) || !SlidePose_IsFiniteVec(scratch.srcScale[s]))
			return;

		const SlidePose_Mat3x4_t localMat = SlidePose_MatFromTRS(scratch.srcPos[s], scratch.srcQ[s], scratch.srcScale[s]);
		const int nParent = s_SlidePoseSource.parents[s];
		scratch.srcWorld[s] = nParent >= 0 ? SlidePose_MatMultiply(scratch.srcWorld[nParent], localMat) : localMat;
	}

	// Retarget matched target bones into target local TRS space and blend against native pose.
	const SlidePose_TargetRig_t& rig = *frame.rig;
	for (int k = 0; k < rig.numBones; ++k)
	{
		const int t = rig.topoOrder[k];
		const int nParent = rig.parents[t];
		const int s = rig.targetToSource[t];

		if (s >= 0)
		{
			scratch.retargetWorld[t] = SlidePose_MatMultiply(scratch.srcWorld[s], rig.correction[t]);

			SlidePose_Mat3x4_t localMat = scratch.retargetWorld[t];
			if (nParent >= 0)
			{
				SlidePose_Mat3x4_t parentInv;
				if (!SlidePose_MatInvert(scratch.retargetWorld[nParent], parentInv))
					return;
				localMat = SlidePose_MatMultiply(parentInv, scratch.retargetWorld[t]);
			}

			Vector newPos;
			Quaternion newQuat;
			Vector newScale;
			if (!SlidePose_MatDecompose(localMat, newPos, newQuat, newScale))
				return;

			if (eval.blend >= 0.999f)
			{
				scratch.outPos[t] = newPos;
				scratch.outQ[t] = newQuat;
				scratch.outScale[t] = newScale;
			}
			else
			{
				if (!SlidePose_IsFiniteVec(pTargetPos[t]) || !SlidePose_IsFiniteQuat(pTargetQ[t]) || !SlidePose_IsFiniteVec(pTargetScale[t]))
					return;

				scratch.outPos[t] = SlidePose_LerpVec(pTargetPos[t], newPos, eval.blend);
				scratch.outQ[t] = SlidePose_SlerpQuat(pTargetQ[t], newQuat, eval.blend);
				scratch.outScale[t] = SlidePose_LerpVec(pTargetScale[t], newScale, eval.blend);
			}
		}
		else
		{
			// Unmatched bones (e.g., facial locators, scapula, toes) preserve their native local TRS.
			if (!SlidePose_IsFiniteVec(pTargetPos[t]) || !SlidePose_IsFiniteQuat(pTargetQ[t]) || !SlidePose_IsFiniteVec(pTargetScale[t]))
				return;

			const SlidePose_Mat3x4_t nativeLocal = SlidePose_MatFromTRS(pTargetPos[t], pTargetQ[t], pTargetScale[t]);
			scratch.retargetWorld[t] = nParent >= 0
				? SlidePose_MatMultiply(scratch.retargetWorld[nParent], nativeLocal) : nativeLocal;
		}
	}

	// All bones validated cleanly; commit matched bones to native arrays.
	for (int t = 0; t < rig.numBones; ++t)
	{
		if (rig.targetToSource[t] >= 0)
		{
			pTargetPos[t] = scratch.outPos[t];
			pTargetQ[t] = scratch.outQ[t];
			pTargetScale[t] = scratch.outScale[t];
		}
	}
}

//-----------------------------------------------------------------------------
// Scope guard for thread-local outer frame
//-----------------------------------------------------------------------------
struct SlidePose_FrameScope_t
{
	SlidePose_OuterFrame_t& target;
	SlidePose_OuterFrame_t saved;

	SlidePose_FrameScope_t(SlidePose_OuterFrame_t& frame, const uintp entity, CStudioHdr* const pStudio,
		std::shared_ptr<const SlidePose_TargetRig_t> pRig, const float flTime)
		: target(frame), saved(frame)
	{
		target.entity = entity;
		target.studio = pStudio;
		target.rig = std::move(pRig);
		target.currentTime = flTime;
		target.active = true;
	}

	~SlidePose_FrameScope_t()
	{
		target = std::move(saved);
	}
};

//-----------------------------------------------------------------------------
// Client hooks: C_BaseAnimating::StandardBlendingRules & AccumulateLayers
//-----------------------------------------------------------------------------
DECLARE_HOOK(MovementSlidePoseClientOuter,
	"client.dll + 0x0DFA10 : 48 85 D2 0F 84 20 05 00 00 55 41 54 41 55 41 56 41 57 48 8D AC 24 60 EA",
	[](auto& hook, C_BaseAnimating* pEnt, CStudioHdr* pStudio, Vector* pos, Quaternion* q,
		Vector* scale, float flCurrentTime, const SlidePose_BoneList_t* pBones) -> void
{
	if (s_SlidePoseClient.hasActive.load(std::memory_order_acquire) && pEnt && pStudio && Movement_IsSlideBodyEnabled())
	{
		const uintp entity = reinterpret_cast<uintp>(pEnt);
		const uint32 nHandle = SlidePose_EntityHandle(s_SlidePoseClient, entity);
		if (nHandle != MOVEMENT_INVALID_HANDLE && SlidePose_HasRecord(s_SlidePoseClient, entity, nHandle))
		{
			if (std::shared_ptr<const SlidePose_TargetRig_t> pRig = SlidePose_ResolveTargetRig(s_SlidePoseClient, pStudio))
			{
				const SlidePose_BoneList_t* const pFullBones = &pRig->fullTarget;
				const SlidePose_FrameScope_t scope(s_SlidePoseClientFrame, entity, pStudio, std::move(pRig), flCurrentTime);
				hook.Original(pEnt, pStudio, pos, q, scale, flCurrentTime, pFullBones);
				return;
			}
		}
	}

	hook.Original(pEnt, pStudio, pos, q, scale, flCurrentTime, pBones);
}, [] { return !IsDedicated(); });

DECLARE_HOOK(MovementSlidePoseClientBoundary,
	"client.dll + 0x0F1040 : 4C 89 4C 24 20 4C 89 44 24 18 53 57 41 55 41 56 48 81 EC 18 01 00 00 48",
	[](auto& hook, C_BaseAnimatingOverlay* pEnt, void* pBoneSetupWrapper, Vector* pos, Quaternion* q,
		Vector* scale, float flCurrentTime) -> void
{
	if (s_SlidePoseClientFrame.active
		&& reinterpret_cast<uintp>(pEnt) == s_SlidePoseClientFrame.entity
		&& reinterpret_cast<uintp>(hook.ReturnAddress()) == (s_SlidePoseClient.moduleBase + SLIDE_CLIENT_BOUNDARY_RETURN_RVA))
	{
		s_SlidePoseClientFrame.currentTime = flCurrentTime;
		SlidePose_ApplyRetargetedPose(s_SlidePoseClient, s_SlidePoseClientFrame, pos, q, scale);
	}

	// Native upper-body weapon & gesture overlay layers compose cleanly on top.
	hook.Original(pEnt, pBoneSetupWrapper, pos, q, scale, flCurrentTime);
}, [] { return !IsDedicated(); });

//-----------------------------------------------------------------------------
// Server hooks: CBaseAnimatingOverlay::GetSkeleton & BlendSequenceTransitions
//-----------------------------------------------------------------------------
DECLARE_HOOK(MovementSlidePoseServerOuter,
	"server_local.dll + 0x09A8A0 : 48 85 D2 0F 84 08 04 00 00 57 41 54 41 55 41 56 41 57 B8 10 16 00 00 E8",
	[](auto& hook, CBaseAnimating* pEnt, CStudioHdr* pStudio, Vector* pos, Quaternion* q,
		Vector* scale, const SlidePose_BoneList_t* pBones) -> void
{
	if (s_SlidePoseServer.hasActive.load(std::memory_order_acquire) && pEnt && pStudio && Movement_IsSlideBodyEnabled())
	{
		const uintp entity = reinterpret_cast<uintp>(pEnt);
		const uint32 nHandle = SlidePose_EntityHandle(s_SlidePoseServer, entity);
		if (nHandle != MOVEMENT_INVALID_HANDLE && SlidePose_HasRecord(s_SlidePoseServer, entity, nHandle))
		{
			if (std::shared_ptr<const SlidePose_TargetRig_t> pRig = SlidePose_ResolveTargetRig(s_SlidePoseServer, pStudio))
			{
				const SlidePose_BoneList_t* const pFullBones = &pRig->fullTarget;
				const float flNow = SlidePose_CurrentTime(s_SlidePoseServer);
				const SlidePose_FrameScope_t scope(s_SlidePoseServerFrame, entity, pStudio, std::move(pRig), flNow);
				hook.Original(pEnt, pStudio, pos, q, scale, pFullBones);
				return;
			}
		}
	}

	hook.Original(pEnt, pStudio, pos, q, scale, pBones);
});

DECLARE_HOOK(MovementSlidePoseServerBoundary,
	"server_local.dll + 0x098950 : 4C 89 4C 24 20 4C 89 44 24 18 41 54 41 57 48 81 EC F8 00 00",
	[](auto& hook, CBaseAnimating* pEnt, void* pBoneSetupWrapper, Vector* pos, Quaternion* q, Vector* scale) -> void
{
	hook.Original(pEnt, pBoneSetupWrapper, pos, q, scale);

	// BlendSequenceTransitions returns right before CBaseAnimatingOverlay::GetSkeleton accumulates overlay layers.
	if (s_SlidePoseServerFrame.active
		&& reinterpret_cast<uintp>(pEnt) == s_SlidePoseServerFrame.entity
		&& reinterpret_cast<uintp>(hook.ReturnAddress()) == (s_SlidePoseServer.moduleBase + SLIDE_SERVER_BOUNDARY_RETURN_RVA))
	{
		SlidePose_ApplyRetargetedPose(s_SlidePoseServer, s_SlidePoseServerFrame, pos, q, scale);
	}
});

//-----------------------------------------------------------------------------
// Module load / unload callbacks
//-----------------------------------------------------------------------------
ON_DLL_LOAD_CLIENT_RELIESON("client.dll", VMovementSlidePoseClient,
	(HookBinding_MovementSlidePoseClientOuter, HookBinding_MovementSlidePoseClientBoundary,
	VMultiPlayerAnimStateBindings, VClientBasePlayerBindings), [](CModule& module)
{
	s_SlidePoseClient.domain = MovementDomain_t::CLIENT;
	s_SlidePoseClient.moduleBase = module.Offset(0).GetPtr();
	s_SlidePoseClient.ppClientGlobals = module.Offset(SLIDE_CLIENT_GLOBALS_RVA).RCast<CGlobalVarsBase**>();

	Module_CheckedRVA(module, 0x59BA20, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 4C 8B 51 08").GetPtr(s_SlidePoseClient.fnInitPose);
	Module_CheckedRVA(module, 0x59CE20, "4C 89 4C 24 20 4C 89 44 24 18 48 89 54 24 10 55 56 57 41 54 41 55 41 56").GetPtr(s_SlidePoseClient.fnAccumulatePose);
	Module_CheckedRVA(module, 0x59CD90, "48 89 74 24 10 57 48 83 EC 20 33 F6 48 8B F9 39 B1 10 05 00 00 7E 63 48").GetPtr(s_SlidePoseClient.fnBoneSetupDtor);
	Module_CheckedRVA(module, 0x28FE70, "48 89 4C 24 08 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 48").GetPtr(s_SlidePoseClient.fnStudioHdrCtor0);
	Module_CheckedRVA(module, 0x28FFC0, "48 89 5C 24 18 57 48 83 EC 20 33 FF 48 89 51 08 48 89 79 10 48 8B D9 89").GetPtr(s_SlidePoseClient.fnStudioHdrInit);
	Module_CheckedRVA(module, 0x09CF60, "40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 40 48 8B D9 48").GetPtr(s_SlidePoseClient.fnStudioHdrDtor);
	Module_CheckedRVA(module, 0x290310, "48 8B 41 10 48 85 C0 75 11 48 8B 41 08 48 85 C0 74 07 8B 80 2C 01 00 00").GetPtr(s_SlidePoseClient.fnGetNumPoseParams);
	Module_CheckedRVA(module, 0x290340, "40 53 48 83 EC 20 48 8B D9 48 63 C2 48 8B 49 10 48 85 C9 75 1D 4C 8B 4B").GetPtr(s_SlidePoseClient.fnGetPoseParam);
	Module_CheckedRVA(module, 0x594160, "40 53 48 83 EC 30 48 8B 41 10 49 8B D9 0F 29 74 24 20 0F 28 F2 48 85 C0").GetPtr(s_SlidePoseClient.fnSetPoseParam);

	MovementSlidePose_Reset(MovementDomain_t::CLIENT);
	s_SlidePoseClient.attached.store(true, std::memory_order_release);
});

ON_DLL_UNLOAD_CLIENT("client.dll", VMovementSlidePoseClientShutdown, [](CModule&)
{
	s_SlidePoseClient.attached.store(false, std::memory_order_release);
	MovementSlidePose_Reset(MovementDomain_t::CLIENT);
	SlidePose_ClearSideRigs(s_SlidePoseClient);
	SlidePose_DestroySideStudio(s_SlidePoseClient);
	s_SlidePoseClient.moduleBase = 0;
	s_SlidePoseClient.ppClientGlobals = nullptr;
});

ON_DLL_LOAD_RELIESON("server_local.dll", VMovementSlidePoseServer,
	(HookBinding_MovementSlidePoseServerOuter, HookBinding_MovementSlidePoseServerBoundary,
	VPlayerMovementQueries), [](CModule& module)
{
	s_SlidePoseServer.domain = MovementDomain_t::AUTHORITY;
	s_SlidePoseServer.moduleBase = module.Offset(0).GetPtr();

	Module_CheckedRVA(module, 0x63C510, "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 4C 8B 51 08").GetPtr(s_SlidePoseServer.fnInitPose);
	Module_CheckedRVA(module, 0x63DAD0, "4C 89 4C 24 20 4C 89 44 24 18 48 89 54 24 10 55 56 57 41 54 41 55 41 56").GetPtr(s_SlidePoseServer.fnAccumulatePose);
	Module_CheckedRVA(module, 0x63DA40, "48 89 74 24 10 57 48 83 EC 20 33 F6 48 8B F9 39 B1 10 05 00 00 7E 63 48").GetPtr(s_SlidePoseServer.fnBoneSetupDtor);
	Module_CheckedRVA(module, 0x20FC00, "48 89 4C 24 08 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 48").GetPtr(s_SlidePoseServer.fnStudioHdrCtor0);
	Module_CheckedRVA(module, 0x20FD60, "48 89 5C 24 18 57 48 83 EC 20 33 FF 48 89 51 08 48 89 79 10 48 8B D9 89").GetPtr(s_SlidePoseServer.fnStudioHdrInit);
	Module_CheckedRVA(module, 0x081780, "40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 40 48 8B D9 48").GetPtr(s_SlidePoseServer.fnStudioHdrDtor);
	Module_CheckedRVA(module, 0x2100F0, "48 8B 41 10 48 85 C0 75 11 48 8B 41 08 48 85 C0 74 07 8B 80 2C 01 00 00").GetPtr(s_SlidePoseServer.fnGetNumPoseParams);
	Module_CheckedRVA(module, 0x210120, "40 53 48 83 EC 20 48 8B D9 48 63 C2 48 8B 49 10 48 85 C9 75 1D 4C 8B 4B").GetPtr(s_SlidePoseServer.fnGetPoseParam);
	Module_CheckedRVA(module, 0x639F00, "40 53 48 83 EC 30 48 8B 41 10 49 8B D9 0F 29 74 24 20 0F 28 F2 48 85 C0").GetPtr(s_SlidePoseServer.fnSetPoseParam);
	Module_CheckedRVA(module, 0x526260, "48 89 5C 24 08 57 48 83 EC 20 48 8B 99 68 01 00 00 48 8B F9").GetPtr(s_SlidePoseServer.fnServerIsGrounded);
	Module_CheckedRVA(module, 0x41CDA0, "8B 91 90 15 00 00 83 FA FF 74 2C 0F B7 C2 3D 00").GetPtr(s_SlidePoseServer.fnServerHasVehicle);

	MovementSlidePose_Reset(MovementDomain_t::AUTHORITY);
	s_SlidePoseServer.attached.store(true, std::memory_order_release);
});

ON_DLL_UNLOAD("server_local.dll", VMovementSlidePoseServerShutdown, [](CModule&)
{
	s_SlidePoseServer.attached.store(false, std::memory_order_release);
	MovementSlidePose_Reset(MovementDomain_t::AUTHORITY);
	SlidePose_ClearSideRigs(s_SlidePoseServer);
	SlidePose_DestroySideStudio(s_SlidePoseServer);
	s_SlidePoseServer.moduleBase = 0;
});

//-----------------------------------------------------------------------------
// Public runtime entry points (movement_slide_pose.h)
//-----------------------------------------------------------------------------
bool MovementSlidePose_SetActivity(const MovementDomain_t domain, const uintp player, const int nSession, const bool bActive)
{
	if (!player || nSession < 0)
		return false;

	SlidePose_SideState_t& side = SlidePose_Side(domain);
	if (!side.attached.load(std::memory_order_acquire))
		return !bActive;

	if (nSession == 0 || !Movement_IsSlideBodyEnabled())
	{
		AcquireSRWLockExclusive(&side.recordLock);
		SlidePose_ClearPlayerLocked(side, player);
		ReleaseSRWLockExclusive(&side.recordLock);
		return !bActive;
	}

	const uint32 nHandle = SlidePose_EntityHandle(side, player);
	if (nHandle == MOVEMENT_INVALID_HANDLE)
	{
		AcquireSRWLockExclusive(&side.recordLock);
		SlidePose_ClearPlayerLocked(side, player);
		ReleaseSRWLockExclusive(&side.recordLock);
		return !bActive;
	}

	const uint32 nSessionId = static_cast<uint32>(nSession);
	const float flNow = SlidePose_CurrentTime(side);

	if (!bActive)
	{
		AcquireSRWLockExclusive(&side.recordLock);
		if (SlidePose_Record_t* const pRec = SlidePose_FindRecordLocked(side, player, nHandle))
		{
			if (pRec->session == nSessionId)
				pRec->active = false;
			else
				SlidePose_ClearPlayerLocked(side, player);
		}
		ReleaseSRWLockExclusive(&side.recordLock);
		return true;
	}

	if (!SlidePose_EnsureSideStudio(side))
		return false;

	bool bEligible = false;
	float flCurrentYaw = 0.0f;
	bool bGrounded = true;
	bool bJumping = false;
	if (!SlidePose_ReadPlayerAnimInfo(side, player, bEligible, flCurrentYaw, bGrounded, bJumping) || !bEligible)
	{
		AcquireSRWLockExclusive(&side.recordLock);
		SlidePose_ClearPlayerLocked(side, player);
		ReleaseSRWLockExclusive(&side.recordLock);
		return false;
	}

	AcquireSRWLockExclusive(&side.recordLock);

	SlidePose_Record_t* pTarget = nullptr;
	SlidePose_Record_t* pEmpty = nullptr;
	for (SlidePose_Record_t& rec : side.records)
	{
		if (rec.player == player)
		{
			if (rec.handle != nHandle || rec.session != nSessionId)
			{
				rec = SlidePose_Record_t();
				rec.player = player;
				rec.handle = nHandle;
				rec.session = nSessionId;
			}
			pTarget = &rec;
			break;
		}
		if (rec.player == 0 && !pEmpty)
			pEmpty = &rec;
	}

	if (!pTarget)
	{
		if (!pEmpty)
		{
			ReleaseSRWLockExclusive(&side.recordLock);
			return false;
		}
		pEmpty->player = player;
		pEmpty->handle = nHandle;
		pEmpty->session = nSessionId;
		pTarget = pEmpty;
	}

	const bool bWasActive = pTarget->active;
	const int nDesiredSeq = bGrounded ? SLIDE_SEQ_GROUND : SLIDE_SEQ_AIR;
	if (!bWasActive)
	{
		const float flCurBlend = SlidePose_CurrentBlend(*pTarget, flNow);
		const bool bFresh = flCurBlend <= 0.001f || pTarget->curSeq < 0;
		SlidePose_StartSequence(*pTarget, nDesiredSeq, flNow, !bFresh);
		SlidePose_StartBlend(*pTarget, flNow, 1.0f, SLIDE_BLEND_IN_SEC);
		pTarget->playingEnd = false;
		pTarget->slidingYaw = flCurrentYaw;
	}
	else if (bGrounded)
	{
		pTarget->slidingYaw = flCurrentYaw;
	}

	pTarget->active = true;
	pTarget->lastSlideTime = flNow;
	pTarget->lastEvalTime = flNow;
	SlidePose_RefreshActiveFlag(side);
	ReleaseSRWLockExclusive(&side.recordLock);
	return true;
}

void MovementSlidePose_Reset(const MovementDomain_t domain)
{
	SlidePose_SideState_t& side = SlidePose_Side(domain);
	AcquireSRWLockExclusive(&side.recordLock);
	for (SlidePose_Record_t& rec : side.records)
		rec = SlidePose_Record_t();
	side.hasActive.store(false, std::memory_order_release);
	ReleaseSRWLockExclusive(&side.recordLock);
}

void MovementSlidePose_ResetSession(const MovementDomain_t domain, const uint32 nSession)
{
	SlidePose_SideState_t& side = SlidePose_Side(domain);
	AcquireSRWLockExclusive(&side.recordLock);
	bool bChanged = false;
	for (SlidePose_Record_t& rec : side.records)
	{
		if (rec.player != 0 && rec.session == nSession)
		{
			rec = SlidePose_Record_t();
			bChanged = true;
		}
	}
	if (bChanged)
		SlidePose_RefreshActiveFlag(side);
	ReleaseSRWLockExclusive(&side.recordLock);
}
