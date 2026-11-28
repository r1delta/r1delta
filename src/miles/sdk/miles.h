//=============================================================================//
// Purpose: Export ABI of the bank-version-13 Miles runtime.
//=============================================================================//
#ifndef MILES_SDK_MILES_H
#define MILES_SDK_MILES_H

#include "tier0/platform.h"

// Sound-name IDs are distinct from the
// per-play instance IDs returned by MilesQueueEventRun[ByTemplateId].
using SoundId_t = uint64;

inline SoundId_t SoundId_GenerateIdFromName_Append(SoundId_t base, const char* suffix)
{
	for (const byte* p = reinterpret_cast<const byte*>(suffix); *p; ++p)
	{
		byte c = *p;
		if (c >= 'A' && c <= 'Z')
			c += 'a' - 'A';
		else if (c == '.')
			c = '_';
		base = (base * 0x100000001B3ull) ^ c;
	}
	return base;
}

inline SoundId_t SoundId_GenerateIdFromName(const char* name)
{
	return SoundId_GenerateIdFromName_Append(0xCBF29CE484222325ull, name);
}

struct MilesDriver;
struct MilesBank;
struct MilesQueue;

// Resolution returns both the template identifier and its native bank/index.
struct MilesTemplateId_t
{
	int32 m_nTemplate;
	int32 m_nBank;
};

struct MilesEventRecord_t
{
	uint16 m_nType;
	uint16 m_nWords;
};

enum : uint16
{
	MILES_EVENT_COMPLETE = 3
};

#pragma pack(push, 4)
struct MilesEventComplete_t
{
	MilesEventRecord_t m_Header;
	uint64 m_nId;
};
#pragma pack(pop)
static_assert(sizeof(MilesEventRecord_t) == 4);
static_assert(sizeof(MilesEventComplete_t) == 12);
static_assert(offsetof(MilesEventComplete_t, m_nId) == 4);

using MilesOutputProvider = int32 (*)(void*, uint32, uint32, uint32, uint32, const wchar_t*);
struct MilesDriverConfig_t
{
	MilesOutputProvider m_pOutput;
	const wchar_t* m_pEndpoint;
	uint32 m_nChannelSpec;
	uint32 m_nSampleRate;
	uint32 m_nOutputFlag;
};
static_assert(offsetof(MilesDriverConfig_t, m_nOutputFlag) == 0x18);

struct MilesApi_t
{
	const char* (*MilesGetVersionString)();
	int32 (*MilesStartup)(void (*)(int32, const char*));
	void (*MilesShutdown)();
	MilesDriver* (*MilesDriverCreate)(const MilesDriverConfig_t*);
	void (*MilesDriverDestroy)(MilesDriver*);
	int32 (*MilesDriverRegisterBinkAudio)(MilesDriver*);
	void (*MilesDriverSetMasterVolume)(MilesDriver*, float);
	uint32 (*MilesDriverGetActiveSampleCount)(MilesDriver*);
	void (*MilesServiceDriverStartup)(MilesDriver*);
	uint32 (*MilesServiceDrivers)();
	MilesOutputProvider (*MilesOutputGetNull)();
	int32 (*MilesProjectLoad)(MilesDriver*, const char*, const char*, const char*);
	int32 (*MilesProjectWaitForLoad)(MilesDriver*);
	MilesBank* (*MilesBankLoad)(MilesDriver*, const char*, const char*, const char*, int32, const char*);
	int32 (*MilesBankPatch)(MilesBank*, const char*, const char*);
	void (*MilesBankCommitPatches)(MilesBank*);
	uint32 (*MilesBankWaitForLoad)(MilesBank*);
	void (*MilesBankFree)(MilesBank*);
	MilesQueue* (*MilesQueueCreate)(MilesDriver*);
	void (*MilesQueueDestroy)(MilesQueue*);
	uint32 (*MilesQueueSubmit)(MilesQueue*);
	int32 (*MilesQueueGetIsRetired)(MilesQueue*, uint32);
	int32 (*MilesQueueControllerValue)(MilesQueue*, const char*, float);
	uint64 (*MilesQueueEventRun)(MilesQueue*, const char*);
	uint64 (*MilesQueueEventRunByTemplateId)(MilesQueue*, const MilesTemplateId_t*);
	int32 (*MilesEventResolveName)(MilesDriver*, const char*, MilesTemplateId_t*);
	int32 (*MilesQueueEventInfoMask)(MilesQueue*, uint32);
	int32 (*MilesQueueEventListenerMask)(MilesQueue*, uint32);
	int32 (*MilesQueueEvent3DPosition)(MilesQueue*, float, float, float);
	int32 (*MilesQueueEvent3DOrientation)(MilesQueue*, float, float, float, float, float, float);
	int32 (*MilesQueueEventStartTime)(MilesQueue*, float);
	int32 (*MilesQueueEventDelayVoicesByTime)(MilesQueue*, float);
	int32 (*MilesQueueEventFilterId)(MilesQueue*, uint64);
	int32 (*MilesQueueActiveEvent3DPosition)(MilesQueue*, uint64, float, float, float);
	int32 (*MilesQueueListener3DPosition)(MilesQueue*, uint32, float, float, float);
	int32 (*MilesQueueListener3DOrientation)(MilesQueue*, uint32, float, float, float, float, float, float);
	void (*MilesEventInfoQueueEnable)(MilesDriver*);
	int32 (*MilesEventInfoQueueEnum)(MilesDriver*, const MilesEventRecord_t**);
	void (*MilesFileSetCallbacks)(int32 (*)(const char*, void**, int64*), int32 (*)(void**), int32 (*)(void**, int64), size_t (*)(void**, void*, size_t));
};

#endif // MILES_SDK_MILES_H
