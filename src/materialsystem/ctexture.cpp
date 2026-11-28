#include "core/stdafx.h"
#include "core/init.h"
#include <intrin.h>
#include "materialsystem/graphics_flight_recorder_hooks.h"
#include "tier0/memstd.h"
#include "materialsystem/ctexture.h"
#include "tier1/utlbuffer.h"

// CTexture: loads the VTF bits of a texture and uploads them.
static void(*v_CTexture__LoadTextureBits)(CTexture* thisptr, void* pHeaderBuffer);

// CTexture: reads the VTF header for the texture's size and format.
static void(*v_CTexture__LoadTextureHeader)(CTexture* thisptr);


// CVTFTexture constructor.
static void*(*v_CVTFTexture__CVTFTexture)(void* thisptr);

static char(*v_QueueTextureUpload)(CTexture* pTexture, int64 pDescriptorArray, int nImageFormat);
static int64(*v_ExecuteTextureUpload)(CTexture* pTexture, int64 pDescriptorArray, int nFormat, int nDepth,
	int nCount, int nFlags);

// Opaque native decoder view, never an SDK storage/layout type (do not use sizeof).
// Only the existing native allocator/constructor may create it; the load scope
// retains the native virtual reset and deleting-destructor ABI.
class CVTFTexture
{
public:
	static CVTFTexture* Create();

private:
	CVTFTexture() = delete;
	CVTFTexture(const CVTFTexture&) = delete;
	CVTFTexture& operator=(const CVTFTexture&) = delete;
	~CVTFTexture() = delete;
};



//=============================================================================//
//
// Purpose: VTF read buffer and decoder per thread and nesting level.
//
// CTexture::LoadTextureBits reads the file into one process-wide buffer and
// decodes it with the logical thread's decoder; LoadTextureHeader uses the
// same decoder. Every thread but the render thread has logical index 0, so
// all of them share decoder slot 0. LoadTextureBits can also wait for the
// render thread while it still uses the decoder's image data, and the wait
// runs worker-thread jobs on this thread; a texture load among them resets
// the decoder (freeing that image data) and regrows the shared buffer.
//
// Each thread now keeps a stack of load frames. Every load gets its own
// decoder, destroyed when the load returns, and its own read buffer, kept
// for the next load at that depth unless it is 4 MB or more (the stock code
// frees its shared buffer at that size too).
//
// -----------------------------------------------------------------------------
// See docs/re/security.md, REND-27.
//=============================================================================//
// Stock AllocVTFReadBuffer: at least 2 MB; the buffer is freed after a load
// once it reaches 4 MB.
constexpr size_t VTF_READ_BUFFER_MIN_SIZE = 0x200000;
constexpr size_t VTF_READ_BUFFER_RETAIN_LIMIT = 0x400000;

// VirtualAlloc granularity; a multiple of every sector size the file system
// aligns unbuffered reads to.
constexpr size_t VTF_READ_BUFFER_ALIGNMENT = 0x10000;

// sizeof(CVTFTexture), the size GetThreadVTFTexture allocates.
constexpr size_t VTF_TEXTURE_SIZE = 0x128;

CVTFTexture* CVTFTexture::Create()
{
	return static_cast<CVTFTexture*>(v_CVTFTexture__CVTFTexture(v_MaterialSystem_OperatorNew(VTF_TEXTURE_SIZE)));
}

// CVTFTexture virtual methods.
constexpr size_t VTF_TEXTURE_SLOT_DESTRUCTOR = 0; // Scalar deleting destructor.
constexpr size_t VTF_TEXTURE_SLOT_RESET = 1;      // Releases image data; GetThreadVTFTexture calls it on every use.
constexpr unsigned int VTF_TEXTURE_DELETE_FLAG = 1;

//-----------------------------------------------------------------------------
// One texture load on a thread.
//-----------------------------------------------------------------------------
struct VtfLoadFrame_t
{
	void* m_pReadBuffer = nullptr;
	size_t m_nReadBufferSize = 0;
	void* m_pDecoder = nullptr;
};

//-----------------------------------------------------------------------------
// The texture loads in progress on a thread. Read buffers are the SDK's own
// allocations so the thread exit can free them without the material system.
//-----------------------------------------------------------------------------
class CVtfThreadState
{
public:
	~CVtfThreadState()
	{
		for (VtfLoadFrame_t& frame : m_Frames)
			FreeReadBuffer(frame);
	}

	static void FreeReadBuffer(VtfLoadFrame_t& frame)
	{
		if (frame.m_pReadBuffer)
		{
			VirtualFree(frame.m_pReadBuffer, 0, MEM_RELEASE);
			frame.m_pReadBuffer = nullptr;
			frame.m_nReadBufferSize = 0;
		}
	}

	VtfLoadFrame_t* CurrentFrame(void)
	{
		return m_nDepth ? &m_Frames[m_nDepth - 1] : nullptr;
	}

	std::vector<VtfLoadFrame_t> m_Frames;
	size_t m_nDepth = 0;
};

static thread_local CVtfThreadState t_VtfThreadState;

//-----------------------------------------------------------------------------
// Purpose: calls a CVTFTexture virtual method
//-----------------------------------------------------------------------------
template<typename Fn>
static Fn VTFTexture_GetMethod(void* const pDecoder, const size_t nSlot)
{
	return reinterpret_cast<Fn>((*reinterpret_cast<void***>(pDecoder))[nSlot]);
}

//-----------------------------------------------------------------------------
// Purpose: one texture load on the calling thread
//-----------------------------------------------------------------------------
class CVtfLoadScope
{
public:
	CVtfLoadScope(void)
	{
		CVtfThreadState& state = t_VtfThreadState;

		if (state.m_Frames.size() == state.m_nDepth)
			state.m_Frames.emplace_back();

		++state.m_nDepth;
	}

	~CVtfLoadScope(void)
	{
		CVtfThreadState& state = t_VtfThreadState;
		VtfLoadFrame_t& frame = *state.CurrentFrame();

		if (frame.m_pDecoder)
		{
			VTFTexture_GetMethod<void*(*)(void*, unsigned int)>(frame.m_pDecoder, VTF_TEXTURE_SLOT_DESTRUCTOR)(frame.m_pDecoder, VTF_TEXTURE_DELETE_FLAG);
			frame.m_pDecoder = nullptr;
		}

		if (frame.m_nReadBufferSize >= VTF_READ_BUFFER_RETAIN_LIMIT)
			CVtfThreadState::FreeReadBuffer(frame);

		--state.m_nDepth;
	}

	CVtfLoadScope(const CVtfLoadScope&) = delete;
	CVtfLoadScope& operator=(const CVtfLoadScope&) = delete;
};

//-----------------------------------------------------------------------------
// Purpose: texture loads that use the VTF decoder
//-----------------------------------------------------------------------------
void CTexture::LoadTextureBits(void* const pHeaderBuffer)
{
	CVtfLoadScope scope;
	v_CTexture__LoadTextureBits(this, pHeaderBuffer);
}

void CTexture::LoadTextureHeader()
{
	CVtfLoadScope scope;
	v_CTexture__LoadTextureHeader(this);
}

//-----------------------------------------------------------------------------
// Purpose: returns the current load's decoder after resetting it
//-----------------------------------------------------------------------------
DECLARE_HOOK(GetThreadVTFTexture, "materialsystem_dx11.dll + 0xB24B0 : 48 89 5C 24 10 57 48 83 EC 20 8B 0D F4 E5 10 00 65 48 8B 04",
	[](auto& hook) -> void*
{
	VtfLoadFrame_t* const pFrame = t_VtfThreadState.CurrentFrame();

	// Both callers are hooked loads; keep the stock path for any other.
	if (!pFrame)
		return hook.Original();

	if (!pFrame->m_pDecoder)
		pFrame->m_pDecoder = CVTFTexture::Create();

	VTFTexture_GetMethod<void(*)(void*)>(pFrame->m_pDecoder, VTF_TEXTURE_SLOT_RESET)(pFrame->m_pDecoder);
	return pFrame->m_pDecoder;
});

//-----------------------------------------------------------------------------
// Purpose: attaches the current load's read buffer, grown to fit nRequested
// Output : size of the attached buffer, the most the read may write
//-----------------------------------------------------------------------------
DECLARE_HOOK(AllocVTFReadBuffer, "materialsystem_dx11.dll + 0xB2580 : 48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 48 89 4C 24 08",
	[](auto& hook, void* const pUnused, void* const hFile, const int64 nRequested, void* const pBuffer) -> int64
{
	VtfLoadFrame_t* const pFrame = t_VtfThreadState.CurrentFrame();

	// The only caller runs inside LoadTextureBits; keep the stock path for any other.
	if (!pFrame)
		return hook.Original(pUnused, hFile, nRequested, pBuffer);

	size_t nSize = VTF_READ_BUFFER_MIN_SIZE;
	if (nRequested > static_cast<int64>(nSize))
		nSize = static_cast<size_t>(nRequested);

	nSize = (nSize + VTF_READ_BUFFER_ALIGNMENT - 1) & ~(VTF_READ_BUFFER_ALIGNMENT - 1);

	if (nSize > pFrame->m_nReadBufferSize)
	{
		CVtfThreadState::FreeReadBuffer(*pFrame);

		pFrame->m_pReadBuffer = VirtualAlloc(nullptr, nSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
		if (!pFrame->m_pReadBuffer)
		{
			Error(eDLL_T::MS, SDK_FATAL_EXIT_CODE, "Failed to allocate a VTF read buffer of %zu bytes (error %lu)\n",
				nSize, GetLastError());
			return 0;
		}

		pFrame->m_nReadBufferSize = nSize;
	}

	CUtlBuffer::SetExternalBuffer(static_cast<CUtlBuffer*>(pBuffer), pFrame->m_pReadBuffer, static_cast<int64>(pFrame->m_nReadBufferSize), 0, 0);
	return static_cast<int64>(pFrame->m_nReadBufferSize);
});

ON_DLL_LOAD("materialsystem_dx11.dll", VVtfScratchBindings, [](CModule&)
{
	Module_CheckedRVA(g_MaterialSystemDll, 0x107A20, "40 53 48 83 EC 20 48 8D 05 2B 68 07 00 48 8B D9 48 89 01 33").GetPtr(v_CVTFTexture__CVTFTexture);
	LogFunAdr("CVTFTexture::CVTFTexture", v_CVTFTexture__CVTFTexture);
});

DECLARE_HOOK(VVtfScratch_CTexture__LoadTextureBits, "materialsystem_dx11.dll + 0xB73A0 : 40 53 56 41 54 48 81 EC 50 09 00 00 48 8B DA 4C 8B E1 33 F6", &v_CTexture__LoadTextureBits, &CTexture::LoadTextureBits);

DECLARE_HOOK(VVtfScratch_CTexture__LoadTextureHeader, "materialsystem_dx11.dll + 0xB4790 : 40 55 57 41 54 41 56 41 57 48 81 EC B0 01 00 00 48 8D 6C 24", &v_CTexture__LoadTextureHeader, &CTexture::LoadTextureHeader);

char CTexture::AllocateGfxAPITextures(CTexture* pTexture, int64 pDescriptorArray, int nImageFormat)
{
	const uint32 nCaller = static_cast<uint32>(Gfr_CallerRva(_ReturnAddress()));

	// The queue function can decline without touching the texture; its fields
	// are not read here. value4: high 32 caller RVA, low 32 UINT32_MAX while
	// pending, then the native result.
	GraphicsFlightRecorder_Record(GfrEventKind_t::TextureUploadQueued, 0, 0,
		reinterpret_cast<uintp>(pTexture), static_cast<uintp>(pDescriptorArray),
		static_cast<uint32>(nImageFormat), Gfr_Pack32(UINT32_MAX, nCaller));

	const char nResult = v_QueueTextureUpload(pTexture, pDescriptorArray, nImageFormat);

	GraphicsFlightRecorder_Record(GfrEventKind_t::TextureUploadQueued, 0, 0,
		reinterpret_cast<uintp>(pTexture), static_cast<uintp>(pDescriptorArray),
		static_cast<uint32>(nImageFormat), Gfr_Pack32(static_cast<unsigned char>(nResult), nCaller));

	return nResult;
}

int64 CTexture::AllocateGfxAPITextures_RT(int64 pDescriptorArray, int nFormat, int nDepth,
	int nCount, int nFlags)
{
	const GfrUploadContext_t context
	{
		reinterpret_cast<uintp>(this), static_cast<uintp>(pDescriptorArray),
		Gfr_Pack32(static_cast<uint32>(nFormat), static_cast<uint32>(nDepth)),
		Gfr_Pack32(static_cast<uint32>(nCount), static_cast<uint32>(nFlags)),
	};

	const GfrUploadContext_t* const pPrevious = s_pUploadContext;
	Gfr_RecordUploadBegin(context);
	s_pUploadContext = &context;

	int64 nResult;

	// Restores the nested correlation even if native code unwinds; nothing is
	// caught or suppressed.
	__try
	{
		nResult = v_ExecuteTextureUpload(this, pDescriptorArray, nFormat, nDepth, nCount, nFlags);
	}
	__finally
	{
		s_pUploadContext = pPrevious;
	}

	GraphicsFlightRecorder_Record(GfrEventKind_t::TextureUploadEnd, 0, 0,
		context.m_nTexture, context.m_nDescriptorArray, Gfr_CallerRva(_ReturnAddress()), static_cast<uint64>(nResult));

	return nResult;
}

// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(VGraphicsFlightRecorder_QueueTextureUpload, "materialsystem_dx11.dll + 0xB32A0 : 40 55 57 41 56 48 83 EC 20 80 3D ?? ?? ?? ?? 00 41 8B E8 4C 8B F2 48 8B F9", &v_QueueTextureUpload, &CTexture::AllocateGfxAPITextures, [] { return !IsDedicated(); });

// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
DECLARE_HOOK(VGraphicsFlightRecorder_ExecuteTextureUpload, "materialsystem_dx11.dll + 0xB3370 : 48 8B C4 48 89 50 10 53 56 41 56 41 57 48 81 EC 18 01 00 00", &v_ExecuteTextureUpload, &CTexture::AllocateGfxAPITextures_RT, [] { return !IsDedicated(); });
