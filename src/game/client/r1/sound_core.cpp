//=============================================================================//
// Purpose: Native bank playback and lifetime ownership for enabled addons.
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "miles/sdk/miles.h"
#include "game/client/r1/sound_eventtable.h"
#include "game/client/r1/sound_internal.h"
#include "engine/host.h"
#include "filesystem/basefilesystem.h"
#include "game/client/soundscape_system.h"
#include "tier1/cmd.h"
#include "tier1/convar.h"
#include "tier0/icommandline.h"
#include <array>
#include <mutex>
#include <stdexcept>

struct MilesProject_t
{
	MilesDriver* m_pDriver = nullptr;
	MilesQueue* m_pQueue = nullptr;
	std::vector<MilesBank*> m_Banks;
	std::array<uint32, 8> m_Fences{};
	size_t m_nFence = 0;
	uint32 m_nCommands = 0;
	std::array<float, SOUND_MILES_CHANNEL_COUNT> m_ChannelVolumes{};
	bool m_bChannelsInitialized = false;
};

struct MilesPlayingEvent_t
{
	uint64 m_nId = 0; // native playback instance, not a SoundId_t
	SoundId_t m_nSoundId;
	size_t m_nProject;
	int32 m_nEntity;
	Vector m_Origin;
	bool m_bSpatial;
};

struct MilesRuntime_t
{
	MilesCatalog_t m_Catalog;
	MilesApi_t m_Api{};
	HMODULE m_hRuntime = nullptr;
	HMODULE m_hCodec = nullptr;
	std::vector<MilesProject_t> m_Projects;
	std::vector<MilesPlayingEvent_t> m_Events;
	bool m_bStarted = false;
	bool m_bAccepting = false;
	uint64 m_nPlays = 0;
	uint64 m_nCompletions = 0;
	float m_flMasterVolume = -1.0f;
};

static std::mutex s_MilesMutex;
static MilesRuntime_t s_MilesRuntime;
static bool s_bMilesFrameRegistered = false;

static void MilesAudio_Message(const int32 level, const char* const message)
{
	Warning(eDLL_T::AUDIO, "Miles [%d]: %s\n", level, message ? message : "(no diagnostic)");
}

static void MilesAudio_Require(const bool condition, const char* const message)
{
	if (!condition)
		throw std::runtime_error(message);
}

static void MilesAudio_Require(const bool condition, const std::string& message)
{
	MilesAudio_Require(condition, message.c_str());
}

static void MilesAudio_WaitFence(MilesProject_t& project, const uint32 fence)
{
	while (fence && !s_MilesRuntime.m_Api.MilesQueueGetIsRetired(project.m_pQueue, fence))
		Sleep(1);
}

static void MilesAudio_Submit(MilesProject_t& project)
{
	if (!project.m_nCommands)
		return;
	// Eight outstanding submissions fit within the native sixteen-entry limit.
	MilesAudio_WaitFence(project, project.m_Fences[project.m_nFence]);
	const uint32 fence = s_MilesRuntime.m_Api.MilesQueueSubmit(project.m_pQueue);
	MilesAudio_Require(fence != 0, "command queue submission failed");
	project.m_Fences[project.m_nFence] = fence;
	project.m_nFence = (project.m_nFence + 1) % project.m_Fences.size();
	project.m_nCommands = 0;
}

static void MilesAudio_Command(MilesProject_t& project)
{
	if (++project.m_nCommands >= 64)
		MilesAudio_Submit(project);
}

static void MilesAudio_UpdateChannels()
{
	static const char* const controllers[SOUND_MILES_CHANNEL_COUNT] = {
		"SfxVolume", "DialogueVolume", "GameMusicVolume", "LobbyMusicVolume", "VoiceCommVolume"
	};
	std::array<float, SOUND_MILES_CHANNEL_COUNT> volumes;
	for (int channel = 0; channel < SOUND_MILES_CHANNEL_COUNT; ++channel)
		volumes[channel] = 100.0f * SoundMiles_GetChannelVolume(static_cast<SoundMilesChannel_t>(channel));
	for (MilesProject_t& project : s_MilesRuntime.m_Projects)
	{
		for (int channel = 0; channel < SOUND_MILES_CHANNEL_COUNT; ++channel)
			if (!project.m_bChannelsInitialized || project.m_ChannelVolumes[channel] != volumes[channel])
			{
				MilesAudio_Require(s_MilesRuntime.m_Api.MilesQueueControllerValue(
					project.m_pQueue, controllers[channel], volumes[channel]) != 0, "cannot queue audio channel volume");
				MilesAudio_Command(project);
				project.m_ChannelVolumes[channel] = volumes[channel];
			}
		project.m_bChannelsInitialized = true;
	}
}

static void MilesAudio_Control(MilesProject_t& project, const uint64 id, const char* const command)
{
	s_MilesRuntime.m_Api.MilesQueueEventFilterId(project.m_pQueue, id);
	s_MilesRuntime.m_Api.MilesQueueEventRun(project.m_pQueue, command);
	MilesAudio_Command(project);
}

static void MilesAudio_ConsumeCompletions(const size_t projectIndex)
{
	const MilesEventRecord_t* record = nullptr;
	while (s_MilesRuntime.m_Api.MilesEventInfoQueueEnum(s_MilesRuntime.m_Projects[projectIndex].m_pDriver, &record))
	{
		if (record->m_nType != MILES_EVENT_COMPLETE)
			continue;
		const auto* const complete = reinterpret_cast<const MilesEventComplete_t*>(record);
		auto& events = s_MilesRuntime.m_Events;
		for (size_t i = 0; i < events.size(); ++i)
		{
			if (events[i].m_nProject == projectIndex && events[i].m_nId == complete->m_nId)
			{
				if (i + 1 != events.size())
					events[i] = std::move(events.back());
				events.pop_back();
				++s_MilesRuntime.m_nCompletions;
				break;
			}
		}
	}
}

static void MilesAudio_StopAllLocked()
{
	for (MilesProject_t& project : s_MilesRuntime.m_Projects)
	{
		if (!project.m_pQueue)
			continue;
		s_MilesRuntime.m_Api.MilesQueueEventRun(project.m_pQueue, "STOPNOW");
		MilesAudio_Command(project);
		MilesAudio_Submit(project);
	}
}

static void MilesAudio_ReleaseLocked()
{
	s_MilesRuntime.m_bAccepting = false;
	if (s_MilesRuntime.m_bStarted)
	{
		MilesAudio_StopAllLocked();
		for (MilesProject_t& project : s_MilesRuntime.m_Projects)
		{
			if (project.m_pQueue)
			{
				MilesAudio_Submit(project);
				MilesAudio_WaitFence(project, static_cast<uint32>(-1));
			}
		}
		for (MilesProject_t& project : s_MilesRuntime.m_Projects)
			while (project.m_pDriver && s_MilesRuntime.m_Api.MilesDriverGetActiveSampleCount(project.m_pDriver))
			{
				s_MilesRuntime.m_Api.MilesServiceDrivers();
				Sleep(1);
			}
		for (auto p = s_MilesRuntime.m_Projects.rbegin(); p != s_MilesRuntime.m_Projects.rend(); ++p)
		{
			if (p->m_pQueue)
				s_MilesRuntime.m_Api.MilesQueueDestroy(p->m_pQueue);
			for (auto bank = p->m_Banks.rbegin(); bank != p->m_Banks.rend(); ++bank)
				s_MilesRuntime.m_Api.MilesBankFree(*bank);
			if (p->m_pDriver)
				s_MilesRuntime.m_Api.MilesDriverDestroy(p->m_pDriver);
		}
		s_MilesRuntime.m_Api.MilesShutdown();
	}
	MilesCatalog_Publish(nullptr);
	if (s_MilesRuntime.m_hCodec)
		FreeLibrary(s_MilesRuntime.m_hCodec);
	if (s_MilesRuntime.m_hRuntime)
		FreeLibrary(s_MilesRuntime.m_hRuntime);
	s_MilesRuntime = MilesRuntime_t{};
}

static void MilesAudio_Frame(double)
{
	std::lock_guard lock(s_MilesMutex);
	if (!s_MilesRuntime.m_bAccepting)
		return;
	for (size_t i = 0; i < s_MilesRuntime.m_Projects.size(); ++i)
		MilesAudio_ConsumeCompletions(i);
	for (MilesPlayingEvent_t& event : s_MilesRuntime.m_Events)
	{
		MilesProject_t& project = s_MilesRuntime.m_Projects[event.m_nProject];
		if (!event.m_bSpatial || event.m_nEntity <= 0)
			continue;
		Vector origin;
		if (SoundMiles_GetEntityOrigin(event.m_nEntity, origin))
		{
			event.m_Origin = origin;
			s_MilesRuntime.m_Api.MilesQueueActiveEvent3DPosition(project.m_pQueue, event.m_nId, origin.x, origin.y, origin.z);
		}
		else
			MilesAudio_Control(project, event.m_nId, "STOP");
		MilesAudio_Command(project);
	}
	const float gain = SoundMiles_GetMasterVolume();
	if (gain != s_MilesRuntime.m_flMasterVolume)
	{
		for (MilesProject_t& project : s_MilesRuntime.m_Projects)
			s_MilesRuntime.m_Api.MilesDriverSetMasterVolume(project.m_pDriver, gain);
		s_MilesRuntime.m_flMasterVolume = gain;
	}
	MilesAudio_UpdateChannels();
	for (MilesProject_t& project : s_MilesRuntime.m_Projects)
		MilesAudio_Submit(project);
	s_MilesRuntime.m_Api.MilesServiceDrivers();
}

static void MilesAudio_LoadExports()
{
	auto& api = s_MilesRuntime.m_Api;
#define MILES_EXPORT(name) api.name = reinterpret_cast<decltype(api.name)>(GetProcAddress(s_MilesRuntime.m_hRuntime, #name)); MilesAudio_Require(api.name != nullptr, "missing runtime export " #name)
	MILES_EXPORT(MilesGetVersionString);
	const char* const version = api.MilesGetVersionString();
	MilesAudio_Require(version && strcmp(version, "10.0.10") == 0, "unsupported runtime version (requires Miles 10.0.10 / bank 13)");
	MILES_EXPORT(MilesStartup);
	MILES_EXPORT(MilesShutdown);
	MILES_EXPORT(MilesDriverCreate);
	MILES_EXPORT(MilesDriverDestroy);
	MILES_EXPORT(MilesDriverSetMasterVolume);
	MILES_EXPORT(MilesDriverGetActiveSampleCount);
	MILES_EXPORT(MilesServiceDriverStartup);
	MILES_EXPORT(MilesServiceDrivers);
	MILES_EXPORT(MilesOutputGetNull);
	MILES_EXPORT(MilesProjectLoad);
	MILES_EXPORT(MilesProjectWaitForLoad);
	MILES_EXPORT(MilesBankLoad);
	MILES_EXPORT(MilesBankPatch);
	MILES_EXPORT(MilesBankCommitPatches);
	MILES_EXPORT(MilesBankWaitForLoad);
	MILES_EXPORT(MilesBankFree);
	MILES_EXPORT(MilesQueueCreate);
	MILES_EXPORT(MilesQueueDestroy);
	MILES_EXPORT(MilesQueueSubmit);
	MILES_EXPORT(MilesQueueGetIsRetired);
	MILES_EXPORT(MilesQueueControllerValue);
	MILES_EXPORT(MilesQueueEventRun);
	MILES_EXPORT(MilesQueueEventRunByTemplateId);
	MILES_EXPORT(MilesEventResolveName);
	MILES_EXPORT(MilesQueueEventInfoMask);
	MILES_EXPORT(MilesQueueEventListenerMask);
	MILES_EXPORT(MilesQueueEvent3DPosition);
	MILES_EXPORT(MilesQueueEvent3DOrientation);
	MILES_EXPORT(MilesQueueEventStartTime);
	MILES_EXPORT(MilesQueueEventDelayVoicesByTime);
	MILES_EXPORT(MilesQueueEventFilterId);
	MILES_EXPORT(MilesQueueActiveEvent3DPosition);
	MILES_EXPORT(MilesQueueListener3DPosition);
	MILES_EXPORT(MilesQueueListener3DOrientation);
	MILES_EXPORT(MilesEventInfoQueueEnable);
	MILES_EXPORT(MilesEventInfoQueueEnum);
	MILES_EXPORT(MilesFileSetCallbacks);
#undef MILES_EXPORT
}

static const char* MilesAudio_Nullable(const std::string& string)
{
	return string.empty() ? nullptr : string.c_str();
}

void MilesAudio_Init()
{
	std::lock_guard lock(s_MilesMutex);
	MilesAudio_ReleaseLocked();
	try
	{
		s_MilesRuntime.m_Catalog = MilesCatalog_Load();
		if (IsDedicated() || s_MilesRuntime.m_Catalog.m_Projects.empty())
		{
			MilesCatalog_Publish(&s_MilesRuntime.m_Catalog);
			return;
		}
		s_MilesRuntime.m_hRuntime = LoadLibraryExA(s_MilesRuntime.m_Catalog.m_Runtime.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
		MilesAudio_Require(s_MilesRuntime.m_hRuntime != nullptr, "cannot load configured runtime " + s_MilesRuntime.m_Catalog.m_Runtime);
		MilesAudio_LoadExports();
		s_MilesRuntime.m_hCodec = LoadLibraryExA(s_MilesRuntime.m_Catalog.m_Codec.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
		MilesAudio_Require(s_MilesRuntime.m_hCodec != nullptr, "cannot load configured codec " + s_MilesRuntime.m_Catalog.m_Codec);
		auto& api = s_MilesRuntime.m_Api;
		api.MilesDriverRegisterBinkAudio = reinterpret_cast<decltype(api.MilesDriverRegisterBinkAudio)>(GetProcAddress(s_MilesRuntime.m_hCodec, "MilesDriverRegisterBinkAudio"));
		MilesAudio_Require(api.MilesDriverRegisterBinkAudio != nullptr, "missing codec export MilesDriverRegisterBinkAudio");
		api.MilesFileSetCallbacks(CBaseFileSystem::MilesFileOpen, CBaseFileSystem::MilesFileClose,
			CBaseFileSystem::MilesFileSeek, CBaseFileSystem::MilesFileRead);
		MilesAudio_Require(api.MilesStartup(MilesAudio_Message) == 1, "startup failed");
		s_MilesRuntime.m_bStarted = true;
		s_MilesRuntime.m_Projects.reserve(s_MilesRuntime.m_Catalog.m_Projects.size());
		for (const MilesProjectConfig_t& config : s_MilesRuntime.m_Catalog.m_Projects)
		{
			s_MilesRuntime.m_Projects.emplace_back();
			MilesProject_t& project = s_MilesRuntime.m_Projects.back();
			MilesDriverConfig_t output{api.MilesOutputGetNull(), nullptr, 2, 48000, 0};
			project.m_pDriver = api.MilesDriverCreate(CommandLine()->FindParm("-nosound") ? &output : nullptr);
			MilesAudio_Require(project.m_pDriver != nullptr, "cannot create project driver: " + config.m_Path);
			api.MilesDriverSetMasterVolume(project.m_pDriver, SoundMiles_GetMasterVolume());
			MilesAudio_Require(api.MilesDriverRegisterBinkAudio(project.m_pDriver) == 1, "Bink decoder registration failed");
			api.MilesServiceDriverStartup(project.m_pDriver);
			MilesAudio_Require(api.MilesProjectLoad(project.m_pDriver, config.m_Path.c_str(), MilesAudio_Nullable(config.m_Language), nullptr) != 0,
				"cannot load project: " + config.m_Path);
			MilesAudio_Require(api.MilesProjectWaitForLoad(project.m_pDriver) == 1, "project load failed: " + config.m_Path);
			for (const MilesBankConfig_t& bankConfig : config.m_Banks)
			{
				const std::string bankPath = bankConfig.m_Path + ".mbnk";
				MilesBank* const bank = api.MilesBankLoad(project.m_pDriver, bankPath.c_str(), MilesAudio_Nullable(bankConfig.m_Stream),
					MilesAudio_Nullable(bankConfig.m_LocalStream), 1, nullptr);
				MilesAudio_Require(bank != nullptr, "cannot load bank: " + bankPath);
				project.m_Banks.push_back(bank);
				for (const MilesBankPatchConfig_t& patch : bankConfig.m_Patches)
					MilesAudio_Require(api.MilesBankPatch(bank, MilesAudio_Nullable(patch.m_Stream), MilesAudio_Nullable(patch.m_LocalStream)) != 0,
						"bank patch failed: " + bankPath);
				api.MilesBankCommitPatches(bank);
				MilesAudio_Require(api.MilesBankWaitForLoad(bank) == 1, "bank load failed: " + bankPath);
			}
			project.m_pQueue = api.MilesQueueCreate(project.m_pDriver);
			MilesAudio_Require(project.m_pQueue != nullptr, "cannot create native event queue");
			api.MilesEventInfoQueueEnable(project.m_pDriver);
			for (const MilesControllerConfig_t& controller : config.m_Controllers)
			{
				MilesAudio_Require(api.MilesQueueControllerValue(project.m_pQueue, controller.m_Name.c_str(), controller.m_flValue) != 0,
					"cannot queue project controller: " + controller.m_Name);
				MilesAudio_Command(project);
			}
		}
		MilesAudio_UpdateChannels();
		for (MilesProject_t& project : s_MilesRuntime.m_Projects)
			MilesAudio_Submit(project);
		s_MilesRuntime.m_Events.reserve(256);
		s_MilesRuntime.m_bAccepting = true;
		MilesCatalog_Publish(&s_MilesRuntime.m_Catalog);
		if (!s_bMilesFrameRegistered)
		{
			Host_AddFrameCallback(MilesAudio_Frame);
			s_bMilesFrameRegistered = true;
		}
	}
	catch (const std::exception& error)
	{
		Warning(eDLL_T::AUDIO, "Miles initialization failed: %s\n", error.what());
		MilesAudio_ReleaseLocked();
	}
}

void MilesAudio_Shutdown()
{
	std::lock_guard lock(s_MilesMutex);
	MilesAudio_ReleaseLocked();
}

void MilesAudio_Emit(const SoundId_t soundId, const int32 entity, const Vector* const origin, const float seek)
{
	std::lock_guard lock(s_MilesMutex);
	if (!s_MilesRuntime.m_bAccepting)
		return;
	const auto found = s_MilesRuntime.m_Catalog.m_Events.find(soundId);
	if (found == s_MilesRuntime.m_Catalog.m_Events.end())
		return;
	const auto& definition = found->second;
	MilesProject_t& project = s_MilesRuntime.m_Projects[definition.m_nProject];
	auto& api = s_MilesRuntime.m_Api;
	MilesTemplateId_t templateId{};
	if (!api.MilesEventResolveName(project.m_pDriver, definition.m_Name.c_str(), &templateId))
	{
		Warning(eDLL_T::AUDIO, "Miles event is absent from loaded bank: %s\n", definition.m_Name.c_str());
		return;
	}
	MilesPlayingEvent_t event;
	event.m_nSoundId = soundId;
	event.m_nProject = definition.m_nProject;
	event.m_nEntity = entity;
	event.m_Origin = origin ? *origin : Vector(0, 0, 0);
	event.m_bSpatial = origin != nullptr;
	api.MilesQueueEventInfoMask(project.m_pQueue, 1);
	api.MilesQueueEventListenerMask(project.m_pQueue, 1);
	if (origin)
	{
		api.MilesQueueEvent3DPosition(project.m_pQueue, origin->x, origin->y, origin->z);
		api.MilesQueueEvent3DOrientation(project.m_pQueue, 1, 0, 0, 0, 0, 1);
	}
	if (seek > 0)
		api.MilesQueueEventStartTime(project.m_pQueue, seek);
	else if (seek < 0)
		api.MilesQueueEventDelayVoicesByTime(project.m_pQueue, -seek);
	event.m_nId = api.MilesQueueEventRunByTemplateId(project.m_pQueue, &templateId);
	if (event.m_nId)
	{
		s_MilesRuntime.m_Events.push_back(std::move(event));
		++s_MilesRuntime.m_nPlays;
	}
	MilesAudio_Command(project);
	MilesAudio_Submit(project);
}

void MilesAudio_Stop(const SoundId_t soundId, const int32 entity)
{
	std::lock_guard lock(s_MilesMutex);
	if (!s_MilesRuntime.m_bAccepting)
		return;
	for (const MilesPlayingEvent_t& event : s_MilesRuntime.m_Events)
		if ((!soundId || event.m_nSoundId == soundId) && event.m_nEntity == entity)
			MilesAudio_Control(s_MilesRuntime.m_Projects[event.m_nProject], event.m_nId, "STOP");
	for (MilesProject_t& project : s_MilesRuntime.m_Projects)
		MilesAudio_Submit(project);
}

void MilesAudio_StopAtPosition(const SoundId_t soundId, const Vector& origin)
{
	std::lock_guard lock(s_MilesMutex);
	if (!s_MilesRuntime.m_bAccepting)
		return;
	for (const MilesPlayingEvent_t& event : s_MilesRuntime.m_Events)
		if ((!soundId || event.m_nSoundId == soundId) && event.m_bSpatial && event.m_Origin == origin)
			MilesAudio_Control(s_MilesRuntime.m_Projects[event.m_nProject], event.m_nId, "STOP");
	for (MilesProject_t& project : s_MilesRuntime.m_Projects)
		MilesAudio_Submit(project);
}


void MilesAudio_StopAll()
{
	std::lock_guard lock(s_MilesMutex);
	if (s_MilesRuntime.m_bAccepting)
		MilesAudio_StopAllLocked();
}

void MilesAudio_SetListener(const Vector& origin, const Vector& forward, const Vector& up)
{
	std::lock_guard lock(s_MilesMutex);
	if (!s_MilesRuntime.m_bAccepting)
		return;
	for (MilesProject_t& project : s_MilesRuntime.m_Projects)
	{
		s_MilesRuntime.m_Api.MilesQueueListener3DPosition(project.m_pQueue, 0, origin.x, origin.y, origin.z);
		s_MilesRuntime.m_Api.MilesQueueListener3DOrientation(project.m_pQueue, 0, forward.x, forward.y, forward.z, up.x, up.y, up.z);
		MilesAudio_Command(project);
		MilesAudio_Submit(project);
	}
}

void MilesAudio_Report()
{
	std::lock_guard lock(s_MilesMutex);
	uint32 activeSamples = 0;
	size_t loadedBanks = 0;
	for (const MilesProject_t& project : s_MilesRuntime.m_Projects)
	{
		activeSamples += s_MilesRuntime.m_Api.MilesDriverGetActiveSampleCount(project.m_pDriver);
		loadedBanks += project.m_Banks.size();
	}
	Msg(eDLL_T::AUDIO, "Miles: runtime=%s codec=%s loaded=%d projects=%zu banks=%zu loadedBanks=%zu events=%zu activeEvents=%zu activeSamples=%u plays=%llu completions=%llu\n",
		s_MilesRuntime.m_Catalog.m_Runtime.c_str(), s_MilesRuntime.m_Catalog.m_Codec.c_str(), s_MilesRuntime.m_bStarted,
		s_MilesRuntime.m_Projects.size(), s_MilesRuntime.m_Catalog.m_nBanks, loadedBanks,
		s_MilesRuntime.m_Catalog.m_Events.size(), s_MilesRuntime.m_Events.size(), activeSamples, s_MilesRuntime.m_nPlays, s_MilesRuntime.m_nCompletions);
}

static void MilesAudio_Info_f(const CCommand& args)
{
	if (args.ArgC() < 2)
	{
		MilesAudio_Report();
		Soundscape_LogR2Stats();
		return;
	}

	const MilesEventInfo_t* const event = MilesAudio_FindEvent(SoundId_GenerateIdFromName(args.Arg(1)));
	if (!event)
	{
		Msg(eDLL_T::AUDIO, "Miles: '%s' is not in an enabled bank digest\n", args.Arg(1));
		return;
	}
	Msg(eDLL_T::AUDIO, "Miles: %s hash=%016llx duration=%.3f radius=%.3f tags=%08x%s\n", args.Arg(1),
		static_cast<unsigned long long>(event->m_nSoundId), event->m_flDuration, event->m_flRadius, event->m_nTags,
		MilesAudio_FindEvent(args.Arg(1)) ? "" : " (not played: the game's own alias of this name plays)");
}

static ConCommand miles_audio_info("miles_audio_info", MilesAudio_Info_f,
	"Print native Miles runtime/bank state, or the digest metadata of an event name.", FCVAR_NONE);
