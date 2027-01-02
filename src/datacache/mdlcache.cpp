//=============================================================================//
//
// Purpose: Studio sequence ordering, converted R2 model selection, coherent
//          companion caching and static-prop claims at the filesystem bridge.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "studio.h"
#include "filesystem/vpkmount.h"
#include "datacache/model_sequence_order.h"
#include "datacache/mdlcache.h"
#include "engine/modelloader.h"
#include "materialsystem/cmaterialsystem.h"
#include "filesystem/basefilesystem.h"
#include "filesystem/titanfall2_install.h"
#include "filesystem/r2cache.h"
#include "vpklib/packedstore.h"
#include "datacache/model_convert.h"
#include "datacache/modelcache_blob.h"
#include "rtech/bsp/sprp.h"

#include <chrono>
#include <condition_variable>
#include <span>
#include <unordered_set>

namespace modelconv = r2port::modelconv;

namespace
{
// TFO datacache.dll uses a CRITICAL_SECTION here, not the fast mutex
// in the public studio.h virtualmodel_t. The group and sequence ABIs match.
struct NativeVirtualModel_t
{
	CRITICAL_SECTION lock;
	CUtlVector<virtualsequence_t> sequences;
	CUtlVector<virtualgeneric_t> animations, attachments, poses;
	CUtlVector<virtualgroup_t> groups;
	CUtlVector<virtualgeneric_t> nodes, ikLocks;
	CUtlVector<unsigned short> autoplay;
};
static_assert(sizeof(virtualsequence_t) == 16 && sizeof(virtualgroup_t) == 232);
static_assert(offsetof(virtualgroup_t, masterSeq) == 72);
static_assert(offsetof(NativeVirtualModel_t, sequences) == 40);
static_assert(offsetof(NativeVirtualModel_t, groups) == 168);
static_assert(offsetof(NativeVirtualModel_t, autoplay) == 264);
static_assert(sizeof(NativeVirtualModel_t) == 296);

static void* s_pModelCache;
static const char* (*s_GetModelName)(void*, MDLHandle_t);
}

ON_DLL_LOAD("datacache.dll", VModelSequenceBindings, [](CModule& module)
{
	// Use the cache that AppendModels itself passes to FindMDL.
	s_pModelCache = Module_CheckedRVA(module, 0x126A5, "48 8D 0D 54 AF 06 00 E8").ResolveRelativeAddress(3, 7).RCast<void*>();
	Module_CheckedRVA(module, 0x9B80, "B8 FF FF 00 00 4C 8B C1 66 3B D0 75 08").GetPtr(s_GetModelName);
});

// AppendModels recurses for each $includemodel. Only the root sees the
// complete table. Keep its recursive lock until every mapping agrees, on
// both client and server, before the first lookup can cache a sequence ID.
DECLARE_HOOK(VirtualModel_AppendModels,
	"datacache.dll + 0x12540 : 4C 89 44 24 18 53 55 56 57 48 81 EC 48 04 00 00 48 C7 44 24 28 FE FF FF FF",
	[](auto& hook, NativeVirtualModel_t* model, int group, const studiohdr_t* header) -> void
{
	if (group != 0)
		return hook.Original(model, group, header);

	EnterCriticalSection(&model->lock);
	hook.Original(model, group, header);
	if (const auto base = VPKMount_GetBase())
	{
		model_sequence_order::OrderModelSequences(
			std::span(model->sequences.Base(), model->sequences.Count()),
			std::span(model->groups.Base(), model->groups.Count()),
			std::span(model->autoplay.Base(), model->autoplay.Count()),
			[&](const virtualgroup_t& entry)
			{
				return base->HasFile(s_GetModelName(s_pModelCache, VoidPtrToMDLHandle(entry.cache)));
			});
	}
	LeaveCriticalSection(&model->lock);
});

namespace
{
// Cache revision 2 adds overlay fade alpha; 3 prefers map-claimed R2 props over R1.
constexpr char R2MODEL_CACHE_REVISION[] = "3";

struct R2ModelEntry_t
{
	bool m_bDone = false;
	std::shared_ptr<const R2ModelSet_t> m_pSet; // null: not an R2 model, R1 owns it, or the conversion failed
};

static std::string R2Model_Lower(std::string svValue)
{
	for (char& c : svValue)
		c = c == '\\' ? '/' : static_cast<char>(tolower(static_cast<unsigned char>(c)));
	return svValue;
}

static bool R2Model_Parse(const std::string_view svPath, std::string& svStem, ER2ModelFile& eKind)
{
	constexpr std::string_view svPrefix = "models/";
	if (svPath.size() <= svPrefix.size() + 4 || svPath.compare(0, svPrefix.size(), svPrefix) != 0)
		return false;

	static const std::pair<std::string_view, ER2ModelFile> s_Suffixes[] =
	{
		{ ".dx11.vtx", ER2ModelFile::Vtx }, { ".vtx", ER2ModelFile::Vtx }, { ".mdl", ER2ModelFile::Mdl },
		{ ".vvd", ER2ModelFile::Vvd }, { ".phy", ER2ModelFile::Phy }, { ".vvc", ER2ModelFile::Vvc },
	};
	for (const auto& [svSuffix, eSuffixKind] : s_Suffixes)
	{
		if (svPath.size() > svSuffix.size() && svPath.compare(svPath.size() - svSuffix.size(), svSuffix.size(), svSuffix) == 0)
		{
			svStem.assign(svPath.substr(0, svPath.size() - svSuffix.size()));
			eKind = eSuffixKind;
			return true;
		}
	}
	return false;
}


// Every models/...mdl token of an entity text.
static void R2Model_EntityModelNames(const std::vector<uint8>& vecText, std::vector<std::string>& vecNames)
{
	const std::string_view svText(reinterpret_cast<const char*>(vecText.data()), vecText.size());
	const auto isStop = [](const char c) { return c == '"' || c == '\n' || c == '\r' || c == '\0' || c == ' ' || c == '\t'; };

	for (size_t nAt = 0; nAt + 7 < svText.size(); ++nAt)
	{
		if (_strnicmp(svText.data() + nAt, "models", 6) != 0 || (svText[nAt + 6] != '/' && svText[nAt + 6] != '\\'))
			continue;
		if (nAt && !isStop(svText[nAt - 1]))
			continue;

		size_t nEnd = nAt;
		while (nEnd < svText.size() && !isStop(svText[nEnd]))
			++nEnd;
		const std::string svName = R2Model_Lower(std::string(svText.substr(nAt, nEnd - nAt)));
		if (svName.size() > 4 && svName.compare(svName.size() - 4, 4, ".mdl") == 0)
			vecNames.push_back(svName);
		nAt = nEnd;
	}
}

struct R2ModelPackage_t
{
	std::shared_ptr<const CPackedStore> m_pStore;
	std::string m_svSignature;
};

static bool R2Model_IsClaimedLocked(const std::string& svMap, const std::string& svStem);
static std::vector<R2ModelPackage_t> R2Model_RefreshLocked();
static std::shared_ptr<const R2ModelSet_t> R2Model_GetSet(const std::string& svStem);
static std::filesystem::path R2Model_BlobPath(const R2ModelPackage_t& package, const std::string& svStem);
static std::shared_ptr<const R2ModelSet_t> R2Model_LoadBlob(const std::filesystem::path& file, bool& bFailed);
static void R2Model_StoreBlob(const std::filesystem::path& file, const R2ModelSet_t* pSet);
static std::shared_ptr<const R2ModelSet_t> R2Model_Build(const std::string& svStem, const std::vector<R2ModelPackage_t>& vecPackages, const bool bClaimed);

static std::mutex s_R2ModelMutex;
static std::condition_variable s_R2ModelEntryDone;
static std::string s_svR2ModelMap;
static std::vector<R2ModelPackage_t> s_vecR2ModelPackages;
static std::unordered_map<std::string, std::shared_ptr<R2ModelEntry_t>> s_R2ModelEntries;
// The models of the claimed map's static props (stems), set before its BSP is handed out.
static std::unordered_map<std::string, std::unordered_set<std::string>> s_R2ModelClaimsByMap;

static std::atomic<bool> s_bR2ModelLoggedServed{ false };
static std::atomic<uint64> s_nR2ModelConverted{ 0 };
static std::atomic<uint64> s_nR2ModelDiskHits{ 0 };
static std::atomic<uint64> s_nR2ModelFailed{ 0 };
static std::atomic<uint64> s_nR2ModelAbsent{ 0 };
static std::atomic<uint64> s_nR2ModelR1Owned{ 0 };
static std::atomic<uint64> s_nR2ModelR1Replaced{ 0 };
static std::atomic<uint64> s_nR2ModelFilesServed{ 0 };
static std::atomic<uint64> s_nR2ModelConvertUs{ 0 };

static bool R2Model_Enabled()
{
	static const bool bEnabled = []()
	{
		char szDisabled[8] = {};
		if (GetEnvironmentVariableA("R1DELTA_R2PORT_NO_MODELS", szDisabled, sizeof(szDisabled)) && szDisabled[0] == '1')
		{
			Msg(eDLL_T::ENGINE, "R2 models off (R1DELTA_R2PORT_NO_MODELS=1)\n");
			return false;
		}
		if (!R2Cache_GetRoot().empty())
			R2Cache_RemoveStale(R2Cache_GetRoot() / "models", std::string(R2MODEL_CACHE_REVISION) + "-" + R2Cache_GetBuildKey() + "-");
		return true;
	}();
	return bEnabled;
}

bool R2Model_IsClaimedLocked(const std::string& svMap, const std::string& svStem)
{
	const auto found = s_R2ModelClaimsByMap.find(svMap);
	return found != s_R2ModelClaimsByMap.end() && found->second.count(svStem) != 0;
}


// The archives the active map's models come from; a map change drops the
// converted models of the previous one.
std::vector<R2ModelPackage_t> R2Model_RefreshLocked()
{
	const std::string svMap = CModelLoader::GetR2MapName();
	if (svMap != s_svR2ModelMap)
	{
		s_svR2ModelMap = svMap;
		s_R2ModelEntries.clear();
		s_vecR2ModelPackages.clear();
		if (!svMap.empty())
		{
			for (const std::filesystem::path& vpk : { R2Install_GetMapVpk(svMap), R2Install_GetCommonVpk("englishclient_mp_common.bsp.pak000_dir.vpk") })
			{
				if (const std::shared_ptr<const CPackedStore> pStore = R2Install_OpenVpk(vpk))
					s_vecR2ModelPackages.push_back({ pStore, R2Cache_FileSignature(vpk) });
			}
		}
	}
	return s_vecR2ModelPackages;
}

std::shared_ptr<const R2ModelSet_t> R2Model_GetSet(const std::string& svStem)
{
	std::shared_ptr<R2ModelEntry_t> pEntry;
	std::vector<R2ModelPackage_t> vecPackages;
	bool bClaimed = false;
	{
		std::unique_lock<std::mutex> lock(s_R2ModelMutex);
		vecPackages = R2Model_RefreshLocked();
		if (vecPackages.empty())
			return nullptr;

		bClaimed = R2Model_IsClaimedLocked(s_svR2ModelMap, svStem);
		const auto found = s_R2ModelEntries.find(svStem);
		if (found != s_R2ModelEntries.end())
		{
			pEntry = found->second;
			s_R2ModelEntryDone.wait(lock, [&]() { return pEntry->m_bDone; });
			return pEntry->m_pSet;
		}
		pEntry = std::make_shared<R2ModelEntry_t>();
		s_R2ModelEntries.emplace(svStem, pEntry);
	}

	std::shared_ptr<const R2ModelSet_t> pSet;
	try
	{
		pSet = R2Model_Build(svStem, vecPackages, bClaimed);
	}
	catch (const std::exception& e)
	{
		s_nR2ModelFailed.fetch_add(1, std::memory_order_relaxed);
		Msg(eDLL_T::ENGINE, "R2 model cache could not convert %s.mdl: %s\n", svStem.c_str(), e.what());
	}

	{
		std::lock_guard<std::mutex> lock(s_R2ModelMutex);
		pEntry->m_pSet = pSet;
		pEntry->m_bDone = true;
	}
	s_R2ModelEntryDone.notify_all();
	return pSet;
}

std::filesystem::path R2Model_BlobPath(const R2ModelPackage_t& package, const std::string& svStem)
{
	const std::filesystem::path& root = R2Cache_GetRoot();
	if (root.empty())
		return {};
	const std::string svSignature = R2Cache_HexDigest(R2Cache_Sha256(package.m_svSignature.data(), package.m_svSignature.size())).substr(0, 16);
	return root / "models" / (std::string(R2MODEL_CACHE_REVISION) + "-" + R2Cache_GetBuildKey() + "-" + svSignature) / (svStem + ".r1m");
}

std::shared_ptr<const R2ModelSet_t> R2Model_LoadBlob(const std::filesystem::path& file, bool& bFailed)
{
	bFailed = false;
	std::vector<uint8> blob;
	if (!R2Cache_Load(file, blob))
		return nullptr;
	return R2Model_DecodeBlob(blob, bFailed);
}

void R2Model_StoreBlob(const std::filesystem::path& file, const R2ModelSet_t* pSet)
{
	if (file.empty())
		return;
	const std::vector<uint8> blob = R2Model_EncodeBlob(pSet);
	R2Cache_Store(file, blob.data(), blob.size());
}


std::shared_ptr<const R2ModelSet_t> R2Model_Build(const std::string& svStem, const std::vector<R2ModelPackage_t>& vecPackages, const bool bClaimed)
{
	const std::string svMdl = svStem + ".mdl";
	const R2ModelPackage_t* pSource = nullptr;
	for (const R2ModelPackage_t& package : vecPackages)
	{
		if (package.m_pStore->HasFile(svMdl.c_str()))
		{
			pSource = &package;
			break;
		}
	}
	if (!pSource)
	{
		s_nR2ModelAbsent.fetch_add(1, std::memory_order_relaxed);
		return nullptr;
	}

	const bool bR1Has = FileSystem_NativeFileExists(svMdl.c_str());
	if (bR1Has && !bClaimed)
	{
		s_nR2ModelR1Owned.fetch_add(1, std::memory_order_relaxed);
		return nullptr;
	}
	if (bR1Has)
		s_nR2ModelR1Replaced.fetch_add(1, std::memory_order_relaxed);

	const auto started = std::chrono::steady_clock::now();
	const std::filesystem::path blobPath = R2Model_BlobPath(*pSource, svStem);
	bool bCachedFailure = false;
	if (std::shared_ptr<const R2ModelSet_t> pCached = R2Model_LoadBlob(blobPath, bCachedFailure))
	{
		s_nR2ModelDiskHits.fetch_add(1, std::memory_order_relaxed);
		return pCached;
	}
	if (bCachedFailure)
	{
		s_nR2ModelDiskHits.fetch_add(1, std::memory_order_relaxed);
		s_nR2ModelFailed.fetch_add(1, std::memory_order_relaxed);
		return nullptr;
	}

	const FileBytes_t pSourceMdl = CPackedStoreFile::ReadAll(pSource->m_pStore, svMdl);
	if (!pSourceMdl)
		throw std::runtime_error("the R2 MDL could not be read from its VPK");

	modelconv::ModelInput input;
	input.mdl = std::span<const uint8>(pSourceMdl->data(), pSourceMdl->size());
	input.fadeMaterial = [](const std::string& svMaterial, modelconv::FadeMask& fade) {
		return CMaterialSystem::GetR2FadeMask(svMaterial, fade.ramp, fade.plane, fade.width, fade.height);
	};
	modelconv::ModelOutput output;
	auto pSet = std::make_shared<R2ModelSet_t>();
	std::string svError;
	if (!modelconv::ConvertModelR2ToR1(input, output, svError) || !modelconv::VerifyModelR1(output, svError)
		|| !modelconv::ListModelMaterials(input.mdl, pSet->m_vecMaterials, svError)
		|| output.mdl.empty() || output.vvd.empty() || output.vtx.empty())
	{
		s_nR2ModelFailed.fetch_add(1, std::memory_order_relaxed);
		Msg(eDLL_T::ENGINE, "R2 model cache could not convert %s: %s\n", svMdl.c_str(), svError.empty() ? "empty MDL, VVD or VTX" : svError.c_str());
		R2Model_StoreBlob(blobPath, nullptr);
		return nullptr;
	}

	std::vector<uint8>* const pParts[] = { &output.mdl, &output.vvd, &output.vtx, &output.vvc, &output.phy };
	for (size_t i = 0; i < _countof(pParts); ++i)
	{
		if (!pParts[i]->empty())
			pSet->m_Files[i] = std::make_shared<const std::vector<uint8>>(std::move(*pParts[i]));
	}

	s_nR2ModelConverted.fetch_add(1, std::memory_order_relaxed);
	s_nR2ModelConvertUs.fetch_add(static_cast<uint64>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count()),
		std::memory_order_relaxed);
	R2Model_StoreBlob(blobPath, pSet.get());
	return pSet;
}
} // namespace

FileBytes_t MDLCache_ReadR2File(const std::string_view svPath)
{
	if (!R2Model_Enabled())
		return nullptr;

	std::string svStem;
	ER2ModelFile eKind;
	if (!R2Model_Parse(svPath, svStem, eKind))
		return nullptr;

	const std::shared_ptr<const R2ModelSet_t> pSet = R2Model_GetSet(svStem);
	if (!pSet)
		return nullptr;

	const FileBytes_t& pFile = pSet->m_Files[static_cast<size_t>(eKind)];
	if (pFile && eKind == ER2ModelFile::Mdl)
	{
		// The engine resolves the model's materials right after the MDL.
		CMaterialSystem::PrefetchR2Materials(pSet->m_vecMaterials);
		if (!s_bR2ModelLoggedServed.exchange(true))
			Msg(eDLL_T::ENGINE, "R2 model cache served first model path=%s bytes=%zu\n", std::string(svPath).c_str(), pFile->size());
	}
	if (pFile)
		s_nR2ModelFilesServed.fetch_add(1, std::memory_order_relaxed);
	return pFile;
}

// The models the map's static props name are this map's, whatever a Titanfall 1 source has under the same name (a stock R1 model of the
// name is another model: the Titanfall 2 autumn aspens are orange, the R1 ones brown). Called before the BSP is published, so the first
// file request of the engine already finds the claim.
void MDLCache_ClaimR2Map(const std::string_view svMapName, const FileBytes_t& pBsp)
{
	if (!R2Model_Enabled() || !pBsp)
		return;
	const std::vector<uint8>& vecBsp = *pBsp;

	// R2PORT_MODEL_CLAIMS=0: the Titanfall 1 model of the same name wins, as before revision 3 (A/B captures).
	char szClaims[8] = {};
	if (GetEnvironmentVariableA("R2PORT_MODEL_CLAIMS", szClaims, sizeof(szClaims)) && szClaims[0] == '0')
		return;

	std::vector<std::string> vecNames;
	rtech::bsp::StaticPropModelNames(vecBsp, vecNames);

	std::unordered_set<std::string> claims;
	for (const std::string& svName : vecNames)
	{
		std::string svStem = R2Model_Lower(svName);
		if (svStem.size() > 4 && svStem.compare(svStem.size() - 4, 4, ".mdl") == 0)
		{
			svStem.resize(svStem.size() - 4);
			claims.insert(std::move(svStem));
		}
	}

	std::lock_guard<std::mutex> lock(s_R2ModelMutex);
	s_R2ModelClaimsByMap[std::string(svMapName)] = std::move(claims);
}

// True for every file of a claimed model of the active map whose R2 conversion succeeded (a failed one stays with the Titanfall 1 model).
bool MDLCache_IsR2FileClaimed(const std::string_view svPath)
{
	if (!R2Model_Enabled())
		return false;

	std::string svStem;
	ER2ModelFile eKind;
	if (!R2Model_Parse(svPath, svStem, eKind))
		return false;

	{
		std::lock_guard<std::mutex> lock(s_R2ModelMutex);
		const std::string svActive = CModelLoader::GetR2MapName();
		if (svActive.empty() || !R2Model_IsClaimedLocked(svActive, svStem))
			return false;
	}
	return R2Model_GetSet(svStem) != nullptr;
}

void MDLCache_PrefetchR2Map(const std::string_view svMapName, const FileBytes_t& pBsp)
{
	if (!R2Model_Enabled() || !pBsp)
		return;

	std::thread([svMap = std::string(svMapName), pBsp]()
	{
		SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
		const auto started = std::chrono::steady_clock::now();

		std::vector<std::string> vecNames;
		rtech::bsp::StaticPropModelNames(*pBsp, vecNames);
		const size_t nPropNames = vecNames.size();

		const std::shared_ptr<const CPackedStore> pStore = R2Install_OpenVpk(R2Install_GetMapVpk(svMap));
		for (const char* pszSuffix : { "_env.ent", "_fx.ent", "_script.ent", "_snd.ent", "_spawn.ent" })
		{
			if (const FileBytes_t pText = CPackedStoreFile::ReadAll(pStore, "maps/" + svMap + pszSuffix))
				R2Model_EntityModelNames(*pText, vecNames);
		}

		std::unordered_set<std::string> seen;
		size_t nAvailable = 0;
		for (const std::string& svName : vecNames)
		{
			std::string svStem = R2Model_Lower(svName);
			if (svStem.size() <= 4 || svStem.compare(svStem.size() - 4, 4, ".mdl") != 0)
				continue;
			svStem.resize(svStem.size() - 4);
			if (!seen.insert(svStem).second)
				continue;

			if (const std::shared_ptr<const R2ModelSet_t> pSet = R2Model_GetSet(svStem))
			{
				++nAvailable;
				CMaterialSystem::PrefetchR2Materials(pSet->m_vecMaterials);
			}
		}

		Msg(eDLL_T::FS, "R2 model prefetch map=%s static-prop-names=%zu unique-models=%zu converted-or-cached=%zu time=%llu ms\n",
			svMap.c_str(), nPropNames, seen.size(), nAvailable,
			static_cast<unsigned long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count()));
		MDLCache_LogR2Stats();
	}).detach();
}

void MDLCache_LogR2Stats()
{
	if (!R2Model_Enabled())
		return;

	Msg(eDLL_T::ENGINE, "R2 models: converted=%llu disk-hits=%llu failed=%llu absent=%llu r1-owned=%llu r1-replaced=%llu files-served=%llu convert-ms=%llu\n",
		static_cast<unsigned long long>(s_nR2ModelConverted.load()), static_cast<unsigned long long>(s_nR2ModelDiskHits.load()),
		static_cast<unsigned long long>(s_nR2ModelFailed.load()), static_cast<unsigned long long>(s_nR2ModelAbsent.load()),
		static_cast<unsigned long long>(s_nR2ModelR1Owned.load()), static_cast<unsigned long long>(s_nR2ModelR1Replaced.load()),
		static_cast<unsigned long long>(s_nR2ModelFilesServed.load()), static_cast<unsigned long long>(s_nR2ModelConvertUs.load() / 1000));
}
