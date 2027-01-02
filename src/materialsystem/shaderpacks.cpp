//=============================================================================//
// Purpose: Map-scoped shader packs, built-in R2/R5 shaders for converted maps,
//          external addon declarations, immutable source snapshots and native
//          VCS programs. Stock R1 maps and the menu retain native rendering
//          unless explicitly targeted by an enabled external addon.
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/modelloader.h"
#include "engine/filesystem_engine.h"
#include "engine/host.h"
#include "engine/host_state.h"
#include "filesystem/addons.h"
#include "filesystem/addonlist_state.h"
#include "filesystem/r5provider.h"
#include "launcher/launcher.h"
#include "materialsystem/imaterialsystem.h"
#include "materialsystem/r2look_shadersources.h"
#include "materialsystem/shaderpacks.h"
#include "materialsystem/shaderapidx11/shadermanager.h"
#include "tier1/convar.h"
#include "tier1/icvar.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <set>

static ConVar r2port_builtin_shaders("r2port_builtin_shaders", "1", FCVAR_CLIENTDLL,
	"Enable the built-in R2/R5 shader and lighting pack on converted Titanfall 2 and Apex maps "
	"(0 = native shaders unless an external addon supplies one). Stock Titanfall 1 maps and the menu always retain native rendering.");

namespace
{
constexpr size_t MAX_PACK_TEXT = 4 * 1024 * 1024;
constexpr size_t MAX_PACK_MEMBERS = 128;
constexpr size_t MAX_PACK_BYTES = 32 * 1024 * 1024;
constexpr std::string_view CACHE_REVISION = "addon-shaders-vcs6-1";

struct Source_t
{
	std::string member;
	std::string text;
};
struct Pack_t
{
	ShaderPackSettings_t settings;
	std::string addon, declaration, manifest, identity;
	std::vector<std::string> maps;
	std::map<std::string, Source_t, std::less<>> sources, includes;
	std::vector<std::pair<std::string, std::string>> cvars;
};
struct Program_t
{
	std::string pixelName, vertexName;
	bool pixel = false, vertex = false;
	std::string error;
};
struct ProgramRequest_t
{
	std::string role, variant, macros;
	Program_t* program;
};
struct SavedCvar_t
{
	ConVar* variable;
	std::string value;
};

// Catalog changes and map-boundary bookkeeping are serialized. Render readers
// use the atomic active pointer; every published owner survives later catalogs.
std::mutex s_CatalogMutex;
std::vector<std::unique_ptr<Pack_t>> s_Owners;
std::vector<const Pack_t*> s_Catalog;
std::unique_ptr<Pack_t> s_BuiltInR2Pack;
std::unique_ptr<Pack_t> s_BuiltInR5Pack;
std::atomic<const Pack_t*> s_Active{ nullptr };
std::atomic<uint64> s_MaterialGeneration{ 0 };
const Pack_t* s_CvarsApplied = nullptr;
std::vector<SavedCvar_t> s_SavedCvars;
bool s_CatalogReady = false, s_ReloadPending = false;
std::string s_Map;

std::mutex s_ProgramMutex;
std::map<std::string, Program_t, std::less<>> s_Programs;
std::map<const Pack_t*, std::vector<ProgramRequest_t>> s_Requests;
std::map<std::string, std::string, std::less<>> s_Files;
std::atomic<bool> s_HasFiles{ false };
std::filesystem::path s_CacheDir;

std::string Lower(std::string text)
{
	for (char& c : text)
		c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
	return text;
}

bool Identifier(const std::string_view text)
{
	if (text.empty())
		return false;
	for (const unsigned char c : text)
		if (!(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9') && c != '_')
			return false;
	return true;
}

bool SafeMember(const std::string_view member)
{
	if (member.empty() || member.size() >= MAX_PATH || member.front() == '/' || member.back() == '/')
		return false;
	size_t start = 0;
	for (size_t i = 0; i <= member.size(); ++i)
	{
		if (i < member.size() && member[i] != '/')
			continue;
		const std::string_view part = member.substr(start, i - start);
		if (!AddonList_IsSafeName(part))
			return false;
		start = i + 1;
	}
	return true;
}

bool ReadText(const std::string& addon, const std::string& member, std::string& text)
{
	std::vector<uint8> bytes;
	if (!SafeMember(member) || !Addons_ReadFile(addon.c_str(), member.c_str(), MAX_PACK_TEXT, bytes))
		return false;
	text.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
	return text.find('\0') == std::string::npos;
}

// Only finite numeric values are accepted, and only actual visual knobs, never
// arbitrary commands, aliases, gameplay/network cvars or command text.
bool AllowedCvar(const std::string_view name)
{
	static constexpr const char* names[] =
	{
		"mat_sky_scale", "mat_envmap_scale", "r_rimlight", "mat_rimlightnearstrength", "mat_rimlightfarstrength",
		"r_hbaoenabled", "r_hbaoready", "r_hbaoradius", "r_hbaointensity", "r_hbaoexponent", "r_hbaoblurradius",
		"r2port_sso_strength", "r2port_ao_blur", "r2port_ao_detail", "r2port_ao_luma", "r2port_ao_luma_lo",
		"r2port_ao_luma_hi", "r2port_ao_tech", "r2port_ao_radius", "r2port_ao_intensity", "r2port_ao_exponent",
		"mat_tonemap_percent_bright_pixels", "mat_tonemap_percent_target", "mat_hdr_manual_tonemap_rate"
	};
	for (const char* const allowed : names)
		if (name == allowed)
			return true;
	return false;
}

bool ParseFloat(const std::string& text, float& value)
{
	char* end = nullptr;
	value = strtof(text.c_str(), &end);
	return end != text.c_str() && *end == '\0' && std::isfinite(value);
}

bool ParseBool(const std::string& text, bool& value)
{
	if (text != "0" && text != "1")
		return false;
	value = text == "1";
	return true;
}

bool ParseMaps(const std::string& text, std::vector<std::string>& maps)
{
	size_t i = 0;
	while (i < text.size())
	{
		while (i < text.size() && (text[i] == ',' || isspace(static_cast<unsigned char>(text[i]))))
			++i;
		const size_t start = i;
		while (i < text.size() && text[i] != ',' && !isspace(static_cast<unsigned char>(text[i])))
			++i;
		if (start == i)
			break;
		std::string name = Lower(text.substr(start, i - start));
		if (!Identifier(name))
			return false; // No wildcards, path prefixes, extensions or implicit all-map syntax.
		maps.push_back(std::move(name));
	}
	return !maps.empty();
}

bool Defines(const char* macros, std::string& prefix)
{
	if (!macros)
		return true;
	for (const char* p = macros; *p;)
	{
		const char* const end = strchr(p, ';');
		const std::string_view item(p, end ? static_cast<size_t>(end - p) : strlen(p));
		p += item.size() + (end ? 1 : 0);
		if (item.empty())
			continue;
		const size_t equals = item.find('=');
		const std::string_view name = item.substr(0, equals);
		const std::string_view value = equals == std::string_view::npos ? "1" : item.substr(equals + 1);
		if (!Identifier(name) || isdigit(static_cast<unsigned char>(name.front())) || value.empty()
			|| value.find_first_of("\r\n#") != std::string_view::npos)
			return false;
		prefix += "#define ";
		prefix.append(name);
		prefix += ' ';
		prefix.append(value);
		prefix += '\n';
	}
	return true;
}

bool ReadPack(Pack_t& pack, std::string& error)
{
	if (!ReadText(pack.addon, pack.declaration, pack.manifest))
	{
		error = "manifest is missing, empty, unsafe or exceeds 4 MiB";
		return false;
	}
	std::vector<std::pair<std::string, std::string>> values;
	if (!AddonInfo_Parse(pack.manifest, values))
	{
		error = "manifest must be a flat KeyValues object";
		return false;
	}
	std::set<std::string> keys;
	for (const auto& item : values)
	{
		const std::string key = Lower(item.first);
		const std::string& value = item.second;
		bool ok = keys.insert(key).second;
		if (key == "maps") ok = ok && ParseMaps(value, pack.maps);
		else if (key == "tag") { pack.settings.svTag = value; ok = ok && Identifier(value) && value.size() <= 32; }
		else if (key == "world_defines") { pack.settings.svWorldDefines = value; std::string prefix; ok = ok && Defines(value.c_str(), prefix); }
		else if (key == "model_defines") { pack.settings.svModelDefines = value; std::string prefix; ok = ok && Defines(value.c_str(), prefix); }
		else if (key == "packed_materials") ok = ok && ParseBool(value, pack.settings.bPackedMaterials);
		else if (key == "sso") ok = ok && ParseBool(value, pack.settings.bSso);
		else if (key == "bicubic") ok = ok && ParseBool(value, pack.settings.bBicubic);
		else if (key == "world") ok = ok && ParseBool(value, pack.settings.bWorld);
		else if (key == "models") ok = ok && ParseBool(value, pack.settings.bModels);
		else if (key == "display_curve") ok = ok && ParseFloat(value, pack.settings.flDisplayCurve) && pack.settings.flDisplayCurve >= 0 && pack.settings.flDisplayCurve <= 1;
		else if (key == "sharpen_amount") ok = ok && ParseFloat(value, pack.settings.flSharpenAmount) && pack.settings.flSharpenAmount >= 0 && pack.settings.flSharpenAmount <= 1;
		else if (key == "sharpen_denoise") ok = ok && ParseFloat(value, pack.settings.flSharpenDenoise) && pack.settings.flSharpenDenoise >= 0 && pack.settings.flSharpenDenoise <= 1;
		else if (key == "sharpen_width") ok = ok && ParseFloat(value, pack.settings.flSharpenWidth) && pack.settings.flSharpenWidth > 0 && pack.settings.flSharpenWidth <= 8;
		else if (key.compare(0, 7, "source.") == 0 || key.compare(0, 8, "include.") == 0)
		{
			const bool source = key[0] == 's';
			const std::string name = source ? key.substr(7) : item.first.substr(8);
			ok = ok && (source ? Identifier(name) : SafeMember(name)) && SafeMember(value);
			if (ok)
				(source ? pack.sources : pack.includes).emplace(name, Source_t{ value, {} });
		}
		else if (key.compare(0, 5, "cvar.") == 0)
		{
			const std::string name = key.substr(5);
			float numeric = 0;
			ok = ok && AllowedCvar(name) && ParseFloat(value, numeric);
			if (ok) pack.cvars.emplace_back(item.first.substr(5), value);
		}
		else ok = false;
		if (!ok)
		{
			error = "invalid, duplicate or unsupported manifest key/value: " + item.first + " = " + value;
			return false;
		}
	}
	if (pack.maps.empty() || pack.sources.empty() || pack.sources.size() + pack.includes.size() > MAX_PACK_MEMBERS)
	{
		error = "required explicit maps/source roles are absent, or more than 128 source/include members were declared";
		return false;
	}
	size_t bytes = pack.manifest.size();
	for (auto* const members : { &pack.sources, &pack.includes })
		for (auto& member : *members)
		{
			if (!ReadText(pack.addon, member.second.member, member.second.text))
			{
				error = "cannot read declared member " + member.second.member;
				return false;
			}
			bytes += member.second.text.size();
			if (bytes > MAX_PACK_BYTES)
			{
				error = "declared source/include text exceeds 32 MiB";
				return false;
			}
		}
	if (!keys.count("world")) pack.settings.bWorld = pack.sources.count("world") != 0;
	if (!keys.count("models")) pack.settings.bModels = pack.sources.count("models") != 0;
	if ((pack.settings.bWorld && !pack.sources.count("world")) || (pack.settings.bModels && !pack.sources.count("models")))
	{
		error = "world/models enabled without its source role";
		return false;
	}
	if (pack.settings.bPackedMaterials && !pack.settings.bWorld)
	{
		error = "packed_materials requires an enabled source.world shader to consume its carriers";
		return false;
	}
	if (pack.settings.bSso && !pack.sources.count("ao_composite"))
	{
		error = "sso requires source.ao_composite to produce its occlusion texture";
		return false;
	}
	return true;
}

bool BuiltInPackDisabledByEnv()
{
	static const bool s_bDisabled = []() -> bool
	{
		char szValue[16] = {};
		const DWORD nLength = GetEnvironmentVariableA("R2_UBER", szValue, static_cast<DWORD>(sizeof(szValue)));
		if (nLength == 0 || nLength >= static_cast<DWORD>(sizeof(szValue)))
			return false;
		return strcmp(szValue, "0") == 0 || _stricmp(szValue, "off") == 0;
	}();
	return s_bDisabled;
}

bool BuiltInPackAllowed()
{
	return !IsDedicated() && r2port_builtin_shaders.GetBool() && !BuiltInPackDisabledByEnv();
}

// Lazily initializes the immutable built-in packs for converted R2 and R5/Apex
// maps. Never selected for stock Titanfall 1 maps or the menu.
std::unique_ptr<Pack_t> CreateBuiltInPackLocked(const bool bApex)
{
	auto pack = std::make_unique<Pack_t>();
	pack->addon = "builtin";
	pack->declaration = bApex ? "r5_lighting" : "r2_lighting";
	// Share identity/manifest so compiled VCS shaders are reused across R2 and R5.
	pack->identity = "builtin:r2_lighting";
	pack->manifest = "builtin:r2_lighting:1";
	pack->settings.svId = bApex ? "builtin:r5_lighting" : "builtin:r2_lighting";
	pack->settings.svTag = bApex ? "r5" : "r2";
	pack->settings.svWorldDefines = "R2_T_SO=1;R2_T_LOD=1;R2_T_FENV=1;R2_T_GGX=1";
	pack->settings.svModelDefines = "R2_T_SO=1;R2_T_LOD=1;R2_T_FENV=1;R2_T_GGX=1";
	pack->settings.bWorld = true;
	pack->settings.bModels = true;
	pack->settings.bPackedMaterials = true;
	pack->settings.bSso = true;
	pack->settings.bBicubic = true;
	// R2 maps use TFO's native Engine_Post + r2look_postfx display curve (v5.1.2).
	// Apex/R5 maps run Frostbite tonemapping + ST.2084 PQ LUT in r2look_hdr_post,
	// so keep the secondary display curve at 0.0 to avoid double-curving.
	pack->settings.flDisplayCurve = bApex ? 0.0f : 1.0f;
	pack->settings.flSharpenAmount = 0.0f;
	pack->settings.flSharpenDenoise = 0.5f;
	pack->settings.flSharpenWidth = 1.0f;

	std::string svXeGtao;
	for (const char* const pszChunk : s_pszXeGtaoHlslChunks)
		svXeGtao += pszChunk;

	pack->sources.emplace("world", Source_t{ "shaders/world.hlsl", s_szUberLmgSource });
	pack->sources.emplace("models", Source_t{ "shaders/models.hlsl", s_szUberVlgSource });
	pack->sources.emplace("dome", Source_t{ "shaders/dome_native.hlsl", s_szUtDomeSource });
	pack->sources.emplace("dome_screenspace", Source_t{ "shaders/dome.hlsl", s_szDomeSource });
	pack->sources.emplace("probe", Source_t{ "shaders/probe.hlsl", s_szProbeSource });
	pack->sources.emplace("postfx", Source_t{ "shaders/postfx.hlsl", s_szPostfxSource });
	pack->sources.emplace("ao_composite", Source_t{ "shaders/ao_composite.hlsl", s_szAoCompositeSource });
	pack->sources.emplace("xegtao", Source_t{ "shaders/xegtao.hlsl", std::move(svXeGtao) });
	pack->includes.emplace("r2_common.hlsli", Source_t{ "shaders/r2_common.hlsli", s_szCommonInclude });

	// Lighting preset scoped strictly to converted maps; HostFrame saves and
	// RestoreCvars restores the player's values on menu, stock R1, and R2<->R5 switches.
	if (bApex)
	{
		pack->cvars =
		{
			{ "mat_sky_scale", "1.0" },
			{ "mat_envmap_scale", "1.0" },
			{ "r_rimlight", "1" },
			{ "mat_rimlightnearstrength", "0.35" },
			{ "mat_rimlightfarstrength", "4.0" },
			{ "r_hbaoEnabled", "1" },
			{ "r_hbaoReady", "1" },
			// Expose for scene midtones (~60th percentile) like Apex's geometric-mean
			// auto-exposure instead of TFO's 98th-percentile highlight lock (2%/60%).
			{ "mat_tonemap_percent_bright_pixels", "40.0" },
			{ "mat_tonemap_percent_target", "37.0" },
			{ "mat_hdr_manual_tonemap_rate", "2.5" },
		};
	}
	else
	{
		pack->cvars =
		{
			{ "mat_sky_scale", "1.6" },
			{ "mat_envmap_scale", "2" },
			{ "r_rimlight", "1" },
			{ "mat_rimlightnearstrength", "0.5" },
			{ "mat_rimlightfarstrength", "15" },
			{ "r_hbaoEnabled", "1" },
			{ "r_hbaoReady", "1" },
		};
	}

	return pack;
}

const Pack_t* GetBuiltInPackLocked(const bool bApex)
{
	std::unique_ptr<Pack_t>& slot = bApex ? s_BuiltInR5Pack : s_BuiltInR2Pack;
	if (!slot)
		slot = CreateBuiltInPackLocked(bApex);
	return slot.get();
}

const Pack_t* SelectPackForMapLocked(const std::string& svLowerMap, const bool bConverted)
{
	if (svLowerMap.empty())
		return nullptr;
	for (const Pack_t* const pack : s_Catalog)
		if (std::find(pack->maps.begin(), pack->maps.end(), svLowerMap) != pack->maps.end())
			return pack;
	if (bConverted && BuiltInPackAllowed())
		return GetBuiltInPackLocked(R5Provider_IsApexMap(svLowerMap));
	return nullptr;
}

void ReloadCatalogLocked()
{
	std::vector<AddonInfo_t> addons;
	if (!Addons_GetList(addons))
		return;
	std::vector<const Pack_t*> catalog;
	for (const AddonInfo_t& addon : addons)
	{
		if (!addon.m_bEnabled)
			continue;
		const std::string* declaration = nullptr;
		bool duplicate = false;
		for (const auto& item : addon.m_KeyValues)
			if (_stricmp(item.first.c_str(), "shaderpack") == 0)
			{
				duplicate = declaration != nullptr;
				declaration = &item.second;
			}
		if (!declaration)
			continue; // No shader directory scan, cache creation or compilation.
		auto owner = std::make_unique<Pack_t>();
		owner->addon = addon.m_Name;
		owner->declaration = *declaration;
		owner->settings.svId = addon.m_Name + ":" + *declaration;
		owner->settings.svTag = "pack";
		owner->identity = Addons_GetDirectory() + "/" + addon.m_Name + ":" + *declaration;
		std::string error;
		if (duplicate || !ReadPack(*owner, error))
		{
			Warning(eDLL_T::MS, "Shader pack '%s' rejected: %s; native shaders remain available. Fix the addon and run shaderpacks_reload before loading a map.\n",
				owner->settings.svId.c_str(), duplicate ? "duplicate addoninfo shaderpack declaration" : error.c_str());
			continue;
		}
		catalog.push_back(owner.get());
		s_Owners.push_back(std::move(owner));
	}
	{
		std::lock_guard<std::mutex> lock(s_ProgramMutex);
		// Failed programs have never been published to native materials. A
		// requested catalog refresh may retry after a filesystem/compiler fix.
		for (auto& requests : s_Requests)
			requests.second.erase(std::remove_if(requests.second.begin(), requests.second.end(),
				[](const ProgramRequest_t& request) { return !request.program->error.empty(); }), requests.second.end());
		for (auto program = s_Programs.begin(); program != s_Programs.end();)
			if (!program->second.error.empty()) program = s_Programs.erase(program);
			else ++program;
	}
	s_Catalog = std::move(catalog);
	s_CatalogReady = true;
	s_ReloadPending = false;
	Msg(eDLL_T::MS, "Shader packs: %zu enabled addon declarations (built-in R2/R5 pack %s); selection changes at the next level boundary.\n",
		s_Catalog.size(), BuiltInPackAllowed() ? "enabled" : "disabled");
}

void ReloadCatalog()
{
	std::lock_guard<std::mutex> lock(s_CatalogMutex);
	ReloadCatalogLocked();
}

Program_t& BuildProgram(const Pack_t& pack, const char* role, const char* variant, const char* macros);

void RefreshMaterials(const Pack_t* pack)
{
	const Pack_t* const previous = s_Active.load(std::memory_order_acquire);
	if (previous == pack)
		return;
	// A shutdown/load can select the same pack again before the next host frame.
	// Consumers must observe the material lifetime, not just the pack pointer.
	s_MaterialGeneration.fetch_add(1, std::memory_order_acq_rel);
	s_Active.store(pack, std::memory_order_release);
	ShaderManager_RequestShaderPackCapabilities(pack && pack->settings.bSso, pack && pack->settings.bBicubic);
	// Unlike a draw-time map gate, the native reload discards retained shader
	// parameter blocks and snapshots, then reruns the native material selectors.
	// Only call at post-shutdown/pre-BSP boundaries, never while a map is drawing.
	if (g_pMaterialSystem)
	{
		g_pMaterialSystem->ReloadMaterials(nullptr);
		// This queues native render snapshot teardown/refcount reset before
		// recaching. Capability growth purges unused shader chunks there, not
		// on this loading thread, so previously warm stock shaders get twins.
		g_pMaterialSystem->RecomputeAllStateSnapshots();
	}
	Msg(eDLL_T::MS, "Shader pack selection: %s (map %s); native retained materials reloaded.\n",
		pack ? pack->settings.svId.c_str() : "native", s_Map.empty() ? "menu" : s_Map.c_str());
}

void LevelLoading(const char* map, const bool converted)
{
	std::lock_guard<std::mutex> lock(s_CatalogMutex);
	if (!s_CatalogReady || s_ReloadPending)
		ReloadCatalogLocked();
	s_Map = Lower(map ? map : "");
	const Pack_t* selected = SelectPackForMapLocked(s_Map, converted);
	if (selected && selected->settings.bPackedMaterials)
	{
		// The provider will author AO/cavity carriers only after publication.
		// Reject a malformed selected world program before it can create VMTs
		// which the fallback native shader would misinterpret as detail maps.
		std::lock_guard<std::mutex> programLock(s_ProgramMutex);
		const std::string defines = "R2_T_PACK=1;" + selected->settings.svWorldDefines;
		const Program_t& preflight = BuildProgram(*selected, "world", "selected_pack_preflight", defines.c_str());
		if (!preflight.pixel)
		{
			Warning(eDLL_T::MS, "Shader pack '%s' rejected for map '%s': packed world preflight failed: %s. Native materials/shaders retained; fix the source and use shaderpacks_reload before loading the map again.\n",
				selected->settings.svId.c_str(), s_Map.c_str(), preflight.error.c_str());
			selected = nullptr;
		}
	}
	RefreshMaterials(selected);
}

void RestoreCvars()
{
	for (const SavedCvar_t& saved : s_SavedCvars)
		saved.variable->SetValue(saved.value.c_str());
	s_SavedCvars.clear();
	s_CvarsApplied = nullptr;
}

void HostFrame(double)
{
	const Pack_t* const pack = s_Active.load(std::memory_order_acquire);
	if (pack == s_CvarsApplied)
		return;
	RestoreCvars();
	if (!pack || !g_pCVar)
		return;
	for (const auto& setting : pack->cvars)
	{
		ConVar* const var = g_pCVar->FindVar(setting.first.c_str());
		if (!var)
		{
			Warning(eDLL_T::MS, "Shader pack '%s': visual cvar '%s' does not exist in this runtime.\n", pack->settings.svId.c_str(), setting.first.c_str());
			continue;
		}
		s_SavedCvars.push_back({ var, var->GetString() });
		var->SetValue(setting.second.c_str());
	}
	s_CvarsApplied = pack;
}

bool ResolveInclude(const void* context, const std::string_view name, std::string& text)
{
	const Pack_t& pack = *static_cast<const Pack_t*>(context);
	const auto found = pack.includes.find(name);
	if (found == pack.includes.end())
		return false;
	text = found->second.text;
	return true;
}

void HashPart(uint64& first, uint64& second, const std::string_view text)
{
	const std::string length = std::to_string(text.size()) + ":";
	first = R2Look_HashBytes(text, R2Look_HashBytes(length, first));
	second = R2Look_HashBytes(text, R2Look_HashBytes(length, second));
}

std::string ProgramName(const Pack_t& pack, const char* role, const char* variant, const std::string& text)
{
	uint64 first = 14695981039346656037ull, second = 7809847782465536322ull;
	for (const std::string_view part : { CACHE_REVISION, std::string_view(pack.identity), std::string_view(pack.manifest),
		std::string_view(role), std::string_view(variant), std::string_view(text) })
		HashPart(first, second, part);
	for (const auto& member : pack.includes)
	{
		HashPart(first, second, member.first);
		HashPart(first, second, member.second.member);
		HashPart(first, second, member.second.text);
	}
	char name[40];
	snprintf(name, sizeof(name), "sp_%016llx%016llx", static_cast<unsigned long long>(first), static_cast<unsigned long long>(second));
	return name;
}

bool WriteBytes(const std::filesystem::path& path, const std::vector<uint8>& bytes)
{
	std::filesystem::path temp = path;
	temp += L".tmp";
	bool written = false;
	{
		std::ofstream output(temp, std::ios::binary | std::ios::trunc);
		output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		output.close();
		written = output.good();
	}
	std::error_code ec;
	if (written)
	{
		std::filesystem::remove(path, ec);
		ec.clear();
		std::filesystem::rename(temp, path, ec);
		if (!ec)
			return true;
	}
	std::filesystem::remove(temp, ec);
	return false;
}

bool ReadCached(const std::filesystem::path& path, const size_t statics, const size_t records)
{
	std::ifstream input(path, std::ios::binary | std::ios::ate);
	if (!input)
		return false;
	const std::streamoff size = input.tellg();
	if (size < 28 || size > 64 * 1024 * 1024)
		return false;
	std::vector<uint8> bytes(static_cast<size_t>(size));
	input.seekg(0);
	input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	return input.good() && R2Look_ValidateVcs(bytes, statics, records).empty();
}

Program_t& BuildProgram(const Pack_t& pack, const char* role, const char* variant, const char* macros)
{
	auto& requests = s_Requests[&pack];
	const std::string_view requestedMacros = macros ? macros : "";
	for (const ProgramRequest_t& request : requests)
		if (request.role == role && request.variant == variant && request.macros == requestedMacros)
			return *request.program;
	const auto source = pack.sources.find(role);
	std::string text;
	const bool valid = Defines(macros, text);
	if (source != pack.sources.end()) text += source->second.text;
	const std::string name = ProgramName(pack, role, variant, text);
	const auto existing = s_Programs.find(name);
	if (existing != s_Programs.end())
	{
		requests.push_back({ role, variant, std::string(requestedMacros), &existing->second });
		return existing->second;
	}
	Program_t& result = s_Programs[name];
	requests.push_back({ role, variant, std::string(requestedMacros), &result });
	result.pixelName = name + "_ps40";
	result.vertexName = name + "_vs40";
	if (!valid || source == pack.sources.end())
	{
		result.error = "missing source role or malformed variant defines";
		return result;
	}
	std::error_code ec;
	if (s_CacheDir.empty())
		s_CacheDir = std::filesystem::path(Launcher_GetModDir()) / L"shadercache";
	std::filesystem::create_directories(s_CacheDir, ec);
	if (ec)
	{
		result.error = "cannot create cache directory: " + ec.message();
		return result;
	}
	const std::filesystem::path pixel = s_CacheDir / (result.pixelName + ".vcs");
	const std::filesystem::path vertex = s_CacheDir / (result.vertexName + ".vcs");
	const std::filesystem::path color = s_CacheDir / (name + "_vcol_vs40.vcs");
	const bool wantsPixel = text.find("PSMain") != std::string::npos;
	const bool wantsVertex = text.find("VSMain") != std::string::npos || text.find("R2_STANDARD_VS") != std::string::npos;
	size_t statics = 1, records = 1;
	const size_t marker = text.find("// R2_PS_DYNAMIC ");
	if (marker != std::string::npos && wantsPixel && !wantsVertex)
	{
		int dynamic = 0, fixed = 1;
		sscanf_s(text.c_str() + marker + strlen("// R2_PS_DYNAMIC "), "%d %d", &dynamic, &fixed);
		if (dynamic > 0 && fixed > 0) { records = static_cast<size_t>(dynamic); statics = static_cast<size_t>(fixed); }
	}
	const bool cached = (wantsPixel || wantsVertex) && (!wantsPixel || ReadCached(pixel, statics, records))
		&& (!wantsVertex || (ReadCached(vertex, 1, 1) && ReadCached(color, 1, 1)));
	if (cached)
	{
		result.pixel = wantsPixel;
		result.vertex = wantsVertex;
	}
	else
	{
		const R2LookBuiltShader built = R2Look_BuildShader(pack.settings.svId + "/" + role, text, &ResolveInclude, &pack);
		result.error = built.svError;
		if (result.error.empty() && built.bHasPixel)
		{
			result.error = R2Look_ValidateVcs(built.pixelVcs, built.nPixelStatics, built.nPixelRecords);
			if (result.error.empty() && !WriteBytes(pixel, built.pixelVcs)) result.error = "cannot write pixel VCS";
		}
		if (result.error.empty() && built.bHasVertex)
		{
			result.error = R2Look_ValidateVcs(built.vertexVcs, 1);
			if (result.error.empty()) result.error = R2Look_ValidateVcs(built.vertexColorVcs, 1);
			if (result.error.empty() && (!WriteBytes(vertex, built.vertexVcs) || !WriteBytes(color, built.vertexColorVcs)))
				result.error = "cannot write vertex VCS";
		}
		if (result.error.empty())
		{
			result.pixel = built.bHasPixel;
			result.vertex = built.bHasVertex;
		}
	}
	if (!result.error.empty())
	{
		// Only this content-addressed generation is removed. Previously published
		// programs stay valid for any native material still referencing them.
		std::filesystem::remove(pixel, ec);
		std::filesystem::remove(vertex, ec);
		std::filesystem::remove(color, ec);
		Warning(eDLL_T::MS, "Shader pack '%s', role '%s' rejected: %s; native shader path retained.\n", pack.settings.svId.c_str(), role, result.error.c_str());
		return result;
	}
	if (result.pixel) s_Files.emplace(result.pixelName, pixel.string());
	if (result.vertex)
	{
		s_Files.emplace(result.vertexName, vertex.string());
		s_Files.emplace(name + "_vcol_vs40", color.string());
	}
	s_HasFiles.store(!s_Files.empty(), std::memory_order_release);
	Msg(eDLL_T::MS, "Shader pack '%s' role '%s' variant '%s': %s (%s).\n", pack.settings.svId.c_str(), role, variant, name.c_str(), cached ? "cached" : "compiled");
	return result;
}
} // namespace

const ShaderPackSettings_t* ShaderPacks_GetActive()
{
	const Pack_t* const pack = s_Active.load(std::memory_order_acquire);
	return pack ? &pack->settings : nullptr;
}

bool ShaderPacks_ExpectsPackedMaterials(const char* const map)
{
	if (IsDedicated() || !map || !*map)
		return false;
	std::lock_guard<std::mutex> lock(s_CatalogMutex);
	const std::string svMap = Lower(map);
	if (svMap == s_Map)
	{
		const Pack_t* const active = s_Active.load(std::memory_order_acquire);
		return active && active->settings.bWorld && active->settings.bPackedMaterials;
	}
	const Pack_t* const selected = SelectPackForMapLocked(svMap, CModelLoader::IsConvertedMap(svMap.c_str()));
	return selected && selected->settings.bWorld && selected->settings.bPackedMaterials;
}

uint64 ShaderPacks_GetMaterialGeneration()
{
	return s_MaterialGeneration.load(std::memory_order_acquire);
}

bool ShaderPacks_HasRole(const char* const role)
{
	const Pack_t* const pack = s_Active.load(std::memory_order_acquire);
	return pack && role && pack->sources.find(role) != pack->sources.end();
}

R2LookCompileResult ShaderPacks_Compile(const char* const role, const R2LookCompileRequest& request)
{
	const Pack_t* const pack = s_Active.load(std::memory_order_acquire);
	if (!pack || !role)
		return { false, {}, "no shader pack is selected for this level" };
	const auto source = pack->sources.find(role);
	if (source == pack->sources.end())
		return { false, {}, "selected shader pack has no source role '" + std::string(role) + "'" };
	R2LookCompileRequest owned = request;
	owned.svSourceName = pack->settings.svId + "/" + source->second.member;
	owned.svSource = source->second.text;
	owned.pfnIncludes = &ResolveInclude;
	owned.pIncludeContext = pack;
	return R2Look_CompileHlsl(owned);
}

bool ShaderPacks_EnsureVariant(const char* const role, const char* const variant, const char* const macros, std::string& runtimePixelName)
{
	const Pack_t* const pack = s_Active.load(std::memory_order_acquire);
	if (!pack || !role || !variant || pack->sources.find(role) == pack->sources.end())
		return false;
	std::lock_guard<std::mutex> lock(s_ProgramMutex);
	Program_t& program = BuildProgram(*pack, role, variant, macros);
	if (!program.pixel)
		return false;
	runtimePixelName = program.pixelName;
	return true;
}

bool ShaderPacks_GetShader(const char* const role, const char** const pixelName, const char** const vertexName)
{
	if (pixelName) *pixelName = nullptr;
	if (vertexName) *vertexName = nullptr;
	const Pack_t* const pack = s_Active.load(std::memory_order_acquire);
	if (!pack || !role || pack->sources.find(role) == pack->sources.end())
		return false;
	std::lock_guard<std::mutex> lock(s_ProgramMutex);
	Program_t& program = BuildProgram(*pack, role, "default", "");
	if (pixelName && program.pixel) *pixelName = program.pixelName.c_str();
	if (vertexName && program.vertex) *vertexName = program.vertexName.c_str();
	return program.pixel;
}

bool ShaderPacks_ResolveFile(const char* const relative, char* const absolute, const size_t size)
{
	if (!relative || !absolute || size == 0 || !s_HasFiles.load(std::memory_order_acquire))
		return false;
	// Reject ordinary filesystem requests without allocations, locking or I/O.
	static constexpr char prefix[] = "shaders/fxc/";
	constexpr size_t prefixSize = sizeof(prefix) - 1;
	size_t length = 0;
	char normalized[MAX_PATH];
	for (; relative[length] && length < sizeof(normalized) - 1; ++length)
	{
		const unsigned char c = static_cast<unsigned char>(relative[length]);
		normalized[length] = c == '\\' ? '/' : static_cast<char>(tolower(c));
	}
	if (relative[length] || length <= prefixSize + 4 || memcmp(normalized, prefix, prefixSize) != 0
		|| memcmp(normalized + length - 4, ".vcs", 4) != 0)
		return false;
	const std::string_view stem(normalized + prefixSize, length - prefixSize - 4);
	std::lock_guard<std::mutex> lock(s_ProgramMutex);
	const auto file = s_Files.find(stem);
	if (file == s_Files.end() || file->second.size() >= size)
		return false;
	memcpy(absolute, file->second.c_str(), file->second.size() + 1);
	return true;
}

void ShaderPacks_GetPatchCapabilities(bool& sso, bool& bicubic)
{
	const Pack_t* const pack = s_Active.load(std::memory_order_acquire);
	sso = pack && pack->settings.bSso;
	bicubic = pack && pack->settings.bBicubic;
}

void ShaderPacks_OnLevelShutdown()
{
	std::lock_guard<std::mutex> lock(s_CatalogMutex);
	s_Map.clear();
	CModelLoader::OnLevelShutdown();
	RefreshMaterials(nullptr);
}

void R2LookShaderOverride_PrintStatus();

static void ShaderPacks_Status(const CCommand&)
{
	std::lock_guard<std::mutex> catalogLock(s_CatalogMutex);
	const Pack_t* const active = s_Active.load(std::memory_order_acquire);
	const bool bConverted = !s_Map.empty() && CModelLoader::IsConvertedMap(s_Map.c_str());
	Msg(eDLL_T::MS, "Shader packs: %zu enabled addon declarations; built-in R2/R5 pack %s; map '%s' (%s); active '%s'; catalog reload %s.\n",
		s_Catalog.size(), BuiltInPackAllowed() ? "enabled" : "disabled",
		s_Map.empty() ? "menu" : s_Map.c_str(), s_Map.empty() ? "menu" : (bConverted ? "converted" : "stock"),
		active ? active->settings.svId.c_str() : "native", s_ReloadPending ? "queued for next level" : "not queued");
	for (const Pack_t* const builtIn : { s_BuiltInR2Pack.get(), s_BuiltInR5Pack.get() })
		if (builtIn)
			Msg(eDLL_T::MS, "  %s: converted %s maps, %zu sources, %zu includes; world=%d models=%d sso=%d bicubic=%d\n",
				builtIn->settings.svId.c_str(), builtIn->settings.svTag.c_str(), builtIn->sources.size(), builtIn->includes.size(),
				builtIn->settings.bWorld, builtIn->settings.bModels, builtIn->settings.bSso, builtIn->settings.bBicubic);
	for (const Pack_t* const pack : s_Catalog)
		Msg(eDLL_T::MS, "  %s: %zu exact maps, %zu sources, %zu includes; world=%d models=%d sso=%d bicubic=%d\n", pack->settings.svId.c_str(),
			pack->maps.size(), pack->sources.size(), pack->includes.size(), pack->settings.bWorld, pack->settings.bModels, pack->settings.bSso, pack->settings.bBicubic);
	{
		std::lock_guard<std::mutex> lock(s_ProgramMutex);
		Msg(eDLL_T::MS, "  %zu retained native program generations; %zu retained files.\n", s_Programs.size(), s_Files.size());
		for (const auto& program : s_Programs)
			if (!program.second.error.empty())
				Msg(eDLL_T::MS, "  %s FAILED: %s\n", program.first.c_str(), program.second.error.c_str());
	}
	ShaderManager_PrintShaderPackStatus();
	R2LookShaderOverride_PrintStatus();
}

static void ShaderPacks_Reload(const CCommand&)
{
	std::lock_guard<std::mutex> lock(s_CatalogMutex);
	s_ReloadPending = true;
	Msg(eDLL_T::MS, "Shader pack source/catalog refresh queued for the next level load. No unsafe live shader/material reload is performed. "
		"Disconnect/load a map to apply; the native material lifecycle rebuilds retained snapshots at that boundary. "
		"Changed content receives new native shader names; unchanged content reuses its validated VCS cache.\n");
}

static ConCommand shaderpacks_status("shaderpacks_status", &ShaderPacks_Status, "Show enabled map-scoped shader packs, native program failures and selector counters", FCVAR_CLIENTDLL);
static ConCommand shaderpacks_reload("shaderpacks_reload", &ShaderPacks_Reload, "Queue source/catalog refresh for the next safe native material/level boundary (not live reload)", FCVAR_CLIENTDLL);

ON_DLL_LOAD_CLIENT("engine.dll", ShaderPackLifecycle, [](CModule&)
{
	FileSystem_AddAddonsChangedCallback(&ReloadCatalog);
	CModelLoader::AddLevelCallback(&LevelLoading);
	HostState_AddGameShutdownCallback([]
	{
		// TFO can retain the client material world after disconnect. The host
		// boundary must still remove the pack from the menu's retained draws.
		std::lock_guard<std::mutex> lock(s_CatalogMutex);
		s_Map.clear();
		RefreshMaterials(nullptr);
	});
	Host_AddFrameCallback(&HostFrame);
	Host_AddShutdownCallback(&RestoreCvars);
});
