//=============================================================================//
// Purpose: Enabled-addon Miles configuration and immutable bank catalog.
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "game/client/r1/sound_eventtable.h"
#include "game/client/r1/sound_internal.h"
#include "filesystem/addons.h"
#include "filesystem/titanfall2_install.h"
#include "engine/audio/sound_audio_file.h"
#include "codecs/sound_cache.h"
#include "filesystem/addonlist_state.h"
#include "filesystem.h"
#include "tier1/utlbuffer.h"
#include "tier2/tier2.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <unordered_set>

struct MilesCatalogAddonConfig_t
{
	std::string m_Runtime;
	std::string m_Codec;
	std::string m_Project;
	std::string m_Language = "english";
	std::vector<MilesBankConfig_t> m_Banks;
	std::vector<std::string> m_Tags;
	std::vector<MilesControllerConfig_t> m_Controllers;
	// A path named the Titanfall 2 install ("$titanfall2/...") and none was found.
	bool m_bTitanfall2Missing = false;
};

// "$titanfall2/<path>" in a Miles path names that file of the player's Titanfall 2 install, which is found as the
// converted maps find it (R2Install_GetRoot: R1DELTA_TITANFALL2_PATH, the registry, uninstall entries, Steam
// libraries, known folders), so an addon can use Titanfall 2's sound bank without naming a folder of one machine.
constexpr std::string_view MILES_TITANFALL2_PREFIX = "$titanfall2";

// False when the value names the Titanfall 2 install and no install was found.
static bool MilesCatalog_ExpandInstall(const std::string& value, std::string& result)
{
	const size_t n = MILES_TITANFALL2_PREFIX.size();
	if (value.size() <= n || _strnicmp(value.c_str(), MILES_TITANFALL2_PREFIX.data(), n) != 0
		|| (value[n] != '/' && value[n] != '\\'))
	{
		result = value;
		return true;
	}
	const std::filesystem::path& root = R2Install_GetRoot();
	if (root.empty())
		return false;
	result = (root / std::filesystem::u8path(value.substr(n + 1))).lexically_normal().string();
	return true;
}

static std::atomic<const MilesCatalog_t*> s_pCatalog{nullptr};

static std::string MilesCatalog_PathKey(std::string path)
{
	for (char& c : path)
	{
		if (c == '\\') c = '/';
		else if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
	}
	return path;
}

static std::string MilesCatalog_AssetPath(const std::string& path)
{
	return std::filesystem::path(path).lexically_normal().generic_string();
}

static bool MilesCatalog_RuntimePath(const AddonInfo_t& addon, const std::string& value, std::string& result, std::string& error)
{
	std::filesystem::path path(value);
	if (!path.is_absolute())
	{
		if (addon.m_bIsArchive)
		{
			error = "a runtime DLL in an archive requires an absolute loose-file path";
			return false;
		}
		path = std::filesystem::path(Addons_GetDirectory()) / addon.m_Name / path;
	}
	result = path.lexically_normal().string();
	return true;
}

static bool MilesCatalog_ParsePairs(const AddonInfo_t& addon,
	const std::vector<std::pair<std::string, std::string>>& pairs,
	const bool allowManifest, MilesCatalogAddonConfig_t& config, std::string& error)
{
	for (const auto& [key, rawValue] : pairs)
	{
		std::string value;
		if (!MilesCatalog_ExpandInstall(rawValue, value))
		{
			config.m_bTitanfall2Missing = true;
			continue;
		}
		if (_stricmp(key.c_str(), "milesmanifest") == 0)
		{
			if (!allowManifest)
			{
				error = "nested milesmanifest includes are not supported";
				return false;
			}
			std::vector<uint8> bytes;
			std::vector<std::pair<std::string, std::string>> manifest;
			if (!Addons_ReadFile(addon.m_Name.c_str(), value.c_str(), 1024 * 1024, bytes)
				|| !AddonInfo_Parse(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()), manifest))
			{
				error = "cannot read/parse milesmanifest '" + value + "'";
				return false;
			}
			if (!MilesCatalog_ParsePairs(addon, manifest, false, config, error)) return false;
		}
		else if (_stricmp(key.c_str(), "milesruntime") == 0 || _stricmp(key.c_str(), "milescodec") == 0)
		{
			if (value.empty())
			{
				error = "empty Miles DLL path";
				return false;
			}
			std::string& path = _stricmp(key.c_str(), "milesruntime") == 0 ? config.m_Runtime : config.m_Codec;
			if (!MilesCatalog_RuntimePath(addon, value, path, error)) return false;
		}
		else if (_stricmp(key.c_str(), "milesproject") == 0)
			config.m_Project = MilesCatalog_AssetPath(value);
		else if (_stricmp(key.c_str(), "mileslanguage") == 0)
			config.m_Language = value;
		else if (_stricmp(key.c_str(), "milesbank") == 0)
		{
			std::string path = MilesCatalog_AssetPath(value);
			if (path.size() >= 5 && _stricmp(path.c_str() + path.size() - 5, ".mbnk") == 0)
				path.resize(path.size() - 5);
			if (path.empty() || path == ".")
			{
				error = "empty milesbank path";
				return false;
			}
			config.m_Banks.push_back({std::move(path), 0});
		}
		else if (_stricmp(key.c_str(), "milespatches") == 0)
		{
			if (config.m_bTitanfall2Missing)
				continue;
			uint32 count = 0;
			const auto parsed = std::from_chars(value.data(), value.data() + value.size(), count);
			if (config.m_Banks.empty() || parsed.ec != std::errc() || parsed.ptr != value.data() + value.size())
			{
				error = "milespatches must be a nonnegative count following milesbank";
				return false;
			}
			config.m_Banks.back().m_nPatches = count;
		}
		else if (_strnicmp(key.c_str(), "milescontroller.", 16) == 0)
		{
			float scalar = 0.0f;
			const auto parsed = std::from_chars(value.data(), value.data() + value.size(), scalar);
			if (key.size() == 16 || parsed.ec != std::errc() || parsed.ptr != value.data() + value.size()
				|| !std::isfinite(scalar))
			{
				error = "Miles controllers require a name and finite value";
				return false;
			}
			config.m_Controllers.push_back({key.substr(16), scalar});
		}
		else if (_stricmp(key.c_str(), "milestag") == 0)
		{
			if (value.empty() || config.m_Tags.size() == 32)
			{
				error = "milestag requires a name and at most 32 ordered tags";
				return false;
			}
			config.m_Tags.push_back(value);
		}
	}
	return true;
}

static bool MilesCatalog_ReadDigest(const std::string& path, const std::vector<std::string>& tags,
	std::vector<MilesDigestEvent_t>& events, std::string& error)
{
	const int64 size = g_pFullFileSystem->Size(path.c_str(), "GAME");
	if (size < 0)
	{
		error = "digest not found on the GAME search paths";
		return false;
	}
	CUtlBuffer bytes;
	// Digests contain metadata, never the bank or streamed sample payload.
	if (size < static_cast<int64>(sizeof(MilesDigestHeader_t)) || size > 256ll * 1024 * 1024
		|| !g_pFullFileSystem->ReadFile(path.c_str(), "GAME", bytes, size)
		|| bytes.TellPut() != size)
	{
		error = "digest is truncated or exceeds the 256 MiB metadata limit";
		return false;
	}
	return MilesBank_ReadDigest({static_cast<const uint8*>(bytes.Base()), static_cast<size_t>(size)}, tags, events, error);
}

static std::string MilesCatalog_FindStream(const std::string& path)
{
	return g_pFullFileSystem->FileExists(path.c_str(), "GAME") ? path : std::string{};
}

MilesCatalog_t MilesCatalog_Load()
{
	MilesCatalog_t catalog;
	std::vector<AddonInfo_t> addons;
	if (!g_pFullFileSystem || !Addons_GetList(addons)) return catalog;

	std::vector<MilesCatalogAddonConfig_t> configs;
	std::unordered_set<std::string> declaredBanks;
	for (const AddonInfo_t& addon : addons)
	{
		if (!addon.m_bEnabled) continue;
		MilesCatalogAddonConfig_t config;
		std::string error;
		if (!MilesCatalog_ParsePairs(addon, addon.m_KeyValues, true, config, error))
		{
			Warning(eDLL_T::AUDIO, "Miles: configuration rejected in addon '%s': %s\n", addon.m_Name.c_str(), error.c_str());
			return {};
		}
		if (config.m_bTitanfall2Missing)
		{
			Msg(eDLL_T::AUDIO, "Miles: addon '%s' plays Titanfall 2's sound bank, but no Titanfall 2 install was found; "
				"its own sound aliases play instead\n", addon.m_Name.c_str());
			continue;
		}
		if (!config.m_Banks.empty() && (config.m_Project.empty() || config.m_Project == "." || config.m_Language.empty()))
		{
			Warning(eDLL_T::AUDIO, "Miles: addon '%s' declares banks without milesproject/mileslanguage\n", addon.m_Name.c_str());
			return {};
		}
		if (!config.m_Runtime.empty())
		{
			if (!catalog.m_Runtime.empty() && MilesCatalog_PathKey(catalog.m_Runtime) != MilesCatalog_PathKey(config.m_Runtime))
			{
				Warning(eDLL_T::AUDIO, "Miles: addons declare conflicting runtime DLLs; not loading audio\n");
				return {};
			}
			catalog.m_Runtime = std::move(config.m_Runtime);
		}
		if (!config.m_Codec.empty())
		{
			if (!catalog.m_Codec.empty() && MilesCatalog_PathKey(catalog.m_Codec) != MilesCatalog_PathKey(config.m_Codec))
			{
				Warning(eDLL_T::AUDIO, "Miles: addons declare conflicting codec DLLs; not loading audio\n");
				return {};
			}
			catalog.m_Codec = std::move(config.m_Codec);
		}

		// The first enabled addon wins. Within one declaration, the last bank
		// occurrence wins, matching Miles' native last-loaded-bank precedence.
		for (size_t i = config.m_Banks.size(); i-- > 0;)
		{
			const std::string key = MilesCatalog_PathKey(config.m_Project) + '\n' + config.m_Language + '\n' + MilesCatalog_PathKey(config.m_Banks[i].m_Path);
			if (!declaredBanks.insert(key).second) config.m_Banks.erase(config.m_Banks.begin() + i);
		}
		if (!config.m_Banks.empty()) configs.push_back(std::move(config));
	}

	if (configs.empty()) return {};
	if (catalog.m_Runtime.empty())
	{
		Warning(eDLL_T::AUDIO, "Miles: enabled banks require an explicit milesruntime DLL path\n");
		return {};
	}
	if (catalog.m_Codec.empty())
		catalog.m_Codec = (std::filesystem::path(catalog.m_Runtime).parent_path() / "binkawin64.dll").string();

	// Load lower-priority declarations first; the native bank resolver and the
	// hash catalog then agree with GAME/addonlist first-wins precedence.
	for (auto it = configs.rbegin(); it != configs.rend(); ++it)
	{
		MilesCatalogAddonConfig_t& config = *it;
		size_t project = 0;
		for (; project < catalog.m_Projects.size(); ++project)
		{
			const MilesProjectConfig_t& existing = catalog.m_Projects[project];
			if (MilesCatalog_PathKey(existing.m_Path) == MilesCatalog_PathKey(config.m_Project) && existing.m_Language == config.m_Language) break;
		}
		if (project == catalog.m_Projects.size())
			catalog.m_Projects.push_back({std::move(config.m_Project), std::move(config.m_Language), {}, {}});
		for (MilesControllerConfig_t& controller : config.m_Controllers)
		{
			auto& controllers = catalog.m_Projects[project].m_Controllers;
			const auto previous = std::find_if(controllers.begin(), controllers.end(),
				[&](const MilesControllerConfig_t& value) { return value.m_Name == controller.m_Name; });
			if (previous != controllers.end())
				controllers.erase(previous);
			controllers.push_back(std::move(controller));
		}
		for (MilesBankConfig_t& bank : config.m_Banks)
		{
			if (!IsDedicated())
			{
				const std::string& language = catalog.m_Projects[project].m_Language;
				bank.m_Stream = MilesCatalog_FindStream(bank.m_Path + "_stream.mstr");
				bank.m_LocalStream = MilesCatalog_FindStream(bank.m_Path + "_" + language + ".mstr");
				for (uint32 patch = 0; patch < bank.m_nPatches; ++patch)
				{
					const std::string suffix = "_patch_" + std::to_string(patch + 1) + ".mstr";
					MilesBankPatchConfig_t paths{
						MilesCatalog_FindStream(bank.m_Path + "_stream" + suffix),
						MilesCatalog_FindStream(bank.m_Path + "_" + language + suffix)};
					if (paths.m_Stream.empty() && paths.m_LocalStream.empty())
					{
						Warning(eDLL_T::AUDIO, "Miles: missing configured bank patch '%s%s'; catalog rejected\n",
							bank.m_Path.c_str(), suffix.c_str());
						return {};
					}
					bank.m_Patches.push_back(std::move(paths));
				}
			}
			std::vector<MilesDigestEvent_t> events;
			std::string error;
			const std::string digest = bank.m_Path + ".mbnk_digest";
			if (!MilesCatalog_ReadDigest(digest, config.m_Tags, events, error))
			{
				Warning(eDLL_T::AUDIO, "Miles: cannot load '%s': %s; catalog rejected\n", digest.c_str(), error.c_str());
				return {};
			}
			for (MilesDigestEvent_t& event : events)
			{
				const SoundId_t soundId = event.m_Info.m_nSoundId;
				MilesCatalogEvent_t entry;
				static_cast<MilesDigestEvent_t&>(entry) = std::move(event);
				entry.m_nProject = project;
				catalog.m_Events.insert_or_assign(soundId, std::move(entry));
			}
			catalog.m_Projects[project].m_Banks.push_back(std::move(bank));
			++catalog.m_nBanks;
		}
	}
	return catalog;
}

void MilesCatalog_Publish(const MilesCatalog_t* const catalog)
{
	s_pCatalog.store(catalog, std::memory_order_release);
}

const MilesEventInfo_t* MilesAudio_FindEvent(const SoundId_t soundId)
{
	const MilesCatalog_t* const catalog = s_pCatalog.load(std::memory_order_acquire);
	if (!catalog) return nullptr;
	const auto found = catalog->m_Events.find(soundId);
	return found == catalog->m_Events.end() ? nullptr : &found->second.m_Info;
}

// Titanfall 2 kept most of Titanfall 1's sound names (its menu music, menu and
// weapon sounds among them), so an addon's bank would replace the game's own
// sounds. A name that is a native alias playing one of the game's own files
// (not an enabled addon's) therefore plays that alias; the bank plays the
// names an addon brings (its fallback aliases, whose files it ships) and names
// no alias has. Decided once per name for the loaded alias table.
static bool MilesAudio_IsGameAlias(const char* const name)
{
	static std::mutex s_Mutex;
	static std::unordered_map<std::string, bool> s_Decisions;
	static const MilesCatalog_t* s_pDecidedCatalog = nullptr;
	static int s_nDecidedAliases = -1;
	static uint32 s_nDecidedCrc = 0;

	std::string key(name);
	for (char& c : key)
		c = static_cast<char>(tolower(static_cast<unsigned char>(c)));

	std::lock_guard lock(s_Mutex);
	const MilesCatalog_t* const catalog = s_pCatalog.load(std::memory_order_acquire);
	if (catalog != s_pDecidedCatalog || SoundAlias_GetCount() != s_nDecidedAliases || SoundAlias_GetScriptCrc() != s_nDecidedCrc)
	{
		s_Decisions.clear();
		s_pDecidedCatalog = catalog;
		s_nDecidedAliases = SoundAlias_GetCount();
		s_nDecidedCrc = SoundAlias_GetScriptCrc();
	}
	if (const auto found = s_Decisions.find(key); found != s_Decisions.end())
		return found->second;

	const char* const wave = SoundAlias_GetFirstWave(SoundAlias_Find(name));
	const bool bGame = wave && !SoundCache_IsAddonSound(wave);
	s_Decisions.emplace(std::move(key), bGame);
	return bGame;
}

const MilesEventInfo_t* MilesAudio_FindEvent(const char* const name)
{
	if (!name || !*name)
		return nullptr;
	const MilesEventInfo_t* const event = MilesAudio_FindEvent(SoundId_GenerateIdFromName(name));
	return event && !MilesAudio_IsGameAlias(name) ? event : nullptr;
}
