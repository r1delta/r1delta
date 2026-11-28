//=============================================================================//
//
// Purpose: Safe archive validation, ZIP/VPK extraction (with Zip-Slip, symlink,
//          reserved-name and zip-bomb defenses) and atomic installation into
//          '<MOD>/addons/'. Engine-free (unit-tested).
//
//=============================================================================//
#ifndef FASTDL_ARCHIVE_H
#define FASTDL_ARCHIVE_H

#include "tier0/platform.h"

#include "filesystem/fastdl_manifest.h"

#include <filesystem>
#include <string>
#include <string_view>

constexpr uint32 FASTDL_MAX_ARCHIVE_ENTRIES = 65536;
constexpr size_t FASTDL_MAX_ENTRY_PATH_LEN = 240;
constexpr size_t FASTDL_MAX_ENTRY_PATH_DEPTH = 32;

// Validates a relative archive entry path against Zip-Slip ('..'), absolute
// paths, drive letters, NTFS alternate data streams (':'), control characters,
// trailing dots/spaces, and Windows reserved device names.
bool FastDL_ValidateArchiveEntryPath(std::string_view svRawPath,
	std::string& svNormalizedOut, bool& bIsDirectoryOut, std::string& svError);

// Safely extracts a ZIP archive (methods 0=STORE, 8=DEFLATE, 93=ZSTD; supports
// ZIP32 & ZIP64) into 'destDir'. Refuses path traversal, symlinks, encrypted
// entries, CRC mismatches, and archives exceeding 'nMaxUncompressedBytes'.
// If all entries live under a single '<svStripTopDir>/' wrapper, strips it.
bool FastDL_ExtractZipSafe(const std::filesystem::path& zipPath,
	const std::filesystem::path& destDir, std::string_view svStripTopDir,
	uint64 nMaxUncompressedBytes, std::string& svError);

// Installs an already signature- and SHA-256-verified archive into 'addonsDir'
// via staging + atomic move, and writes its FastDL receipt.
bool FastDL_InstallVerifiedArchive(const std::filesystem::path& archivePath,
	const FastDlManifest_t& manifest, const std::filesystem::path& addonsDir,
	uint64 nMaxUncompressedBytes, std::string& svInstalledNameOut, std::string& svError);

#endif // FASTDL_ARCHIVE_H
