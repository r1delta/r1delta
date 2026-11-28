//===========================================================================//
//
// Purpose: Unit tests for the engine-free vehicle sound state tracker
//          (src/game/server/vehicle_sound_state.h).
//
//===========================================================================//
#include "core/stdafx.h"
#include "game_tests.h"
#include "game/server/vehicle_sound_state.h"

#include <cstring>
#include <iostream>

static void CheckVehicleSound(const bool bCondition, const char* const pszName, int& nFailures)
{
	if (bCondition)
		return;

	++nFailures;
	std::cerr << "FAILED [vehicle_sound_state]: " << pszName << '\n';
}

int VehicleSoundState_RunTests()
{
	int nFailures = 0;
	CVehicleSoundTracker tracker;

	int nServerVehicleA = 0;
	int nServerVehicleB = 0;
	int nEntityA = 0;
	int nEntityB = 0;

	CheckVehicleSound(tracker.Empty() && tracker.Size() == 0, "vehicle sound tracker starts empty", nFailures);
	CheckVehicleSound(tracker.GetPlayingLoop(&nEntityA) == nullptr, "GetPlayingLoop returns null when empty", nFailures);
	CheckVehicleSound(tracker.GetPlayingLoop(nullptr) == nullptr, "GetPlayingLoop handles null entity", nFailures);
	CheckVehicleSound(!tracker.Stop(&nServerVehicleA).m_bHadSound, "Stop on untracked vehicle is a no-op", nFailures);

	// Owns its loop string copy (no dangling pointer if caller buffer changes).
	char szLoopBuf[64] = "ATV_engine_idle";
	tracker.RecordStart(&nServerVehicleA, &nEntityA, szLoopBuf, "ATV_engine_idle_intro", 10.0, 1.5);
	strcpy_s(szLoopBuf, "OVERWRITTEN");

	CheckVehicleSound(tracker.Size() == 1, "RecordStart inserts vehicle entry", nFailures);
	CheckVehicleSound(tracker.IsSameLoop(&nServerVehicleA, "ATV_engine_idle"), "IsSameLoop matches owned copy", nFailures);
	CheckVehicleSound(!tracker.IsSameLoop(&nServerVehicleA, "ATV_rev"), "IsSameLoop rejects different alias", nFailures);
	CheckVehicleSound(!tracker.IsSameLoop(&nServerVehicleA, nullptr), "IsSameLoop rejects null alias", nFailures);
	CheckVehicleSound(!tracker.IsSameLoop(&nServerVehicleA, ""), "IsSameLoop rejects empty alias", nFailures);

	const char* const pszPlayingA = tracker.GetPlayingLoop(&nEntityA);
	CheckVehicleSound(pszPlayingA && strcmp(pszPlayingA, "ATV_engine_idle") == 0, "GetPlayingLoop resolves entity without dereferencing server vehicle", nFailures);

	// Second vehicle tracked independently.
	tracker.RecordStart(&nServerVehicleB, &nEntityB, "ATV_rev", "", 0.0, 0.0);
	CheckVehicleSound(tracker.Size() == 2, "two vehicles tracked independently", nFailures);
	const char* const pszPlayingB = tracker.GetPlayingLoop(&nEntityB);
	CheckVehicleSound(pszPlayingB && strcmp(pszPlayingB, "ATV_rev") == 0, "second vehicle returns its own loop", nFailures);

	// Switching/stopping vehicle A leaves vehicle B intact and returns intro metadata.
	const VehicleSoundStop_t stopA = tracker.Stop(&nServerVehicleA);
	CheckVehicleSound(stopA.m_bHadSound, "Stop reports previously active sound", nFailures);
	CheckVehicleSound(stopA.m_pVehicle == &nEntityA, "Stop returns captured vehicle entity", nFailures);
	CheckVehicleSound(stopA.m_svLoop == "ATV_engine_idle", "Stop returns loop alias", nFailures);
	CheckVehicleSound(stopA.m_svIntro == "ATV_engine_idle_intro", "Stop returns intro alias", nFailures);
	CheckVehicleSound(stopA.m_flIntroStart == 10.0 && stopA.m_flIntroLength == 1.5, "Stop returns intro timing", nFailures);
	CheckVehicleSound(tracker.Find(&nServerVehicleA) == nullptr, "Stop removes vehicle A", nFailures);
	CheckVehicleSound(tracker.GetPlayingLoop(&nEntityA) == nullptr, "GetPlayingLoop returns null after stop", nFailures);
	CheckVehicleSound(tracker.Size() == 1 && tracker.IsSameLoop(&nServerVehicleB, "ATV_rev"), "Stop on A keeps B intact", nFailures);

	// Level shutdown clears all remaining entries so stale pointers cannot survive map reload.
	tracker.Clear();
	CheckVehicleSound(tracker.Empty() && tracker.Size() == 0, "Clear drops all tracked vehicles", nFailures);
	CheckVehicleSound(tracker.GetPlayingLoop(&nEntityB) == nullptr, "GetPlayingLoop returns null after Clear", nFailures);

	return nFailures;
}
