//=============================================================================//
//
// Purpose: CStaticPropMgr's deterministic -skipclutterprops load policy.
//
// With the rule active, UnserializeModels is preceded by a pass over the
// sprp records still in the lump buffer: every dictionary model is loaded
// at once (so the engine sets every prop up inside UnserializeModels instead
// of from deferred load callbacks), each prop's world bounds come from its
// model's studiohdr hull, and the solid type of every clutter prop is set to
// 0 in the buffer. After the engine set the props up, their squared fade
// distance is made negative. Without the rule the engine runs unchanged.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier0/icommandline.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "const.h"
#include "engine/cmd.h"
#include "engine/client/clientstate.h"
#include "engine/server/sv_server.h"
#include "engine/modelloader.h"
#include "engine/staticpropmgr.h"
#include "datacache/imdlcache.h"
#include "engine/staticprop_clutter_rule.h"

constexpr const char* CLUTTER_PARM = "-skipclutterprops";
constexpr float CLUTTER_MAX_SIZE_LIMIT = 4096.0f;

static void (*s_pUnserializeModels)(CStaticPropMgr*, void*);
static IMDLCache** s_ppMDLCache;
constexpr float CLUTTER_GAP_LIMIT = 1024.0f;
// Fade distance squared of a skipped prop: below any distance, so the draw list builder drops it.
constexpr float CLUTTER_HIDDEN_FADE_SQ = -1.0f;
// Prop cluster models in previously converted map content.
constexpr const char* CLUTTER_CLUSTER_MODEL_PREFIX = "models/r5/_clusters/";

// sprp record (version 12, 84 bytes) after the prop count and two class boundaries.
constexpr size_t SPRP_HEADER_SIZE = 12;
constexpr size_t SPRP_RECORD_SIZE = 84;
constexpr size_t SPRP_ORIGIN = 0;
constexpr size_t SPRP_ANGLES = 12;
constexpr size_t SPRP_MODEL = 24;                  // u16 dictionary index
constexpr size_t SPRP_SOLID = 30;                  // u8 solid type
constexpr size_t SPRP_SCALE = 72;                  // float
// Solid types CStaticProp::Init keeps (others become 0 there).
constexpr uint8 SOLID_TYPE_8 = 8, SOLID_TYPE_9 = 9;

// CUtlBuffer of the engine, as UnserializeModels reads it.
constexpr size_t UTLBUF_MEMORY = 0;                // char*
constexpr size_t UTLBUF_MEMORY_SIZE = 8;           // int64 allocation size
constexpr size_t UTLBUF_GET = 24;                  // int64 read position
constexpr size_t UTLBUF_ERROR = 40;                // u8, bit 1: read past the end
constexpr size_t UTLBUF_FLAGS = 41;                // u8, bit 0: text mode
constexpr size_t UTLBUF_MAX_PUT = 48;              // int64 end of the data
constexpr size_t UTLBUF_OFFSET = 56;               // int64 position of the memory's first byte
constexpr uint8 UTLBUF_GET_OVERFLOW = 2;
constexpr uint8 UTLBUF_TEXT = 1;


static ConVar skipclutterprops_maxsize("skipclutterprops_maxsize", "400", FCVAR_NONE,
	"-skipclutterprops: a solid static prop whose longest world side is below this is small.",
	true, 1.0f, true, CLUTTER_MAX_SIZE_LIMIT);
static ConVar skipclutterprops_gap("skipclutterprops_gap", "8", FCVAR_NONE,
	"-skipclutterprops: a small prop is isolated when no other static prop's bounds come within this many units of its bounds.",
	true, 0.0f, true, CLUTTER_GAP_LIMIT);
static ConVar skipclutterprops_serverset("skipclutterprops_serverset", "", FCVAR_REPLICATED,
	"Set by the server at each level load: '<map> off <props>' or '<map> <maxsize> <gap> <props> <skipped> <hash>'. "
	"Clients of a remote server skip the same clutter props and disconnect when their set differs.");

struct ClutterSettings_t
{
	bool bEnabled;
	float flMaxSize;
	float flGap;
};

struct ClutterServerSet_t
{
	char szMap[MAX_PATH];
	ClutterSettings_t settings;
	int nTotal;
	int nSkipped;
	uint32 nHash;
};

struct ClutterResult_t
{
	int nTotal;
	int nSkipped;
	int nClusterProps;
	int nModelsLoaded;
	uint32 nHash;
	std::vector<uint8> vbSkip;
};


//-----------------------------------------------------------------------------
// Purpose: the sprp records in the lump buffer, from its read position;
//          nullptr when the buffer is not a whole binary lump in memory
//-----------------------------------------------------------------------------
static uint8* StaticPropClutter_Records(void* const pBuf, int& nCount)
{
	char* const pBytes = static_cast<char*>(pBuf);
	if ((*reinterpret_cast<uint8*>(pBytes + UTLBUF_ERROR) & UTLBUF_GET_OVERFLOW) || (*reinterpret_cast<uint8*>(pBytes + UTLBUF_FLAGS) & UTLBUF_TEXT))
		return nullptr;

	char* const pMemory = *reinterpret_cast<char**>(pBytes + UTLBUF_MEMORY);
	const int64 nGet = *reinterpret_cast<int64*>(pBytes + UTLBUF_GET);
	const int64 nOffset = *reinterpret_cast<int64*>(pBytes + UTLBUF_OFFSET);
	const int64 nEnd = (std::min)(*reinterpret_cast<int64*>(pBytes + UTLBUF_MAX_PUT), nOffset + *reinterpret_cast<int64*>(pBytes + UTLBUF_MEMORY_SIZE));
	if (!pMemory || nGet < nOffset || nEnd - nGet < static_cast<int64>(SPRP_HEADER_SIZE))
		return nullptr;

	uint8* const pHeader = reinterpret_cast<uint8*>(pMemory + (nGet - nOffset));
	memcpy(&nCount, pHeader, sizeof(nCount));
	if (nCount < 0 || nCount > CStaticPropMgr::MAX_STATIC_PROPS || nEnd - nGet < static_cast<int64>(SPRP_HEADER_SIZE + SPRP_RECORD_SIZE * static_cast<size_t>(nCount)))
		return nullptr;
	return pHeader + SPRP_HEADER_SIZE;
}

//-----------------------------------------------------------------------------
// Purpose: loads a dictionary model and returns its hull; false when it is
//          not a studio model or has no header
//-----------------------------------------------------------------------------
static bool StaticPropClutter_ModelHull(model_t** const ppModel, float vecMins[3], float vecMaxs[3], int& nLoaded)
{
	model_t* pModel = *ppModel;
	if (!pModel)
		return false;

	if (!(pModel->nLoadFlags & IModelLoader::FMODELLOADER_LOADED))
	{
		const int nFlags = IModelLoader::FMODELLOADER_STATICPROP;
		pModel = g_pModelLoader->LoadModel(pModel, &nFlags);
		*ppModel = pModel;
		++nLoaded;
		if (!pModel)
			return false;
	}
	if (pModel->type != mod_studio)
		return false;

	const studiohdr_t* const pHdr = (*s_ppMDLCache)->GetStudioHdr(pModel->studio);
	if (!pHdr)
		return false;
	memcpy(vecMins, &pHdr->hull_min, 3 * sizeof(float));
	memcpy(vecMaxs, &pHdr->hull_max, 3 * sizeof(float));
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: applies the rule to the records in the buffer and clears the solid
//          type of the props it skips; false when the buffer is unreadable
//-----------------------------------------------------------------------------
static bool StaticPropClutter_Prepare(CStaticPropMgr* const pMgr, void* const pBuf, const ClutterSettings_t& settings, ClutterResult_t& result)
{
	int nCount = 0;
	uint8* const pRecords = StaticPropClutter_Records(pBuf, nCount);
	if (!pRecords)
		return false;

	model_t** const ppModels = pMgr->GetModels();
	const int nModels = pMgr->GetModelCount();

	// Per dictionary model: 0 not read, 1 hull known, 2 no hull, 3 prop cluster.
	std::vector<uint8> vnModelState(static_cast<size_t>((std::max)(nModels, 0)), 0);
	std::vector<float> vflHulls(vnModelState.size() * 6);
	std::vector<ClutterProp_t> vProps(static_cast<size_t>(nCount));

	result = {};
	result.nTotal = nCount;
	for (int i = 0; i < nCount; ++i)
	{
		const uint8* const pRecord = pRecords + static_cast<size_t>(i) * SPRP_RECORD_SIZE;
		ClutterProp_t& prop = vProps[i];
		const uint8 nSolid = pRecord[SPRP_SOLID];
		prop.bSolid = nSolid == SOLID_BBOX || nSolid == SOLID_VPHYSICS || nSolid == SOLID_TYPE_8 || nSolid == SOLID_TYPE_9;
		prop.bCounted = false;

		uint16 nModel;
		memcpy(&nModel, pRecord + SPRP_MODEL, sizeof(nModel));
		if (nModel >= nModels || !ppModels)
			continue;

		uint8& nState = vnModelState[nModel];
		float* const pHull = &vflHulls[static_cast<size_t>(nModel) * 6];
		if (nState == 0)
		{
			nState = StaticPropClutter_ModelHull(&ppModels[nModel], pHull, pHull + 3, result.nModelsLoaded) ? 1 : 2;
			const model_t* const pModel = ppModels[nModel];
			if (pModel && _strnicmp(pModel->GetName(), CLUTTER_CLUSTER_MODEL_PREFIX, strlen(CLUTTER_CLUSTER_MODEL_PREFIX)) == 0)
				nState = 3;
		}
		if (nState == 3)
		{
			++result.nClusterProps;
			continue;
		}
		if (nState != 1)
			continue;

		float vecOrigin[3], vecAngles[3], flScale;
		memcpy(vecOrigin, pRecord + SPRP_ORIGIN, sizeof(vecOrigin));
		memcpy(vecAngles, pRecord + SPRP_ANGLES, sizeof(vecAngles));
		memcpy(&flScale, pRecord + SPRP_SCALE, sizeof(flScale));
		prop.bCounted = ClutterProps_WorldBounds(vecOrigin, vecAngles, flScale, pHull, pHull + 3, prop.vecMins, prop.vecMaxs);
	}

	result.nSkipped = ClutterProps_Select(vProps, settings.flMaxSize, settings.flGap, result.vbSkip);

	// FNV-1a over the skipped indices.
	result.nHash = 2166136261u;
	for (int i = 0; i < nCount; ++i)
	{
		if (!result.vbSkip[i])
			continue;
		pRecords[static_cast<size_t>(i) * SPRP_RECORD_SIZE + SPRP_SOLID] = 0;
		for (int nShift = 0; nShift < 32; nShift += 8)
			result.nHash = (result.nHash ^ ((static_cast<uint32>(i) >> nShift) & 0xFF)) * 16777619u;
	}
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: hides the skipped props the engine set up; returns how many
//-----------------------------------------------------------------------------
static int StaticPropClutter_Hide(CStaticPropMgr* const pMgr, const ClutterResult_t& result)
{
	CStaticProp* const pProps = pMgr->GetProps();
	const int nCount = (std::min)(pMgr->GetPropCount(), static_cast<int>(result.vbSkip.size()));
	int nHidden = 0;
	for (int i = 0; pProps && i < nCount; ++i)
	{
		CStaticProp& prop = pProps[i];
		if (!result.vbSkip[i] || prop.GetTaggedIndex() != (i | CStaticProp::INDEX_TAG))
			continue;
		prop.FadeDistanceSquared() = CLUTTER_HIDDEN_FADE_SQ;
		++nHidden;
	}
	return nHidden;
}

static bool StaticPropClutter_ParseServerSet(const char* const pszValue, ClutterServerSet_t& set)
{
	char szSecond[32];
	set = {};
	if (sscanf_s(pszValue, "%259s %31s", set.szMap, static_cast<unsigned>(sizeof(set.szMap)), szSecond, static_cast<unsigned>(sizeof(szSecond))) != 2)
		return false;
	if (strcmp(szSecond, "off") == 0)
		return sscanf_s(pszValue, "%*s %*s %d", &set.nTotal) == 1;

	set.settings.bEnabled = true;
	return sscanf_s(pszValue, "%*s %f %f %d %d %x", &set.settings.flMaxSize, &set.settings.flGap, &set.nTotal, &set.nSkipped, &set.nHash) == 5
		&& set.settings.flMaxSize >= 1.0f && set.settings.flMaxSize <= CLUTTER_MAX_SIZE_LIMIT && set.settings.flGap >= 0.0f && set.settings.flGap <= CLUTTER_GAP_LIMIT;
}

static void StaticPropClutter_Disconnect(const char* const pszLevel, const char* const pszWhy)
{
	Warning(eDLL_T::ENGINE, "Clutter props on %s: %s; disconnecting so the static prop collision cannot differ from the server's\n", pszLevel, pszWhy);
	Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, "disconnect\n");
}

//-----------------------------------------------------------------------------
// Purpose: decides the level's clutter prop set around the engine's sprp read
//-----------------------------------------------------------------------------
void CStaticPropMgr::UnserializeModels(void* const pBuf)
{
	char szLevel[MAX_PATH];
	CModelLoader::GetLevelName(szLevel, sizeof(szLevel));

	// A server level load decides with its own launch flag; a client of a remote server takes the server's set.
	const bool bServer = g_pServer->GetState() != ss_dead;
	const bool bRemoteClient = !bServer && !IsDedicated() && g_pClientState->GetSignonState() != SIGNONSTATE::SIGNONSTATE_NONE;
	const bool bLocalFlag = CommandLine()->FindParm(CLUTTER_PARM) != 0;

	ClutterServerSet_t serverSet = {};
	ClutterSettings_t settings = { bLocalFlag, skipclutterprops_maxsize.GetFloat(), skipclutterprops_gap.GetFloat() };
	if (bRemoteClient)
	{
		const char* const pszServerSet = skipclutterprops_serverset.GetString();
		if (!StaticPropClutter_ParseServerSet(pszServerSet, serverSet))
		{
			Warning(eDLL_T::ENGINE, "Clutter props on %s: the server published no clutter prop set ('%s'); all static props load\n", szLevel, pszServerSet);
			settings.bEnabled = false;
		}
		else if (_stricmp(serverSet.szMap, szLevel) != 0)
		{
			s_pUnserializeModels(this, pBuf);
			StaticPropClutter_Disconnect(szLevel, "the server's clutter prop set names another map");
			return;
		}
		else
		{
			settings = serverSet.settings;
			if (bLocalFlag && !settings.bEnabled)
				Msg(eDLL_T::ENGINE, "Clutter props on %s: the server loads every static prop; %s does not apply to its levels\n", szLevel, CLUTTER_PARM);
		}
	}

	ClutterResult_t result;
	bool bPrepared = false;
	double flPrepareMs = 0.0;
	if (settings.bEnabled)
	{
		const auto start = std::chrono::steady_clock::now();
		bPrepared = StaticPropClutter_Prepare(this, pBuf, settings, result);
		flPrepareMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
		if (!bPrepared)
			Error(eDLL_T::ENGINE, 0, "Clutter props on %s: the sprp lump buffer is not a whole binary lump in memory; every static prop loads\n", szLevel);
	}

	s_pUnserializeModels(this, pBuf);

	if (!bPrepared)
	{
		if (bServer)
		{
			char szSet[sizeof(ClutterServerSet_t::szMap) + 32];
			snprintf(szSet, sizeof(szSet), "%s off %d", szLevel, GetPropCount());
			skipclutterprops_serverset.SetValue(szSet);
		}
		else if (bRemoteClient && settings.bEnabled)
			StaticPropClutter_Disconnect(szLevel, "the server skips clutter props and this client could not read the level's props");
		return;
	}

	const int nHidden = IsDedicated() ? result.nSkipped : StaticPropClutter_Hide(this, result);
	Msg(eDLL_T::ENGINE, "Clutter props on %s: skipped %d of %d static props (solid, longest side < %g, no other prop within %g units; "
		"%d cluster props not counted; %s; hash %08x; %d models loaded early, %.0f ms)\n",
		szLevel, result.nSkipped, result.nTotal, settings.flMaxSize, settings.flGap, result.nClusterProps,
		bRemoteClient ? "the server's set" : CLUTTER_PARM, result.nHash, result.nModelsLoaded, flPrepareMs);
	if (nHidden != result.nSkipped)
		Warning(eDLL_T::ENGINE, "Clutter props on %s: %d skipped props were not set up during the sprp read and stay drawn\n", szLevel, result.nSkipped - nHidden);

	if (bServer)
	{
		char szSet[sizeof(ClutterServerSet_t::szMap) + 96];
		snprintf(szSet, sizeof(szSet), "%s %.9g %.9g %d %d %08x", szLevel, settings.flMaxSize, settings.flGap, result.nTotal, result.nSkipped, result.nHash);
		skipclutterprops_serverset.SetValue(szSet);
	}
	else if (bRemoteClient && (result.nTotal != serverSet.nTotal || result.nSkipped != serverSet.nSkipped || result.nHash != serverSet.nHash))
	{
		char szWhy[192];
		snprintf(szWhy, sizeof(szWhy), "this client skips %d of %d props (hash %08x), the server %d of %d (hash %08x)",
			result.nSkipped, result.nTotal, result.nHash, serverSet.nSkipped, serverSet.nTotal, serverSet.nHash);
		StaticPropClutter_Disconnect(szLevel, szWhy);
	}
}

ON_DLL_LOAD("engine.dll", StaticPropClutterBindings, [](CModule& module)
{
	s_ppMDLCache = module.Offset(0x22FB690).RCast<IMDLCache**>();
});

DECLARE_HOOK(CStaticPropMgr_UnserializeModels, "engine.dll + 0x1BD260 : 40 55 53 57 41 54 41 55 41 57 48 8D 6C 24 D1 48 81 EC 88 00 00 00",
	&s_pUnserializeModels, &CStaticPropMgr::UnserializeModels);
