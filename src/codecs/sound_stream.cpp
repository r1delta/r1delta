//=============================================================================//
//
// Purpose: Streams the PCM of the sounds whose metadata the SDK generated.
//
//=============================================================================//
#include "core/stdafx.h"
#include "filesystem/basefilesystem.h"
#include "engine/audio/sound_main_client.h"
#include "codecs/sound_cache.h"
#include "codecs/sound_source.h"
#include "codecs/sound_stream.h"
#include "codecs/sound_stream_gate.h"

// Read failures are reported up to this many times per session; the engine
// keeps requesting a failing stream.
constexpr int SOUND_STREAM_WARNING_BUDGET = 8;
static std::atomic<int> s_nWarningBudget{ SOUND_STREAM_WARNING_BUDGET };
static CSoundStreamGate s_StreamGate;
struct SoundStreamJob_t
{
	std::shared_ptr<const SoundCacheEntry_t> m_pEntry;
	FileAsyncRequest_t m_Request;
	CBaseFileSystem* m_pFileSystem;
};

//-----------------------------------------------------------------------------
// Purpose: decodes the request into its chunks the way the filesystem's
//          decoded read does (filesystem_stdio.dll+0x2D120): chunk i starts
//          at pData + i * nChunkBytes and holds up to nChunkBytes of
//          the frames that follow the previous chunk
//-----------------------------------------------------------------------------
static bool SoundStream_Decode(const SoundStreamJob_t& job, std::vector<FileAsyncChunk_t>& vecChunks, std::string& svError)
{
	const SoundCacheEntry_t& entry = *job.m_pEntry;
	const FileAsyncRequest_t& request = job.m_Request;
	const int64 nFrameBytes = static_cast<int64>(entry.m_Record.m_nChannels) * static_cast<int64>(sizeof(int16));

	if (request.nOffset < 0 || request.nBytes < 0 || request.nChunkBytes <= 0 || request.nChunkBytes % nFrameBytes)
	{
		svError = "the engine requested a range that is not whole frames";
		return false;
	}

	const int64 nChunks = (request.nBytes + request.nChunkBytes - 1) / request.nChunkBytes;
	vecChunks.resize(static_cast<size_t>(nChunks));

	CSoundSource source;
	uint64 nFrame = static_cast<uint64>(request.nOffset);
	bool bOk = true;

	for (int64 i = 0; i < nChunks; ++i)
	{
		FileAsyncChunk_t& chunk = vecChunks[static_cast<size_t>(i)];
		chunk.m_pData = static_cast<uint8*>(request.pData) + i * request.nChunkBytes;
		chunk.m_nFirstFrame = static_cast<int>(nFrame);

		const uint64 nLeft = nFrame < entry.m_nFrames ? entry.m_nFrames - nFrame : 0;
		const size_t nCount = static_cast<size_t>(Min<uint64>(nLeft, static_cast<uint64>(request.nChunkBytes / nFrameBytes)));

		if (bOk && nCount)
		{
			if (!source.IsOpen())
				bOk = source.Open(entry.m_svSource.c_str(), svError);

			if (bOk)
				bOk = source.ReadMixerFrames(nFrame, nCount, static_cast<int16*>(chunk.m_pData), svError);

			if (bOk)
			{
				chunk.m_nBytes = static_cast<int>(nCount * nFrameBytes);
				nFrame += nCount;
			}
		}

		chunk.m_nEndFrame = static_cast<int>(nFrame);
	}

	return bOk;
}

//-----------------------------------------------------------------------------
// Purpose: thread pool work item: decodes, then lets the filesystem complete
//          the read under its native callback lock with a copy of the request
//-----------------------------------------------------------------------------
static void CALLBACK SoundStream_Run(PTP_CALLBACK_INSTANCE /*pInstance*/, void* const pContext)
{
	// Declared before pJob so pJob (and its SoundCacheEntry_t reference) is
	// destroyed before EndJob() wakes a waiting Sound_Rebuild / S_Shutdown.
	CSoundStreamGate::CScopedJob jobGuard(s_StreamGate);
	const std::unique_ptr<SoundStreamJob_t> pJob(static_cast<SoundStreamJob_t*>(pContext));

	std::vector<FileAsyncChunk_t> vecChunks;
	std::string svError;
	const bool bOk = SoundStream_Decode(*pJob, vecChunks, svError);

	if (!bOk && s_nWarningBudget.fetch_sub(1, std::memory_order_relaxed) > 0)
	{
		Warning(eDLL_T::AUDIO, "R1Delta audio read '%s' at frame %lld: %s\n",
			pJob->m_pEntry->m_svSource.c_str(), pJob->m_Request.nOffset, svError.c_str());
	}

	FileAsyncChunkList_t chunks = { vecChunks.data(), vecChunks.data() + vecChunks.size(), vecChunks.data() + vecChunks.size() };
	pJob->m_pFileSystem->CompleteDecodedRead(pJob->m_Request, &chunks, bOk ? FSASYNC_OK : FSASYNC_ERR_READING);
}

bool SoundStream_IsPaused()
{
	return s_StreamGate.IsPaused();
}

SoundStream_ScopedPause::SoundStream_ScopedPause()
{
	s_StreamGate.BeginPauseAndDrain();
}

SoundStream_ScopedPause::~SoundStream_ScopedPause()
{
	s_StreamGate.EndPause();
}

//-----------------------------------------------------------------------------
// Purpose: supplies decoded PCM for the SDK's own sound-cache records.
//          S_Shutdown / Sound_Rebuild drain every accepted read through
//          s_StreamGate before freeing the engine's stream buffer.
//-----------------------------------------------------------------------------
bool SoundStream_Read(CBaseFileSystem* const pFileSystem, const FileAsyncRequest_t& request)
{
	std::shared_ptr<const SoundCacheEntry_t> pEntry = SoundCache_FindStreamEntry(request.pszFilename);
	if (!pEntry)
		return false;

	// Refuse to touch request.pData if the stream buffer is torn down or
	// currently being rebuilt. Complete synchronously with an error so the
	// engine marks the slot failed (state 3) and does not fall through to the
	// native Vorbis reader.
	if (!g_ppStreamBuffer || !*g_ppStreamBuffer || !s_StreamGate.TryBeginJob())
	{
		FileAsyncChunkList_t emptyChunks = { nullptr, nullptr, nullptr };
		pFileSystem->CompleteDecodedRead(request, &emptyChunks, FSASYNC_ERR_READING);
		return true;
	}

	CSoundStreamGate::CScopedJob jobGuard(s_StreamGate);
	SoundStreamJob_t* const pJob = new SoundStreamJob_t{ std::move(pEntry), request, pFileSystem };
	jobGuard.Release();

	// No pool thread: decode on the caller, which completes it too.
	if (!TrySubmitThreadpoolCallback(&SoundStream_Run, pJob, nullptr))
		SoundStream_Run(nullptr, pJob);

	return true;
}

