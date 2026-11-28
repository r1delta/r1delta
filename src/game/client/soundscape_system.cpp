// Converted map soundscape scripts and entity compatibility; no audio decoding.
#include "core/stdafx.h"
#include "game/client/soundscape_system.h"
#include "filesystem/titanfall2_install.h"
#include "vpklib/packedstore.h"
#include "game/shared/soundscape_r2_convert.h"

#include <atomic>
#include <mutex>
#include <unordered_map>

static std::mutex s_SoundscapeMutex;
static std::unordered_map<std::string, FileBytes_t> s_Soundscapes;
static std::atomic<uint64> s_nSoundscapeTriggersWired{0};

static FileBytes_t R2Soundscape_ToBytes(const std::string& text)
{
	return std::make_shared<const std::vector<uint8>>(text.begin(), text.end());
}

static void R2Soundscape_Cache(const std::string& map, std::string_view entities)
{
	const std::string script = r2audio::BuildSoundscapeScript(entities);
	std::lock_guard<std::mutex> lock(s_SoundscapeMutex);
	s_Soundscapes[map] = script.empty() ? nullptr : R2Soundscape_ToBytes(script);
}

static bool R2Soundscape_MapName(std::string_view path, std::string& map)
{
	constexpr std::string_view prefix = "scripts/soundscapes_", suffix = ".txt";
	if (!path.starts_with(prefix) || !path.ends_with(suffix) || path.size() <= prefix.size() + suffix.size())
		return false;
	map.assign(path.substr(prefix.size(), path.size() - prefix.size() - suffix.size()));
	return map.find('/') == std::string::npos && map.find('\\') == std::string::npos;
}

FileBytes_t Soundscape_ReadR2File(std::string_view path)
{
	std::string map;
	if (!R2Soundscape_MapName(path, map))
		return nullptr;
	{
		std::lock_guard<std::mutex> lock(s_SoundscapeMutex);
		const auto it = s_Soundscapes.find(map);
		if (it != s_Soundscapes.end())
			return it->second;
	}

	const FileBytes_t entities = CPackedStoreFile::ReadAll(R2Install_OpenVpk(R2Install_GetMapVpk(map)), "maps/" + map + "_snd.ent");
	if (!entities)
		return nullptr;
	R2Soundscape_Cache(map, std::string_view(reinterpret_cast<const char*>(entities->data()), entities->size()));
	std::lock_guard<std::mutex> lock(s_SoundscapeMutex);
	return s_Soundscapes.at(map);
}

// Composed directly after entity/physics conversion, and only for _snd.ent.
FileBytes_t Soundscape_RewriteR2Entities(const std::string& map, const FileBytes_t& data)
{
	const std::string_view entities(reinterpret_cast<const char*>(data->data()), data->size());
	R2Soundscape_Cache(map, entities);
	uint64 changed = 0;
	const std::string rewritten = r2audio::RewriteSoundscapeTriggers(entities, &changed);
	s_nSoundscapeTriggersWired.fetch_add(changed, std::memory_order_relaxed);
	return changed ? R2Soundscape_ToBytes(rewritten) : nullptr;
}

void Soundscape_LogR2Stats()
{
	std::lock_guard<std::mutex> lock(s_SoundscapeMutex);
	Msg(eDLL_T::AUDIO, "Converted map audio: %zu soundscape metadata files; %llu triggers wired; playback uses native Miles\n",
		s_Soundscapes.size(), static_cast<unsigned long long>(s_nSoundscapeTriggersWired.load()));
}
