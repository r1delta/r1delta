//=============================================================================//
//
// Purpose: Engine-free state tracker for driveable vehicle engine sound loops.
//
// Owns std::string copies of the active loop and intro aliases and remembers
// the vehicle entity pointer captured when the loop started, so neither a
// freed vehicle script nor a stale CBaseServerVehicle pointer is ever
// dereferenced during queries or cleanup.
//
//=============================================================================//
#ifndef VEHICLE_SOUND_STATE_H
#define VEHICLE_SOUND_STATE_H

#include "tier0/platform.h"
#include <string>
#include <unordered_map>

// What a vehicle is playing for its sound state.
struct VehicleSoundEntry_t
{
	const void* m_pVehicle = nullptr; // owning vehicle entity captured at loop start
	std::string m_svLoop;             // alias of the state's loop
	std::string m_svIntro;            // alias played once before the loop; empty when there is none
	double m_flIntroStart = 0.0;      // Plat_FloatTime when the intro was emitted
	double m_flIntroLength = 0.0;     // seconds; the loop starts at m_flIntroStart + this
	bool m_bLoopLogged = false;       // g_debug_vehiclesound: the loop start was reported
};

// Details of a stopped loop returned to the caller so it can emit StopSound
// and log the stop after removing the map entry.
struct VehicleSoundStop_t
{
	const void* m_pVehicle = nullptr;
	std::string m_svLoop;
	std::string m_svIntro;
	double m_flIntroStart = 0.0;
	double m_flIntroLength = 0.0;
	bool m_bHadSound = false;
};

class CVehicleSoundTracker
{
public:
	const VehicleSoundEntry_t* Find(const void* const pServerVehicle) const
	{
		const auto it = m_Playing.find(pServerVehicle);
		return it != m_Playing.end() ? &it->second : nullptr;
	}

	bool IsSameLoop(const void* const pServerVehicle, const char* const pszLoop) const
	{
		if (!pszLoop || !pszLoop[0])
			return false;

		const VehicleSoundEntry_t* const pEntry = Find(pServerVehicle);
		return pEntry && pEntry->m_svLoop == pszLoop;
	}

	// Returns the active loop alias for a vehicle entity without dereferencing
	// any CBaseServerVehicle key.
	const char* GetPlayingLoop(const void* const pVehicle) const
	{
		if (!pVehicle)
			return nullptr;

		for (const auto& [pServerVehicle, entry] : m_Playing)
		{
			(void)pServerVehicle;
			if (entry.m_pVehicle == pVehicle)
				return entry.m_svLoop.c_str();
		}

		return nullptr;
	}

	VehicleSoundEntry_t& RecordStart(const void* const pServerVehicle, const void* const pVehicle,
		const char* const pszLoop, const std::string& svIntro, const double flIntroStart, const double flIntroLength)
	{
		VehicleSoundEntry_t& entry = m_Playing[pServerVehicle];
		entry = VehicleSoundEntry_t();
		entry.m_pVehicle = pVehicle;
		entry.m_svLoop = pszLoop ? pszLoop : "";
		entry.m_svIntro = svIntro;
		entry.m_flIntroStart = flIntroStart;
		entry.m_flIntroLength = flIntroLength;
		entry.m_bLoopLogged = false;
		return entry;
	}

	VehicleSoundStop_t Stop(const void* const pServerVehicle)
	{
		VehicleSoundStop_t result;
		const auto it = m_Playing.find(pServerVehicle);
		if (it == m_Playing.end())
			return result;

		result.m_pVehicle = it->second.m_pVehicle;
		result.m_svLoop = std::move(it->second.m_svLoop);
		result.m_svIntro = std::move(it->second.m_svIntro);
		result.m_flIntroStart = it->second.m_flIntroStart;
		result.m_flIntroLength = it->second.m_flIntroLength;
		result.m_bHadSound = true;

		m_Playing.erase(it);
		return result;
	}

	void Clear()
	{
		m_Playing.clear();
	}

	bool Empty() const { return m_Playing.empty(); }
	size_t Size() const { return m_Playing.size(); }

	std::unordered_map<const void*, VehicleSoundEntry_t>& Entries() { return m_Playing; }
	const std::unordered_map<const void*, VehicleSoundEntry_t>& Entries() const { return m_Playing; }

private:
	std::unordered_map<const void*, VehicleSoundEntry_t> m_Playing;
};

#endif // VEHICLE_SOUND_STATE_H
