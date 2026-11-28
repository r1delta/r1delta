#ifndef RDSDK_ANTILAG_H
#define RDSDK_ANTILAG_H

struct ID3D11Device;

void Radeon_EnableLowLatencySDK(const bool enable);
bool Radeon_IsLowLatencySDKAvailable(void);

bool Radeon_InitLowLatencySDK();
void Radeon_ShutdownLowLatencySDK();

void Radeon_RunLowLatencyFrame(const unsigned int maxFPS);

void AntiLag_RegisterConVars();
void AntiLag_OnDeviceReady(ID3D11Device* pDevice);
void AntiLag_OnDeviceShutdown();
void AntiLag_BeforeInputPoll();

#endif // RDSDK_ANTILAG_H
