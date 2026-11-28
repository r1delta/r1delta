//=============================================================================//
//
// Purpose: HL2 driveable buggy usability tuning (hill-climbing power, AWD
//          torque split, steering curve, low-CG anti-roll) and the
//          buggy_unstuck self-right/hop command.
//
//=============================================================================//
#ifndef GAME_SERVER_VEHICLE_TUNING_H
#define GAME_SERVER_VEHICLE_TUNING_H

class CBasePlayer;

// Applies live-tweakable buggy_* convar tuning to a vehicleparams_t buffer
// inside CFourWheelVehiclePhysics::CalcWheelData (before CreateVehicleController).
void VehicleTuning_ApplyParams(float* pVehicleParams);

// Handles the 'buggy_unstuck' client command for a seated player: levels pitch
// and roll, lifts safely under ceiling traces, and applies an upward/forward
// unstuck hop with per-player cooldown. Returns true if the command was handled.
bool VehicleTuning_HandleUnstuck(CBasePlayer* pPlayer);
void VehicleTuning_OnLevelShutdown();

#endif // GAME_SERVER_VEHICLE_TUNING_H
