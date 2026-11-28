//=============================================================================//
//
// Purpose: Rules that tell whether a game, or the script file behind a call
//          stack frame, is modded. No engine, filesystem or Windows
//          dependency: the facts they judge (addon directories, file
//          hashes, loaded modules) are passed in, so the rules are covered
//          by tests/scripterror.
//
// Mods reach the scripts three ways and each has its own reason:
//   addons  an enabled addon (the supported route)
//   core    a file of the game's own 'r1delta' tree that differs from, or is
//           absent from, the content manifest written at release time (a
//           hand-installed mod replaces stock files in place)
//   native  a DLL inside the game tree that no release ships, or a shipped
//           DLL whose bytes differ from the release
//
//=============================================================================//
#ifndef SCRIPTERROR_MODDING_H
#define SCRIPTERROR_MODDING_H

#include "tier0/platform.h"
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ScriptModding
{
using ReasonMask_t = uint8;

constexpr ReasonMask_t REASON_ADDONS = 1;
constexpr ReasonMask_t REASON_CORE = 2;
constexpr ReasonMask_t REASON_NATIVE = 4;

// The names a payload lists, in this order.
std::vector<std::string_view> ReasonNames(const ReasonMask_t nReasons);

// "addons,core", or "none".
std::string ReasonText(const ReasonMask_t nReasons);

//-----------------------------------------------------------------------------
// Content manifest: '<mod dir>\content_manifest.txt', written by
// ci\new_content_manifest.ps1:
//   r1delta-content-manifest 1
//   S <sha256> <path>   scripts\vscripts\** and resource\**\*.res|*.menu
//   N <sha256> <path>   *.dll under bin_delta and bin_tfo
// Paths are relative to the mod directory, lower case, '/' separated; hashes
// are lower case hex.
//-----------------------------------------------------------------------------
constexpr std::string_view MANIFEST_FILE_NAME = "content_manifest.txt";
constexpr std::string_view MANIFEST_HEADER = "r1delta-content-manifest 1";
constexpr size_t SHA256_HEX_LENGTH = 64;

struct Manifest_t
{
	std::unordered_map<std::string, std::string> m_Content; // path -> sha256
	std::unordered_map<std::string, std::string> m_Modules; // path -> sha256
};

// Replaces 'manifest' on success. On failure 'manifest' is untouched and
// 'pszError' (when given) names the first bad line.
bool ParseManifest(std::string_view svText, Manifest_t& manifest, std::string* pszError = nullptr);

// Lower case, '\\' -> '/', leading "./" and "/" removed.
std::string NormalizePath(std::string_view svPath);

// The files the manifest tracks as content: scripts/vscripts/** and
// resource/**/*.res|*.menu.
bool IsTrackedContentPath(std::string_view svNormalizedPath);

// The modules the manifest tracks: *.dll under bin_delta/ and bin_tfo/.
bool IsTrackedModulePath(std::string_view svNormalizedPath);

// The mod-directory-relative path of the file behind a call stack frame
// ("client/cl_player.nut" -> "scripts/vscripts/client/cl_player.nut"). Empty
// for sources that are not files ("console", "mcp").
std::string FrameContentPath(std::string_view svFrameSource);

enum class FileState_t
{
	STOCK,    // Present, hash matches the manifest.
	MODIFIED, // Present, hash differs.
	ADDED,    // Present, not in the manifest.
	MISSING,  // In the manifest, not present (or no hash given).
};

FileState_t CompareContentFile(const Manifest_t& manifest, std::string_view svNormalizedPath, std::string_view svSha256);

//-----------------------------------------------------------------------------
// Call stack frames
//-----------------------------------------------------------------------------
struct FrameFacts_t
{
	// The relative path is a file of an enabled addon.
	std::function<bool(const std::string& svRelativePath)> m_pfnAddonProvides;

	// SHA-256 (lower case hex) of the file under the mod directory; false when
	// it does not exist.
	std::function<bool(const std::string& svRelativePath, std::string& svSha256)> m_pfnHashCoreFile;
};

struct FrameVerdict_t
{
	bool m_bModded = false;
	ReasonMask_t m_nReasons = 0;
};

// A frame is modded when an enabled addon provides its file, or its copy in
// the mod directory differs from the manifest or is not in it.
FrameVerdict_t ClassifyFrame(const Manifest_t& manifest, std::string_view svFrameSource, const FrameFacts_t& facts);

//-----------------------------------------------------------------------------
// Native modules
//-----------------------------------------------------------------------------
struct ModuleInfo_t
{
	std::string m_svName; // File name.
	std::string m_svPath; // Full path as loaded.
};

struct ModuleContext_t
{
	std::string m_svSystemRoot; // %SystemRoot%, normalized.
	std::string m_svGameRoot;   // Directory of the running exe, normalized.
	std::string m_svModRoot;    // The mod directory ('<root>\r1delta'), normalized.
	const Manifest_t* m_pManifest = nullptr;

	// SHA-256 of a file on disk; false when unreadable. Empty skips the byte
	// comparison of shipped modules (the crash report path, which must not
	// hash 60 MB of DLLs).
	std::function<bool(const std::string& svPath, std::string& svSha256)> m_pfnHashFile;
};

enum class ModuleKind_t
{
	SYSTEM,        // Under the Windows directory.
	SHIPPED,       // R1Delta release module, bytes match the release.
	RETAIL,        // The game's own module, by name, outside the mod directory.
	MODIFIED,      // R1Delta release module whose bytes differ from the release.
	FOREIGN_GAME,  // Inside the game tree, shipped by neither R1Delta nor the game.
	FOREIGN_OTHER, // Outside the game tree: overlays, hooks, injected software.
	UNVERIFIABLE,  // No manifest to judge against, or a shipped module that could not be read.
};

ModuleKind_t ClassifyModule(const ModuleInfo_t& module, const ModuleContext_t& context);

// The kinds that make the game's native code modded: foreign inside the game
// tree, or shipped modules that were changed.
bool IsNativeModdingKind(const ModuleKind_t kind);

// The game's own module names (lower case): the Titanfall Online binaries
// and the libraries they load.
bool IsRetailModuleName(std::string_view svLowerName);
}

#endif // SCRIPTERROR_MODDING_H
