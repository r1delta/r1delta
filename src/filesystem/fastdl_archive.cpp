//=============================================================================//
//
// Purpose: Safe archive validation, ZIP/VPK extraction, and atomic addon
//          installation.
//
//=============================================================================//
#include "core/stdafx.h"
#include "filesystem/fastdl_archive.h"
#include "vpklib/packedstore.h"

#define STBI_NO_STDIO
#include "stb/stb_image.h"
#include "zstd/zstd.h"

#include <algorithm>
#include <fstream>
#include <limits>
#include <random>

static constexpr uint32 ZIP_SIG_LOCAL_HEADER = 0x04034B50u;
static constexpr uint32 ZIP_SIG_CENTRAL_DIR = 0x02014B50u;
static constexpr uint32 ZIP_SIG_EOCD = 0x06054B50u;
static constexpr uint32 ZIP_SIG_ZIP64_EOCD = 0x06064B50u;
static constexpr uint32 ZIP_SIG_ZIP64_LOCATOR = 0x07064B50u;

static constexpr uint16 ZIP_METHOD_STORE = 0;
static constexpr uint16 ZIP_METHOD_DEFLATE = 8;
static constexpr uint16 ZIP_METHOD_ZSTD = 93;
static constexpr uint16 ZIP_EXTRA_ZIP64 = 0x0001u;
static constexpr uint16 ZIP_FLAG_ENCRYPTED = 0x0001u;
static constexpr uint8 ZIP_MADE_BY_UNIX = 3;
static constexpr uint16 ZIP_UNIX_TYPE_MASK = 0xF000u;
static constexpr uint16 ZIP_UNIX_TYPE_REG = 0x8000u;
static constexpr uint16 ZIP_UNIX_TYPE_DIR = 0x4000u;
static constexpr uint16 ZIP_UNIX_TYPE_SYMLINK = 0xA000u;

static constexpr size_t ZIP_EOCD_MIN_SIZE = 22;
static constexpr size_t ZIP_EOCD_SEARCH_MAX = 65535 + ZIP_EOCD_MIN_SIZE;
static constexpr size_t ZIP_ZIP64_LOCATOR_SIZE = 20;
static constexpr size_t ZIP_ZIP64_EOCD_MIN_SIZE = 56;
static constexpr size_t ZIP_CENTRAL_HEADER_MIN_SIZE = 46;
static constexpr size_t ZIP_LOCAL_HEADER_MIN_SIZE = 30;
static constexpr uint64 FASTDL_MIN_VPK_BYTES = 12;

static uint16 ReadLE16(const uint8* const p)
{
	return static_cast<uint16>(p[0]) | (static_cast<uint16>(p[1]) << 8);
}

static uint32 ReadLE32(const uint8* const p)
{
	return static_cast<uint32>(p[0])
		| (static_cast<uint32>(p[1]) << 8)
		| (static_cast<uint32>(p[2]) << 16)
		| (static_cast<uint32>(p[3]) << 24);
}

static uint64 ReadLE64(const uint8* const p)
{
	return static_cast<uint64>(ReadLE32(p))
		| (static_cast<uint64>(ReadLE32(p + 4)) << 32);
}

static uint32 FastDL_Crc32(const uint8* const pData, const size_t nSize)
{
	static uint32 s_Table[256];
	static bool s_bInit = false;
	if (!s_bInit)
	{
		for (uint32 i = 0; i < 256; ++i)
		{
			uint32 c = i;
			for (int j = 0; j < 8; ++j)
				c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
			s_Table[i] = c;
		}
		s_bInit = true;
	}

	uint32 nCrc = 0xFFFFFFFFu;
	for (size_t i = 0; i < nSize; ++i)
		nCrc = s_Table[(nCrc ^ pData[i]) & 0xFFu] ^ (nCrc >> 8);
	return nCrc ^ 0xFFFFFFFFu;
}

static bool FastDL_IsReservedSegment(const std::string_view svSeg)
{
	// Windows reserves device names even when followed by an extension (e.g., "nul.txt").
	const size_t nDot = svSeg.find('.');
	const std::string_view svStem = nDot == std::string_view::npos ? svSeg : svSeg.substr(0, nDot);

	std::string svLower(svStem);
	for (char& c : svLower)
		c = static_cast<char>(tolower(static_cast<unsigned char>(c)));

	if (svLower == "con" || svLower == "prn" || svLower == "aux" || svLower == "nul")
		return true;

	if (svLower.size() == 4
		&& (svLower.compare(0, 3, "com") == 0 || svLower.compare(0, 3, "lpt") == 0)
		&& svLower[3] >= '1' && svLower[3] <= '9')
	{
		return true;
	}

	return false;
}

bool FastDL_ValidateArchiveEntryPath(const std::string_view svRawPath,
	std::string& svNormalizedOut, bool& bIsDirectoryOut, std::string& svError)
{
	svNormalizedOut.clear();
	bIsDirectoryOut = false;
	svError.clear();

	if (svRawPath.empty() || svRawPath.size() > FASTDL_MAX_ENTRY_PATH_LEN)
	{
		svError = "archive entry path is empty or exceeds length limit";
		return false;
	}

	for (const char c : svRawPath)
	{
		const unsigned char uc = static_cast<unsigned char>(c);
		if (uc < 0x20 || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
		{
			svError = "archive entry path contains forbidden character";
			return false;
		}
	}

	if (svRawPath.front() == '/' || svRawPath.front() == '\\')
	{
		svError = "archive entry path must not be absolute";
		return false;
	}

	std::string_view svTrimmed = svRawPath;
	if (svTrimmed.back() == '/' || svTrimmed.back() == '\\')
	{
		bIsDirectoryOut = true;
		while (!svTrimmed.empty() && (svTrimmed.back() == '/' || svTrimmed.back() == '\\'))
			svTrimmed.remove_suffix(1);
	}

	if (svTrimmed.empty())
	{
		svError = "archive entry path resolves to root";
		return false;
	}

	size_t nDepth = 0;
	size_t nPos = 0;
	while (nPos < svTrimmed.size())
	{
		size_t nSep = svTrimmed.find_first_of("/\\", nPos);
		if (nSep == std::string_view::npos)
			nSep = svTrimmed.size();

		const std::string_view svSeg = svTrimmed.substr(nPos, nSep - nPos);
		nPos = nSep + 1;

		if (svSeg.empty() || svSeg == "." || svSeg == "..")
		{
			svError = "archive entry path contains traversal or empty segment";
			return false;
		}

		if (svSeg.back() == '.' || svSeg.back() == ' ')
		{
			svError = "archive entry path segment ends with dot or space";
			return false;
		}

		if (FastDL_IsReservedSegment(svSeg))
		{
			svError = "archive entry path uses reserved Windows device name";
			return false;
		}

		if (++nDepth > FASTDL_MAX_ENTRY_PATH_DEPTH)
		{
			svError = "archive entry path exceeds maximum directory depth";
			return false;
		}

		if (!svNormalizedOut.empty())
			svNormalizedOut.push_back('/');
		svNormalizedOut.append(svSeg);
	}

	return !svNormalizedOut.empty();
}

struct ZipEntry_t
{
	std::string m_svPath;
	bool m_bIsDirectory = false;
	uint16 m_nMethod = 0;
	uint32 m_nCrc32 = 0;
	uint64 m_nCompressedSize = 0;
	uint64 m_nUncompressedSize = 0;
	uint64 m_nLocalHeaderOffset = 0;
};

static bool Zip_ReadAt(std::ifstream& file, const uint64 nOffset, void* const pDst, const size_t nBytes)
{
	file.clear();
	file.seekg(static_cast<std::streamoff>(nOffset), std::ios::beg);
	return static_cast<bool>(file.read(reinterpret_cast<char*>(pDst), static_cast<std::streamsize>(nBytes)));
}

static bool Zip_ParseCentralDirectory(std::ifstream& file, const uint64 nFileSize,
	std::vector<ZipEntry_t>& vecEntries, uint64& nTotalUncompressed,
	const uint64 nMaxUncompressedBytes, std::string& svError)
{
	if (nFileSize < ZIP_EOCD_MIN_SIZE)
	{
		svError = "archive is too small to be a valid ZIP";
		return false;
	}

	const size_t nTailLen = static_cast<size_t>((std::min<uint64>)(nFileSize, ZIP_EOCD_SEARCH_MAX));
	const uint64 nTailOffset = nFileSize - nTailLen;
	std::vector<uint8> vecTail(nTailLen);
	if (!Zip_ReadAt(file, nTailOffset, vecTail.data(), nTailLen))
	{
		svError = "failed to read ZIP end-of-central-directory";
		return false;
	}

	size_t nEocdPos = std::string::npos;
	for (size_t i = nTailLen - ZIP_EOCD_MIN_SIZE + 1; i-- > 0;)
	{
		if (ReadLE32(vecTail.data() + i) == ZIP_SIG_EOCD)
		{
			const uint16 nCommentLen = ReadLE16(vecTail.data() + i + 20);
			if (i + ZIP_EOCD_MIN_SIZE + nCommentLen == nTailLen)
			{
				nEocdPos = i;
				break;
			}
		}
	}

	if (nEocdPos == std::string::npos)
	{
		svError = "ZIP end-of-central-directory record not found";
		return false;
	}

	const uint8* const pEocd = vecTail.data() + nEocdPos;
	const uint16 nDisk = ReadLE16(pEocd + 4);
	const uint16 nCdDisk = ReadLE16(pEocd + 6);
	if (nDisk != 0 || nCdDisk != 0)
	{
		svError = "multi-disk ZIP archives are not supported";
		return false;
	}

	uint64 nEntryCount = ReadLE16(pEocd + 10);
	uint64 nCdSize = ReadLE32(pEocd + 12);
	uint64 nCdOffset = ReadLE32(pEocd + 16);

	// Check for ZIP64 End of Central Directory Locator right before EOCD.
	const uint64 nEocdAbsOffset = nTailOffset + nEocdPos;
	if (nEocdAbsOffset >= ZIP_ZIP64_LOCATOR_SIZE)
	{
		uint8 locBuf[ZIP_ZIP64_LOCATOR_SIZE];
		if (Zip_ReadAt(file, nEocdAbsOffset - ZIP_ZIP64_LOCATOR_SIZE, locBuf, sizeof(locBuf))
			&& ReadLE32(locBuf) == ZIP_SIG_ZIP64_LOCATOR)
		{
			const uint64 nZip64EocdOffset = ReadLE64(locBuf + 8);
			if (nZip64EocdOffset + ZIP_ZIP64_EOCD_MIN_SIZE <= nFileSize)
			{
				uint8 z64Buf[ZIP_ZIP64_EOCD_MIN_SIZE];
				if (!Zip_ReadAt(file, nZip64EocdOffset, z64Buf, sizeof(z64Buf))
					|| ReadLE32(z64Buf) != ZIP_SIG_ZIP64_EOCD)
				{
					svError = "invalid ZIP64 end-of-central-directory record";
					return false;
				}
				nEntryCount = ReadLE64(z64Buf + 32);
				nCdSize = ReadLE64(z64Buf + 40);
				nCdOffset = ReadLE64(z64Buf + 48);
			}
		}
	}

	if (nEntryCount == 0 || nEntryCount > FASTDL_MAX_ARCHIVE_ENTRIES)
	{
		svError = "ZIP archive entry count is zero or exceeds safety limit";
		return false;
	}

	if (nCdOffset > nFileSize || nCdSize > nFileSize - nCdOffset || nCdSize > 64u * 1024u * 1024u)
	{
		svError = "ZIP central directory bounds are invalid";
		return false;
	}

	std::vector<uint8> vecCd(static_cast<size_t>(nCdSize));
	if (!Zip_ReadAt(file, nCdOffset, vecCd.data(), vecCd.size()))
	{
		svError = "failed to read ZIP central directory";
		return false;
	}

	vecEntries.clear();
	vecEntries.reserve(static_cast<size_t>(nEntryCount));
	nTotalUncompressed = 0;

	size_t nCursor = 0;
	for (uint64 nIdx = 0; nIdx < nEntryCount; ++nIdx)
	{
		if (nCursor + ZIP_CENTRAL_HEADER_MIN_SIZE > vecCd.size())
		{
			svError = "truncated ZIP central directory entry";
			return false;
		}

		const uint8* const pHdr = vecCd.data() + nCursor;
		if (ReadLE32(pHdr) != ZIP_SIG_CENTRAL_DIR)
		{
			svError = "corrupt ZIP central directory signature";
			return false;
		}

		const uint16 nMadeBy = ReadLE16(pHdr + 4);
		const uint16 nFlags = ReadLE16(pHdr + 8);
		const uint16 nMethod = ReadLE16(pHdr + 10);
		const uint32 nCrc = ReadLE32(pHdr + 16);
		uint64 nCompSize = ReadLE32(pHdr + 20);
		uint64 nUncompSize = ReadLE32(pHdr + 24);
		const uint16 nNameLen = ReadLE16(pHdr + 28);
		const uint16 nExtraLen = ReadLE16(pHdr + 30);
		const uint16 nCommentLen = ReadLE16(pHdr + 32);
		const uint32 nExtAttr = ReadLE32(pHdr + 38);
		uint64 nLocalOff = ReadLE32(pHdr + 42);

		const size_t nRecordSize = ZIP_CENTRAL_HEADER_MIN_SIZE + nNameLen + nExtraLen + nCommentLen;
		if (nCursor + nRecordSize > vecCd.size())
		{
			svError = "truncated ZIP central directory variable fields";
			return false;
		}

		if (nFlags & ZIP_FLAG_ENCRYPTED)
		{
			svError = "encrypted ZIP entries are not allowed";
			return false;
		}

		// Refuse Unix symlinks and special device/FIFO files.
		if ((nMadeBy >> 8) == ZIP_MADE_BY_UNIX)
		{
			const uint16 nUnixType = static_cast<uint16>((nExtAttr >> 16) & ZIP_UNIX_TYPE_MASK);
			if (nUnixType == ZIP_UNIX_TYPE_SYMLINK
				|| (nUnixType != 0 && nUnixType != ZIP_UNIX_TYPE_REG && nUnixType != ZIP_UNIX_TYPE_DIR))
			{
				svError = "ZIP archive contains symlink or special file entry";
				return false;
			}
		}

		// Parse ZIP64 extra field if any 32-bit field is saturated.
		const uint8* const pExtra = pHdr + ZIP_CENTRAL_HEADER_MIN_SIZE + nNameLen;
		size_t nExtraPos = 0;
		while (nExtraPos + 4 <= nExtraLen)
		{
			const uint16 nTag = ReadLE16(pExtra + nExtraPos);
			const uint16 nSize = ReadLE16(pExtra + nExtraPos + 2);
			nExtraPos += 4;
			if (nExtraPos + nSize > nExtraLen)
				break;

			if (nTag == ZIP_EXTRA_ZIP64)
			{
				size_t nZ = 0;
				if (nUncompSize == 0xFFFFFFFFu && nZ + 8 <= nSize)
				{
					nUncompSize = ReadLE64(pExtra + nExtraPos + nZ);
					nZ += 8;
				}
				if (nCompSize == 0xFFFFFFFFu && nZ + 8 <= nSize)
				{
					nCompSize = ReadLE64(pExtra + nExtraPos + nZ);
					nZ += 8;
				}
				if (nLocalOff == 0xFFFFFFFFu && nZ + 8 <= nSize)
				{
					nLocalOff = ReadLE64(pExtra + nExtraPos + nZ);
					nZ += 8;
				}
			}
			nExtraPos += nSize;
		}

		const std::string_view svRawName(reinterpret_cast<const char*>(pHdr + ZIP_CENTRAL_HEADER_MIN_SIZE), nNameLen);
		ZipEntry_t entry;
		if (!FastDL_ValidateArchiveEntryPath(svRawName, entry.m_svPath, entry.m_bIsDirectory, svError))
			return false;

		if (nUncompSize > nMaxUncompressedBytes || nTotalUncompressed > nMaxUncompressedBytes - nUncompSize)
		{
			svError = "ZIP uncompressed size exceeds safety limit";
			return false;
		}

		nTotalUncompressed += nUncompSize;
		entry.m_nMethod = nMethod;
		entry.m_nCrc32 = nCrc;
		entry.m_nCompressedSize = nCompSize;
		entry.m_nUncompressedSize = nUncompSize;
		entry.m_nLocalHeaderOffset = nLocalOff;

		vecEntries.push_back(std::move(entry));
		nCursor += nRecordSize;
	}

	return true;
}

static bool FastDL_PathWithinRoot(const std::filesystem::path& rootNorm, const std::filesystem::path& candidate)
{
	const std::filesystem::path candNorm = candidate.lexically_normal();
	const std::filesystem::path rel = candNorm.lexically_relative(rootNorm);
	if (rel.empty() || rel.is_absolute())
		return false;

	const auto first = rel.begin();
	return first != rel.end() && *first != L"..";
}

bool FastDL_ExtractZipSafe(const std::filesystem::path& zipPath,
	const std::filesystem::path& destDir, const std::string_view svStripTopDir,
	const uint64 nMaxUncompressedBytes, std::string& svError)
{
	svError.clear();

	std::error_code ec;
	const uint64 nFileSize = std::filesystem::file_size(zipPath, ec);
	if (ec || nFileSize < ZIP_EOCD_MIN_SIZE)
	{
		svError = "ZIP archive cannot be opened or is too small";
		return false;
	}

	std::ifstream file(zipPath, std::ios::binary);
	if (!file)
	{
		svError = "failed to open ZIP archive";
		return false;
	}

	std::vector<ZipEntry_t> vecEntries;
	uint64 nTotalUncompressed = 0;
	if (!Zip_ParseCentralDirectory(file, nFileSize, vecEntries, nTotalUncompressed, nMaxUncompressedBytes, svError))
		return false;

	// If every entry is wrapped inside '<svStripTopDir>/', strip that single wrapper directory.
	bool bStripWrapper = false;
	if (!svStripTopDir.empty())
	{
		bStripWrapper = true;
		for (const ZipEntry_t& e : vecEntries)
		{
			const bool bExactDir = e.m_bIsDirectory && e.m_svPath.size() == svStripTopDir.size()
				&& _strnicmp(e.m_svPath.c_str(), svStripTopDir.data(), svStripTopDir.size()) == 0;
			const bool bUnderDir = e.m_svPath.size() > svStripTopDir.size()
				&& e.m_svPath[svStripTopDir.size()] == '/'
				&& _strnicmp(e.m_svPath.c_str(), svStripTopDir.data(), svStripTopDir.size()) == 0;

			if (!bExactDir && !bUnderDir)
			{
				bStripWrapper = false;
				break;
			}
		}
	}

	std::filesystem::create_directories(destDir, ec);
	if (ec)
	{
		svError = "failed to create extraction staging directory";
		return false;
	}

	const std::filesystem::path rootNorm = destDir.lexically_normal();

	for (const ZipEntry_t& entry : vecEntries)
	{
		std::string svRelPath = entry.m_svPath;
		if (bStripWrapper)
		{
			if (svRelPath.size() == svStripTopDir.size())
				continue; // The wrapper directory itself.
			svRelPath.erase(0, svStripTopDir.size() + 1);
		}

		if (svRelPath.empty())
			continue;

		const std::filesystem::path outPath = (rootNorm / std::filesystem::u8path(svRelPath)).lexically_normal();
		if (!FastDL_PathWithinRoot(rootNorm, outPath))
		{
			svError = "archive entry escapes extraction root";
			return false;
		}

		if (entry.m_bIsDirectory)
		{
			std::filesystem::create_directories(outPath, ec);
			if (ec)
			{
				svError = "failed to create directory during ZIP extraction";
				return false;
			}
			continue;
		}

		if (entry.m_nLocalHeaderOffset + ZIP_LOCAL_HEADER_MIN_SIZE > nFileSize)
		{
			svError = "ZIP local header offset out of bounds";
			return false;
		}

		uint8 localHdr[ZIP_LOCAL_HEADER_MIN_SIZE];
		if (!Zip_ReadAt(file, entry.m_nLocalHeaderOffset, localHdr, sizeof(localHdr))
			|| ReadLE32(localHdr) != ZIP_SIG_LOCAL_HEADER)
		{
			svError = "corrupt ZIP local file header";
			return false;
		}

		const uint16 nLocalNameLen = ReadLE16(localHdr + 26);
		const uint16 nLocalExtraLen = ReadLE16(localHdr + 28);
		const uint64 nDataOffset = entry.m_nLocalHeaderOffset + ZIP_LOCAL_HEADER_MIN_SIZE + nLocalNameLen + nLocalExtraLen;

		if (nDataOffset > nFileSize || entry.m_nCompressedSize > nFileSize - nDataOffset)
		{
			svError = "ZIP entry compressed payload out of bounds";
			return false;
		}

		if (entry.m_nUncompressedSize > static_cast<uint64>(INT_MAX)
			|| entry.m_nCompressedSize > static_cast<uint64>(INT_MAX))
		{
			svError = "single ZIP entry exceeds maximum supported in-memory file size (2 GiB)";
			return false;
		}

		std::vector<uint8> vecComp(static_cast<size_t>(entry.m_nCompressedSize));
		if (!vecComp.empty() && !Zip_ReadAt(file, nDataOffset, vecComp.data(), vecComp.size()))
		{
			svError = "failed to read ZIP entry data";
			return false;
		}

		std::vector<uint8> vecUncomp;
		if (entry.m_nMethod == ZIP_METHOD_STORE)
		{
			if (entry.m_nCompressedSize != entry.m_nUncompressedSize)
			{
				svError = "stored ZIP entry size mismatch";
				return false;
			}
			vecUncomp = std::move(vecComp);
		}
		else if (entry.m_nMethod == ZIP_METHOD_DEFLATE)
		{
			vecUncomp.resize(static_cast<size_t>(entry.m_nUncompressedSize));
			if (!vecUncomp.empty())
			{
				const int nDecoded = stbi_zlib_decode_noheader_buffer(
					reinterpret_cast<char*>(vecUncomp.data()), static_cast<int>(vecUncomp.size()),
					reinterpret_cast<const char*>(vecComp.data()), static_cast<int>(vecComp.size()));
				if (nDecoded < 0 || static_cast<uint64>(nDecoded) != entry.m_nUncompressedSize)
				{
					svError = "DEFLATE decompression failed for ZIP entry '" + svRelPath + "'";
					return false;
				}
			}
		}
		else if (entry.m_nMethod == ZIP_METHOD_ZSTD)
		{
			vecUncomp.resize(static_cast<size_t>(entry.m_nUncompressedSize));
			if (!vecUncomp.empty())
			{
				const size_t nDecoded = ZSTD_decompress(vecUncomp.data(), vecUncomp.size(),
					vecComp.data(), vecComp.size());
				if (ZSTD_isError(nDecoded) || nDecoded != vecUncomp.size())
				{
					svError = "ZSTD decompression failed for ZIP entry '" + svRelPath + "'";
					return false;
				}
			}
		}
		else
		{
			svError = "unsupported ZIP compression method " + std::to_string(entry.m_nMethod);
			return false;
		}

		if (FastDL_Crc32(vecUncomp.data(), vecUncomp.size()) != entry.m_nCrc32)
		{
			svError = "CRC-32 mismatch for ZIP entry '" + svRelPath + "'";
			return false;
		}

		std::filesystem::create_directories(outPath.parent_path(), ec);
		if (ec)
		{
			svError = "failed to create parent directory for '" + svRelPath + "'";
			return false;
		}

		std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
		if (!out)
		{
			svError = "failed to create extracted file '" + svRelPath + "'";
			return false;
		}

		if (!vecUncomp.empty())
		{
			out.write(reinterpret_cast<const char*>(vecUncomp.data()), static_cast<std::streamsize>(vecUncomp.size()));
			if (!out)
			{
				svError = "failed to write extracted file '" + svRelPath + "'";
				return false;
			}
		}
	}

	return true;
}

static std::string FastDL_RandomTag()
{
	std::random_device rd;
	const uint64 nVal = (static_cast<uint64>(rd()) << 32) ^ static_cast<uint64>(rd());
	char szBuf[24];
	snprintf(szBuf, sizeof(szBuf), "%016llx", static_cast<unsigned long long>(nVal));
	return szBuf;
}

bool FastDL_InstallVerifiedArchive(const std::filesystem::path& archivePath,
	const FastDlManifest_t& manifest, const std::filesystem::path& addonsDir,
	const uint64 nMaxUncompressedBytes, std::string& svInstalledNameOut, std::string& svError)
{
	svInstalledNameOut.clear();
	svError.clear();

	if (!FastDL_IsValidAddonId(manifest.m_svAddonId))
	{
		svError = "unsafe addon_id";
		return false;
	}

	std::error_code ec;
	std::filesystem::create_directories(addonsDir, ec);
	if (ec)
	{
		svError = "failed to create addons directory";
		return false;
	}

	const std::filesystem::path stagingBase = addonsDir / FASTDL_STATE_DIR_NAME / "staging";
	std::filesystem::create_directories(stagingBase, ec);
	if (ec)
	{
		svError = "failed to create FastDL staging directory";
		return false;
	}

	if (manifest.m_svFormat == "vpk")
	{
		const uint64 nSize = std::filesystem::file_size(archivePath, ec);
		if (ec || nSize < FASTDL_MIN_VPK_BYTES)
		{
			svError = "VPK archive is unreadable or too small";
			return false;
		}

		uint32 nMagic = 0;
		{
			std::ifstream in(archivePath, std::ios::binary);
			if (!in.read(reinterpret_cast<char*>(&nMagic), sizeof(nMagic)) || nMagic != VPK_HEADER_MARKER)
			{
				svError = "downloaded VPK archive does not have valid VPK header marker";
				return false;
			}
		}

		const std::string svVpkName = manifest.m_svAddonId + ".vpk";
		const std::filesystem::path targetPath = addonsDir / svVpkName;
		if (!MoveFileExW(archivePath.c_str(), targetPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		{
			svError = "failed to move verified VPK archive into addons directory";
			return false;
		}

		// Remove any opposite-format directory payload for the same addon ID.
		const std::filesystem::path staleDir = addonsDir / manifest.m_svAddonId;
		std::error_code removeEc;
		if (std::filesystem::is_directory(staleDir, removeEc))
		{
			std::filesystem::remove_all(staleDir, removeEc);
			if (removeEc)
			{
				svError = "failed to remove conflicting addon directory '" + manifest.m_svAddonId + "'";
				return false;
			}
		}

		svInstalledNameOut = svVpkName;
	}
	else if (manifest.m_svFormat == "zip")
	{
		const std::string svTag = FastDL_RandomTag();
		const std::filesystem::path stageDir = stagingBase / (manifest.m_svAddonId + "." + svTag + ".extract");
		const std::filesystem::path backupDir = stagingBase / (manifest.m_svAddonId + "." + svTag + ".backup");

		if (!FastDL_ExtractZipSafe(archivePath, stageDir, manifest.m_svAddonId, nMaxUncompressedBytes, svError))
		{
			std::filesystem::remove_all(stageDir, ec);
			return false;
		}

		if (!std::filesystem::is_regular_file(stageDir / "addoninfo.txt", ec))
		{
			std::filesystem::remove_all(stageDir, ec);
			svError = "extracted addon archive is missing addoninfo.txt at root";
			return false;
		}

		const std::filesystem::path targetDir = addonsDir / manifest.m_svAddonId;
		bool bMovedOld = false;

		if (std::filesystem::exists(targetDir, ec))
		{
			if (!MoveFileExW(targetDir.c_str(), backupDir.c_str(), MOVEFILE_WRITE_THROUGH))
			{
				std::filesystem::remove_all(stageDir, ec);
				svError = "failed to replace existing addon directory (files may be in use)";
				return false;
			}
			bMovedOld = true;
		}

		if (!MoveFileExW(stageDir.c_str(), targetDir.c_str(), MOVEFILE_WRITE_THROUGH))
		{
			if (bMovedOld)
				MoveFileExW(backupDir.c_str(), targetDir.c_str(), MOVEFILE_WRITE_THROUGH);
			std::filesystem::remove_all(stageDir, ec);
			svError = "failed to move staged addon into addons directory";
			return false;
		}

		if (bMovedOld)
			std::filesystem::remove_all(backupDir, ec);

		// Remove any opposite-format VPK payload so it does not shadow the
		// extracted directory addon.
		const std::filesystem::path staleVpk = addonsDir / (manifest.m_svAddonId + ".vpk");
		std::error_code removeEc;
		if (std::filesystem::exists(staleVpk, removeEc) && !std::filesystem::is_directory(staleVpk, removeEc))
		{
			std::filesystem::remove(staleVpk, removeEc);
			if (removeEc)
			{
				svError = "failed to remove conflicting VPK archive '" + manifest.m_svAddonId + ".vpk'";
				return false;
			}
		}

		svInstalledNameOut = manifest.m_svAddonId;
	}
	else
	{
		svError = "unsupported archive format '" + manifest.m_svFormat + "'";
		return false;
	}

	FastDlReceipt_t receipt;
	receipt.m_svAddonId = manifest.m_svAddonId;
	receipt.m_svVersion = manifest.m_svVersion;
	receipt.m_svFormat = manifest.m_svFormat;
	receipt.m_svSha256 = manifest.m_svSha256;
	receipt.m_svKeyId = manifest.m_svKeyId;
	receipt.m_svInstalledName = svInstalledNameOut;

	if (!FastDL_WriteReceipt(addonsDir, receipt, svError))
		return false;

	return true;
}
