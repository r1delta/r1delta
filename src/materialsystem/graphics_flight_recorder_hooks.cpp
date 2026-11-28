//===========================================================================//
//
// Purpose: Shared passive graphics-recorder correlation and lifecycle feeds.
//          Native texture hooks live with CTexture and the DX11 texture API.
//
//===========================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "tier0/crash_report_context.h"
#include "materialsystem/shaderapidx11/shaderdevicedx11.h"
#include "materialsystem/graphics_flight_recorder.h"
#include "materialsystem/graphics_flight_recorder_hooks.h"

// Texture pool layout (see the header).
constexpr uint32 GFR_MAX_TEXTURE_BUCKETS = 256;
constexpr uint32 GFR_TEXTURE_BUCKET_SHIFT = 7;
constexpr uint32 GFR_TEXTURE_BUCKET_MASK = 127;
constexpr uintp GFR_TEXTURE_RECORD_BYTES = 72;
constexpr uintp GFR_TEXTURE_BUCKET_HEADER_BYTES = 16;

// Texture record fields copied into the resource state (qword indices).
constexpr size_t GFR_RECORD_RESOURCE = 0;
constexpr size_t GFR_RECORD_SHADER_VIEW = 1;
constexpr size_t GFR_RECORD_TARGET_VIEW = 4;

// RecorderStarted coverage bits, as the original.
constexpr uint32 GFR_COVERAGE_CREATE_2D = 1u << 0;
constexpr uint32 GFR_COVERAGE_RELEASE = 1u << 1;
constexpr uint32 GFR_COVERAGE_QUEUE = 1u << 2;
constexpr uint32 GFR_COVERAGE_EXECUTE = 1u << 3;
constexpr uint32 GFR_COVERAGE_LEVEL_SHUTDOWN = 1u << 4;
constexpr uint32 GFR_COVERAGE_CREATE_1D = 1u << 5;
constexpr uint32 GFR_COVERAGE_CREATE_3D = 1u << 6;
constexpr uint32 GFR_COVERAGE_EXPECTED = GFR_COVERAGE_CREATE_2D | GFR_COVERAGE_RELEASE | GFR_COVERAGE_QUEUE
	| GFR_COVERAGE_EXECUTE | GFR_COVERAGE_LEVEL_SHUTDOWN | GFR_COVERAGE_CREATE_1D | GFR_COVERAGE_CREATE_3D;


static std::atomic<uintp> s_nLastDevice{ 0 };


static int Gfr_ReadExceptionFilter(const unsigned long nCode)
{
	return nCode == EXCEPTION_ACCESS_VIOLATION || nCode == EXCEPTION_IN_PAGE_ERROR
		? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
}

//-----------------------------------------------------------------------------
// Purpose: address of the texture record behind a handle, or 0
//-----------------------------------------------------------------------------
uintp Gfr_TextureKey(const int16 nHandle)
{
	// The release function sign-extends the handle before subtracting one;
	// nonpositive handles do not index the pool and are never dereferenced.
	if (nHandle <= 0)
		return 0;

	const uint32 nIndex = static_cast<uint32>(static_cast<int32>(nHandle) - 1);
	const uint32 nBucket = nIndex >> GFR_TEXTURE_BUCKET_SHIFT;
	const uint32 nSlot = nIndex & GFR_TEXTURE_BUCKET_MASK;

	// One bounded snapshot of a table another thread may grow: changed or
	// unreadable state yields no key. The original still receives the handle.
	__try
	{
		const volatile uint32* const pnCount = g_pnTextureBucketCount;
		const volatile uintp* const pnTable = g_ppTextureBuckets;
		const uint32 nCount = *pnCount;
		const uintp nTable = *pnTable;

		if (!nTable || nCount > GFR_MAX_TEXTURE_BUCKETS || nBucket >= nCount)
			return 0;

		const volatile uintp* const pBuckets = reinterpret_cast<const volatile uintp*>(nTable);
		const uintp nBucketBase = pBuckets[nBucket];

		if (!nBucketBase || *pnTable != nTable || *pnCount != nCount
			|| pBuckets[nBucket] != nBucketBase)
			return 0;

		// The allocation bit is not tested: retiring an already free slot keeps
		// the last identity as evidence.
		return nBucketBase + GFR_TEXTURE_BUCKET_HEADER_BYTES + GFR_TEXTURE_RECORD_BYTES * nSlot;
	}
	__except (Gfr_ReadExceptionFilter(GetExceptionCode()))
	{
		return 0;
	}
}



uint64 Gfr_BeginCreation(int64* const pRecord, const GfrResourceDescription_t& description, void* const pCaller)
{
	const uintp nKey = reinterpret_cast<uintp>(pRecord);
	const uint64 nGeneration = GraphicsFlightRecorder_ResourceCreateBegin(nKey, description, Gfr_CallerRva(pCaller));

	if (s_pUploadContext)
		Gfr_RecordUploadBegin(*s_pUploadContext, nKey, nGeneration);

	return nGeneration;
}

void Gfr_EndCreation(int64* const pRecord, const uint64 nGeneration, GfrResourceDescription_t& description, const int64 nResult)
{
	// Scalar fields of the caller's live record; COM objects and view arrays
	// are never followed.
	description.m_nResource = static_cast<uintp>(pRecord[GFR_RECORD_RESOURCE]);
	description.m_nShaderView = static_cast<uintp>(pRecord[GFR_RECORD_SHADER_VIEW]);
	description.m_nTargetView = static_cast<uintp>(pRecord[GFR_RECORD_TARGET_VIEW]);
	GraphicsFlightRecorder_ResourceCreateEnd(reinterpret_cast<uintp>(pRecord), nGeneration, description, nResult);
}




//-----------------------------------------------------------------------------
// Purpose: present boundaries; a new device pointer starts a device epoch
//-----------------------------------------------------------------------------
static void Gfr_PresentBefore(void)
{
	const uintp nDevice = reinterpret_cast<uintp>(ShaderDevice_GetDevice());

	if (s_nLastDevice.exchange(nDevice, std::memory_order_relaxed) != nDevice)
		GraphicsFlightRecorder_ResetBoundary(GfrEventKind_t::DeviceReady, nDevice);

	GraphicsFlightRecorder_FrameBoundary(true);
}

static void Gfr_PresentAfter(void)
{
	GraphicsFlightRecorder_FrameBoundary(false);
}

static void Gfr_PreCapture() noexcept
{
	GraphicsFlightRecorder_Freeze();
}

static void Gfr_WriteSection(std::string& svOut)
{
	GraphicsFlightRecorder_WriteReport(svOut);
}

ON_DLL_LOAD("materialsystem_dx11.dll", VGraphicsFlightRecorderBindings, [](CModule&)
{
	g_ppTextureBuckets = g_MaterialSystemDll.Offset(0x2B14B8).RCast<const uintp*>();
	g_pnTextureBucketCount = g_MaterialSystemDll.Offset(0x2B1494).RCast<const uint32*>();
	LogVarAdr("g_ppTextureBuckets", g_ppTextureBuckets);
	LogVarAdr("g_pnTextureBucketCount", g_pnTextureBucketCount);
});




ON_DLL_LOAD_CLIENT("materialsystem_dx11.dll", VGraphicsFlightRecorderPatches, [](CModule&)
{
	if (!GraphicsFlightRecorder_Initialize())
		Warning(eDLL_T::MS, "Graphics flight recorder: storage is not registered with the crash minidump\n");

	RegisterCrashReportPreCaptureCallback(&Gfr_PreCapture);
	RegisterCrashReportSection("Graphics Flight Recorder", &Gfr_WriteSection);
	ShaderDevice_AddPresentCallbacks(&Gfr_PresentBefore, &Gfr_PresentAfter);

	// Every target is byte-checked at startup (a mismatch is fatal), so all
	// seven coverage bits are installed. value4: high 32 PE timestamp, low
	// 32 SizeOfImage of the module.
	const QWORD nBase = g_MaterialSystemDll.GetModuleBase();
	const IMAGE_NT_HEADERS64* const pNtHeaders = reinterpret_cast<const IMAGE_NT_HEADERS64*>(
		nBase + reinterpret_cast<const IMAGE_DOS_HEADER*>(nBase)->e_lfanew);
	GraphicsFlightRecorder_Record(GfrEventKind_t::RecorderStarted, 0, 0, GFR_COVERAGE_EXPECTED, GFR_COVERAGE_EXPECTED,
		nBase, Gfr_Pack32(pNtHeaders->OptionalHeader.SizeOfImage, pNtHeaders->FileHeader.TimeDateStamp));
});
