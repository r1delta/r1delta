//=============================================================================//
//
// Purpose: Client-side per-region fog volume controller for converted Apex maps.
//
// Reads `env_fog_controller` presets and `r2_fog_volume` AABB metadata entries
// from `maps/<map>_env.ent`, selects the highest-priority volume containing the
// active camera (falling back to the master `env_fog_controller`), smoothly
// blends all MaterialFogDesc_t fields over `minfadetime`, and applies the
// resulting fog to both world and (when `forceontosky` is set) skybox passes.
//
// Stock R1 maps and menu have zero overhead: the hooks bail out immediately
// when no fog volumes are loaded for the current level.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier1/convar.h"
#include "tier1/cmd.h"
#include "tier1/utlbuffer.h"
#include "filesystem.h"
#include "engine/modelloader.h"
#include "materialsystem/cmaterialsystem.h"
#include "materialsystem/imaterialsystem.h"
#include "game/client/r2look_fog_volumes.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace
{
// TFO CViewSetup view matrix offset (verified in client.dll+0x331EF4..0x331F18
// and worldborder_render.cpp).
constexpr ptrdiff_t FOGVOL_VIEW_MATRIX_OFFSET = 0x40;
// Bit 0x40 on SetWorldFog's flags argument enables world fog (client.dll+0x3346F9).
constexpr uint64 FOGVOL_WORLD_ENABLE_FLAG = 0x40ull;
// IMatRenderContext::SetFog vtable offset (+408 = slot 51, materialsystem_dx11.dll+0x179EF8).
constexpr ptrdiff_t FOGVOL_IMATCONTEXT_SETFOG_VTABLE_OFFSET = 408;
constexpr int64 FOGVOL_MAX_ENT_BYTES = 16ll * 1024 * 1024;
constexpr float FOGVOL_DEG_TO_RAD = 0.017453292519943295f;
constexpr float FOGVOL_DEFAULT_HALF_DIST_MAX = 30000.0f;

static ConVar r2port_fog_volumes("r2port_fog_volumes", "1", FCVAR_CLIENTDLL | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Per-region fog volumes on converted Apex maps: 1 = enabled (smooth priority transitions), 0 = disabled.");
static ConVar r2port_fog_volumes_debug("r2port_fog_volumes_debug", "0", FCVAR_CLIENTDLL,
	"1 = log fog volume region transitions to the console.");

// Exact 80-byte MaterialFogDesc_t passed to IMatRenderContext::SetFog (verified
// against client.dll+0x334620 FillFogDesc and materialsystem_dx11.dll+0x62D50).
struct alignas(16) NativeMaterialFogDesc_t
{
	int32 mode;             // +0x00: 0 = none, 1 = exp vertical, 2 = water
	int32 pad0;             // +0x04
	float botAlt;           // +0x08
	float topAlt;           // +0x0C
	float halfDistBot;      // +0x10
	float halfDistTop;      // +0x14
	float distColor[3];     // +0x18 (0..1 sRGB, converted via pow(2.2) in SetFog)
	float distColorStr;     // +0x24
	float dirColor[3];      // +0x28
	float dirColorStr;      // +0x34
	float direction[3];     // +0x38
	float distOffset;       // +0x44
	float densityScale;     // +0x48
	float halfAngleDeg;     // +0x4C
};
static_assert(sizeof(NativeMaterialFogDesc_t) == 0x50);

struct FogPreset_t
{
	std::string name;
	bool enable = false;
	bool forceOntoSky = false;
	bool isMaster = false;
	float minFadeTime = 3.0f;
	float botAlt = -1000.0f;
	float topAlt = 10000.0f;
	float halfDistBot = 22000.0f;
	float halfDistTop = FOGVOL_DEFAULT_HALF_DIST_MAX;
	float distColor[3] = { 1.0f, 1.0f, 1.0f };
	float distColorStr = 1.0f;
	float dirColor[3] = { 1.0f, 1.0f, 1.0f };
	float dirColorStr = 0.0f;
	float direction[3] = { 0.0f, 0.0f, -1.0f };
	float distOffset = 0.0f;
	float densityScale = 1.0f;
	float halfAngleDeg = 60.0f;
};

struct FogVolumeBox_t
{
	std::string target;
	int presetIndex = -1;
	int priority = 0;
	float mins[3] = {};
	float maxs[3] = {};
};

struct FogVolumeState_t
{
	std::mutex mutex;
	std::string loadedMap;
	std::vector<FogPreset_t> presets;
	std::vector<FogVolumeBox_t> volumes;
	int masterIndex = -1;

	// Smooth blend state (render/main thread, guarded by mutex only during load).
	bool blendInitialized = false;
	int targetPresetIndex = -1;
	int lastVolumeIndex = -1;
	double transitionStartSec = 0.0;
	double transitionDurationSec = 0.0;
	FogPreset_t fromPreset{};
	FogPreset_t curPreset{};
	float lastCamPos[3] = {};
};

static FogVolumeState_t s_FogState;
static std::atomic<bool> s_bHasActiveVolumes{ false };
static LARGE_INTEGER s_QpcFreq{};

static double FogVol_NowSeconds()
{
	if (s_QpcFreq.QuadPart == 0)
		QueryPerformanceFrequency(&s_QpcFreq);
	LARGE_INTEGER now{};
	QueryPerformanceCounter(&now);
	return s_QpcFreq.QuadPart > 0 ? static_cast<double>(now.QuadPart) / static_cast<double>(s_QpcFreq.QuadPart) : 0.0;
}

static bool FogVol_ParseFloats(const char* pszText, float* pOut, const int nCount)
{
	if (!pszText || !pOut)
		return false;
	const char* p = pszText;
	for (int i = 0; i < nCount; ++i)
	{
		char* pEnd = nullptr;
		const float v = std::strtof(p, &pEnd);
		if (pEnd == p || !std::isfinite(v))
			return false;
		pOut[i] = v;
		p = pEnd;
	}
	return true;
}

static void FogVol_AnglesToNegForward(const float anglesDeg[3], float outDir[3])
{
	// Matches CFogController::Spawn (server_local.dll+0x137CD0):
	// AngleVectors(angles, &forward) followed by negating forward.
	const float pitch = anglesDeg[0] * FOGVOL_DEG_TO_RAD;
	const float yaw = anglesDeg[1] * FOGVOL_DEG_TO_RAD;
	const float sp = std::sin(pitch);
	const float cp = std::cos(pitch);
	const float sy = std::sin(yaw);
	const float cy = std::cos(yaw);
	outDir[0] = -(cp * cy);
	outDir[1] = -(cp * sy);
	outDir[2] = sp;
}

static bool FogVol_CameraPosFromViewMatrix(const float* const m, float outPos[3])
{
	if (!m)
		return false;
	const float col3Norm = std::fabs(m[3]) + std::fabs(m[7]) + std::fabs(m[11]);
	const float row3Norm = std::fabs(m[12]) + std::fabs(m[13]) + std::fabs(m[14]);
	if (col3Norm >= row3Norm)
	{
		const float tx = m[3], ty = m[7], tz = m[11];
		outPos[0] = -(m[0] * tx + m[4] * ty + m[8] * tz);
		outPos[1] = -(m[1] * tx + m[5] * ty + m[9] * tz);
		outPos[2] = -(m[2] * tx + m[6] * ty + m[10] * tz);
	}
	else
	{
		const float tx = m[12], ty = m[13], tz = m[14];
		outPos[0] = -(m[0] * tx + m[1] * ty + m[2] * tz);
		outPos[1] = -(m[4] * tx + m[5] * ty + m[6] * tz);
		outPos[2] = -(m[8] * tx + m[9] * ty + m[10] * tz);
	}
	return std::isfinite(outPos[0]) && std::isfinite(outPos[1]) && std::isfinite(outPos[2]);
}

static bool FogVol_ReadEnvPartition(const char* pszMapName, std::string& outText)
{
	if (!g_pFullFileSystem || !pszMapName || !pszMapName[0])
		return false;

	char szPath[MAX_PATH];
	std::snprintf(szPath, sizeof(szPath), "maps/%s_env.ent", pszMapName);

	const int64 nSize = g_pFullFileSystem->Size(szPath, "GAME");
	if (nSize <= 0 || nSize > FOGVOL_MAX_ENT_BYTES)
		return false;

	CUtlBuffer buf;
	if (!g_pFullFileSystem->ReadFile(szPath, "GAME", buf, static_cast<int>(nSize)) || buf.TellPut() <= 0)
		return false;

	const char* pData = static_cast<const char*>(buf.Base());
	size_t nLen = static_cast<size_t>(buf.TellPut());
	while (nLen > 0 && pData[nLen - 1] == '\0')
		--nLen;
	outText.assign(pData, nLen);
	return !outText.empty();
}

static bool FogVol_ParseEntityBlock(const std::string_view block, std::unordered_map<std::string, std::string>& kv)
{
	kv.clear();
	size_t i = 0;
	const size_t n = block.size();
	while (i < n)
	{
		while (i < n && block[i] != '"')
			++i;
		if (i >= n)
			break;
		const size_t kStart = ++i;
		while (i < n && block[i] != '"')
			++i;
		if (i >= n)
			break;
		std::string key(block.substr(kStart, i - kStart));
		++i;

		while (i < n && block[i] != '"')
			++i;
		if (i >= n)
			break;
		const size_t vStart = ++i;
		while (i < n && block[i] != '"')
			++i;
		if (i >= n)
			break;
		std::string val(block.substr(vStart, i - vStart));
		++i;

		for (char& c : key)
			if (c >= 'A' && c <= 'Z')
				c = static_cast<char>(c - 'A' + 'a');
		kv[std::move(key)] = std::move(val);
	}
	return !kv.empty();
}

static FogPreset_t FogVol_BuildPreset(const std::unordered_map<std::string, std::string>& kv)
{
	FogPreset_t p{};
	auto getStr = [&](const char* k) -> const char*
	{
		const auto it = kv.find(k);
		return it != kv.end() ? it->second.c_str() : nullptr;
	};
	auto getFloat = [&](const char* k, const float def) -> float
	{
		const char* s = getStr(k);
		if (!s || !s[0])
			return def;
		char* end = nullptr;
		const float v = std::strtof(s, &end);
		return (end != s && std::isfinite(v)) ? v : def;
	};
	auto getInt = [&](const char* k, const int def) -> int
	{
		const char* s = getStr(k);
		if (!s || !s[0])
			return def;
		return std::atoi(s);
	};

	if (const char* tn = getStr("targetname"))
		p.name = tn;
	p.enable = getInt("fogenable", 0) != 0;
	p.forceOntoSky = getInt("forceontosky", 0) != 0;
	p.isMaster = (getInt("spawnflags", 0) & 1) != 0 || p.name == "env_fog_mid";
	p.minFadeTime = std::max(0.0f, getFloat("minfadetime", 3.0f));
	p.botAlt = getFloat("fogzbottom", -1000.0f);
	p.topAlt = getFloat("fogztop", 10000.0f);
	p.halfDistBot = std::clamp(getFloat("foghalfdistbottom", 22000.0f), 0.001f, FOGVOL_DEFAULT_HALF_DIST_MAX);
	p.halfDistTop = std::clamp(getFloat("foghalfdisttop", FOGVOL_DEFAULT_HALF_DIST_MAX), 0.001f, FOGVOL_DEFAULT_HALF_DIST_MAX);
	p.distOffset = getFloat("fogdistoffset", 0.0f);
	p.densityScale = getFloat("fogdensity", 1.0f);
	p.halfAngleDeg = getFloat("fogdirhalfangle", 60.0f);
	p.distColorStr = getFloat("fogcolorstrength", 1.0f);
	p.dirColorStr = getFloat("fogdircolorstrength", 0.0f);

	const float flHdrScale = getFloat("hdrcolorscale", 1.0f);
	float rgb[3] = { 255.0f, 255.0f, 255.0f };
	if (FogVol_ParseFloats(getStr("fogcolor"), rgb, 3))
	{
		for (int i = 0; i < 3; ++i)
			p.distColor[i] = std::max(0.0f, rgb[i] * flHdrScale / 255.0f);
	}
	if (FogVol_ParseFloats(getStr("fogdircolor"), rgb, 3))
	{
		for (int i = 0; i < 3; ++i)
			p.dirColor[i] = std::max(0.0f, rgb[i] * flHdrScale / 255.0f);
	}

	const bool bUseAngles = getInt("use_angles", 0) != 0;
	float angles[3] = { 0.0f, 0.0f, 0.0f };
	if (bUseAngles && FogVol_ParseFloats(getStr("angles"), angles, 3))
		FogVol_AnglesToNegForward(angles, p.direction);
	else if (FogVol_ParseFloats(getStr("fogangles"), angles, 3))
		FogVol_AnglesToNegForward(angles, p.direction);

	return p;
}

static void FogVol_ParsePartition(const std::string& text, std::vector<FogPreset_t>& outPresets,
	std::vector<FogVolumeBox_t>& outVolumes, int& outMasterIndex)
{
	outPresets.clear();
	outVolumes.clear();
	outMasterIndex = -1;

	std::unordered_map<std::string, std::string> kv;
	size_t pos = 0;
	while ((pos = text.find('{', pos)) != std::string::npos)
	{
		const size_t close = text.find('}', pos + 1);
		if (close == std::string::npos)
			break;
		const std::string_view block(text.data() + pos + 1, close - pos - 1);
		pos = close + 1;

		if (!FogVol_ParseEntityBlock(block, kv))
			continue;

		const auto clsIt = kv.find("classname");
		if (clsIt == kv.end())
			continue;

		if (clsIt->second == "env_fog_controller")
		{
			FogPreset_t preset = FogVol_BuildPreset(kv);
			const int idx = static_cast<int>(outPresets.size());
			if (outMasterIndex < 0 || preset.isMaster)
				outMasterIndex = idx;
			outPresets.push_back(std::move(preset));
		}
		else if (kv.find("r2_fog_volume") != kv.end())
		{
			const auto targetIt = kv.find("r2_fog_target");
			const auto minsIt = kv.find("r2_fog_mins");
			const auto maxsIt = kv.find("r2_fog_maxs");
			if (targetIt == kv.end() || minsIt == kv.end() || maxsIt == kv.end())
				continue;

			FogVolumeBox_t vol{};
			vol.target = targetIt->second;
			if (const auto priIt = kv.find("r2_fog_priority"); priIt != kv.end())
				vol.priority = std::atoi(priIt->second.c_str());

			if (!FogVol_ParseFloats(minsIt->second.c_str(), vol.mins, 3)
				|| !FogVol_ParseFloats(maxsIt->second.c_str(), vol.maxs, 3))
				continue;

			for (int a = 0; a < 3; ++a)
			{
				if (vol.mins[a] > vol.maxs[a])
					std::swap(vol.mins[a], vol.maxs[a]);
			}
			outVolumes.push_back(std::move(vol));
		}
	}

	// Resolve volume target names to preset indices and sort descending by priority
	// (matching CFogVolume::AddToGlobalList in server_local.dll+0x1393A0).
	for (auto& vol : outVolumes)
	{
		for (int i = 0; i < static_cast<int>(outPresets.size()); ++i)
		{
			if (_stricmp(outPresets[i].name.c_str(), vol.target.c_str()) == 0)
			{
				vol.presetIndex = i;
				break;
			}
		}
	}
	outVolumes.erase(
		std::remove_if(outVolumes.begin(), outVolumes.end(),
			[](const FogVolumeBox_t& v) { return v.presetIndex < 0; }),
		outVolumes.end());
	std::stable_sort(outVolumes.begin(), outVolumes.end(),
		[](const FogVolumeBox_t& a, const FogVolumeBox_t& b) { return a.priority > b.priority; });
}

static void FogVol_LoadForMap(const char* pszMapName, const bool bConverted)
{
	std::lock_guard<std::mutex> lock(s_FogState.mutex);
	s_FogState.loadedMap.clear();
	s_FogState.presets.clear();
	s_FogState.volumes.clear();
	s_FogState.masterIndex = -1;
	s_FogState.blendInitialized = false;
	s_FogState.targetPresetIndex = -1;
	s_FogState.lastVolumeIndex = -1;
	s_bHasActiveVolumes.store(false, std::memory_order_release);

	if (!bConverted || !pszMapName || !pszMapName[0])
		return;

	s_FogState.loadedMap = pszMapName;

	std::string envText;
	if (!FogVol_ReadEnvPartition(pszMapName, envText))
		return;

	FogVol_ParsePartition(envText, s_FogState.presets, s_FogState.volumes, s_FogState.masterIndex);
	if (s_FogState.masterIndex < 0 || s_FogState.volumes.empty())
		return;

	s_FogState.curPreset = s_FogState.presets[s_FogState.masterIndex];
	s_FogState.fromPreset = s_FogState.curPreset;
	s_FogState.targetPresetIndex = s_FogState.masterIndex;
	s_FogState.blendInitialized = true;
	s_bHasActiveVolumes.store(true, std::memory_order_release);

	Msg(eDLL_T::CLIENT, "r2port_fog_volumes: loaded %zu fog preset(s) and %zu volume(s) for '%s' (master='%s')\n",
		s_FogState.presets.size(), s_FogState.volumes.size(), pszMapName,
		s_FogState.presets[s_FogState.masterIndex].name.c_str());
}

static float FogVol_Lerp(const float a, const float b, const float t)
{
	return a + (b - a) * t;
}

static FogPreset_t FogVol_BlendPresets(const FogPreset_t& a, const FogPreset_t& b, const float t)
{
	FogPreset_t out = b;
	out.enable = a.enable || b.enable;
	out.botAlt = FogVol_Lerp(a.botAlt, b.botAlt, t);
	out.topAlt = FogVol_Lerp(a.topAlt, b.topAlt, t);
	// Interpolate inverse half-distances so fog density transitions linearly rather
	// than popping near small half-distances (e.g. 22000 -> 5000 in Swamps).
	const float invBotA = 1.0f / std::max(0.001f, a.halfDistBot);
	const float invBotB = 1.0f / std::max(0.001f, b.halfDistBot);
	const float invTopA = 1.0f / std::max(0.001f, a.halfDistTop);
	const float invTopB = 1.0f / std::max(0.001f, b.halfDistTop);
	out.halfDistBot = 1.0f / std::max(1e-6f, FogVol_Lerp(invBotA, invBotB, t));
	out.halfDistTop = 1.0f / std::max(1e-6f, FogVol_Lerp(invTopA, invTopB, t));
	out.distOffset = FogVol_Lerp(a.distOffset, b.distOffset, t);
	out.densityScale = FogVol_Lerp(a.densityScale, b.densityScale, t);
	out.halfAngleDeg = FogVol_Lerp(a.halfAngleDeg, b.halfAngleDeg, t);
	out.distColorStr = FogVol_Lerp(a.distColorStr, b.distColorStr, t);
	out.dirColorStr = FogVol_Lerp(a.dirColorStr, b.dirColorStr, t);
	for (int i = 0; i < 3; ++i)
	{
		out.distColor[i] = FogVol_Lerp(a.distColor[i], b.distColor[i], t);
		out.dirColor[i] = FogVol_Lerp(a.dirColor[i], b.dirColor[i], t);
		out.direction[i] = FogVol_Lerp(a.direction[i], b.direction[i], t);
	}
	const float lenSq = out.direction[0] * out.direction[0]
		+ out.direction[1] * out.direction[1]
		+ out.direction[2] * out.direction[2];
	if (lenSq > 1e-6f)
	{
		const float invLen = 1.0f / std::sqrt(lenSq);
		out.direction[0] *= invLen;
		out.direction[1] *= invLen;
		out.direction[2] *= invLen;
	}
	out.forceOntoSky = (t >= 0.5f) ? b.forceOntoSky : a.forceOntoSky;
	return out;
}

static void FogVol_UpdateForCamera(const float camPos[3], FogPreset_t& outCurrent)
{
	std::lock_guard<std::mutex> lock(s_FogState.mutex);
	if (!s_FogState.blendInitialized || s_FogState.masterIndex < 0)
		return;

	std::memcpy(s_FogState.lastCamPos, camPos, sizeof(s_FogState.lastCamPos));

	int chosenVolume = -1;
	int desiredPreset = s_FogState.masterIndex;
	for (int i = 0; i < static_cast<int>(s_FogState.volumes.size()); ++i)
	{
		const FogVolumeBox_t& v = s_FogState.volumes[i];
		if (camPos[0] >= v.mins[0] && camPos[0] <= v.maxs[0]
			&& camPos[1] >= v.mins[1] && camPos[1] <= v.maxs[1]
			&& camPos[2] >= v.mins[2] && camPos[2] <= v.maxs[2])
		{
			chosenVolume = i;
			desiredPreset = v.presetIndex;
			break;
		}
	}

	const double now = FogVol_NowSeconds();
	if (desiredPreset != s_FogState.targetPresetIndex)
	{
		const FogPreset_t& target = s_FogState.presets[desiredPreset];
		s_FogState.fromPreset = s_FogState.curPreset;
		s_FogState.targetPresetIndex = desiredPreset;
		s_FogState.lastVolumeIndex = chosenVolume;
		s_FogState.transitionStartSec = now;
		s_FogState.transitionDurationSec = std::max(s_FogState.fromPreset.minFadeTime, target.minFadeTime);

		if (r2port_fog_volumes_debug.GetBool())
		{
			Msg(eDLL_T::CLIENT, "r2port_fog_volumes: transition -> '%s' (fade=%.1fs, cam=%.0f %.0f %.0f)\n",
				target.name.c_str(), s_FogState.transitionDurationSec, camPos[0], camPos[1], camPos[2]);
		}
	}

	const FogPreset_t& target = s_FogState.presets[s_FogState.targetPresetIndex];
	if (s_FogState.transitionDurationSec <= 0.001)
	{
		s_FogState.curPreset = target;
	}
	else
	{
		const double elapsed = now - s_FogState.transitionStartSec;
		const float t = static_cast<float>(std::clamp(elapsed / s_FogState.transitionDurationSec, 0.0, 1.0));
		// Smoothstep easing for seamless transitions between valleys/swamps/mid-map.
		const float smooth = t * t * (3.0f - 2.0f * t);
		s_FogState.curPreset = FogVol_BlendPresets(s_FogState.fromPreset, target, smooth);
	}

	outCurrent = s_FogState.curPreset;
}

static void FogVol_FillNativeDesc(const FogPreset_t& p, NativeMaterialFogDesc_t& desc)
{
	std::memset(&desc, 0, sizeof(desc));
	if (!p.enable)
		return;

	desc.mode = 1;
	desc.botAlt = p.botAlt;
	desc.topAlt = p.topAlt;
	desc.halfDistBot = p.halfDistBot;
	desc.halfDistTop = p.halfDistTop;
	std::memcpy(desc.distColor, p.distColor, sizeof(desc.distColor));
	desc.distColorStr = p.distColorStr;
	std::memcpy(desc.dirColor, p.dirColor, sizeof(desc.dirColor));
	desc.dirColorStr = p.dirColorStr;
	std::memcpy(desc.direction, p.direction, sizeof(desc.direction));
	desc.distOffset = p.distOffset;
	desc.densityScale = p.densityScale;
	desc.halfAngleDeg = p.halfAngleDeg;
}

static void FogVol_ApplyToRenderContext(void* pRenderContext, const FogPreset_t& p)
{
	if (!pRenderContext)
		return;
	using SetFogFn_t = void(__fastcall*)(void*, const NativeMaterialFogDesc_t*);
	void** pVtable = *reinterpret_cast<void***>(pRenderContext);
	auto pfnSetFog = reinterpret_cast<SetFogFn_t>(pVtable[FOGVOL_IMATCONTEXT_SETFOG_VTABLE_OFFSET / sizeof(void*)]);
	if (!pfnSetFog)
		return;

	if (!p.enable)
	{
		pfnSetFog(pRenderContext, nullptr);
		return;
	}
	NativeMaterialFogDesc_t desc{};
	FogVol_FillNativeDesc(p, desc);
	pfnSetFog(pRenderContext, &desc);
}

static void R2LookFogVolumes_Status_f(const CCommand&)
{
	std::lock_guard<std::mutex> lock(s_FogState.mutex);
	const char* pszActive = (s_FogState.targetPresetIndex >= 0 && s_FogState.targetPresetIndex < static_cast<int>(s_FogState.presets.size()))
		? s_FogState.presets[s_FogState.targetPresetIndex].name.c_str()
		: "<none>";
	Msg(eDLL_T::CLIENT, "r2port_fog_volumes: enabled=%d active=%d map='%s' presets=%zu volumes=%zu target='%s' cam=(%.0f, %.0f, %.0f) halfDist=(%.0f, %.0f) density=%.2f forceSky=%d\n",
		r2port_fog_volumes.GetBool() ? 1 : 0, s_bHasActiveVolumes.load(std::memory_order_relaxed) ? 1 : 0,
		s_FogState.loadedMap.c_str(), s_FogState.presets.size(), s_FogState.volumes.size(), pszActive,
		s_FogState.lastCamPos[0], s_FogState.lastCamPos[1], s_FogState.lastCamPos[2],
		s_FogState.curPreset.halfDistBot, s_FogState.curPreset.halfDistTop,
		s_FogState.curPreset.densityScale, s_FogState.curPreset.forceOntoSky ? 1 : 0);
}

static ConCommand r2port_fog_volumes_status("r2port_fog_volumes_status", R2LookFogVolumes_Status_f,
	"Print active per-region fog volume state for the current converted map.", FCVAR_CLIENTDLL);

} // namespace

//-----------------------------------------------------------------------------
// Purpose: Hook CViewRender::SetWorldFog (client.dll+0x3346F0).
//          On converted maps with fog volume presets, overrides the fog desc
//          with the smoothly blended volume fog for the active camera position.
//-----------------------------------------------------------------------------
DECLARE_HOOK(R2LookFog_SetWorldFog,
	"client.dll + 0x3346F0 : 40 57 48 83 EC 70 48 8B F9 41 F6 C0 40 0F 84 02 01 00 00",
	[](auto& hook, void* pRenderContext, const void* pView, uint64 nFlags) -> int64
{
	const int64 nResult = hook.Original(pRenderContext, pView, nFlags);
	if (!pRenderContext || !pView || (nFlags & FOGVOL_WORLD_ENABLE_FLAG) == 0)
		return nResult;
	if (!r2port_fog_volumes.GetBool() || !s_bHasActiveVolumes.load(std::memory_order_acquire))
		return nResult;

	const float* const pViewMatrix = reinterpret_cast<const float*>(
		reinterpret_cast<const uint8*>(pView) + FOGVOL_VIEW_MATRIX_OFFSET);
	float camPos[3] = {};
	if (!FogVol_CameraPosFromViewMatrix(pViewMatrix, camPos))
		return nResult;

	FogPreset_t cur{};
	FogVol_UpdateForCamera(camPos, cur);
	FogVol_ApplyToRenderContext(pRenderContext, cur);
	return nResult;
}, [] { return !IsDedicated(); });

//-----------------------------------------------------------------------------
// Purpose: Hook CViewRender::SetSkyboxFog (client.dll+0x334850).
//          When the active fog volume sets `forceontosky = 1` (e.g. Swamps),
//          mirrors the blended world fog onto the 3D skybox pass just like
//          native C_BasePlayer::m_PlayerFog::forceOntoSky.
//-----------------------------------------------------------------------------
DECLARE_HOOK(R2LookFog_SetSkyboxFog,
	"client.dll + 0x334850 : 48 8B C4 48 89 48 08 57 48 81 EC 80 00 00 00",
	[](auto& hook) -> int64
{
	const int64 nResult = hook.Original();
	if (!r2port_fog_volumes.GetBool() || !s_bHasActiveVolumes.load(std::memory_order_acquire))
		return nResult;

	FogPreset_t cur{};
	bool bForceSky = false;
	{
		std::lock_guard<std::mutex> lock(s_FogState.mutex);
		if (s_FogState.blendInitialized && s_FogState.curPreset.forceOntoSky)
		{
			cur = s_FogState.curPreset;
			bForceSky = true;
		}
	}
	if (!bForceSky || !g_pMaterialSystem)
		return nResult;

	IMatRenderContext* const pCtx = g_pMaterialSystem->GetRenderContext();
	if (pCtx)
	{
		FogVol_ApplyToRenderContext(pCtx, cur);
		pCtx->Release();
	}
	return nResult;
}, [] { return !IsDedicated(); });

void R2LookFogVolumes_OnLevelChanged(const char* pszMapName, const bool bConverted)
{
	FogVol_LoadForMap(pszMapName, bConverted);
}

ON_DLL_LOAD_CLIENT("client.dll", R2LookFogVolumesLifecycle, [](CModule&)
{
	CModelLoader::AddLevelCallback(R2LookFogVolumes_OnLevelChanged);
});
