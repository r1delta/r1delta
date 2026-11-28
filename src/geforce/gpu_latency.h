//===========================================================================//
//
// Purpose: Engine frame points of the GPU low-latency SDKs (NVIDIA Reflex,
//          AMD Anti-Lag 2), their shared frame limiter fps_max_low_latency
//          and the -r1delta_disable_gpu_low_latency launch flag.
//
//===========================================================================//
#ifndef GPU_LATENCY_H
#define GPU_LATENCY_H

// Launch flag that disables Reflex and Anti-Lag 2 and skips their convars.
constexpr char GPU_LATENCY_DISABLE_PARM[] = "-r1delta_disable_gpu_low_latency";

// Highest frame rate fps_max_low_latency accepts.
constexpr float GPU_LATENCY_MAX_FPS = 295.0f;

// Frame rate limit the SDKs apply, from fps_max_low_latency: 0 = none, -1 =
// desktop refresh rate while fps_max is 0 (unlimited), else at most 295.
float GpuLatency_GetFrameRateLimit();

// Engine-owned frame/input hooks call these shared low-latency policies.
void GpuLatency_OnFrameComplete();
void GpuLatency_BeforeMessagePump();
void GpuLatency_OnInputEvent(const int* pEvent);

#endif // GPU_LATENCY_H
