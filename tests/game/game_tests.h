#ifndef GAME_TESTS_H
#define GAME_TESTS_H

void Check(bool bCondition, const char* pszName);

void FfaTargeting_RunTests();
int PData_RunCodecTests(); // returns its own failure count
int DynamicWeapons_RunManifestTests(); // returns its own failure count
int Movement_RunTests(); // Check() counts its failures
void TitanInsignia_RunTests(); // Check() counts its failures
void PhysicsCollisionScale_RunTests(); // Check() counts its failures
void PhysicsMindist_RunTests(); // Check() counts its failures
void PointContentsCache_RunTests(); // Check() counts its failures
void VoicePtt_RunTests(); // Check() counts its failures
void VoiceOpus_RunTests(); // Check() counts its failures
int VehicleSoundState_RunTests(); // returns its own failure count
void VehicleViewClamp_RunTests(); // Check() counts its failures
void WorldBorder_RunTests(); // Check() counts its failures
void MilesBank_RunTests(); // Check() counts its failures
void SoundStreamGate_RunTests(); // Check() counts its failures

#endif // GAME_TESTS_H
