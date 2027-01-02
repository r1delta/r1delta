//=============================================================================//
//
// Purpose: Model loading and the SDK's converted-level observer state.
// TFO ABI/layout evidence: docs/re/r2look.md and security_client.md.
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/modelloader.h"
#include "engine/host.h"
#include "engine/host_state.h"
#include "engine/host_transition_trace.h"
#include "core/init.h"
#include "security/guard.h"
#include "filesystem/basefilesystem.h"
#include "filesystem/r2cache.h"
#include "filesystem/titanfall2_install.h"
#include "filesystem/r5provider.h"
#include "datacache/mdlcache.h"
#include "materialsystem/cmaterialsystem.h"
#include "game/client/soundscape_system.h"
#include "particles/particle_requests.h"
#include "rtech/bsp/bsp_edit.h"
#include "rtech/bsp/bsp_entity_lighting.h"
#include "rtech/bsp/bsp_convert.h"
#include "rtech/bsp/trigger_brush.h"
#include "rtech/bsp/r2patch.h"
#include "game/shared/mapentities_r2_convert.h"
#include "vpklib/packedstore.h"
#include "zstd/zstd.h"
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <map>

static model_t* (*CModelLoader__LoadModel)(CModelLoader*, model_t*, const int*);
static model_t* (*CModelLoader__GetModelForName)(CModelLoader*, const char*, int);

model_t* CModelLoader::LoadModel(model_t* pModel, const int* pFlags)
{
	return CModelLoader__LoadModel(this, pModel, pFlags);
}

model_t* CModelLoader::GetModelForName(const char* pszName, int nReferenceType)
{
	return CModelLoader__GetModelForName(this, pszName, nReferenceType);
}

static const char* const s_pszTitanfall2Maps[] =
{
	"mp_black_water_canal", "mp_coliseum", "mp_coliseum_column", "mp_colony02", "mp_complex3",
	"mp_crashsite3", "mp_drydock", "mp_eden", "mp_forwardbase_kodai", "mp_glitch",
	"mp_grave", "mp_homestead", "mp_lf_deck", "mp_lf_meadow", "mp_lf_stacks",
	"mp_lf_township", "mp_lf_traffic", "mp_lf_uma", "mp_relic02", "mp_thaw",
	"sp_beacon", "sp_beacon_spoke0", "sp_boomtown", "sp_boomtown_end", "sp_boomtown_start",
	"sp_crashsite", "sp_hub_timeshift", "sp_s2s", "sp_sewers1", "sp_skyway_v1",
	"sp_tday", "sp_timeshift_spoke02", "sp_training",
};

// Apex Legends maps with previously converted content (docs/MAPCONV.md).
static const char* const s_pszApexMaps[] =
{
	"mp_rr_canyonlands_64k_x_64k",
	"mp_apex_firing_range", "mp_arena_composite", "mp_overflow", "mp_party_crasher", "mp_phase_runner",
	"mp_skulltown", "mp_thermal_station", "mp_thunderdome",
};

//-----------------------------------------------------------------------------
// Purpose: a map name without a "maps/" prefix or ".bsp" suffix
//-----------------------------------------------------------------------------
static bool NameEquals(const char* pszMapName, const char* pszCandidate)
{
	const char* pszName = pszMapName;
	if (_strnicmp(pszName, "maps/", 5) == 0 || _strnicmp(pszName, "maps\\", 5) == 0)
		pszName += 5;

	const size_t nCandidate = strlen(pszCandidate);
	if (_strnicmp(pszName, pszCandidate, nCandidate) != 0)
		return false;

	return pszName[nCandidate] == '\0' || _stricmp(pszName + nCandidate, ".bsp") == 0;
}

bool CModelLoader::IsTitanfall2Map(const char* pszMapName)
{
	if (!pszMapName)
		return false;
	for (const char* const pszCandidate : s_pszTitanfall2Maps)
		if (NameEquals(pszMapName, pszCandidate))
			return true;
	return false;
}

size_t CModelLoader::GetTitanfall2Maps(const char* const*& ppszMaps)
{
	ppszMaps = s_pszTitanfall2Maps;
	return _countof(s_pszTitanfall2Maps);
}

bool CModelLoader::IsConvertedMap(const char* pszMapName)
{
	if (IsTitanfall2Map(pszMapName))
		return true;
	if (!pszMapName)
		return false;
	for (const char* const pszCandidate : s_pszApexMaps)
		if (NameEquals(pszMapName, pszCandidate))
			return true;
	return R5Provider_IsApexMap(pszMapName);
}

static constexpr size_t MAX_LEVEL_CALLBACKS = 16;

static void R2Map_ReleaseCaches();

static std::atomic<bool> s_bConvertedLevel{ false };
static std::mutex s_LevelNameMutex;
static char s_szLevelName[CModelLoader::LEVEL_NAME_SIZE];
static CModelLoader::LevelCallback_t s_LevelCallbacks[MAX_LEVEL_CALLBACKS];
static std::atomic<size_t> s_nLevelCallbacks{ 0 };

bool CModelLoader::IsConvertedLevel()
{
	return s_bConvertedLevel.load(std::memory_order_acquire);
}

void CModelLoader::GetLevelName(char* const pszOut, const size_t nOutSize)
{
	std::lock_guard<std::mutex> lock(s_LevelNameMutex);
	strncpy_s(pszOut, nOutSize, s_szLevelName, _TRUNCATE);
}

void CModelLoader::AddLevelCallback(const LevelCallback_t pCallback)
{
	const size_t nIndex = s_nLevelCallbacks.load();
	if (nIndex >= MAX_LEVEL_CALLBACKS)
	{
		Error(eDLL_T::ENGINE, SDK_FATAL_EXIT_CODE, "CModelLoader::AddLevelCallback: more than %zu callbacks\n", MAX_LEVEL_CALLBACKS);
		return;
	}
	s_LevelCallbacks[nIndex] = pCallback;
	s_nLevelCallbacks.store(nIndex + 1);
}

void CModelLoader::OnLevelLoading(const char* const pszMapName)
{
	const bool bConverted = IsConvertedMap(pszMapName);
	{
		std::lock_guard<std::mutex> lock(s_LevelNameMutex);
		strncpy_s(s_szLevelName, pszMapName, _TRUNCATE);
	}
	s_bConvertedLevel.store(bConverted, std::memory_order_release);
	Msg(eDLL_T::ENGINE, "Level %s loads (%s map)\n", pszMapName, bConverted ? "converted" : "stock");

	const size_t nCallbacks = s_nLevelCallbacks.load();
	for (size_t i = 0; i < nCallbacks; ++i)
		s_LevelCallbacks[i](pszMapName, bConverted);
}

void CModelLoader::OnLevelShutdown()
{
	{
		std::lock_guard<std::mutex> lock(s_LevelNameMutex);
		s_szLevelName[0] = '\0';
	}
	s_bConvertedLevel.store(false, std::memory_order_release);

	// The wide real-time light list of the loaded map is SDK memory: release
	// it with the level instead of keeping it until the next map's lump load
	// (Kings Canyon's is about 53 MB). The material system's level shutdown is
	// skipped on a client disconnect, so the host shutdown callback reaches
	// this path too.
	Mod_ReleaseR2LightmapData();
	R2Map_ReleaseCaches();
}

ON_DLL_LOAD("engine.dll", ModelLoaderBindings, [](CModule& module)
{
	g_pModelLoader = module.Offset(0x24D1680).RCast<CModelLoader*>();
	Module_CheckedRVA(module, 0xE6450, "48 8B C4 41 56 48 81 EC 60 01 00 00").GetPtr(CModelLoader__LoadModel);
	Module_CheckedRVA(module, 0xE55E0, "44 89 44 24 18 53 48 83 EC 20 48 8B D9").GetPtr(CModelLoader__GetModelForName);
	// TFO can skip CMaterialSystem::OnLevelShutdown on disconnect; clear converted-level
	// observer state at the host game-shutdown boundary as shaderpacks.cpp does.
	HostState_AddGameShutdownCallback([]
	{
		CModelLoader::OnLevelShutdown();
	});
});


//-----------------------------------------------------------------------------
// Purpose: true for 'maps/<name>.bsp' (any case, either slash), with the
//          short name written to szShort
//-----------------------------------------------------------------------------
static bool Mod_GetMapShortName(const char* const pszName, char* const szShort, const size_t nShortSize)
{
	const char* const pszExtension = strrchr(pszName, '.');
	if (!pszExtension || _stricmp(pszExtension, ".bsp") != 0)
		return false;

	const char* pszBase = pszName;
	for (const char* p = pszName; p < pszExtension; ++p)
	{
		if (*p == '/' || *p == '\\')
			pszBase = p + 1;
	}

	const size_t nLength = static_cast<size_t>(pszExtension - pszBase);
	if (nLength == 0 || nLength >= nShortSize)
		return false;

	memcpy(szShort, pszBase, nLength);
	szShort[nLength] = '\0';
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: records the level before the engine reads its BSP lumps
//-----------------------------------------------------------------------------
void CModelLoader::Map_LoadModel(model_t* const pModel)
{
	HostTransition_ProfileMark("world-load-begin");

	const char* const pszName = pModel ? pModel->GetName() : nullptr;
	char szMap[CModelLoader::LEVEL_NAME_SIZE];
	if (pszName && Mod_GetMapShortName(pszName, szMap, sizeof(szMap)))
	{
		CModelLoader::OnLevelLoading(szMap);
	}
	else
	{
		Warning(eDLL_T::ENGINE, "CModelLoader::Map_LoadModel: world model name '%s' is not maps/<name>.bsp; level state unchanged\n",
			pszName ? pszName : "(null)");
	}

	v_CModelLoader__Map_LoadModel(this, pModel);
	HostTransition_ProfileMark("world-load-end");
}


DECLARE_HOOK(VR2LookLevel_v_CModelLoader__Map_LoadModel, "engine.dll + 0xE7080 : 48 89 5C 24 08 57 48 83 EC 20 48 8B 05 EF F0 98 02 45 33 C0 48 8B DA", &v_CModelLoader__Map_LoadModel, &CModelLoader::Map_LoadModel);

// Mod_GetMaterialCount is owned by modelloader.cpp in the pinned Valve private
// source baseline, not matsys/gl_rsurf. TFO GAME-38 reads this same model/brush
// prefix. Preserve native behavior unless the surface table is unavailable.
DECLARE_HOOK(Mod_GetMaterialCount, "engine.dll + 0xE6E20 : 40 55 48 83 EC 40 83 B9 10 01 00 00 01 48 8B E9 74 08 33 C0",
	[](auto& hook, const model_t* pModel) -> int
{
	if (!pModel->IsBrushModel() || pModel->brush.nummodelsurfaces == 0 || pModel->HasBrushSurfaceTable())
		return hook.Original(pModel);

	constexpr int BRUSH_MATERIAL_WARNING_BUDGET = 8;
	static std::atomic<int> s_nBudget = BRUSH_MATERIAL_WARNING_BUDGET;
	if (s_nBudget.fetch_sub(1) > 0)
	{
		const worldbrushdata_t* const pShared = pModel->brush.pShared;
		DevWarning(eDLL_T::ENGINE, "R1Delta: unavailable client brush material lookup: model=%p type=%d shared=%p surfaces=%p first=%d count=%d\n",
			pModel, model_t::TYPE_BRUSH, pShared, pShared ? pShared->surfaces2 : nullptr,
			pModel->brush.firstmodelsurface, pModel->brush.nummodelsurfaces);
	}
	return 0;
});

// Entity partition order follows the native map loader and trigger brush bake.
static constexpr const char* R2BSP_ENTITY_SUFFIXES[] =
{
	"_env.ent", "_fx.ent", "_script.ent", "_snd.ent", "_spawn.ent",
};
static constexpr size_t R2BSP_ENTITY_PARTITIONS = _countof(R2BSP_ENTITY_SUFFIXES);
using R2EntityPartitions_t = std::array<FileBytes_t, R2BSP_ENTITY_PARTITIONS>;

static std::mutex s_R2MapNameMutex;
static std::string s_svR2MapName;

static void Mod_SetR2MapName(const std::string_view svMapName)
{
	std::lock_guard<std::mutex> lock(s_R2MapNameMutex);
	if (s_svR2MapName == svMapName)
		return;
	s_svR2MapName.assign(svMapName);
	Msg(eDLL_T::ENGINE, "R2 active map %s\n", s_svR2MapName.empty() ? "<none>" : s_svR2MapName.c_str());
}

std::string CModelLoader::GetR2MapName()
{
	std::lock_guard<std::mutex> lock(s_R2MapNameMutex);
	return s_svR2MapName;
}

void CModelLoader::OnClientLevelChange(const char* pszMapName)
{
	if (!pszMapName || !*pszMapName || IsTitanfall2Map(pszMapName) || GetR2MapName().empty())
		return;
	Mod_SetR2MapName("");
	CMaterialSystem::ReleaseR2MapState();
}

namespace entity_rewrite = r2port::entity_rewrite;
namespace trigger_brush = r2port::trigger_brush;

constexpr uint32 R2BSP_LUMP_COUNT = 128;
constexpr uint32 R2BSP_LUMP_ENTITIES = 0x00;
constexpr uint32 R2BSP_LUMP_PHYSICS = 0x1D;
constexpr size_t R2BSP_LUMP_RECORDS_OFFSET = offsetof(rtech::bsp::HeaderDisk, lumps);

constexpr double R2BSP_SPAWNPOINT_LIFT = 8.0;

constexpr size_t R2PATCH_MAX_FILE_BYTES = 256ull << 20;
constexpr uint64 R2PATCH_MAX_PHYSICS_BYTES = 256ull << 20;
constexpr uint32 R2PATCH_MAX_AIN_BODY_BYTES = 64u << 20;
constexpr uint16 R2PATCH_AIN_FORMAT = 2;
constexpr uint16 R2PATCH_AIN_COMPRESSION_ZSTD = 1;
constexpr size_t R2PATCH_AIN_FIXED_HEADER = 52;
constexpr size_t R2PATCH_AIN_SHA_OFFSET = 20;
constexpr uint32 R2BSP_AIN_VERSION = 54;
constexpr size_t R2BSP_AIN_HEADER_SIZE = 12;


static void R2Bsp_CountUnsupported(const entity_rewrite::RewriteReport& report, std::map<std::string, uint64>& unsupported)
{
	for (const entity_rewrite::ClassCount& entry : report.unsupportedClasses)
		unsupported[entry.name] += entry.occurrences;
	if (report.droppedScriptMoverLightweight)
		unsupported["#script_mover_lightweight"] += report.droppedScriptMoverLightweight;
	if (report.droppedLightEnvironmentVolume)
		unsupported["#light_environment_volume"] += report.droppedLightEnvironmentVolume;
}

//-----------------------------------------------------------------------------
// Purpose: entity rewrite and spawn lift of one entity text; text the rewrite
//          cannot parse is kept as it is
//-----------------------------------------------------------------------------
static std::string R2Bsp_RewriteText(const std::string& svMapName, const char* pszWhat, const std::string_view svText,
	std::map<std::string, uint64>& unsupported)
{
	try
	{
		entity_rewrite::RewriteReport report;
		const entity_rewrite::RewriteOptions options{ svMapName, false, &r2particles::ConvertedTargetName };
		std::string svRewritten = entity_rewrite::RewriteEntityLump(svText, options, &report);
		if (report.unknownConstructs)
		{
			Warning(eDLL_T::FS, "R2 entity rewrite map=%s file=%s could not parse the entity text; served unchanged\n", svMapName.c_str(), pszWhat);
			return std::string(svText);
		}

		uint64 nRaised = 0;
		svRewritten = entity_rewrite::RaiseSpawnpointOrigins(svRewritten, R2BSP_SPAWNPOINT_LIFT, &nRaised);
		R2Bsp_CountUnsupported(report, unsupported);

		Msg(eDLL_T::FS, "R2 entity rewrite map=%s %s entities=%llu->%llu renamed-classnames=%llu eden-space-nodes=%llu ctf-team-keys=%llu "
			"dropped-script-mover-lightweight=%llu dropped-light-environment-volume=%llu dropped-spawners=%llu npc-keys-lowered=%llu spawn-origins-raised=%llu added-view-points=%llu bytes=%zu->%zu version=%u\n",
			svMapName.c_str(), pszWhat,
			static_cast<unsigned long long>(report.entitiesIn), static_cast<unsigned long long>(report.entitiesOut),
			static_cast<unsigned long long>(report.renamedClassnames), static_cast<unsigned long long>(report.renamedEdenSpaceNodes),
			static_cast<unsigned long long>(report.renamedCtfTeamKeys), static_cast<unsigned long long>(report.droppedScriptMoverLightweight),
			static_cast<unsigned long long>(report.droppedLightEnvironmentVolume), static_cast<unsigned long long>(report.droppedSpawners),
			static_cast<unsigned long long>(report.loweredNpcKeys),
			static_cast<unsigned long long>(nRaised), static_cast<unsigned long long>(report.addedViewPoints), svText.size(), svRewritten.size(), entity_rewrite::kRewriteVersion);
		return svRewritten;
	}
	catch (const std::exception& e)
	{
		Warning(eDLL_T::FS, "R2 entity rewrite map=%s file=%s failed (%s); served unchanged\n", svMapName.c_str(), pszWhat, e.what());
		return std::string(svText);
	}
}

static FileBytes_t R2Bsp_MakeBytes(const std::string& svText)
{
	return std::make_shared<const std::vector<uint8>>(svText.begin(), svText.end());
}

static void Mod_RewriteR2Entities(const std::string& svMapName, std::vector<uint8>& vecBsp,
	const R2EntityPartitions_t& sourcePartitions, R2EntityPartitions_t& outPartitions)
{
	outPartitions = {};
	std::map<std::string, uint64> unsupported;

	std::array<std::string, R2BSP_ENTITY_PARTITIONS> texts;
	for (size_t i = 0; i < R2BSP_ENTITY_PARTITIONS; ++i)
	{
		if (!sourcePartitions[i])
			continue;
		const std::string_view svSource(reinterpret_cast<const char*>(sourcePartitions[i]->data()), sourcePartitions[i]->size());
		texts[i] = R2Bsp_RewriteText(svMapName, R2BSP_ENTITY_SUFFIXES[i], svSource, unsupported);
	}

	rtech::bsp::LumpHeaderDisk entities = {};
	if (vecBsp.size() >= sizeof(rtech::bsp::HeaderDisk))
		memcpy(&entities, vecBsp.data() + R2BSP_LUMP_RECORDS_OFFSET + R2BSP_LUMP_ENTITIES * sizeof(rtech::bsp::LumpHeaderDisk), sizeof(entities));

	const bool bHasLump = entities.length && entities.offset <= vecBsp.size() && entities.length <= vecBsp.size() - entities.offset;
	std::string svLump;
	if (bHasLump)
	{
		const std::string_view svSource(reinterpret_cast<const char*>(vecBsp.data()) + entities.offset, entities.length);
		svLump = R2Bsp_RewriteText(svMapName, "bsp-lump=0", svSource, unsupported);
	}

	std::string svSkipped;
	std::string svDropped;
	for (const auto& [svName, nCount] : unsupported)
	{
		std::string& svTarget = svName[0] == '#' ? svDropped : svSkipped;
		svTarget += ' ' + (svName[0] == '#' ? svName.substr(1) : svName) + '=' + std::to_string(nCount);
	}
	Msg(eDLL_T::FS, "R2 entity classes R1 does not register map=%s skipped-by-R1:%s dropped-by-rewrite:%s\n", svMapName.c_str(),
		svSkipped.empty() ? " none" : svSkipped.c_str(), svDropped.empty() ? " none" : svDropped.c_str());

	// Trigger volumes: partition 0 is lump 0, then the five files in order.
	trigger_brush::Result triggers;
	if (bHasLump)
	{
		std::vector<std::string_view> vecPartitions;
		vecPartitions.push_back(svLump);
		for (const std::string& svText : texts)
			vecPartitions.push_back(svText);

		try
		{
			triggers = trigger_brush::Bake(vecBsp, vecPartitions);
		}
		catch (const std::exception& e)
		{
			triggers = {};
			triggers.report.failure = e.what();
		}

		const trigger_brush::Report& report = triggers.report;
		Msg(eDLL_T::FS, "R2 trigger brushes map=%s %s entities=%llu brushes=%llu non-axial-planes=%llu models=%u..%u skipped-no-brush=%llu skipped-has-model=%llu%s%s version=%u\n",
			svMapName.c_str(), report.failure.empty() ? "baked" : "NOT-BAKED", static_cast<unsigned long long>(report.entitiesBaked),
			static_cast<unsigned long long>(report.brushes), static_cast<unsigned long long>(report.nonAxialPlanes), report.firstModel,
			report.firstModel + report.modelsAdded, static_cast<unsigned long long>(report.entitiesSkippedNoBrush),
			static_cast<unsigned long long>(report.entitiesSkippedHasModel), report.failure.empty() ? "" : " reason=",
			report.failure.c_str(), trigger_brush::kBakeVersion);
	}

	rtech::bsp::LumpReplacements replacements = {};
	std::vector<uint8> vecLump;
	if (triggers.baked)
	{
		for (size_t i = 0; i < R2BSP_LUMP_COUNT; ++i)
		{
			if (!triggers.lumps[i].empty())
				replacements[i] = &triggers.lumps[i];
		}
		for (size_t i = 0; i < R2BSP_ENTITY_PARTITIONS; ++i)
			texts[i] = triggers.texts[i + 1];
	}
	else if (bHasLump)
	{
		vecLump.assign(svLump.begin(), svLump.end());
		replacements[R2BSP_LUMP_ENTITIES] = &vecLump;
	}

	std::vector<uint8> vecOutput;
	if (bHasLump)
	{
		if (rtech::bsp::ReplaceLumps(vecBsp, replacements, vecOutput))
			vecBsp = std::move(vecOutput);
		else
			Warning(eDLL_T::FS, "R2 entity rewrite map=%s: the converted BSP's lump table is invalid; lump 0 left unchanged\n", svMapName.c_str());
	}

	for (size_t i = 0; i < R2BSP_ENTITY_PARTITIONS; ++i)
	{
		if (sourcePartitions[i])
			outPartitions[i] = R2Bsp_MakeBytes(texts[i]);
	}
}

static std::vector<uint8> R2Bsp_ReadPatchFile(const std::filesystem::path& path)
{
	std::ifstream input(path, std::ios::binary | std::ios::ate);
	if (!input)
		return {};

	const std::streamoff nLength = input.tellg();
	if (nLength <= 0 || static_cast<uint64>(nLength) > R2PATCH_MAX_FILE_BYTES)
		return {};

	std::vector<uint8> vecBytes(static_cast<size_t>(nLength));
	input.seekg(0);
	if (!input.read(reinterpret_cast<char*>(vecBytes.data()), nLength))
		return {};
	return vecBytes;
}

static bool Mod_ApplyR2PhysicsPatch(const std::string& svMapName, const R2Sha256_t& sourceHash, std::vector<uint8>& vecBsp)
{
	const std::filesystem::path& patchDir = R2Cache_GetPatchDir();
	if (patchDir.empty())
		return false;

	const std::vector<uint8> vecPatch = R2Bsp_ReadPatchFile(patchDir / (svMapName + ".r2patch"));
	if (vecPatch.empty())
	{
		Msg(eDLL_T::FS, "R2 map physics: no package '%s.r2patch' in '%s'; the map keeps the physics stub\n", svMapName.c_str(), VPK_PathToString(patchDir).c_str());
		return false;
	}

	std::vector<uint8> vecPhysics;
	const r2patch::ApplyResult result = r2patch::Apply(vecPatch.data(), vecPatch.size(), sourceHash.data(), R2PATCH_MAX_PHYSICS_BYTES, &ZSTD_decompress, vecPhysics);
	if (!result || result.lumpId != R2BSP_LUMP_PHYSICS)
	{
		Warning(eDLL_T::FS, "R2 map physics: package of %s rejected (error %d; built for another source BSP when 9)\n",
			svMapName.c_str(), static_cast<int>(result.error));
		return false;
	}

	rtech::bsp::LumpReplacements replacements = {};
	replacements[R2BSP_LUMP_PHYSICS] = &vecPhysics;
	std::vector<uint8> vecOutput;
	if (!rtech::bsp::ReplaceLumps(vecBsp, replacements, vecOutput))
		return false;

	vecBsp = std::move(vecOutput);
	Msg(eDLL_T::FS, "R2 map physics patch applied map=%s lump=0x1D bytes=%zu\n", svMapName.c_str(), vecPhysics.size());
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: structure check of an AIN version 54 body (everything after the
//          12-byte header), so a damaged package is refused, not loaded
//-----------------------------------------------------------------------------
class CR2AinReader
{
public:
	CR2AinReader(const uint8* pData, const size_t nSize) : m_pData(pData), m_nSize(nSize) { }

	bool U16(uint16& nValue) { return Copy(&nValue, sizeof(nValue)); }
	bool I32(int32& nValue) { return Copy(&nValue, sizeof(nValue)); }
	bool Skip(const size_t nCount, const size_t nRecordSize)
	{
		if (nRecordSize && nCount > (m_nSize - m_nOffset) / nRecordSize)
			return false;
		m_nOffset += nCount * nRecordSize;
		return true;
	}
	bool Count(const size_t nElementSize, size_t& nCount)
	{
		int32 nSigned;
		if (!I32(nSigned) || nSigned < 0)
			return false;
		nCount = static_cast<size_t>(nSigned);
		return !nElementSize || nCount <= (m_nSize - m_nOffset) / nElementSize;
	}
	const uint8* At() const { return m_pData + m_nOffset; }
	size_t Left() const { return m_nSize - m_nOffset; }
	bool AtEnd() const { return m_nOffset == m_nSize; }

private:
	bool Copy(void* pOut, const size_t nBytes)
	{
		if (nBytes > m_nSize - m_nOffset)
			return false;
		memcpy(pOut, m_pData + m_nOffset, nBytes);
		m_nOffset += nBytes;
		return true;
	}

	const uint8* m_pData;
	size_t m_nSize;
	size_t m_nOffset = 0;
};

static bool R2Bsp_ValidateAinBody(const uint8* pData, const size_t nSize)
{
	constexpr size_t nNodeSize = 68;
	constexpr size_t nLinkSize = 10;
	constexpr size_t nTraverseSize = 20;
	constexpr int nHulls = 5;
	constexpr size_t nClusterSize = 26;
	constexpr size_t nClusterFixed = 17;
	constexpr size_t nClusterLinkSize = 11;
	constexpr uint16 nMaxTraverses = 0x7FFF;

	CR2AinReader reader(pData, nSize);
	size_t nNodes;
	if (!reader.Count(nNodeSize, nNodes) || !reader.Skip(nNodes, nNodeSize))
		return false;

	size_t nLinks;
	if (!reader.Count(nLinkSize, nLinks))
		return false;
	for (size_t i = 0; i < nLinks; ++i)
	{
		if (reader.Left() < nLinkSize)
			return false;
		uint16 nSource, nDestination;
		memcpy(&nSource, reader.At(), sizeof(nSource));
		memcpy(&nDestination, reader.At() + sizeof(nSource), sizeof(nDestination));
		if (nSource >= nNodes || nDestination >= nNodes || !reader.Skip(1, nLinkSize))
			return false;
	}

	uint16 nTraverses;
	if (!reader.Skip(nNodes, sizeof(int32)) || !reader.U16(nTraverses) || nTraverses > nMaxTraverses || !reader.Skip(nTraverses, nTraverseSize))
		return false;

	for (int i = 0; i < nHulls; ++i)
	{
		uint16 nBits, nWords;
		if (!reader.Skip(1, sizeof(int32)) || !reader.U16(nBits) || !reader.U16(nWords)
			|| nWords != (static_cast<size_t>(nBits) + 31) / 32 || !reader.Skip(nWords, sizeof(uint32)))
			return false;
	}

	size_t nClusters;
	if (!reader.Count(nClusterSize, nClusters))
		return false;
	for (size_t i = 0; i < nClusters; ++i)
	{
		size_t nMembers, nLinkMembers;
		if (!reader.Skip(1, nClusterFixed)
			|| !reader.Count(sizeof(int16), nMembers) || !reader.Skip(nMembers, sizeof(int16))
			|| !reader.Count(sizeof(int16), nLinkMembers) || !reader.Skip(nLinkMembers, sizeof(int16))
			|| !reader.Skip(1, 1))
			return false;
	}

	size_t nClusterLinks;
	int32 nScriptVersion;
	return reader.Count(nClusterLinkSize, nClusterLinks) && reader.Skip(nClusterLinks, nClusterLinkSize)
		&& reader.I32(nScriptVersion) && reader.AtEnd();
}

static uint16 R2Bsp_ReadU16(const uint8* p) { uint16 n; memcpy(&n, p, sizeof(n)); return n; }
static uint32 R2Bsp_ReadU32(const uint8* p) { uint32 n; memcpy(&n, p, sizeof(n)); return n; }

static FileBytes_t Mod_ReadR2AiGraph(const std::string& svMapName, const R2Sha256_t& sourceHash, const int32 nMapRevision)
{
	const std::filesystem::path& patchDir = R2Cache_GetPatchDir();
	if (patchDir.empty() || nMapRevision <= 0)
		return nullptr;

	const std::vector<uint8> vecPatch = R2Bsp_ReadPatchFile(patchDir / (svMapName + ".ain.r2patch"));
	if (vecPatch.empty())
	{
		Msg(eDLL_T::FS, "R2 map AI graph: no package '%s.ain.r2patch' in '%s'\n", svMapName.c_str(), VPK_PathToString(patchDir).c_str());
		return nullptr;
	}

	// 'R2AP', u16 format, u16 header length, u16 name length, u16 compression,
	// u32 body length, u32 compressed length, SHA-256 of the source BSP, name,
	// zero padding up to the header length, zstd body.
	if (vecPatch.size() < R2PATCH_AIN_FIXED_HEADER || memcmp(vecPatch.data(), "R2AP", 4) != 0 || R2Bsp_ReadU16(vecPatch.data() + 4) != R2PATCH_AIN_FORMAT)
	{
		Warning(eDLL_T::FS, "R2 map AI graph: '%s.ain.r2patch' is not an R2AP v%u package\n", svMapName.c_str(), R2PATCH_AIN_FORMAT);
		return nullptr;
	}

	const uint16 nHeaderLength = R2Bsp_ReadU16(vecPatch.data() + 6);
	const uint16 nNameLength = R2Bsp_ReadU16(vecPatch.data() + 8);
	const uint16 nCompression = R2Bsp_ReadU16(vecPatch.data() + 10);
	const uint32 nBodyLength = R2Bsp_ReadU32(vecPatch.data() + 12);
	const uint32 nCompressedLength = R2Bsp_ReadU32(vecPatch.data() + 16);

	if (nCompression != R2PATCH_AIN_COMPRESSION_ZSTD || nNameLength != svMapName.size()
		|| nHeaderLength < R2PATCH_AIN_FIXED_HEADER + nNameLength || nHeaderLength > vecPatch.size()
		|| !nBodyLength || nBodyLength > R2PATCH_MAX_AIN_BODY_BYTES || nCompressedLength != vecPatch.size() - nHeaderLength
		|| memcmp(vecPatch.data() + R2PATCH_AIN_FIXED_HEADER, svMapName.data(), nNameLength) != 0
		|| !std::all_of(vecPatch.begin() + R2PATCH_AIN_FIXED_HEADER + nNameLength, vecPatch.begin() + nHeaderLength, [](const uint8 n) { return n == 0; }))
	{
		Warning(eDLL_T::FS, "R2 map AI graph: '%s.ain.r2patch' has an invalid header\n", svMapName.c_str());
		return nullptr;
	}

	if (memcmp(vecPatch.data() + R2PATCH_AIN_SHA_OFFSET, sourceHash.data(), sourceHash.size()) != 0)
	{
		Warning(eDLL_T::FS, "R2 map AI graph: '%s.ain.r2patch' was built for another source BSP (SHA-256 mismatch)\n", svMapName.c_str());
		return nullptr;
	}

	std::vector<uint8> vecAin(R2BSP_AIN_HEADER_SIZE + nBodyLength);
	const size_t nDecoded = ZSTD_decompress(vecAin.data() + R2BSP_AIN_HEADER_SIZE, nBodyLength, vecPatch.data() + nHeaderLength, nCompressedLength);
	if (ZSTD_isError(nDecoded) || nDecoded != nBodyLength || !R2Bsp_ValidateAinBody(vecAin.data() + R2BSP_AIN_HEADER_SIZE, nBodyLength))
	{
		Warning(eDLL_T::FS, "R2 map AI graph: '%s.ain.r2patch' body is damaged\n", svMapName.c_str());
		return nullptr;
	}

	// Version, map revision, CRC 0 (the engine compares it with a CRC over the
	// BSP and the node entities only with developer > 0; VAI_NetworkManager accepts it).
	const uint32 header[3] = { R2BSP_AIN_VERSION, static_cast<uint32>(nMapRevision), 0 };
	memcpy(vecAin.data(), header, sizeof(header));

	Msg(eDLL_T::FS, "R2 map AI graph served map=%s file=maps/graphs/%s.ain bytes=%zu mapversion=%d\n",
		svMapName.c_str(), svMapName.c_str(), vecAin.size(), nMapRevision);
	return std::make_shared<const std::vector<uint8>>(std::move(vecAin));
}
// Folded into the converted-BSP cache key with the converter versions and the
// build: bump when the map loader's use of bspdown changes its output.
// 2: default light environment from the entities (rtech/bsp/bsp_entity_lighting.cpp)
// 3: mp_coliseum / mp_coliseum_column keep their real CSM environment (the entity sun state follows the default environment)
// 4: the CSM caster tree is the default environment's (bspdown rule 17; sp_sewers1, sp_boomtown, sp_boomtown_end change)
// 5: real-time spots with R2 realtime_shadows 2 and a dynamic model in the cone are never baked (rule 20h; sp_sewers1)
// 6: wide real-time light lists (rule 20g) for the maps whose real-time lights pass slot 254
constexpr uint32 R2MAP_CACHE_VERSION = 6;
constexpr char R2MAP_CACHE_MAGIC[8] = { 'R', '2', 'B', 'S', 'P', 'T', 'F', '1' };
constexpr uint32 R2MAP_BSP_IDENT = 0x50534272; // 'rBSP'
constexpr uint32 R2MAP_SOURCE_VERSION = 37;

#pragma pack(push, 1)
struct R2MapCacheHeader_t
{
	char m_Magic[8];
	uint8 m_SourceSha256[32];
};
#pragma pack(pop)

struct R2MapState_t
{
	explicit R2MapState_t(std::string svName) : m_svName(std::move(svName)) { }

	std::string m_svName;
	std::mutex m_Mutex;
	std::condition_variable m_Ready;
	bool m_bConverting = false;
	bool m_bFailed = false;
	FileBytes_t m_pBsp;
	R2EntityPartitions_t m_Partitions;
	R2Sha256_t m_SourceHash = {};
	FileBytes_t m_pAiGraph;
	bool m_bAiGraphTried = false;
	rtech::bsp::PakfileIndex m_Pakfile;
};

static std::mutex s_MapStatesMutex;
static std::unordered_map<std::string, std::shared_ptr<R2MapState_t>> s_MapStates;

//-----------------------------------------------------------------------------
// Purpose: drops the SDK's references to converted BSPs, entity partitions and
//          AI graphs at level shutdown; the engine keeps its own references to
//          the bytes it still uses, so this only releases the retained cache
//---------------------------------------------------------------------------
static void R2Map_ReleaseCaches()
{
	{
		std::lock_guard<std::mutex> lock(s_MapStatesMutex);
		s_MapStates.clear();
	}
	Mod_SetR2MapName("");
}

static std::shared_ptr<R2MapState_t> R2Map_GetState(const std::string_view svMapName)
{
	std::lock_guard<std::mutex> lock(s_MapStatesMutex);
	std::shared_ptr<R2MapState_t>& pState = s_MapStates[std::string(svMapName)];
	if (!pState)
		pState = std::make_shared<R2MapState_t>(std::string(svMapName));
	return pState;
}

//-----------------------------------------------------------------------------
// Purpose: R1DELTA_R2PORT_BSPDOWN: comma separated tokens that flip one
//          converter option each (A/B runs without a rebuild); part of the
//          cache key
//-----------------------------------------------------------------------------
static const std::string& R2Map_ConverterVariant()
{
	static const std::string s_svVariant = []()
	{
		char szValue[512] = {};
		const DWORD nLength = GetEnvironmentVariableA("R1DELTA_R2PORT_BSPDOWN", szValue, sizeof(szValue));
		return nLength && nLength < sizeof(szValue) ? std::string(szValue, nLength) : std::string();
	}();
	return s_svVariant;
}

static bool R2Map_ApplyScaleToken(bspdown::Options& options, const std::string& svToken)
{
	const size_t nEquals = svToken.find('=');
	if (nEquals == std::string::npos || nEquals + 1 >= svToken.size())
		return false;

	const std::string svKey = svToken.substr(0, nEquals);
	const std::string svValue = svToken.substr(nEquals + 1);
	char* pszEnd = nullptr;
	const double flValue = strtod(svValue.c_str(), &pszEnd);
	if (pszEnd != svValue.c_str() + svValue.size() || !std::isfinite(flValue) || flValue < 0.0)
		return false;

	const float flScale = static_cast<float>(flValue);
	if (svKey == "sky-scale") options.skyAmbientScale = flScale;
	else if (svKey == "sun-scale") options.sunScale = flScale;
	else if (svKey == "pbr-scale") options.pbrScale = flScale;
	else if (svKey == "cube-scale") options.cubemapScale = flScale;
	else if (svKey == "cube-diag") options.cubemapDiag = static_cast<int>(flValue);
	else if (svKey == "light-env") options.lightEnvironment = static_cast<int>(flValue);
	else return false;
	return true;
}

static void R2Map_ApplyVariant(bspdown::Options& options, const std::string& svVariant)
{
	size_t nBegin = 0;
	while (nBegin <= svVariant.size())
	{
		size_t nEnd = svVariant.find(',', nBegin);
		if (nEnd == std::string::npos)
			nEnd = svVariant.size();

		std::string svToken = svVariant.substr(nBegin, nEnd - nBegin);
		nBegin = nEnd + 1;
		svToken.erase(std::remove_if(svToken.begin(), svToken.end(), [](const unsigned char c) { return isspace(c) != 0; }), svToken.end());
		if (svToken.empty())
			continue;

		if (svToken == "csm-rebase") options.csmRebase = true;
		else if (svToken == "csm-no-rebase") options.csmRebase = false;
		else if (svToken == "csm-last-env") options.csmLastEnv = true;
		else if (svToken == "empty-shadow-meshes") options.emptyShadowMeshes = true;
		else if (svToken == "no-sun-alpha") options.lightmapSunAlpha = false;
		else if (svToken == "no-rtl") options.rtlConvert = false;
		else if (svToken == "rtl-stock") options.rtlWide = false;
		else if (svToken == "no-dynamic-casters") options.dynamicCasters.clear();
		else if (svToken == "rtl-bake-edge") options.rtlBake = 1;
		else if (svToken == "rtl-bake-all") options.rtlBake = 2;
		else if (svToken == "rtl-bake-none") options.rtlBake = 0;
		else if (svToken == "rtl-bake-classic") { options.rtlBakeVsm = false; options.rtlBakeHot = 0; options.rtlBakeSmooth = 0; options.rtlBakeBm = 2; }
		else if (svToken == "rtl-bake-vsm") options.rtlBakeVsm = true;
		else if (svToken == "rtl-bake-no-vsm") options.rtlBakeVsm = false;
		else if (svToken == "rtl-bake-hot-clip") options.rtlBakeHot = 1;
		else if (svToken == "rtl-bake-hot-keep") options.rtlBakeHot = 0;
		else if (svToken == "rtl-bake-smooth-0") options.rtlBakeSmooth = 0;
		else if (svToken == "rtl-bake-smooth-1") options.rtlBakeSmooth = 1;
		else if (svToken == "rtl-bake-smooth-2") options.rtlBakeSmooth = 2;
		else if (svToken == "rtl-bake-bm-skip") options.rtlBakeBm = 2;
		else if (svToken == "rtl-bake-bm-terrain") options.rtlBakeBm = 1;
		else if (svToken == "rtl-bake-bm-none") options.rtlBakeBm = 0;
		else if (svToken == "rtl-bake-old-alpha") options.rtlBakeAlphaStep = 0;
		else if (svToken == "light-env-guess") options.lightEnvironment = -1;
		else if (svToken == "cubemaps-split") options.cubemaps = bspdown::CubemapMode::Split;
		else if (svToken == "cubemaps-single") options.cubemaps = bspdown::CubemapMode::None;
		else if (svToken == "cube-box-mips") options.cubemapR2Mips = false;
		else if (svToken == "no-collapse-envs") options.collapseEnvs = false;
		else if (svToken == "no-mesh-order") options.orderMeshes = false;
		else if (svToken == "mesh-order") options.orderMeshes = true;
		else if (svToken == "no-prop-order") options.orderProps = false;
		else if (svToken == "no-material-namespace") options.materialNamespace.clear();
		else if (svToken == "pbr-keep") options.pbrLights = false;
		else if (svToken == "flag2") options.worldLightFlagBit2 = true;
		else if (svToken == "props-keep10") options.keepPropFlag10 = true;
		else if (svToken == "props-keepfade") options.keepPropFade = true;
		else if (svToken == "no-physics-contents") options.physicsContents = false;
		else if (!R2Map_ApplyScaleToken(options, svToken))
			Warning(eDLL_T::FS, "R2 converter variant token '%s' ignored (unknown or bad value)\n", svToken.c_str());
	}
}

//-----------------------------------------------------------------------------
// Purpose: the options the maps are converted with; spelled out so a change
//          of a library default cannot silently change what the game loads
//-----------------------------------------------------------------------------
static bspdown::Options R2Map_ConverterOptions(const std::string& svMapName, const int nLightEnvironment, const std::vector<float>& vecDynamicCasters)
{
	bspdown::Options options;
	options.lightEnvironment = nLightEnvironment; // rule 20a: the default light environment named by the entities
	options.dynamicCasters = vecDynamicCasters;   // rule 20h: the dynamic models a real-time shadow spot keeps its shadow map for
	options.worldLightFlagBit2 = false;
	options.keepPropFlag10 = false;     // rule 16: clear prop flag 0x10 (R1 reads it as "shadow caster only")
	options.keepPropFade = false;       // rule 23: raise the fade distance of props far from their origin
	options.csmRebase = true;           // rule 17: the CSM tree is rooted at the real shadow environment
	options.emptyShadowMeshes = false;
	options.cubemaps = bspdown::CubemapMode::Split; // rule 13d: per-mesh cubemaps through patch materials
	options.cubemapR2Mips = true;       // rule 13e: the cube mips are R2's roughness-prefiltered mips
	options.rtlBake = 1;                // rule 20f: bake spot/point lights with shadow edges into lightmap plane A
	options.rtlBakeVsm = true;
	options.rtlBakeHot = 1;
	options.rtlBakeSmooth = 1;
	options.rtlBakeBm = 1;
	options.rtlWide = true;             // rule 20g: wide lists above real-time light slot 254
	options.materialNamespace = "r2w/"; // rule 25; private world material namespace
	options.orderProps = true;          // rule 27: TFO's static prop draw list saturates at 1024 batches

	// Rule 26 (mesh order): only for the maps with more than 2048 material runs
	// when every mesh is visible (mp_eden 5252, mp_thaw 2780) or the heaviest
	// SP campaign maps with 15k-21k total meshes (sp_s2s, sp_timeshift_spoke02).
	options.orderMeshes = svMapName == "mp_eden" || svMapName == "mp_thaw"
		|| svMapName == "sp_s2s" || svMapName == "sp_timeshift_spoke02";

	R2Map_ApplyVariant(options, R2Map_ConverterVariant());
	return options;
}

//-----------------------------------------------------------------------------
// Purpose: the converted-BSP cache file of a map: its name carries the source
//          archives (names, sizes, write times), the converter versions, the
//          build and the variant string
//-----------------------------------------------------------------------------
static std::filesystem::path R2Map_CacheFile(const std::string& svMapName, const std::filesystem::path& mapVpk)
{
	const std::filesystem::path& root = R2Cache_GetRoot();
	if (root.empty())
		return {};

	std::vector<std::filesystem::path> vecPackages{ mapVpk };
	const std::string svChunkPrefix = "client_" + svMapName + ".bsp.pak000_";
	std::error_code error;
	for (std::filesystem::directory_iterator it(mapVpk.parent_path(), error), end; !error && it != end; it.increment(error))
	{
		const std::string svName = it->path().filename().string();
		if (svName.compare(0, svChunkPrefix.size(), svChunkPrefix) == 0)
			vecPackages.push_back(it->path());
	}
	std::sort(vecPackages.begin(), vecPackages.end());

	std::string svKey;
	for (const std::filesystem::path& package : vecPackages)
		svKey += R2Cache_FileSignature(package) + '\n';
	svKey += "entity-rewrite|" + std::to_string(r2port::entity_rewrite::kRewriteVersion) + '\n';
	svKey += "trigger-brush|" + std::to_string(r2port::trigger_brush::kBakeVersion) + '\n';
	svKey += "provider|" + std::to_string(R2MAP_CACHE_VERSION) + '\n';
	svKey += "build|" + R2Cache_GetBuildKey() + '\n';
	svKey += "bspdown-variant|" + R2Map_ConverterVariant() + '\n';

	const std::string svDigest = R2Cache_HexDigest(R2Cache_Sha256(svKey.data(), svKey.size()));
	return root / "bsp" / (svMapName + "-" + svDigest + ".r2bsp");
}

static bool R2Map_LoadCache(const std::filesystem::path& file, std::vector<uint8>& vecBsp, R2Sha256_t& sourceHash)
{
	std::vector<uint8> vecFile;
	if (!R2Cache_Load(file, vecFile) || vecFile.size() < sizeof(R2MapCacheHeader_t) + sizeof(rtech::bsp::HeaderDisk))
		return false;

	R2MapCacheHeader_t header;
	memcpy(&header, vecFile.data(), sizeof(header));
	if (memcmp(header.m_Magic, R2MAP_CACHE_MAGIC, sizeof(header.m_Magic)) != 0)
		return false;

	memcpy(sourceHash.data(), header.m_SourceSha256, sourceHash.size());
	vecBsp.assign(vecFile.begin() + sizeof(header), vecFile.end());
	return true;
}

// Compressing and writing 100+ MiB must not hold up the load.
static void R2Map_QueueCacheStore(const std::filesystem::path& file, const R2Sha256_t& sourceHash, const std::vector<uint8>& vecBsp)
{
	if (file.empty())
		return;

	auto pCopy = std::make_shared<std::vector<uint8>>(sizeof(R2MapCacheHeader_t) + vecBsp.size());
	R2MapCacheHeader_t header;
	memcpy(header.m_Magic, R2MAP_CACHE_MAGIC, sizeof(header.m_Magic));
	memcpy(header.m_SourceSha256, sourceHash.data(), sourceHash.size());
	memcpy(pCopy->data(), &header, sizeof(header));
	memcpy(pCopy->data() + sizeof(header), vecBsp.data(), vecBsp.size());

	std::thread([file, pCopy]()
	{
		SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
		if (!R2Cache_Store(file, pCopy->data(), pCopy->size()))
			return;

		// Keys of older archives or converters are never read again.
		const std::string svKeep = file.filename().string();
		const std::string svPrefix = svKeep.substr(0, svKeep.rfind('-') + 1);
		std::error_code error;
		for (std::filesystem::directory_iterator it(file.parent_path(), error), end; !error && it != end; it.increment(error))
		{
			const std::string svName = it->path().filename().string();
			if (svName != svKeep && svName.size() == svKeep.size() && svName.compare(0, svPrefix.size(), svPrefix) == 0)
			{
				std::error_code removeError;
				std::filesystem::remove(it->path(), removeError);
			}
		}
	}).detach();
}

// The parser reports values only; missing partitions and map diagnostics are
// filesystem policy. These run on original source text before any rewrite.
static int R2Map_DefaultLightEnvironment(const std::string& svMap, const FileBytes_t& pEnvText)
{
	if (!pEnvText)
	{
		Msg(eDLL_T::FS, "R2 light environments map=%s: no %s; the converter guesses the default environment\n", svMap.c_str(), R2BSP_ENTITY_SUFFIXES[0]);
		return -1;
	}

	const auto result = rtech::bsp::ParseLightEnvironment(std::string_view(reinterpret_cast<const char*>(pEnvText->data()), pEnvText->size()));
	if (result.defaultEnvironment < 0)
	{
		Warning(eDLL_T::FS, "R2 light environments map=%s: %zu environments, volumes name %s, %zu without a volume; the converter guesses the default environment\n",
			svMap.c_str(), result.environmentCount, result.volumeNames.empty() ? "none" : result.volumeNames.c_str(), result.defaultCount);
		return -1;
	}

	Msg(eDLL_T::FS, "R2 light environments map=%s: %zu environments, volumes name %s; default *%d (its sky ambient and sun light the converted map)\n",
		svMap.c_str(), result.environmentCount, result.volumeNames.empty() ? "none" : result.volumeNames.c_str(), result.defaultEnvironment);
	return result.defaultEnvironment;
}

static std::vector<float> R2Map_DynamicShadowCasters(const std::string& svMap, const FileBytes_t& pScriptText)
{
	if (!pScriptText)
		return {};

	std::vector<float> casters = rtech::bsp::ParseDynamicShadowCasters(std::string_view(reinterpret_cast<const char*>(pScriptText->data()), pScriptText->size()));
	Msg(eDLL_T::FS, "R2 dynamic shadow casters map=%s: %zu prop_dynamic / prop_physics entities\n", svMap.c_str(), casters.size() / 3);
	return casters;
}

//-----------------------------------------------------------------------------
// Purpose: converts a map (or loads it from the cache) and builds its entity
//          partitions; one conversion per map, other readers wait for it
//-----------------------------------------------------------------------------
static bool R2Map_Convert(const std::shared_ptr<R2MapState_t>& pState)
{
	{
		std::unique_lock<std::mutex> lock(pState->m_Mutex);
		pState->m_Ready.wait(lock, [&]() { return !pState->m_bConverting; });
		if (pState->m_pBsp)
			return true;
		if (pState->m_bFailed)
			return false;
		pState->m_bConverting = true;
	}

	const std::string& svMap = pState->m_svName;
	const auto started = std::chrono::steady_clock::now();
	const std::filesystem::path mapVpk = R2Install_GetMapVpk(svMap);
	const std::shared_ptr<const CPackedStore> pStore = R2Install_OpenVpk(mapVpk);

	std::vector<uint8> vecBsp;
	R2Sha256_t sourceHash = {};
	const char* pszCache = "off";
	uint64 nReadMs = 0;
	uint64 nDowngradeMs = 0;

	try
	{
		if (!pStore)
			throw std::runtime_error("the Titanfall 2 install has no readable '" + VPK_PathToString(mapVpk.filename()) + "'");

		const std::filesystem::path cacheFile = R2Map_CacheFile(svMap, mapVpk);
		if (!cacheFile.empty())
			pszCache = "miss";

		if (!cacheFile.empty() && R2Map_LoadCache(cacheFile, vecBsp, sourceHash))
		{
			pszCache = "hit";
		}
		else
		{
			// The entity text decides which light environment the converted map keeps.
			const int nLightEnvironment = R2Map_DefaultLightEnvironment(svMap, CPackedStoreFile::ReadAll(pStore, "maps/" + svMap + R2BSP_ENTITY_SUFFIXES[0]));
			const std::vector<float> vecDynamicCasters = R2Map_DynamicShadowCasters(svMap, CPackedStoreFile::ReadAll(pStore, "maps/" + svMap + R2BSP_ENTITY_SUFFIXES[2]));
			const FileBytes_t pSource = CPackedStoreFile::ReadAll(pStore, "maps/" + svMap + ".bsp");
			if (!pSource || pSource->size() < sizeof(rtech::bsp::HeaderDisk))
				throw std::runtime_error("maps/" + svMap + ".bsp is not in " + VPK_PathToString(mapVpk.filename()));

			uint32 nIdent, nVersion;
			memcpy(&nIdent, pSource->data(), sizeof(nIdent));
			memcpy(&nVersion, pSource->data() + sizeof(nIdent), sizeof(nVersion));
			if (nIdent != R2MAP_BSP_IDENT || nVersion != R2MAP_SOURCE_VERSION)
				throw std::runtime_error("maps/" + svMap + ".bsp is not an rBSP version 37 file");

			sourceHash = R2Cache_Sha256(pSource->data(), pSource->size());
			nReadMs = static_cast<uint64>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count());

			// The world materials are known from the source BSP: convert them
			// while bspdown runs.
			if (!IsDedicated())
				CMaterialSystem::PrefetchR2Map(svMap, pSource, true);

			bspdown::Report report;
			const auto downgradeStarted = std::chrono::steady_clock::now();
			vecBsp = bspdown::DowngradeBsp(pSource->data(), pSource->size(), R2Map_ConverterOptions(svMap, nLightEnvironment, vecDynamicCasters), &report);
			for (const std::string& svLine : report.lines)
				if (svLine.find("[rule 20] environments") != std::string::npos || svLine.find("[rule 20] note: light environment") != std::string::npos
					|| svLine.find("[rule 20] level info") != std::string::npos || svLine.find("[rule 17] csm rebase: chose") != std::string::npos
					|| svLine.find("[rule 20h]") != std::string::npos || svLine.find("[rule 20g]") != std::string::npos
					|| svLine.find("[rule 20f] RTL bake (") != std::string::npos || svLine.find("[rule 20] real-time lights (0x69)") != std::string::npos)
					Msg(eDLL_T::FS, "R2 map %s: bspdown %s\n", svMap.c_str(), svLine.c_str());
			nDowngradeMs = static_cast<uint64>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - downgradeStarted).count());
			if (vecBsp.size() < sizeof(rtech::bsp::HeaderDisk))
				throw std::runtime_error("bspdown produced no BSP");

			R2Map_QueueCacheStore(cacheFile, sourceHash, vecBsp);
		}

		R2EntityPartitions_t sourcePartitions;
		for (size_t i = 0; i < R2BSP_ENTITY_PARTITIONS; ++i)
			sourcePartitions[i] = CPackedStoreFile::ReadAll(pStore, "maps/" + svMap + R2BSP_ENTITY_SUFFIXES[i]);

		R2EntityPartitions_t partitions;
		Mod_RewriteR2Entities(svMap, vecBsp, sourcePartitions, partitions);
		Mod_ApplyR2PhysicsPatch(svMap, sourceHash, vecBsp);
		if (partitions[3])
		{
			if (FileBytes_t pSound = Soundscape_RewriteR2Entities(svMap, partitions[3]))
				partitions[3] = std::move(pSound);
		}

		rtech::bsp::PakfileIndex pakfile;
		if (!rtech::bsp::IndexPakfile(vecBsp, pakfile, &FileSystem_NormalizeRelativePath))
			Warning(eDLL_T::ENGINE, "R2 map loader: the pakfile lump of %s is not a store-only zip; its cubemaps and patch materials are missing\n", svMap.c_str());

		const FileBytes_t pBsp = std::make_shared<const std::vector<uint8>>(std::move(vecBsp));
		const uint64 nTotalMs = static_cast<uint64>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count());

		std::string svEntities;
		for (size_t i = 0; i < R2BSP_ENTITY_PARTITIONS; ++i)
		{
			if (!partitions[i])
				continue;
			if (!svEntities.empty())
				svEntities.push_back(',');
			svEntities.append(R2BSP_ENTITY_SUFFIXES[i] + 1, strlen(R2BSP_ENTITY_SUFFIXES[i]) - 1);
		}
		Msg(eDLL_T::ENGINE, "R2 map served map=%s bsp=maps/%s.bsp entities=%s bytes=%zu bsp-cache=%s read+sha-ms=%llu bspdown-ms=%llu total-ms=%llu source-sha256=%s\n",
			svMap.c_str(), svMap.c_str(), svEntities.empty() ? "none" : svEntities.c_str(), pBsp->size(), pszCache,
			static_cast<unsigned long long>(nReadMs), static_cast<unsigned long long>(nDowngradeMs), static_cast<unsigned long long>(nTotalMs),
			R2Cache_HexDigest(sourceHash).c_str());

		// Before the BSP is handed out: the engine's first model request must already find the claims.
		MDLCache_ClaimR2Map(svMap, pBsp);

		{
			std::lock_guard<std::mutex> lock(pState->m_Mutex);
			pState->m_pBsp = pBsp;
			pState->m_Partitions = partitions;
			pState->m_Pakfile = std::move(pakfile);
			pState->m_SourceHash = sourceHash;
			pState->m_bConverting = false;
		}
		pState->m_Ready.notify_all();

		if (!IsDedicated())
			CMaterialSystem::PrefetchR2Map(svMap, pBsp, false);
		MDLCache_PrefetchR2Map(svMap, pBsp);
		return true;
	}
	catch (const std::exception& e)
	{
		Warning(eDLL_T::ENGINE, "R2 map loader: conversion of %s failed: %s\n", svMap.c_str(), e.what());
	}

	{
		std::lock_guard<std::mutex> lock(pState->m_Mutex);
		pState->m_bFailed = true;
		pState->m_bConverting = false;
	}
	pState->m_Ready.notify_all();
	return false;
}

enum class R2MapFileKind { Bsp, Entity, AiGraph };

struct R2MapRequest_t
{
	std::string m_svMap;
	R2MapFileKind m_eKind;
	size_t m_nPartition;
};

static bool Mod_ParseR2MapFile(const std::string_view svPath, R2MapRequest_t& request)
{
	constexpr std::string_view svGraphs = "maps/graphs/";
	constexpr std::string_view svMaps = "maps/";
	if (svPath.starts_with(svGraphs))
	{
		if (svPath.size() <= svGraphs.size() + 4 || !svPath.ends_with(".ain"))
			return false;
		request = { std::string(svPath.substr(svGraphs.size(), svPath.size() - svGraphs.size() - 4)), R2MapFileKind::AiGraph, 0 };
		return CModelLoader::IsTitanfall2Map(request.m_svMap.c_str());
	}
	if (!svPath.starts_with(svMaps))
		return false;
	const std::string_view svFile = svPath.substr(svMaps.size());
	if (svFile.find('/') != std::string_view::npos)
		return false;
	if (svFile.size() > 4 && svFile.ends_with(".bsp"))
	{
		request = { std::string(svFile.substr(0, svFile.size() - 4)), R2MapFileKind::Bsp, 0 };
		return CModelLoader::IsTitanfall2Map(request.m_svMap.c_str());
	}
	for (size_t i = 0; i < R2BSP_ENTITY_PARTITIONS; ++i)
	{
		const std::string_view svSuffix(R2BSP_ENTITY_SUFFIXES[i]);
		if (svFile.size() > svSuffix.size() && svFile.ends_with(svSuffix))
		{
			request = { std::string(svFile.substr(0, svFile.size() - svSuffix.size())), R2MapFileKind::Entity, i };
			return CModelLoader::IsTitanfall2Map(request.m_svMap.c_str());
		}
	}
	return false;
}

bool CModelLoader::HasR2MapFile(const std::string_view svPath)
{
	R2MapRequest_t request;
	if (!Mod_ParseR2MapFile(svPath, request))
		return false;
	// Map enumeration must not convert every BSP.
	if (request.m_eKind == R2MapFileKind::Bsp)
	{
		const auto pStore = R2Install_OpenVpk(R2Install_GetMapVpk(request.m_svMap));
		return pStore && pStore->HasFile(std::string(svPath).c_str());
	}
	return ReadR2MapFile(svPath) != nullptr;
}

FileBytes_t CModelLoader::ReadR2MapFile(const std::string_view svPath)
{
	R2MapRequest_t request;
	if (!Mod_ParseR2MapFile(svPath, request) || R2Install_GetMapVpk(request.m_svMap).empty())
		return nullptr;
	Mod_SetR2MapName(request.m_svMap);
	const auto pState = R2Map_GetState(request.m_svMap);
	if (!R2Map_Convert(pState))
		return nullptr;
	std::lock_guard<std::mutex> lock(pState->m_Mutex);
	switch (request.m_eKind)
	{
	case R2MapFileKind::Bsp:
		return pState->m_pBsp;
	case R2MapFileKind::Entity:
		return pState->m_Partitions[request.m_nPartition];
	case R2MapFileKind::AiGraph:
		if (!pState->m_bAiGraphTried)
		{
			int32 nRevision;
			memcpy(&nRevision, pState->m_pBsp->data() + offsetof(rtech::bsp::HeaderDisk, revision), sizeof(nRevision));
			pState->m_pAiGraph = Mod_ReadR2AiGraph(pState->m_svName, pState->m_SourceHash, nRevision);
			pState->m_bAiGraphTried = true;
		}
		return pState->m_pAiGraph;
	}
	return nullptr;
}

void CModelLoader::FindR2Maps(const std::string_view svDirectory, const std::string_view svPattern, std::vector<std::string>& vecFiles)
{
	if (svDirectory != "maps")
		return;
	for (const char* pszMap : s_pszTitanfall2Maps)
	{
		const std::string svName = std::string(pszMap) + ".bsp";
		if (VPK_WildcardMatch(svPattern, svName) && !R2Install_GetMapVpk(pszMap).empty())
			vecFiles.push_back(svName);
	}
}

FileBytes_t CModelLoader::ReadR2MapMaterial(const std::string_view svPath)
{
	const std::string svMap = GetR2MapName();
	if (svMap.empty())
		return nullptr;

	// Loose VMT/VTF/colour-correction files in the map VPK precede the BSP pak.
	if (svPath.ends_with(".vmt") || svPath.ends_with(".vtf") || svPath.ends_with(".raw"))
	{
		const auto pStore = R2Install_OpenVpk(R2Install_GetMapVpk(svMap));
		constexpr std::string_view svModelPrefix = "materials/r2m/";
		const bool bModelMaterial = svPath.starts_with(svModelPrefix) && svPath.size() > svModelPrefix.size() + 4 && svPath.ends_with(".vmt");
		const std::string svPackPath = bModelMaterial ? "materials/" + std::string(svPath.substr(svModelPrefix.size())) : std::string(svPath);
		if (FileBytes_t pData = CPackedStoreFile::ReadAll(pStore, svPackPath))
		{
			if (bModelMaterial)
			{
				std::string svText(pData->begin(), pData->end());
				constexpr std::string_view svWorld = "\"LightmappedGeneric\"";
				const size_t nAt = svText.find(svWorld);
				if (nAt != std::string::npos && svText.find('{') > nAt)
				{
					svText.replace(nAt, svWorld.size(), "\"VertexLitGeneric\"");
					pData = std::make_shared<const std::vector<uint8>>(svText.begin(), svText.end());
				}
			}
			static std::atomic<bool> s_bPackLogged{ false };
			if (!s_bPackLogged.exchange(true))
				Msg(eDLL_T::ENGINE, "R2 map pack served first material file path=%s pack=%s bytes=%zu\n",
					std::string(svPath).c_str(), svPackPath.c_str(), pData->size());
			return pData;
		}
	}

	const auto pState = R2Map_GetState(svMap);
	FileBytes_t pBsp;
	std::pair<size_t, size_t> entry;
	{
		std::lock_guard<std::mutex> lock(pState->m_Mutex);
		if (!pState->m_pBsp)
			return nullptr;
		const auto found = pState->m_Pakfile.find(std::string(svPath));
		if (found == pState->m_Pakfile.end())
			return nullptr;
		pBsp = pState->m_pBsp;
		entry = found->second;
	}
	static std::atomic<bool> s_bPakLogged{ false };
	if (!s_bPakLogged.exchange(true))
		Msg(eDLL_T::ENGINE, "R2 map pakfile served first file path=%s bytes=%zu\n", std::string(svPath).c_str(), entry.second);
	return std::make_shared<const std::vector<uint8>>(pBsp->begin() + entry.first, pBsp->begin() + entry.first + entry.second);
}

//-----------------------------------------------------------------------------
// BSP map-load memory-safety guards (entity partitions, tricoll hunk wrap and
// mesh material sort sprintf).
//-----------------------------------------------------------------------------
static void* (*v_CMapLoadHelper_Ctor)(void* pHelper, int nLump);
static int (*v_Mod_Sprintf)(char* pBuffer, const char* pszFormat, ...);
static CMemory g_pModLoadMeshesA_SprintfRet;
static CMemory g_pModLoadMeshesB_SprintfRet;

class CSecMapLumpGuard
{
public:
	explicit CSecMapLumpGuard(const int nLump)
	{
		memset(m_Storage, 0, sizeof(m_Storage));
		if (v_CMapLoadHelper_Ctor)
			v_CMapLoadHelper_Ctor(m_Storage, nLump);
	}
	~CSecMapLumpGuard()
	{
		void* const pRaw = *reinterpret_cast<void* const*>(m_Storage + 16);
		if (pRaw && g_pFullFileSystem)
			g_pFullFileSystem->FreeOptimalReadBuffer(pRaw);
	}
	CSecMapLumpGuard(const CSecMapLumpGuard&) = delete;
	CSecMapLumpGuard& operator=(const CSecMapLumpGuard&) = delete;

	int Size() const { return *reinterpret_cast<const int*>(m_Storage + 0); }
	const uint8* Data() const { return *reinterpret_cast<const uint8* const*>(m_Storage + 24); }

private:
	alignas(16) uint8 m_Storage[0x140];
};

static bool BSP_ValidateEntityPartitionsLump()
{
	CSecMapLumpGuard lump(24);
	const int nSize = lump.Size();
	const uint8* const pData = lump.Data();
	if (nSize < 2 || !pData)
		return true;

	uint16 nMagic = 0;
	memcpy(&nMagic, pData, sizeof(nMagic));
	if (nMagic != 0x3130) // "01"
		return true;

	const uint8* pCur = pData + 2;
	const uint8* const pEnd = pData + nSize;
	while (pCur < pEnd)
	{
		while (pCur < pEnd && *pCur == ' ')
			++pCur;
		const uint8* const pTok = pCur;
		while (pCur < pEnd && *pCur != ' ')
			++pCur;
		const size_t nTokLen = static_cast<size_t>(pCur - pTok);
		if (nTokLen == 0 || *pTok == '*')
			continue;

		// LoadEntityPartitions copies each space-delimited span into a 320-byte
		// stack buffer (memmove) and formats "%s_%s.ent" into a 272-byte buffer.
		if (nTokLen >= 256)
		{
			Sec_Refused("bsp_entity_partitions", "BSP lump 24 entity partition token length %zu >= 256", nTokLen);
			return false;
		}
		for (size_t i = 0; i < nTokLen; ++i)
		{
			const uint8 c = pTok[i];
			// Lump 24 is NUL-terminated in stock BSPs; "%s" stops at the first NUL.
			if (c == '\0')
				break;
			if (c < 0x20 || c == '/' || c == '\\' || c == ':' || (c == '.' && i + 1 < nTokLen && pTok[i + 1] == '.'))
			{
				Sec_Refused("bsp_entity_partitions", "BSP lump 24 entity partition token contains invalid path byte 0x%02X", c);
				return false;
			}
		}
	}
	return true;
}

static bool BSP_ValidateTriCollLumps()
{
	CSecMapLumpGuard trisLump(66);
	CSecMapLumpGuard nodesLump(68);
	CSecMapLumpGuard hdrLump(69);
	CSecMapLumpGuard bevelStartsLump(96);
	CSecMapLumpGuard bevelIdxLump(97);

	const int nHdrBytes = hdrLump.Size();
	if (nHdrBytes <= 0 || (nHdrBytes % 44) != 0)
		return true;

	const uint8* const pHdrData = hdrLump.Data();
	if (!pHdrData)
		return true;

	const uint64 nHeaders = static_cast<uint64>(nHdrBytes) / 44ULL;
	const uint64 nTriCount = trisLump.Size() > 0 ? static_cast<uint64>(trisLump.Size()) / 4ULL : 0ULL;
	const uint64 nNodeCount = nodesLump.Size() > 0 ? static_cast<uint64>(nodesLump.Size()) / 16ULL : 0ULL;
	const uint64 nBevelStartCount = bevelStartsLump.Size() > 0 ? static_cast<uint64>(bevelStartsLump.Size()) / 2ULL : 0ULL;
	const uint64 nBevelIdxBytes = bevelIdxLump.Size() > 0 ? static_cast<uint64>(bevelIdxLump.Size()) : 0ULL;

	constexpr uint64 TRICOLL_MAX_HUNK_BYTES = 0x20000000ULL; // 512 MiB; prevents 32-bit wrap
	uint64 nTotalBytes = ((8ULL * nHeaders) + 15ULL) & ~15ULL;

	for (uint64 i = 0; i < nHeaders; ++i)
	{
		const uint8* const pHdr = pHdrData + i * 44ULL;
		uint16 nNumTris = 0;
		uint16 nNumBevelIndices = 0;
		uint32 nTriStart = 0;
		uint32 nNodeStart = 0;
		uint32 nBevelIdxStart = 0;
		memcpy(&nNumTris, pHdr + 8, sizeof(nNumTris));
		memcpy(&nNumBevelIndices, pHdr + 10, sizeof(nNumBevelIndices));
		memcpy(&nTriStart, pHdr + 16, sizeof(nTriStart));
		memcpy(&nNodeStart, pHdr + 20, sizeof(nNodeStart));
		memcpy(&nBevelIdxStart, pHdr + 24, sizeof(nBevelIdxStart));

		const uint64 nNodes = nNumTris > 3u
			? (4ULL * static_cast<uint64>((static_cast<int>(nNumTris - (static_cast<uint32>(nNumTris) + 3u) % 6u + 5u)) / 2) - 4ULL) / 3ULL
			: 0ULL;
		const uint64 nBevelBytes = ((10ULL * static_cast<uint64>(nNumBevelIndices) + 31ULL) >> 3) & 0x3FFFCULL;

		if (static_cast<uint64>(nNodeStart) + nNodes > nNodeCount
			|| static_cast<uint64>(nTriStart) + nNumTris > nTriCount
			|| static_cast<uint64>(nTriStart) + nNumTris > nBevelStartCount
			|| 4ULL * static_cast<uint64>(nBevelIdxStart) + nBevelBytes > nBevelIdxBytes)
		{
			Sec_Refused("bsp_tricoll_bounds", "BSP tricoll header %llu references data past lump bounds",
				static_cast<unsigned long long>(i));
			return false;
		}

		const uint64 nEntryBytes = ((16ULL * nNodes + 15ULL) & ~15ULL)
			+ ((((2ULL * nNumTris + 3ULL) & ~3ULL) + nBevelBytes + 4ULL * nNumTris + 15ULL) & 0xFFFF0ULL)
			+ 32ULL;
		nTotalBytes += nEntryBytes;
		if (nTotalBytes > TRICOLL_MAX_HUNK_BYTES)
		{
			Sec_Refused("bsp_tricoll_bounds", "BSP tricoll hunk allocation %llu exceeds safe limit",
				static_cast<unsigned long long>(nTotalBytes));
			return false;
		}
	}

	return true;
}

static int Mod_Sprintf_Hook(char* pBuffer, const char* pszFormat, ...)
{
	const void* const pRet = _ReturnAddress();
	const bool bMeshSortCaller =
		(g_pModLoadMeshesA_SprintfRet && pRet == g_pModLoadMeshesA_SprintfRet.RCast<const void*>()) ||
		(g_pModLoadMeshesB_SprintfRet && pRet == g_pModLoadMeshesB_SprintfRet.RCast<const void*>());

	constexpr size_t MOD_MESH_MATERIAL_NAME_BUDGET = 512;
	const size_t nLimit = (bMeshSortCaller && !Sec_GuardDisabled("bsp_mesh_sprintf"))
		? MOD_MESH_MATERIAL_NAME_BUDGET
		: static_cast<size_t>(INT_MAX);

	va_list args;
	va_start(args, pszFormat);
	const int nWritten = vsnprintf(pBuffer, nLimit, pszFormat, args);
	va_end(args);
	return nWritten < 0 ? -1 : nWritten;
}

ON_DLL_LOAD("engine.dll", VSecBspLoadBindings, [](CModule&)
{
	Module_CheckedRVA(g_EngineDll, 0xE0370, "40 53 57 48 83 EC 48 48 8B 05 02 5E 99 02 48 8B D9 48 63 FA 48 8D 0D F5").GetPtr(v_CMapLoadHelper_Ctor);
	g_pModLoadMeshesA_SprintfRet = Module_CheckedRVA(g_EngineDll, 0xEB624, "E8 57 B1 F7 FF 48 8D 9D D0 01 00 00").Offset(5);
	g_pModLoadMeshesB_SprintfRet = Module_CheckedRVA(g_EngineDll, 0xEBD14, "E8 67 AA F7 FF 48 8D 9D D0 01 00 00").Offset(5);
});

DECLARE_HOOK(BSP_LoadEntityPartitions,
	"engine.dll + 0x1671D0 : 48 89 4C 24 08 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 00 FB FF FF",
	[](auto& hook, void* pBsp) -> int64
{
	HostTransition_ProfileMark("entity-partitions-begin");
	const int64 nResult = [&]() -> int64
	{
		if (!Sec_GuardDisabled("bsp_entity_partitions") && !BSP_ValidateEntityPartitionsLump())
		{
			v_Host_Error("LoadEntityPartitions: invalid entity partition lump\n");
			return 0;
		}
		return hook.Original(pBsp);
	}();
	HostTransition_ProfileMark("entity-partitions-end");
	return nResult;
});

DECLARE_HOOK(BSP_CollisionLoadTriColl,
	"engine.dll + 0x166C90 : 48 89 4C 24 08 53 55 56 57 41 54 41 55 41 56 41 57 48 81 EC 98 06 00 00",
	[](auto& hook, void* pBsp) -> void*
{
	HostTransition_ProfileMark("collision-load-begin");
	void* const pResult = [&]() -> void*
	{
		if (!Sec_GuardDisabled("bsp_tricoll_bounds") && !BSP_ValidateTriCollLumps())
		{
			v_Host_Error("CollisionBSPData_LoadTriColl: malformed collision lump\n");
			return nullptr;
		}
		return hook.Original(pBsp);
	}();
	HostTransition_ProfileMark("collision-load-end");
	return pResult;
});

DECLARE_HOOK(BSP_Mod_Sprintf,
	"engine.dll + 0x66780 : 48 89 54 24 10 4C 89 44 24 18 4C 89 4C 24 20 53 56 57 48 83 EC 30 48 8B",
	&v_Mod_Sprintf, static_cast<decltype(v_Mod_Sprintf)>(&Mod_Sprintf_Hook));
