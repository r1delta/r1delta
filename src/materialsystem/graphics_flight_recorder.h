//===========================================================================//
//
// Purpose: Graphics flight recorder: a lock-free record of texture lifetime,
//          upload, present and device/level boundary events of the material
//          system, written into the crash log and the crash minidump.
//
// Diagnostic identities never own or dereference native/COM objects. A
// generation identifies one creation attempt, even when a native pool address
// is reused. Every entry point is safe to call before
// GraphicsFlightRecorder_Initialize: the storage is zero-initialized static
// memory, so early events are kept and only the minidump registration waits.
//
//===========================================================================//
#ifndef GRAPHICS_FLIGHT_RECORDER_H
#define GRAPHICS_FLIGHT_RECORDER_H

#include "tier0/platform.h"
#include <string>

enum class GfrEventKind_t : uint32 { RecorderStarted = 1, TextureCreateBegin, TextureCreateEnd, TextureReleaseBegin, TextureReleaseEnd, TextureUploadQueued, TextureUploadBegin, TextureUploadEnd, ShaderResourcePending, ShaderResourceSubmit, VtfLoadBegin, VtfLoadEnd, TxaaQueued, TxaaExecute, PresentBegin, PresentEnd, LevelShutdownBegin, LevelShutdownEnd, DeviceShutdownBegin, DeviceShutdownEnd, DeviceDisconnectBegin, DeviceDisconnectEnd, DeviceReady };

struct GfrResourceDescription_t
{
	uintp m_nResource = 0;
	uintp m_nShaderView = 0;
	uintp m_nTargetView = 0;
	uint32 m_nWidth = 0;
	uint32 m_nHeight = 0;
	uint32 m_nDepth = 0;
	uint32 m_nFormat = 0;
	uint32 m_nMipCount = 0;
	uint32 m_nArraySize = 0;
	uint32 m_nFlags = 0;
	// Native view-array ownership is not a COM view pointer. Layout bits:
	// 0 = shaderView array, 1 = targetView array, 2 = depth-stencil target.
	uint32 m_nViewLayout = 0;
	// Resource dimension: 1/2/3 for native 1D/2D/3D textures.
	uint32 m_nDimension = 0;
};

// Four caller-defined scalar payloads. Native hook callers store command or
// texture addresses, slot/handle, call-site RVA and result per event.
void GraphicsFlightRecorder_Record(GfrEventKind_t eKind, uintp nKey = 0, uint64 nGeneration = 0,
	uint64 nValue1 = 0, uint64 nValue2 = 0, uint64 nValue3 = 0, uint64 nValue4 = 0) noexcept;
uint64 GraphicsFlightRecorder_ResourceCreateBegin(uintp nKey,
	const GfrResourceDescription_t& description, uintp nCallerRva) noexcept;
void GraphicsFlightRecorder_ResourceCreateEnd(uintp nKey, uint64 nGeneration,
	const GfrResourceDescription_t& description, int64 nResult) noexcept;
uint64 GraphicsFlightRecorder_ResourceGeneration(uintp nKey) noexcept;
void GraphicsFlightRecorder_ResourceReleaseBegin(uintp nKey, uint64 nGeneration, uintp nCallerRva) noexcept;
void GraphicsFlightRecorder_ResourceReleaseEnd(uintp nKey, uint64 nGeneration) noexcept;

// Registers the process-lifetime storage with the crash minidump's additional
// memory regions. Returns true once both regions are registered.
bool GraphicsFlightRecorder_Initialize() noexcept;

// Seals every slot without waiting for writers; later writes are rejected.
void GraphicsFlightRecorder_Freeze() noexcept;

// Appends the readable report (the body of the "Graphics Flight Recorder"
// crash report section).
void GraphicsFlightRecorder_WriteReport(std::string& svOut);

void GraphicsFlightRecorder_FrameBoundary(bool bBegin) noexcept;
void GraphicsFlightRecorder_ResetBoundary(GfrEventKind_t eKind, uintp nObject = 0) noexcept;

#endif // GRAPHICS_FLIGHT_RECORDER_H
