//=============================================================================//
//
// Purpose: Native particle configuration and converted R2 particle assets.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/platform.h"
#include "particles/particles.h"
#include "filesystem/titanfall2_install.h"
#include "vpklib/packedstore.h"
#include "particles/particle_convert.h"
#include "particles/particle_requests.h"
 
#include <atomic>
#include <chrono>
#include <mutex>
#include <unordered_set>
 
static constexpr std::string_view R2PARTICLE_PCF_PATH = "particles/r2port.pcf";
static constexpr std::string_view R2PARTICLE_MATERIAL_PREFIX = "materials/particle/";
static constexpr char R2PARTICLE_FRONTEND_PACK[] = "englishclient_frontend.bsp.pak000_dir.vpk";
static constexpr char R2PARTICLE_COMMON_PACK[] = "englishclient_mp_common.bsp.pak000_dir.vpk";
 
struct R2MapOnlyParticleFile_t
{
	std::string_view m_svPath;
	const char* m_pszMap;
};
 
// Dependencies absent from both R1 and the R2 common archive.
static const R2MapOnlyParticleFile_t s_MapOnlyParticleFiles[] =
{
	{ "materials/particle/fire/fire_dir_rand_db5.vmt", "mp_crashsite3" },
	{ "materials/particle/fire/fire_dir_rand_trail_db20.vmt", "mp_drydock" },
	{ "materials/particle/refract/water_droplet_nml_nocull.vmt", "mp_glitch" },
	{ "materials/particle/smoke/cloud_cumulus_db512_nearcull.vmt", "mp_thaw" },
	{ "materials/particle/smoke/cloud_cumulus.vtf", "mp_thaw" },
	{ "materials/particle/smoke/fog_thin_perlin_add_db128_nearcull.vmt", "mp_crashsite3" },
	{ "materials/particle/smoke/fog_thin_perlin_db512_nearcull.vmt", "mp_eden" },
	{ "materials/particle/smoke/fog_thin_perlin_db60.vmt", "mp_glitch" },
	{ "materials/particle/smoke/fog_thin_perlin_db_nearcull2.vmt", "mp_crashsite3" },
	{ "materials/particle/smoke/fog_thin_perlin_db_nearcull_nodoftsaa.vmt", "mp_forwardbase_kodai" },
	{ "materials/particle/smoke/rocket_trail_soft_edge_db10.vmt", "mp_black_water_canal" },
	{ "materials/particle/smoke/smoke_puff_01_nofog.vmt", "mp_crashsite3" },
	{ "materials/particle/water/water_splash_erode_trail_db5.vmt", "mp_glitch" },
};
 
static FileBytes_t R2Particle_BuildPcf()
{
	const auto started = std::chrono::steady_clock::now();
	const std::shared_ptr<const CPackedStore> pStore = R2Install_OpenVpk(R2Install_GetCommonVpk(R2PARTICLE_FRONTEND_PACK));
	if (!pStore)
		return nullptr;
 
	std::vector<r2particles::SourcePcf> vecSources;
	std::vector<r2particles::Request> vecRequests;
	std::unordered_set<std::string> seen;
	for (const r2particles::ParticleRequest& request : r2particles::ConversionRequests())
	{
		vecRequests.push_back({ request.system, request.file });
		if (!seen.insert(request.file).second)
			continue;
 
		const FileBytes_t pBytes = CPackedStoreFile::ReadAll(pStore, std::string("particles/") + request.file);
		if (!pBytes)
			continue;
		vecSources.push_back({ request.file, *pBytes });
	}
 
	std::vector<uint8> vecOutput;
	r2particles::Report report;
	std::string svError;
	try
	{
		static const r2particles::Options s_Options;
		if (!r2particles::ConvertPcf(vecSources, vecRequests, s_Options, vecOutput, report, svError))
		{
			Warning(eDLL_T::FS, "R2 particle conversion failed: %s\n", svError.c_str());
			return nullptr;
		}
	}
	catch (const std::exception& e)
	{
		Warning(eDLL_T::FS, "R2 particle conversion failed: %s\n", e.what());
		return nullptr;
	}
 
	Msg(eDLL_T::FS, "R2 particles converted files=%zu systems=%zu bytes=%zu dropped-functions=%zu approximated=%zu dropped-attributes=%zu missing=%zu time=%llu ms\n",
		vecSources.size(), report.systems.size(), vecOutput.size(), report.droppedFunctions, report.approximatedFunctions,
		report.droppedAttributes, report.missingSystems,
		static_cast<unsigned long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count()));
	return std::make_shared<const std::vector<uint8>>(std::move(vecOutput));
}
 
FileBytes_t CParticleSystemMgr::ReadR2File(const std::string_view svPath)
{
	if (svPath != R2PARTICLE_PCF_PATH || r2particles::ConversionDisabled())
		return nullptr;
 
	static const FileBytes_t s_pPcf = R2Particle_BuildPcf();
	return s_pPcf;
}
 
FileBytes_t CParticleSystemMgr::ReadR2Material(const std::string_view svPath)
{
	if (!svPath.starts_with(R2PARTICLE_MATERIAL_PREFIX) || r2particles::ConversionDisabled())
		return nullptr;
 
	// Particle precaching precedes BSP loading, so this lookup is map-independent.
	static const std::shared_ptr<const CPackedStore> s_pCommon = R2Install_OpenVpk(R2Install_GetCommonVpk(R2PARTICLE_COMMON_PACK));
	const std::string svName(svPath);
	std::shared_ptr<const CPackedStore> pStore;
	if (s_pCommon && s_pCommon->HasFile(svName.c_str()))
		pStore = s_pCommon;
	else
	{
		for (const R2MapOnlyParticleFile_t& file : s_MapOnlyParticleFiles)
		{
			if (file.m_svPath != svPath)
				continue;
			pStore = R2Install_OpenVpk(R2Install_GetMapVpk(file.m_pszMap));
			if (pStore && !pStore->HasFile(svName.c_str()))
				pStore.reset();
			break;
		}
	}
 
	const FileBytes_t pData = CPackedStoreFile::ReadAll(pStore, svPath);
	static std::atomic<bool> s_bLogged{ false };
	if (pData && !s_bLogged.exchange(true))
		Msg(eDLL_T::FS, "R2 particle material served first path=%s bytes=%zu\n", svName.c_str(), pData->size());
	return pData;
}

// The native configuration entry does not use its nullable first argument.
static uint8 (*v_CParticleSystemMgr__ReadParticleConfigFile)(void* pUnused,
	const char* pszFileName, bool bPrecache);

uint8 CParticleSystemMgr::ReadParticleConfigFile(void* const pUnused, const char* const pszFileName, const bool bPrecache)
{
	return v_CParticleSystemMgr__ReadParticleConfigFile(pUnused, pszFileName, bPrecache);
}

ON_DLL_LOAD_CLIENT("client.dll", VParticleSystemMgrBindings, [](CModule&)
{
	Module_CheckedRVA(g_ClientDll, 0x5B50F0, "48 8B C4 57 48 81 EC C0 01 00 00 48 C7 80 D8 FE FF FF FE FF FF FF").GetPtr(v_CParticleSystemMgr__ReadParticleConfigFile);
	LogFunAdr("CParticleSystemMgr::ReadParticleConfigFile", v_CParticleSystemMgr__ReadParticleConfigFile);
});
