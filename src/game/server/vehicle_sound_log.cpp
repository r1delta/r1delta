//=============================================================================//
//
// Purpose: Script access to the engine and gear sounds a driveable vehicle
//          plays: a per-vehicle log of loop starts and stops
//
// The engine sound loops of vehicle_engine_sounds.cpp are emitted by native
// code, so script cannot see them. A script that records a drive (the HL2
// addon's buggy ghost replay) asks for a log of one vehicle with
// StartVehicleSoundLog, takes the events since its last call each frame with
// TakeVehicleSoundLog and replays them on another entity with
// EmitSoundOnEntity, EmitSoundOnEntityAfterDelay (the loop behind its intro)
// and StopSoundOnEntity. Event times are the server's curtime, the clock of
// script's Time().
//
//=============================================================================//
#include "core/stdafx.h"
#include "engine/server/vengineserver_impl.h"
#include "globalvars_base.h"
#include "vscript/vscript.h"
#include "game/server/vehicle_sound_log.h"
#include "game/server/vscript_server_util.h"

#include <unordered_map>

// A log that is not taken grows; past this many events the vehicle's log is
// dropped and TakeVehicleSoundLog fails, so a script that forgot to stop it
// does not hold memory for the rest of the map.
constexpr size_t VEHICLE_SOUND_LOG_MAX_EVENTS = 4096;

struct VehicleSoundEvent_t
{
	float m_flTime;        // server curtime
	bool m_bStop;          // stop the loop and its intro; else start them
	std::string m_svLoop;
	std::string m_svIntro; // empty: the loop starts at m_flTime
	float m_flIntroLength; // seconds from the intro's start to the loop's
};

struct VehicleSoundLog_t
{
	std::vector<VehicleSoundEvent_t> m_vecEvents;
	bool m_bOverflowed = false;
};

// Keyed by the vehicle entity, which is only compared, never dereferenced.
// Server main thread only; cleared with each server VM.
static std::unordered_map<const void*, VehicleSoundLog_t> s_Logs;

static float VehicleSoundLog_Time()
{
	return g_ServerGlobalVariables ? g_ServerGlobalVariables->curtime : 0.0f;
}

static void VehicleSoundLog_Add(const void* const pVehicle, VehicleSoundEvent_t&& event)
{
	const auto it = s_Logs.find(pVehicle);
	if (it == s_Logs.end() || it->second.m_bOverflowed)
		return;

	VehicleSoundLog_t& log = it->second;

	if (log.m_vecEvents.size() >= VEHICLE_SOUND_LOG_MAX_EVENTS)
	{
		Warning(eDLL_T::SERVER, "Vehicle %p sound log reached %zu events without being taken; dropped\n", pVehicle, VEHICLE_SOUND_LOG_MAX_EVENTS);
		log.m_vecEvents.clear();
		log.m_bOverflowed = true;
		return;
	}

	log.m_vecEvents.emplace_back(std::move(event));
}

void VehicleSoundLog_OnLoopStart(const void* const pVehicle, const char* const pszLoop, const char* const pszIntro, const float flIntroLength)
{
	if (s_Logs.empty())
		return;

	VehicleSoundLog_Add(pVehicle, { VehicleSoundLog_Time(), false, pszLoop, pszIntro ? pszIntro : "", pszIntro ? flIntroLength : 0.0f });
}

void VehicleSoundLog_OnLoopStop(const void* const pVehicle, const char* const pszLoop, const char* const pszIntro)
{
	if (s_Logs.empty())
		return;

	VehicleSoundLog_Add(pVehicle, { VehicleSoundLog_Time(), true, pszLoop, pszIntro ? pszIntro : "", 0.0f });
}

//-----------------------------------------------------------------------------
// Purpose: starts (or restarts) the sound log of a vehicle; its first event
//          is the loop the vehicle plays now, if any, as a start without intro
// Input  : vehicle
//-----------------------------------------------------------------------------
static SQInteger ServerScript_StartVehicleSoundLog(HSQUIRRELVM v)
{
	const CBaseEntity* const pVehicle = Script_GetServerEntity(v, 2);

	if (!pVehicle)
		return sq_throwerror(v, "vehicle is null");

	VehicleSoundLog_t& log = s_Logs[pVehicle];
	log = VehicleSoundLog_t();

	if (const char* const pszLoop = VehicleSounds_GetPlayingLoop(pVehicle))
		log.m_vecEvents.push_back({ VehicleSoundLog_Time(), false, pszLoop, "", 0.0f });

	return 0;
}

//-----------------------------------------------------------------------------
// Purpose: stops the sound log of a vehicle and drops its events
// Input  : vehicle
//-----------------------------------------------------------------------------
static SQInteger ServerScript_StopVehicleSoundLog(HSQUIRRELVM v)
{
	const CBaseEntity* const pVehicle = Script_GetServerEntity(v, 2);

	if (!pVehicle)
		return sq_throwerror(v, "vehicle is null");

	s_Logs.erase(pVehicle);
	return 0;
}

// Each adds a slot to the table on top of the stack.
static void VehicleSoundLog_NewSlot(HSQUIRRELVM v, const char* const pszKey, const float flValue)
{
	sq_pushstring(v, pszKey, -1);
	sq_pushfloat(v, flValue);
	sq_newslot(v, -3, SQFalse);
}

static void VehicleSoundLog_NewSlot(HSQUIRRELVM v, const char* const pszKey, const bool bValue)
{
	sq_pushstring(v, pszKey, -1);
	sq_pushbool(v, bValue ? SQTrue : SQFalse);
	sq_newslot(v, -3, SQFalse);
}

static void VehicleSoundLog_NewSlot(HSQUIRRELVM v, const char* const pszKey, const std::string& svValue)
{
	sq_pushstring(v, pszKey, -1);
	sq_pushstring(v, svValue.c_str(), static_cast<SQInteger>(svValue.size()));
	sq_newslot(v, -3, SQFalse);
}

//-----------------------------------------------------------------------------
// Purpose: returns the events of a vehicle's sound log since the last call,
//          oldest first: tables { time, stop, loop, intro, introLength }
// Input  : vehicle
//-----------------------------------------------------------------------------
static SQInteger ServerScript_TakeVehicleSoundLog(HSQUIRRELVM v)
{
	const CBaseEntity* const pVehicle = Script_GetServerEntity(v, 2);

	if (!pVehicle)
		return sq_throwerror(v, "vehicle is null");

	const auto it = s_Logs.find(pVehicle);

	if (it == s_Logs.end())
		return sq_throwerror(v, "the vehicle has no sound log; call StartVehicleSoundLog first");

	if (it->second.m_bOverflowed)
		return sq_throwerror(v, "the vehicle's sound log overflowed and was dropped");

	std::vector<VehicleSoundEvent_t>& vecEvents = it->second.m_vecEvents;
	sq_newarray(v, 0);

	for (const VehicleSoundEvent_t& event : vecEvents)
	{
		sq_newtable(v);

		VehicleSoundLog_NewSlot(v, "time", event.m_flTime);
		VehicleSoundLog_NewSlot(v, "stop", event.m_bStop);
		VehicleSoundLog_NewSlot(v, "loop", event.m_svLoop);
		VehicleSoundLog_NewSlot(v, "intro", event.m_svIntro);
		VehicleSoundLog_NewSlot(v, "introLength", event.m_flIntroLength);

		sq_arrayappend(v, -2);
	}

	vecEvents.clear();
	return 1;
}

//-----------------------------------------------------------------------------
// Purpose: registers the sound log natives in a new server VM; the logs of
//          the previous VM name entities that are gone
//-----------------------------------------------------------------------------
static void VehicleSoundLog_RegisterServerFunctions(CSquirrelVM* const s)
{
	s_Logs.clear();

	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, StartVehicleSoundLog, "Starts logging the engine sound loops a driveable vehicle starts and stops", "void", "entity vehicle", ".I", 2);
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, StopVehicleSoundLog, "Stops a vehicle's engine sound log and drops its events", "void", "entity vehicle", ".I", 2);
	DEFINE_SERVER_SCRIPTFUNC_NAMED(s, TakeVehicleSoundLog, "Returns and clears a vehicle's engine sound events: tables { time, stop, loop, intro, introLength }", "array", "entity vehicle", ".I", 2);
}

ON_DLL_LOAD("server_local.dll", VehicleSoundLogRegistration, [](CModule&)
{
	Script_AddRegisterCallback(SQCONTEXT::SERVER, &VehicleSoundLog_RegisterServerFunctions);
});
