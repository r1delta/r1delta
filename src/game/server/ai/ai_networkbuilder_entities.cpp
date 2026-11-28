//=============================================================================//
//
// Purpose: Node graph build passes driven by map entities: nodes for path
//          points, node pairs for 'traverse' entities, and the indoor flag
//          from 'trigger_indoor_area' volumes.
//
//=============================================================================//
#include "core/stdafx.h"
#include "game/server/ai/ai_networkbuilder.h"
#include "game/server/ai/ai_networkbuilder_trace.h"
#include "game/server/ai_networkmanager.h"
#include "game/server/baseentity.h"
#include "game/server/entitylist.h"
#include "game/server/triggers.h"




// CBaseEntity members.
constexpr ptrdiff_t BASEENTITY_CLASSNAME_OFFSET = 0x80;   // const char*
constexpr ptrdiff_t BASEENTITY_EFLAGS_OFFSET = 0x160;     // int
constexpr ptrdiff_t BASEENTITY_ABSORIGIN_OFFSET = 0x2E8;  // Vector
constexpr ptrdiff_t BASEENTITY_ABSANGLES_OFFSET = 0x2F4;  // QAngle
constexpr ptrdiff_t TRAVERSE_TYPE_OFFSET = 0x638;         // int, the 'traverse' entity's traverse type

// A path point within this distance of a node adds no node.
constexpr float AIN_PATH_POINT_NEAR_XY_SQR = 256.0f;
constexpr float AIN_PATH_POINT_NEAR_Z_SQR = 10000.0f;

// Traverse endpoint placement.
constexpr float AIN_TRAVERSE_TYPE0_SLACK = 8.0f;
constexpr float AIN_TRAVERSE_MIN_HALF_RANGE = 32.0f;
constexpr float AIN_TRAVERSE_HIGH_OFFSET = 100.0f;
constexpr float AIN_TRAVERSE_START_LIFT = 0.1f;
constexpr float AIN_TRAVERSE_CLEARANCE_FRACTION = 0.1f;
constexpr float AIN_HULL_DROP_DISTANCE = 384.0f;
constexpr float AIN_HULL_OFFSET_LIFT = 0.1f;

constexpr float DEG_TO_RAD = 0.01745329251994329576923690768489f;

//-----------------------------------------------------------------------------
// Purpose: per traverse type: local offsets of the two endpoints from the
//          entity, the move bits and link info of the link between them
//-----------------------------------------------------------------------------
struct AINTraverseType_t
{
	int m_nType;
	AIVector_t m_vFirstLocal;
	AIVector_t m_vSecondLocal;
	uint8 m_nMoveType;
	uint8 m_nLinkInfo;
	bool m_bFlipSecondYaw;
};

// The server had these per type offsets in the build code that was removed;
// recovered from the shipped graphs.
static const AINTraverseType_t s_TraverseTypes[] =
{
	{ 0,  { -100.92405f,   1.69949f, -32.97f }, {  100.92405f,  -1.69951f,  -32.97f }, AI_LINK_MOVE_TRAVERSE_LOW,  0x00, true  },
	{ 2,  {    4.41015f,  -0.98829f,   0.03f }, {  105.77455f,   2.99434f,  -71.97f }, AI_LINK_MOVE_TRAVERSE_LOW,  0x00, false },
	{ 4,  {   -0.46342f,  -0.54194f,   0.03f }, {  130.77208f,   3.08706f, -167.97f }, AI_LINK_MOVE_TRAVERSE_LOW,  0xFF, false },
	{ 8,  {   -0.84863f,  -0.39280f,   0.03f }, {   79.00417f,  -5.99709f, -191.97f }, AI_LINK_MOVE_TRAVERSE_HIGH, 0x00, false },
	{ 9,  {  -16.17186f, -15.96875f,   0.03f }, {  112.18557f,  -5.36205f, -421.97f }, AI_LINK_MOVE_TRAVERSE_HIGH, 0x00, false },
	{ 12, {   -0.50146f,   5.59375f,   0.03f }, {  560.00427f,   5.12329f, -127.97f }, AI_LINK_MOVE_TRAVERSE_HIGH, 0x00, false },
	{ 13, {   -0.51072f,   1.24412f,   0.03f }, { 1071.91045f,  14.92080f, -243.97f }, AI_LINK_MOVE_TRAVERSE_HIGH, 0x00, false },
};

//-----------------------------------------------------------------------------
// Purpose: entity iteration and access
//-----------------------------------------------------------------------------
static const char* AIN_GetClassname(void* const pEntity)
{
	return *reinterpret_cast<const char**>(reinterpret_cast<uintp>(pEntity) + BASEENTITY_CLASSNAME_OFFSET);
}

static bool AIN_IsClass(void* const pEntity, const char* const pszClassname)
{
	const char* const pszEntityClass = AIN_GetClassname(pEntity);
	return pszEntityClass && !strcmp(pszEntityClass, pszClassname);
}

// Makes the entity's absolute origin and angles current.
static void AIN_UpdateAbsTransform(void* const pEntity)
{
	const unsigned int nEFlags = *reinterpret_cast<const unsigned int*>(reinterpret_cast<uintp>(pEntity) + BASEENTITY_EFLAGS_OFFSET);

	if (nEFlags & EFL_DIRTY_ABSTRANSFORM)
		static_cast<CBaseEntity*>(pEntity)->CalcAbsolutePosition();
}

static const AIVector_t& AIN_GetAbsOrigin(void* const pEntity)
{
	return *reinterpret_cast<const AIVector_t*>(reinterpret_cast<uintp>(pEntity) + BASEENTITY_ABSORIGIN_OFFSET);
}

static const AIVector_t& AIN_GetAbsAngles(void* const pEntity)
{
	return *reinterpret_cast<const AIVector_t*>(reinterpret_cast<uintp>(pEntity) + BASEENTITY_ABSANGLES_OFFSET);
}

static void* AIN_NextEntity(void* const pCurrent)
{
	return CGlobalEntityList::NextEnt(nullptr, pCurrent);
}

//-----------------------------------------------------------------------------
// Purpose: gives a new node the next Hammer id of the edit tools
//-----------------------------------------------------------------------------
static void AIN_AssignHammerID(const CAI_Node* const pNode)
{
	int* pNextWCIndex = nullptr;
	int* const pNodeIndexTable = AI_GetNodeIndexTable(&pNextWCIndex);

	if (pNodeIndexTable && pNextWCIndex)
		pNodeIndexTable[pNode->m_iID] = (*pNextWCIndex)++;
}

//-----------------------------------------------------------------------------
// Purpose: initializes a node the build created
//-----------------------------------------------------------------------------
static void AIN_InitCreatedNode(CAI_Node* const pNode, const uint32 nInfo)
{
	pNode->m_eNodeType = NODE_GROUND;
	pNode->m_eNodeInfo = nInfo;
	pNode->m_pHint = nullptr;
}

//-----------------------------------------------------------------------------
// Purpose: true when a node is close to the point
//-----------------------------------------------------------------------------
static bool AIN_HasNodeNear(const CAI_Network* const pNetwork, const AIVector_t& vPoint)
{
	if (!pNetwork->m_pAInode)
		return true;

	for (int i = 0; i < pNetwork->m_iNumNodes; ++i)
	{
		const CAI_Node* const pNode = pNetwork->m_pAInode[i];

		if (!pNode)
			continue;

		const float dx = vPoint.x - pNode->m_vOrigin.x;
		const float dy = vPoint.y - pNode->m_vOrigin.y;
		const float dz = vPoint.z - pNode->m_vOrigin.z;

		if ((dx * dx) + (dy * dy) < AIN_PATH_POINT_NEAR_XY_SQR && (dz * dz) < AIN_PATH_POINT_NEAR_Z_SQR)
			return true;
	}

	return false;
}

//-----------------------------------------------------------------------------
// Purpose: adds a ground node at every path point that has none nearby
//-----------------------------------------------------------------------------
void AIN_AddPathPointNodes(CAI_Network* const pNetwork)
{
	for (void* pEntity = AIN_NextEntity(nullptr); pEntity; pEntity = AIN_NextEntity(pEntity))
	{
		if (!AIN_IsClass(pEntity, "path_search_point") && !AIN_IsClass(pEntity, "path_patrol_point"))
			continue;

		AIN_UpdateAbsTransform(pEntity);

		const AIVector_t& vOrigin = AIN_GetAbsOrigin(pEntity);

		if (AIN_HasNodeNear(pNetwork, vOrigin))
			continue;

		CAI_Node* const pNode = pNetwork->AddNode(&vOrigin, 0.0f);

		if (!pNode)
			continue;

		AIN_InitCreatedNode(pNode, 0);
		AIN_AssignHammerID(pNode);
		CAI_NetworkBuilder::InitGroundNodePosition(nullptr, pNetwork, pNode);
	}
}

//-----------------------------------------------------------------------------
// Purpose: position of a local offset of an entity, rotated by its yaw
//-----------------------------------------------------------------------------
static AIVector_t AIN_TransformLocal(const AIVector_t& vOrigin, const AIVector_t& vAngles, const AIVector_t& vLocal)
{
	const float flYaw = vAngles.y * DEG_TO_RAD;
	const float c = cosf(flYaw);
	const float s = sinf(flYaw);

	return AIVector_t
	{
		vOrigin.x + (c * vLocal.x) - (s * vLocal.y),
		vOrigin.y + (s * vLocal.x) + (c * vLocal.y),
		vOrigin.z + vLocal.z
	};
}

//-----------------------------------------------------------------------------
// Purpose: records a traverse entity; returns its index or -1
//-----------------------------------------------------------------------------
static int AIN_AppendTraverseNode(const AIVector_t& vOrigin, const float flYaw, const int nTraverseType)
{
	const int nIndex = g_pAITraverseNodes->m_Size;

	if (nIndex >= g_pAITraverseNodes->m_nAllocationCount)
		AITraverseNodes__Grow(nullptr, 1);

	CAI_TraverseNode* const pRecords = g_pAITraverseNodes->m_pMemory;

	if (!pRecords)
		return -1;

	pRecords[nIndex].m_vOrigin = vOrigin;
	pRecords[nIndex].m_flYaw = flYaw;
	pRecords[nIndex].m_TraverseType = nTraverseType;
	g_pAITraverseNodes->m_Size = nIndex + 1;

	return nIndex;
}

//-----------------------------------------------------------------------------
// Purpose: places one hull's vertical offset of a traverse endpoint node
//-----------------------------------------------------------------------------
static void AIN_PlaceEndpointHull(CAI_Node* const pNode, const int nHull, const bool bClearedEnough, const float flTraceTop)
{
	const AIVector_t* const pMins = AIN_GetHullMins(nHull);
	const AIVector_t* const pMaxs = AIN_GetHullMaxs(nHull);

	if (!pMins || !pMaxs)
		return;

	AIVector_t vHullMaxs = *pMaxs;
	vHullMaxs.z = fmaxf(pMaxs->x, pMaxs->y);

	const AIVector_t vStart = { pNode->m_vOrigin.x, pNode->m_vOrigin.y, (pNode->m_vOrigin.z + 1.0f) - pMins->z };
	const AIVector_t vEnd = { vStart.x, vStart.y, vStart.z - AIN_HULL_DROP_DISTANCE };

	AINTrace_t trace;

	if (!AIN_TraceHull(vStart, vEnd, *pMins, vHullMaxs, trace))
		return;

	const float flFraction = trace.Fraction();
	const AIVector_t vEndPos = trace.EndPos();

	if (flFraction != 1.0f && !(trace.SurfaceFlags() & SURF_SKY))
	{
		if (!trace.StartSolid())
		{
			pNode->m_flVOffset[nHull] = (vEndPos.z - pNode->m_vOrigin.z) + AIN_HULL_OFFSET_LIFT;
		}
		else
		{
			pNode->m_flVOffset[nHull] = AIN_HULL_OFFSET_LIFT - pMins->z;

			if (nHull == 0)
				pNode->m_eNodeInfo |= bits_NODE_INFO_STARTSOLID;
		}
	}
	else if (!bClearedEnough)
	{
		pNode->m_flVOffset[nHull] = 0.0f;

		if (nHull == 0)
			pNode->m_eNodeInfo |= bits_NODE_INFO_STARTSOLID;
	}
	else
	{
		pNode->m_flVOffset[nHull] = vEndPos.z - flTraceTop;

		if (nHull == 0)
			pNode->m_eNodeInfo |= bits_NODE_INFO_NO_GROUND;
	}
}

//-----------------------------------------------------------------------------
// Purpose: creates a traverse endpoint node on the ground below a position;
//          returns null when there is no usable ground (the node then stays
//          in the graph, flagged as rejected)
//-----------------------------------------------------------------------------
static CAI_Node* AIN_CreateTraverseEndpoint(CAI_Network* const pNetwork, const AIVector_t& vPosition, const float flVerticalOffset,
	const float flYaw, const int nTraverseIndex, const uint32 nInfo, const int nTraverseType)
{
	const float flSlack = (nTraverseType == 0) ? AIN_TRAVERSE_TYPE0_SLACK : 0.0f;
	float flHalfRange = fabsf(flVerticalOffset) - flSlack;

	if (flHalfRange <= AIN_TRAVERSE_MIN_HALF_RANGE)
		flHalfRange = AIN_TRAVERSE_MIN_HALF_RANGE;

	float flTraceTop = vPosition.z + AIN_TRAVERSE_START_LIFT;

	if (flVerticalOffset <= AIN_TRAVERSE_HIGH_OFFSET)
		flTraceTop += flHalfRange;
	else
		flTraceTop += flHalfRange * 0.5f;

	const AIVector_t vStart = { vPosition.x, vPosition.y, flTraceTop };
	const AIVector_t vEnd = { vPosition.x, vPosition.y, flTraceTop - (flHalfRange * 2.0f) };

	const AIVector_t* const pGroundMins = AIN_GetHullMins(0);
	const AIVector_t* const pGroundMaxs = AIN_GetHullMaxs(0);

	if (!pGroundMins || !pGroundMaxs)
		return nullptr;

	AINTrace_t trace;

	if (!AIN_TraceHull(vStart, vEnd, *pGroundMins, *pGroundMaxs, trace))
		return nullptr;

	const AIVector_t vGround = trace.EndPos();
	const float flFraction = trace.Fraction();
	const bool bClearedEnough = fabsf(flTraceTop - vGround.z) > (flHalfRange * AIN_TRAVERSE_CLEARANCE_FRACTION);
	const AIVector_t vNodePos = (flFraction < 1.0f) ? vGround : vStart;

	CAI_Node* const pNode = pNetwork->AddNode(&vNodePos, flYaw);

	if (!pNode)
		return nullptr;

	AIN_InitCreatedNode(pNode, nInfo);
	pNode->m_iTraverseIndex = nTraverseIndex;
	AIN_AssignHammerID(pNode);

	if (flFraction == 1.0f || (trace.SurfaceFlags() & SURF_SKY))
		pNode->m_eNodeInfo |= bits_NODE_INFO_NO_GROUND;

	for (int nHull = 0; nHull < MAX_HULLS; ++nHull)
		AIN_PlaceEndpointHull(pNode, nHull, bClearedEnough, flTraceTop);

	if (pNode->m_eNodeInfo & (bits_NODE_INFO_NO_GROUND | bits_NODE_INFO_STARTSOLID))
	{
		pNode->m_eNodeInfo |= bits_NODE_INFO_REJECTED;
		return nullptr;
	}

	return pNode;
}

//-----------------------------------------------------------------------------
// Purpose: adds the two endpoint nodes of every 'traverse' entity and the
//          link between them
//-----------------------------------------------------------------------------
void AIN_AddTraverseNodes(CAI_Network* const pNetwork)
{
	g_pAITraverseNodes->m_Size = 0;

	for (void* pEntity = AIN_NextEntity(nullptr); pEntity; pEntity = AIN_NextEntity(pEntity))
	{
		if (!AIN_IsClass(pEntity, "traverse"))
			continue;

		AIN_UpdateAbsTransform(pEntity);

		const AIVector_t& vOrigin = AIN_GetAbsOrigin(pEntity);
		const AIVector_t& vAngles = AIN_GetAbsAngles(pEntity);
		const int nTraverseType = *reinterpret_cast<const int*>(reinterpret_cast<uintp>(pEntity) + TRAVERSE_TYPE_OFFSET);

		const AINTraverseType_t* pType = nullptr;

		for (const AINTraverseType_t& type : s_TraverseTypes)
		{
			if (type.m_nType == nTraverseType)
			{
				pType = &type;
				break;
			}
		}

		if (!pType)
		{
			Warning(eDLL_T::SERVER, "buildain: unsupported traverseType %d at %.1f %.1f %.1f; skipping traverse node pair.\n",
				nTraverseType, vOrigin.x, vOrigin.y, vOrigin.z);
			continue;
		}

		const int nTraverseIndex = AIN_AppendTraverseNode(vOrigin, vAngles.y, nTraverseType);

		if (nTraverseIndex < 0)
			continue;

		const AIVector_t vFirst = AIN_TransformLocal(vOrigin, vAngles, pType->m_vFirstLocal);
		const AIVector_t vSecond = AIN_TransformLocal(vOrigin, vAngles, pType->m_vSecondLocal);
		const float flSecondYaw = pType->m_bFlipSecondYaw ? vAngles.y + 180.0f : vAngles.y;

		CAI_Node* const pFirst = AIN_CreateTraverseEndpoint(pNetwork, vFirst, vOrigin.z - vFirst.z, vAngles.y,
			nTraverseIndex, bits_NODE_INFO_TRAVERSE_START, nTraverseType);
		CAI_Node* const pSecond = AIN_CreateTraverseEndpoint(pNetwork, vSecond, vOrigin.z - vSecond.z, flSecondYaw,
			nTraverseIndex, bits_NODE_INFO_TRAVERSE_END, nTraverseType);

		if (!pFirst || !pSecond)
			continue;

		CAI_NodeLink* const pLink = pNetwork->CreateLink(pFirst->m_iID, pSecond->m_iID);

		if (!pLink)
			continue;

		pLink->m_iAcceptedMoveTypes[0] = pType->m_nMoveType;

		for (int nHull = 1; nHull < MAX_HULLS; ++nHull)
			pLink->m_iAcceptedMoveTypes[nHull] = 0;

		pLink->m_LinkInfo = pType->m_nLinkInfo;
	}
}

//-----------------------------------------------------------------------------
// Purpose: flags the nodes inside 'trigger_indoor_area' volumes as indoor
//-----------------------------------------------------------------------------
void AIN_MarkIndoorNodes(CAI_Network* const pNetwork)
{
	if (!pNetwork->m_pAInode)
		return;

	for (int i = 0; i < pNetwork->m_iNumNodes; ++i)
	{
		if (pNetwork->m_pAInode[i])
			pNetwork->m_pAInode[i]->m_eNodeInfo &= ~bits_NODE_INFO_INDOOR;
	}

	int nTriggers = 0;
	int nMarked = 0;

	for (void* pEntity = AIN_NextEntity(nullptr); pEntity; pEntity = AIN_NextEntity(pEntity))
	{
		if (!AIN_IsClass(pEntity, "trigger_indoor_area"))
			continue;

		AIN_UpdateAbsTransform(pEntity);
		++nTriggers;

		for (int i = 0; i < pNetwork->m_iNumNodes; ++i)
		{
			CAI_Node* const pNode = pNetwork->m_pAInode[i];

			if (!pNode || !CBaseTrigger::PointIsWithin(pEntity, &pNode->m_vOrigin))
				continue;

			if (!(pNode->m_eNodeInfo & bits_NODE_INFO_INDOOR))
			{
				pNode->m_eNodeInfo |= bits_NODE_INFO_INDOOR;
				++nMarked;
			}
		}
	}

	Msg(eDLL_T::SERVER, "buildain: marked %d nodes inside %d indoor trigger areas.\n", nMarked, nTriggers);
}
