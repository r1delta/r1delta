#ifndef GFSDK_REFLEX_H
#define GFSDK_REFLEX_H

#include <d3d11.h>
#include "thirdparty/nvapi/nvapi.h"

extern bool g_PCLStatsAvailable;

void GeForce_EnableLowLatencySDK(const bool enable);
bool GeForce_IsLowLatencySDKAvailable(void);

bool GeForce_InitLowLatencySDK(void);
void GeForce_ShutdownLowLatencySDK(void);

void GeForce_MarkLowLatencyParametersOutOfDate(void);
bool GeForce_HasPendingLowLatencyParameterUpdates(void);

void GeForce_UpdateLowLatencyParameters(IUnknown* device, const bool useLowLatencyMode,
	const bool useLowLatencyBoost, const bool useMarkersToOptimize,
	const float maxFramesPerSecond);

void GeForce_RunLowLatencyFrame(IUnknown* device);

void GeForce_SetLatencyMarker(IUnknown* device,
	const NV_LATENCY_MARKER_TYPE markerType, const NvU64 frameID);

void Reflex_RegisterConVars();
void Reflex_OnDeviceReady(ID3D11Device* pDevice);
void Reflex_OnDeviceShutdown();
void Reflex_BeginSimulation();
void Reflex_EndSimulationAndBeginRenderSubmit();
void Reflex_Sleep();
void Reflex_OnTriggerFlash();
void Reflex_PresentBegin();
void Reflex_PresentEnd();

#endif // GFSDK_REFLEX_H
