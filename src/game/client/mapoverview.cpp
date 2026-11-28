//===========================================================================//
//
// Purpose: Converted R2 overview text and minimap/loading-screen materials.
//          Native CMapOverview still loads resource/overviews/<map>.txt by name.
//
//===========================================================================//
#include "core/stdafx.h"
#include "game/client/mapoverview.h"
#include "game/client/r2_overview_convert.h"
#include "materialsystem/cmaterialsystem.h"
#include "filesystem/titanfall2_install.h"
#include "vpklib/packedstore.h"
#include "engine/modelloader.h"

#include <atomic>
#include <mutex>
#include <unordered_map>

static constexpr std::string_view R2OVERVIEW_TXT_PREFIX = "resource/overviews/";
static constexpr std::string_view R2OVERVIEW_HUD_PREFIX = "materials/vgui/minimaps/";
static constexpr std::string_view R2OVERVIEW_FULLSCREEN_PREFIX = "materials/vgui/minimaps/fullscreen/";
static constexpr std::string_view R2OVERVIEW_UI_LOADSCREEN_PREFIX = "materials/vgui/r2/loadscreens/";
static constexpr std::string_view R2OVERVIEW_LOADSCREEN_PREFIX = "materials/loadscreens/";
static constexpr std::string_view R2OVERVIEW_LOADSCREEN_SUFFIX = "_widescreen.vmt";

enum class ER2OverviewKind { Txt, HudMaterial, FullscreenMaterial, LoadScreenMaterial };

static std::mutex s_OverviewMutex;
static std::unordered_map<std::string, FileBytes_t> s_OverviewFiles;
static std::atomic<bool> s_bOverviewLogged{ false };

static bool R2Overview_EndsWith(const std::string_view svText, const std::string_view svSuffix)
{
	return svText.size() >= svSuffix.size() && svText.compare(svText.size() - svSuffix.size(), svSuffix.size(), svSuffix) == 0;
}

static bool R2Overview_Parse(const std::string_view svPath, ER2OverviewKind& eKind, std::string& svMap)
{
	std::string_view svPrefix;
	std::string_view svExtension = ".vmt";
	if (svPath.compare(0, R2OVERVIEW_TXT_PREFIX.size(), R2OVERVIEW_TXT_PREFIX) == 0)
	{
		eKind = ER2OverviewKind::Txt;
		svPrefix = R2OVERVIEW_TXT_PREFIX;
		svExtension = ".txt";
	}
	else if (svPath.compare(0, R2OVERVIEW_FULLSCREEN_PREFIX.size(), R2OVERVIEW_FULLSCREEN_PREFIX) == 0)
	{
		eKind = ER2OverviewKind::FullscreenMaterial;
		svPrefix = R2OVERVIEW_FULLSCREEN_PREFIX;
	}
	else if (svPath.compare(0, R2OVERVIEW_HUD_PREFIX.size(), R2OVERVIEW_HUD_PREFIX) == 0)
	{
		eKind = ER2OverviewKind::HudMaterial;
		svPrefix = R2OVERVIEW_HUD_PREFIX;
	}
	else if (svPath.compare(0, R2OVERVIEW_UI_LOADSCREEN_PREFIX.size(), R2OVERVIEW_UI_LOADSCREEN_PREFIX) == 0)
	{
		eKind = ER2OverviewKind::LoadScreenMaterial;
		svPrefix = R2OVERVIEW_UI_LOADSCREEN_PREFIX;
	}
	else if (svPath.compare(0, R2OVERVIEW_LOADSCREEN_PREFIX.size(), R2OVERVIEW_LOADSCREEN_PREFIX) == 0)
	{
		eKind = ER2OverviewKind::LoadScreenMaterial;
		svPrefix = R2OVERVIEW_LOADSCREEN_PREFIX;
		if (R2Overview_EndsWith(svPath, R2OVERVIEW_LOADSCREEN_SUFFIX))
			svExtension = R2OVERVIEW_LOADSCREEN_SUFFIX;
	}
	else
	{
		return false;
	}

	if (svPath.size() <= svPrefix.size() + svExtension.size() || !R2Overview_EndsWith(svPath, svExtension))
		return false;

	svMap.assign(svPath.substr(svPrefix.size(), svPath.size() - svPrefix.size() - svExtension.size()));
	return svMap.find('/') == std::string::npos && CModelLoader::IsTitanfall2Map(svMap.c_str());
}

// '<map>_loadscreen.rpak' or '<map>_loadscreen(NN).rpak'.
static bool R2Overview_HasLoadScreenPak(const std::string& svMap)
{
	const std::string svPrefix = svMap + "_loadscreen";
	std::error_code error;
	for (std::filesystem::directory_iterator it(R2Install_GetRoot() / "r2" / "paks" / "Win64", error), end; !error && it != end; it.increment(error))
	{
		const std::string svName = it->path().filename().string();
		if (_strnicmp(svName.c_str(), svPrefix.c_str(), svPrefix.size()) == 0 && R2Overview_EndsWith(svName, ".rpak"))
			return true;
	}
	return false;
}

static std::string R2Overview_BuildText(const std::string& svMap)
{
	const FileBytes_t pSource = CPackedStoreFile::ReadAll(R2Install_OpenVpk(R2Install_GetMapVpk(svMap)), std::string(R2OVERVIEW_TXT_PREFIX) + svMap + ".txt");
	if (!pSource)
		return {};

	std::string svOutput;
	if (!r2overview::ConvertText(std::string_view(reinterpret_cast<const char*>(pSource->data()), pSource->size()), svMap, svOutput))
	{
		Warning(eDLL_T::FS, "R2 overview of %s has no pos_x/pos_y/scale\n", svMap.c_str());
		return {};
	}
	return svOutput;
}

FileBytes_t MapOverview_ReadR2File(const std::string_view svPath)
{
	ER2OverviewKind eKind;
	std::string svMap;
	if (!R2Overview_Parse(svPath, eKind, svMap))
		return nullptr;

	const std::string svName(svPath);
	{
		std::lock_guard<std::mutex> lock(s_OverviewMutex);
		const auto found = s_OverviewFiles.find(svName);
		if (found != s_OverviewFiles.end())
			return found->second;
	}

	std::string svText;
	switch (eKind)
	{
	case ER2OverviewKind::Txt:
		svText = R2Overview_BuildText(svMap);
		break;
	case ER2OverviewKind::HudMaterial:
		if (MapOverview_ReadR2File(std::string(R2OVERVIEW_TXT_PREFIX) + svMap + ".txt"))
			svText = r2overview::HudMaterial(svMap);
		break;
	case ER2OverviewKind::FullscreenMaterial:
		if (MapOverview_ReadR2File(std::string(R2OVERVIEW_TXT_PREFIX) + svMap + ".txt"))
			svText = r2overview::FullscreenMaterial(svMap);
		break;
	case ER2OverviewKind::LoadScreenMaterial:
		if (R2Overview_HasLoadScreenPak(svMap))
			svText = r2overview::LoadscreenMaterial(svMap);
		break;
	}

	FileBytes_t pData = svText.empty() ? nullptr : std::make_shared<const std::vector<uint8>>(svText.begin(), svText.end());
	{
		std::lock_guard<std::mutex> lock(s_OverviewMutex);
		s_OverviewFiles.emplace(svName, pData);
	}

	if (pData && eKind == ER2OverviewKind::LoadScreenMaterial)
		CMaterialSystem::AddR2UiTexture("materials/loadscreens/" + svMap + "_widescreen.vtf");
	if (pData && (eKind == ER2OverviewKind::HudMaterial || eKind == ER2OverviewKind::FullscreenMaterial))
		CMaterialSystem::AddR2UiTexture("materials/overviews/" + svMap + ".vtf");

	if (pData && !s_bOverviewLogged.exchange(true))
		Msg(eDLL_T::FS, "R2 overview served first path=%s bytes=%zu\n", svName.c_str(), pData->size());
	return pData;
}
