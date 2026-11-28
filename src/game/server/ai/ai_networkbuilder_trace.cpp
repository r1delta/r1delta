//=============================================================================//
//
// Purpose: Hull sizes, traces and the per node safety values of the node
//          graph build.
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/ai/ai_networkbuilder.h"
#include "game/server/ai/ai_networkbuilder_trace.h"
#include "game/shared/util_shared.h"

// Hull_t members.
constexpr ptrdiff_t HULL_MINS_OFFSET = 0x10;
constexpr ptrdiff_t HULL_MAXS_OFFSET = 0x1C;


// Masks of the node placement trace and of the safety rays.
constexpr unsigned int AIN_HULL_TRACE_MASK = 0x2400B;
constexpr int64 AIN_SAFETY_TRACE_MASK = 0x04404001;

// Safety rays: 8 horizontal directions at hull height and half hull height,
// then one ray straight up.
constexpr int AIN_SAFETY_DIRECTIONS = 8;
constexpr float AIN_SAFETY_RAY_LENGTH = 1300.0f;
constexpr float AIN_SAFETY_RAY_WEIGHT = 0.77499998f;
constexpr float AIN_SAFETY_VERTICAL_LENGTH = 260.0f;
constexpr float AIN_SAFETY_VERTICAL_WEIGHT = 1.5f;
constexpr float AIN_SAFETY_INDOOR_SCALE = 1.2f;
constexpr float AIN_MIN_DIRECTION_LENGTH = 1.1920929e-7f;
constexpr unsigned char AIN_SAFETY_MAX = 10;

// Hulls the safety values are computed for.
constexpr int s_SafetyHulls[] = { 0, 4 };

//-----------------------------------------------------------------------------
// Purpose: returns the address of a hull definition, 0 for an invalid hull
//-----------------------------------------------------------------------------
static uintp AIN_GetHull(const int nHull)
{
	if (nHull < 0 || nHull >= MAX_HULLS || !g_pAIHulls)
		return 0;

	return g_pAIHulls[nHull];
}

const AIVector_t* AIN_GetHullMins(const int nHull)
{
	const uintp pHull = AIN_GetHull(nHull);
	return pHull ? reinterpret_cast<const AIVector_t*>(pHull + HULL_MINS_OFFSET) : nullptr;
}

const AIVector_t* AIN_GetHullMaxs(const int nHull)
{
	const uintp pHull = AIN_GetHull(nHull);
	return pHull ? reinterpret_cast<const AIVector_t*>(pHull + HULL_MAXS_OFFSET) : nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: sweeps a box with the node placement mask
//-----------------------------------------------------------------------------
bool AIN_TraceHull(const AIVector_t& vStart, const AIVector_t& vEnd, const AIVector_t& vMins, const AIVector_t& vMaxs, AINTrace_t& trace)
{
	IEngineTrace* const pEngineTrace = g_ppEngineTraceServer ? static_cast<IEngineTrace*>(*g_ppEngineTraceServer) : nullptr;

	if (!pEngineTrace)
		return false;

	Ray_t ray{};
	CTraceFilterSimple filter;

	ray.Init(&vStart, &vEnd, &vMins, &vMaxs);
	memset(trace.m_Data, 0, sizeof(trace.m_Data));
	pEngineTrace->TraceRay(ray, AIN_HULL_TRACE_MASK, &filter, 0, reinterpret_cast<CGameTrace*>(trace.m_Data));

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: traces a line with the safety mask; returns how much of the ray
//          was blocked (0 = open, 1 = blocked at the start)
//-----------------------------------------------------------------------------
static float AIN_TraceSafetyRay(const AIVector_t& vStart, const AIVector_t& vEnd)
{
	AINTrace_t trace;
	memset(trace.m_Data, 0, sizeof(trace.m_Data));

	v_UTIL_TraceLine(&vStart, &vEnd, AIN_SAFETY_TRACE_MASK, 0, 0, trace.m_Data);

	return fminf(fmaxf(1.0f - trace.Fraction(), 0.0f), 1.0f);
}

//-----------------------------------------------------------------------------
// Purpose: stores a node's safety value for a hull and its path cost
//-----------------------------------------------------------------------------
static void AIN_SetNodeSafety(CAI_Node* const pNode, const int nHull, const unsigned char nValue)
{
	const unsigned char nSafety = nValue >= AIN_SAFETY_MAX ? AIN_SAFETY_MAX : nValue;
	pNode->m_nSafety[nHull] = nSafety;

	// The server computes the cost in double precision from float operands.
	const float flOpen = static_cast<float>(1.0 - static_cast<float>(static_cast<float>(nSafety) * 0.1))
		+ static_cast<float>(1.0 - static_cast<float>(static_cast<float>(nSafety) * 0.1));
	const float flCubic = static_cast<float>(static_cast<float>(flOpen * flOpen) + 1.0) * flOpen;
	pNode->m_flSafetyCost[nHull] = static_cast<float>(flCubic * 0.2);
}

//-----------------------------------------------------------------------------
// Purpose: computes the safety value of every node for hulls 0 and 4 from
//          how open the space around it is
//-----------------------------------------------------------------------------
void AIN_ComputeNodeSafety(CAI_Network* const pNetwork)
{
	static const AIVector_t s_Directions[AIN_SAFETY_DIRECTIONS] =
	{
		{ 1.0f, 0.0f, 0.0f },
		{ 1.0f, 1.0f, 0.0f },
		{ 0.0f, 1.0f, 0.0f },
		{ -1.0f, 1.0f, 0.0f },
		{ -1.0f, 0.0f, 0.0f },
		{ -1.0f, -1.0f, 0.0f },
		{ 0.0f, -1.0f, 0.0f },
		{ 1.0f, -1.0f, 0.0f },
	};

	for (const int nHull : s_SafetyHulls)
	{
		const AIVector_t* const pMins = AIN_GetHullMins(nHull);
		const AIVector_t* const pMaxs = AIN_GetHullMaxs(nHull);

		if (!pMins || !pMaxs)
			continue;

		const AIVector_t vHalfExtent =
		{
			(pMaxs->x - pMins->x) * 0.5f,
			(pMaxs->y - pMins->y) * 0.5f,
			(pMaxs->z - pMins->z) * 0.5f
		};
		const float flHullHeight = pMaxs->z - pMins->z;

		for (int i = 0; i < pNetwork->m_iNumNodes; i++)
		{
			CAI_Node* const pNode = pNetwork->m_pAInode[i];
			float flSafety = 0.0f;

			for (int nRay = 0; nRay < AIN_SAFETY_DIRECTIONS * 2; nRay++)
			{
				const float flHeight = (nRay < AIN_SAFETY_DIRECTIONS) ? flHullHeight : (flHullHeight * 0.5f);
				const AIVector_t& vDir = s_Directions[nRay % AIN_SAFETY_DIRECTIONS];

				const AIVector_t vStart =
				{
					pNode->m_vOrigin.x + (vDir.x * vHalfExtent.x),
					pNode->m_vOrigin.y + (vDir.y * vHalfExtent.y),
					pNode->m_vOrigin.z + flHeight + (vDir.z * vHalfExtent.z)
				};

				const float flDirLength = sqrtf((vDir.x * vDir.x) + (vDir.y * vDir.y) + (vDir.z * vDir.z));
				const float flInvLength = 1.0f / fmaxf(flDirLength, AIN_MIN_DIRECTION_LENGTH);

				const AIVector_t vEnd =
				{
					vStart.x + ((vDir.x * flInvLength) * AIN_SAFETY_RAY_LENGTH),
					vStart.y + ((vDir.y * flInvLength) * AIN_SAFETY_RAY_LENGTH),
					vStart.z + ((vDir.z * flInvLength) * AIN_SAFETY_RAY_LENGTH)
				};

				const float flBlocked = AIN_TraceSafetyRay(vStart, vEnd);
				flSafety += ((flBlocked * flBlocked) * flBlocked) * AIN_SAFETY_RAY_WEIGHT;
			}

			const AIVector_t vUpStart = { pNode->m_vOrigin.x, pNode->m_vOrigin.y, pNode->m_vOrigin.z + flHullHeight };
			const AIVector_t vUpEnd = { vUpStart.x, vUpStart.y, vUpStart.z + AIN_SAFETY_VERTICAL_LENGTH };

			const float flBlockedUp = AIN_TraceSafetyRay(vUpStart, vUpEnd);
			flSafety += (flBlockedUp * flBlockedUp) * AIN_SAFETY_VERTICAL_WEIGHT;

			if (pNode->m_eNodeInfo & bits_NODE_INFO_INDOOR)
				flSafety *= AIN_SAFETY_INDOOR_SCALE;

			AIN_SetNodeSafety(pNode, nHull, static_cast<unsigned char>(floorf(flSafety + 0.5f)));
		}
	}
}
