//===========================================================================//
//
// Purpose: Pack file access, chunk decoding and the open-entry reader of a
//          packed store.
//
// A chunk is stored (compressed size equals uncompressed size), a ZSTD frame
// behind the 8-byte marker 'PAM__1DR' (R1Delta content), or an LZHAM stream
// with a 2^20 dictionary (stock Respawn archives and addon archives).
//
//===========================================================================//
#include "core/stdafx.h"
#include "vpklib/packedstore.h"
#include "vpklib/packedstore_prefetch.h"

#include "thirdparty/lzham/include/lzham.h"
#include "thirdparty/zstd/zstd.h"
#include <unordered_set>

// Largest request passed to one ReadFile call.
constexpr size_t VPK_MAX_PACK_READ = 1u << 30;

// A read of at least this many bytes from a stored chunk goes straight to the
// caller's buffer; smaller reads fill a read-ahead window first.
constexpr size_t VPK_DIRECT_READ_MIN = 64 * 1024;
constexpr size_t VPK_STORED_READAHEAD = 256 * 1024;

//-----------------------------------------------------------------------------
// Purpose: gets the open pack file of an entry, opening it on first use
// Output : handle, INVALID_HANDLE_VALUE when the pack file cannot be opened
//-----------------------------------------------------------------------------
void* CPackedStore::GetPackHandle(const VPKEntryBlock_t& entry) const
{
	const uint64 nKey = (static_cast<uint64>(entry.m_nArchiveIndex) << 16) | entry.m_nPackFileIndex;
	{
		std::shared_lock<std::shared_mutex> lock(m_PackHandlesMutex);
		const auto it = m_PackHandles.find(nKey);

		if (it != m_PackHandles.end())
			return it->second;
	}

	std::filesystem::path packFile;
	if (!GetPackFilePath(entry, packFile))
		return INVALID_HANDLE_VALUE;

	std::unique_lock<std::shared_mutex> lock(m_PackHandlesMutex);
	const auto it = m_PackHandles.find(nKey);

	if (it != m_PackHandles.end())
		return it->second;

	// Shared for delete so an updater can replace archives while they are open.
	const HANDLE hPack = CreateFileW(packFile.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
		nullptr, OPEN_EXISTING, FILE_FLAG_RANDOM_ACCESS, nullptr);

	if (hPack == INVALID_HANDLE_VALUE)
	{
		Warning(eDLL_T::FS, "VPK pack file '%s' cannot be opened: error code = %lu\n", packFile.string().c_str(), GetLastError());
		return INVALID_HANDLE_VALUE;
	}

	m_PackHandles.emplace(nKey, hPack);
	return hPack;
}

//-----------------------------------------------------------------------------
// Purpose: opens every pack file an indexed entry's chunks live in; a pack
//          that is listed but cannot be opened stops the game, so no reader
//          meets a missing archive halfway through startup
//-----------------------------------------------------------------------------
void CPackedStore::VerifyPackFiles() const
{
	std::unordered_set<uint64> setVerified;
	uint64 nLastKey = UINT64_MAX;

	for (const auto& [svPath, entry] : m_Entries)
	{
		// Entries without chunks live entirely in the directory file.
		if (entry.m_Chunks.empty())
			continue;

		const uint64 nKey = (static_cast<uint64>(entry.m_nArchiveIndex) << 16) | entry.m_nPackFileIndex;
		if (nKey == nLastKey || !setVerified.insert(nKey).second)
			continue;

		nLastKey = nKey;

		std::filesystem::path packFile;
		if (!GetPackFilePath(entry, packFile))
		{
			Error(eDLL_T::FS, SDK_FATAL_EXIT_CODE, "VPK archive '%s' lists entry '%s' in pack file %u, which cannot be located\n",
				VPK_PathToString(m_Archives[entry.m_nArchiveIndex].m_Path).c_str(), svPath.c_str(),
				static_cast<unsigned int>(entry.m_nPackFileIndex));
			return;
		}

		std::unique_lock<std::shared_mutex> lock(m_PackHandlesMutex);
		if (m_PackHandles.find(nKey) != m_PackHandles.end())
			continue;

		const HANDLE hPack = CreateFileW(packFile.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
			nullptr, OPEN_EXISTING, FILE_FLAG_RANDOM_ACCESS, nullptr);

		if (hPack == INVALID_HANDLE_VALUE)
		{
			const DWORD nError = GetLastError();
			Error(eDLL_T::FS, SDK_FATAL_EXIT_CODE, "VPK pack file '%s' is listed in '%s' but cannot be opened: error code = %lu\n",
				VPK_PathToString(packFile).c_str(), VPK_PathToString(m_Archives[entry.m_nArchiveIndex].m_Path).c_str(), nError);
			return;
		}

		m_PackHandles.emplace(nKey, hPack);
	}
}

//-----------------------------------------------------------------------------
// Purpose: reads raw bytes of an entry's pack file
//-----------------------------------------------------------------------------
bool CPackedStore::ReadPackBytes(const VPKEntryBlock_t& entry, uint64 nOffset, uint8* pOutput, size_t nSize) const
{
	const HANDLE hPack = static_cast<HANDLE>(GetPackHandle(entry));
	if (hPack == INVALID_HANDLE_VALUE)
		return false;

	while (nSize)
	{
		const DWORD nRequest = static_cast<DWORD>(Min(nSize, VPK_MAX_PACK_READ));

		OVERLAPPED position{};
		position.Offset = static_cast<DWORD>(nOffset);
		position.OffsetHigh = static_cast<DWORD>(nOffset >> 32);

		DWORD nRead = 0;
		if (!ReadFile(hPack, pOutput, nRequest, &nRead, &position) || nRead != nRequest)
			return false;

		nOffset += nRead;
		pOutput += nRead;
		nSize -= nRead;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: decodes one whole chunk, or takes a prefetch worker's result
//-----------------------------------------------------------------------------
bool CPackedStore::ReadChunk(const VPKEntryBlock_t& entry, const VPKChunkDescriptor_t& chunk,
	uint8* pOutput, vector<uint8>& vecScratch) const
{
	if (chunk.m_nCompressedSize != chunk.m_nUncompressedSize && VPKPrefetch_TakeChunk(this, entry, chunk, pOutput))
		return true;

	return DecodeChunk(entry, chunk, pOutput, vecScratch);
}

//-----------------------------------------------------------------------------
// Purpose: decodes one whole chunk
//-----------------------------------------------------------------------------
bool CPackedStore::DecodeChunk(const VPKEntryBlock_t& entry, const VPKChunkDescriptor_t& chunk,
	uint8* pOutput, vector<uint8>& vecScratch) const
{
	if (chunk.m_nCompressedSize > UINT32_MAX || chunk.m_nUncompressedSize > UINT32_MAX)
		return false;

	const size_t nCompressedSize = static_cast<size_t>(chunk.m_nCompressedSize);
	const size_t nUncompressedSize = static_cast<size_t>(chunk.m_nUncompressedSize);

	if (nCompressedSize == nUncompressedSize)
		return ReadPackBytes(entry, chunk.m_nPackFileOffset, pOutput, nUncompressedSize);

	vecScratch.resize(nCompressedSize);
	if (!ReadPackBytes(entry, chunk.m_nPackFileOffset, vecScratch.data(), nCompressedSize))
		return false;

	uint64 nMarker = 0;
	if (nCompressedSize >= sizeof(nMarker))
		memcpy(&nMarker, vecScratch.data(), sizeof(nMarker));

	if (nMarker == VPK_ZSTD_CHUNK_MARKER)
	{
		// One decoder context per thread: ZSTD_decompress would create and
		// free one (and its window buffer) for every chunk.
		static thread_local std::unique_ptr<ZSTD_DCtx, size_t(*)(ZSTD_DCtx*)> t_pDecoder(ZSTD_createDCtx(), ZSTD_freeDCtx);
		if (!t_pDecoder)
			return false;

		const size_t nResult = ZSTD_decompressDCtx(t_pDecoder.get(), pOutput, nUncompressedSize,
			vecScratch.data() + sizeof(nMarker), nCompressedSize - sizeof(nMarker));

		if (ZSTD_isError(nResult))
		{
			Warning(eDLL_T::FS, "VPK ZSTD chunk failed to decode (pack=%u offset=%llu): %s\n",
				static_cast<unsigned int>(entry.m_nPackFileIndex),
				static_cast<unsigned long long>(chunk.m_nPackFileOffset), ZSTD_getErrorName(nResult));
			return false;
		}

		return nResult == nUncompressedSize;
	}

	lzham_decompress_params params{};
	params.m_struct_size = sizeof(params);
	params.m_dict_size_log2 = VPK_DICT_SIZE;
	params.m_decompress_flags = LZHAM_DECOMP_FLAG_OUTPUT_UNBUFFERED;

	size_t nDecodedSize = nUncompressedSize;
	const lzham_decompress_status_t nStatus = lzham_decompress_memory(&params, pOutput, &nDecodedSize,
		vecScratch.data(), nCompressedSize, nullptr);

	if (nStatus != LZHAM_DECOMP_STATUS_SUCCESS)
	{
		Warning(eDLL_T::FS, "VPK LZHAM chunk failed to decode (pack=%u offset=%llu): status = %d\n",
			static_cast<unsigned int>(entry.m_nPackFileIndex),
			static_cast<unsigned long long>(chunk.m_nPackFileOffset), static_cast<int>(nStatus));
		return false;
	}

	return nDecodedSize == nUncompressedSize;
}

//-----------------------------------------------------------------------------
// Purpose: opens an entry of a store
//-----------------------------------------------------------------------------
std::unique_ptr<CPackedStoreFile> CPackedStoreFile::Open(const std::shared_ptr<const CPackedStore>& pStore, const char* pszPath)
{
	if (!pStore)
		return nullptr;

	const VPKEntryBlock_t* const pEntry = pStore->FindEntry(pszPath);
	uint64 nSize = 0;

	if (!pEntry || !CPackedStore::GetEntrySize(*pEntry, nSize))
		return nullptr;

	std::unique_ptr<CPackedStoreFile> pFile(new CPackedStoreFile());
	pFile->m_pStore = pStore;
	pFile->m_pEntry = pEntry;
	pFile->m_nSize = nSize;
	pFile->m_nLastChunkStart = pEntry->m_Preload.size();

	return pFile;
}

FileBytes_t CPackedStoreFile::ReadAll(const std::shared_ptr<const CPackedStore>& pStore, const std::string_view svPath)
{
	if (!pStore)
		return nullptr;

	const std::string svName(svPath);
	std::unique_ptr<CPackedStoreFile> pFile = Open(pStore, svName.c_str());
	if (!pFile)
		return nullptr;

	auto pBytes = std::make_shared<std::vector<uint8>>(static_cast<size_t>(pFile->Size()));
	if (!pBytes->empty() && pFile->Read(pBytes->data(), static_cast<int64>(pBytes->size())) != static_cast<int64>(pBytes->size()))
	{
		Warning(eDLL_T::FS, "R2 provider: reading '%s' from its VPK failed\n", svName.c_str());
		return nullptr;
	}
	return pBytes;
}

//-----------------------------------------------------------------------------
// Purpose: finds the chunk that holds a file position past the preload bytes
//-----------------------------------------------------------------------------
bool CPackedStoreFile::FindChunk(const uint64 nPosition, size_t& nChunk, uint64& nChunkStart) const
{
	const vector<VPKChunkDescriptor_t>& vecChunks = m_pEntry->m_Chunks;

	// Reads mostly move forward, so the search resumes at the last chunk.
	if (nPosition < m_nLastChunkStart)
	{
		m_nLastChunk = 0;
		m_nLastChunkStart = m_pEntry->m_Preload.size();
	}

	for (; m_nLastChunk < vecChunks.size(); ++m_nLastChunk)
	{
		const uint64 nChunkSize = vecChunks[m_nLastChunk].m_nUncompressedSize;

		if (nPosition - m_nLastChunkStart < nChunkSize)
		{
			nChunk = m_nLastChunk;
			nChunkStart = m_nLastChunkStart;
			return true;
		}

		m_nLastChunkStart += nChunkSize;
	}

	m_nLastChunk = 0;
	m_nLastChunkStart = m_pEntry->m_Preload.size();
	return false;
}

//-----------------------------------------------------------------------------
// Purpose: copies bytes from the file position; the caller keeps the range
//          inside the file
//-----------------------------------------------------------------------------
bool CPackedStoreFile::CopyBytes(uint8* pOutput, size_t nCount)
{
	const vector<uint8>& vecPreload = m_pEntry->m_Preload;

	while (nCount)
	{
		const uint8* pSource = nullptr;
		size_t nAvailable = 0;

		if (m_nPosition < vecPreload.size())
		{
			pSource = vecPreload.data() + m_nPosition;
			nAvailable = vecPreload.size() - static_cast<size_t>(m_nPosition);
		}
		else if (m_nPosition >= m_nWindowStart && m_nPosition - m_nWindowStart < m_Window.size())
		{
			const size_t nWindowOffset = static_cast<size_t>(m_nPosition - m_nWindowStart);
			pSource = m_Window.data() + nWindowOffset;
			nAvailable = m_Window.size() - nWindowOffset;
		}
		else
		{
			size_t nChunk;
			uint64 nChunkStart;

			if (!FindChunk(m_nPosition, nChunk, nChunkStart))
				return false;

			const VPKChunkDescriptor_t& chunk = m_pEntry->m_Chunks[nChunk];
			const uint64 nChunkOffset = m_nPosition - nChunkStart;
			const uint64 nChunkRemaining = chunk.m_nUncompressedSize - nChunkOffset;

			if (chunk.m_nCompressedSize == chunk.m_nUncompressedSize)
			{
				if (nCount >= VPK_DIRECT_READ_MIN)
				{
					const size_t nDirect = static_cast<size_t>(Min<uint64>(nCount, nChunkRemaining));

					if (!m_pStore->ReadPackBytes(*m_pEntry, chunk.m_nPackFileOffset + nChunkOffset, pOutput, nDirect))
						return false;

					pOutput += nDirect;
					nCount -= nDirect;
					m_nPosition += nDirect;
					continue;
				}

				m_Window.resize(static_cast<size_t>(Min<uint64>(nChunkRemaining, VPK_STORED_READAHEAD)));
				m_nWindowStart = m_nPosition;

				if (!m_pStore->ReadPackBytes(*m_pEntry, chunk.m_nPackFileOffset + nChunkOffset, m_Window.data(), m_Window.size()))
				{
					m_Window.clear();
					return false;
				}

				continue;
			}

			if (chunk.m_nUncompressedSize > UINT32_MAX)
				return false;

			if (nChunkOffset == 0 && nCount >= chunk.m_nUncompressedSize)
			{
				// The request covers the whole chunk: decode in place.
				if (!m_pStore->ReadChunk(*m_pEntry, chunk, pOutput, m_Scratch))
					return false;

				const size_t nDecoded = static_cast<size_t>(chunk.m_nUncompressedSize);
				pOutput += nDecoded;
				nCount -= nDecoded;
				m_nPosition += nDecoded;
				continue;
			}

			m_Window.resize(static_cast<size_t>(chunk.m_nUncompressedSize));
			m_nWindowStart = nChunkStart;

			if (!m_pStore->ReadChunk(*m_pEntry, chunk, m_Window.data(), m_Scratch))
			{
				m_Window.clear();
				return false;
			}

			continue;
		}

		const size_t nCopied = Min(nAvailable, nCount);
		memcpy(pOutput, pSource, nCopied);

		pOutput += nCopied;
		nCount -= nCopied;
		m_nPosition += nCopied;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: reads from the file position
//-----------------------------------------------------------------------------
int64 CPackedStoreFile::Read(void* pOutput, int64 nBytes)
{
	if (!pOutput || nBytes <= 0 || m_nPosition >= m_nSize)
		return 0;

	const uint64 nStart = m_nPosition;
	const size_t nCount = static_cast<size_t>(Min<uint64>(m_nSize - nStart, static_cast<uint64>(nBytes)));

	if (!CopyBytes(static_cast<uint8*>(pOutput), nCount))
	{
		if (!m_bFailed)
		{
			Warning(eDLL_T::FS, "VPK read failed (pack=%u position=%llu)\n",
				static_cast<unsigned int>(m_pEntry->m_nPackFileIndex), static_cast<unsigned long long>(m_nPosition));
		}

		m_bFailed = true;
	}

	return static_cast<int64>(m_nPosition - nStart);
}

//-----------------------------------------------------------------------------
// Purpose: moves the file position
//-----------------------------------------------------------------------------
void CPackedStoreFile::Seek(int64 nOffset, int nOrigin)
{
	int64 nBase;

	switch (nOrigin)
	{
	case SEEK_SET:
		nBase = 0;
		break;
	case SEEK_CUR:
		nBase = static_cast<int64>(m_nPosition);
		break;
	case SEEK_END:
		nBase = static_cast<int64>(m_nSize);
		break;
	default:
		return;
	}

	const int64 nPosition = nBase + nOffset;
	m_nPosition = nPosition > 0 ? static_cast<uint64>(nPosition) : 0;
}

//-----------------------------------------------------------------------------
// Purpose: reads one line, including its newline
//-----------------------------------------------------------------------------
char* CPackedStoreFile::ReadLine(char* pszOutput, int nMaxChars)
{
	if (!pszOutput || nMaxChars <= 0)
		return nullptr;

	pszOutput[0] = '\0';

	if (m_nPosition >= m_nSize)
		return nullptr;

	int nCount = 0;

	while (nCount + 1 < nMaxChars && m_nPosition < m_nSize)
	{
		char c;
		if (Read(&c, 1) != 1)
			break;

		pszOutput[nCount++] = c;

		if (c == '\n')
			break;
	}

	pszOutput[nCount] = '\0';
	return pszOutput;
}
