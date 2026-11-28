//=============================================================================//
//
// Purpose: Rules that tell whether a game, or the script file behind a call
//          stack frame, is modded. See scripterror_modding.h.
//
//=============================================================================//
#include "networksystem/scripterror_modding.h"

#include <algorithm>
#include <array>
#include <cctype>

namespace ScriptModding
{
namespace
{
constexpr std::string_view SCRIPTS_PREFIX = "scripts/vscripts/";
constexpr std::string_view RESOURCE_PREFIX = "resource/";
constexpr std::string_view MODULE_PREFIXES[] = { "bin_delta/", "bin_tfo/" };

// File names of the Titanfall Online April 2017 build and of the libraries
// its modules load (the contents of the game's bin directory).
constexpr std::string_view RETAIL_MODULES[] = {
	"adminserver.dll", "bink2w64.dll", "bugtrap-x64.dll", "client.dll", "coherentgtcore.dll",
	"coherentgtjs.dll", "coherentuigt.dll", "coherenticuin.dll", "coherenticuuc.dll", "datacache.dll",
	"d3dcompiler_47.dll", "engine.dll", "filesystem_stdio.dll", "gbclient.dll", "gfsdk_ssao.win64.dll",
	"gfsdk_txaa.win64.dll", "icudtcoherent53.dll", "inputsystem.dll", "launcher.dll", "localize.dll",
	"materialsystem_dx11.dll", "msvcp100.dll", "msvcr100.dll", "nmcogame64.dll",
	"renoircore.windowsdesktop.dll", "server_local.dll", "studiorender.dll", "tier0.dll",
	"valve_avi.dll", "vaudio_speex.dll", "vgui2.dll", "vguimatsurface.dll", "vphysics.dll",
	"vstdlib.dll", "wtf.dll",
};

// The game ships the Universal CRT forwarders next to its modules.
constexpr std::string_view RETAIL_MODULE_PREFIX = "api-ms-win-";

constexpr std::string_view EXTENSION_RES = ".res";
constexpr std::string_view EXTENSION_MENU = ".menu";
constexpr std::string_view EXTENSION_DLL = ".dll";

static char ToLower(const char ch)
{
	return static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
}

static bool StartsWith(const std::string_view svText, const std::string_view svPrefix)
{
	return svText.size() >= svPrefix.size() && svText.substr(0, svPrefix.size()) == svPrefix;
}

static bool EndsWith(const std::string_view svText, const std::string_view svSuffix)
{
	return svText.size() >= svSuffix.size() && svText.substr(svText.size() - svSuffix.size()) == svSuffix;
}

static bool IsLowerHexDigest(const std::string_view svText)
{
	return svText.size() == SHA256_HEX_LENGTH
		&& std::all_of(svText.begin(), svText.end(), [](const char ch) {
			return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
		});
}

static bool IsCleanRelativePath(const std::string_view svPath)
{
	if (svPath.empty() || svPath.front() == '/' || svPath.find('\\') != std::string_view::npos
		|| svPath.find(':') != std::string_view::npos)
	{
		return false;
	}

	size_t nStart = 0;

	while (nStart <= svPath.size())
	{
		size_t nEnd = svPath.find('/', nStart);

		if (nEnd == std::string_view::npos)
			nEnd = svPath.size();

		const std::string_view svPart = svPath.substr(nStart, nEnd - nStart);

		if (svPart.empty() || svPart == "." || svPart == "..")
			return false;

		nStart = nEnd + 1;
	}

	return std::none_of(svPath.begin(), svPath.end(), [](const char ch) { return ch >= 'A' && ch <= 'Z'; });
}

static std::string_view StripCarriageReturn(std::string_view svLine)
{
	if (!svLine.empty() && svLine.back() == '\r')
		svLine.remove_suffix(1);

	return svLine;
}
}

//-----------------------------------------------------------------------------
std::vector<std::string_view> ReasonNames(const ReasonMask_t nReasons)
{
	std::vector<std::string_view> vecNames;

	if (nReasons & REASON_ADDONS)
		vecNames.push_back("addons");
	if (nReasons & REASON_CORE)
		vecNames.push_back("core");
	if (nReasons & REASON_NATIVE)
		vecNames.push_back("native");

	return vecNames;
}

std::string ReasonText(const ReasonMask_t nReasons)
{
	std::string svText;

	for (const std::string_view svName : ReasonNames(nReasons))
	{
		if (!svText.empty())
			svText += ',';

		svText += svName;
	}

	return svText.empty() ? std::string("none") : svText;
}

//-----------------------------------------------------------------------------
std::string NormalizePath(const std::string_view svPath)
{
	std::string svNormalized;
	svNormalized.reserve(svPath.size());

	for (const char ch : svPath)
		svNormalized.push_back(ch == '\\' ? '/' : ToLower(ch));

	while (StartsWith(svNormalized, "./"))
		svNormalized.erase(0, 2);

	while (!svNormalized.empty() && svNormalized.front() == '/')
		svNormalized.erase(0, 1);

	return svNormalized;
}

bool IsTrackedContentPath(const std::string_view svNormalizedPath)
{
	if (StartsWith(svNormalizedPath, SCRIPTS_PREFIX))
		return svNormalizedPath.size() > SCRIPTS_PREFIX.size();

	return StartsWith(svNormalizedPath, RESOURCE_PREFIX)
		&& (EndsWith(svNormalizedPath, EXTENSION_RES) || EndsWith(svNormalizedPath, EXTENSION_MENU));
}

bool IsTrackedModulePath(const std::string_view svNormalizedPath)
{
	if (!EndsWith(svNormalizedPath, EXTENSION_DLL))
		return false;

	return std::any_of(std::begin(MODULE_PREFIXES), std::end(MODULE_PREFIXES),
		[&](const std::string_view svPrefix) { return StartsWith(svNormalizedPath, svPrefix); });
}

//-----------------------------------------------------------------------------
bool ParseManifest(std::string_view svText, Manifest_t& manifest, std::string* const pszError)
{
	const auto fail = [&](const size_t nLineNumber, const char* const pszReason) {
		if (pszError)
			*pszError = "line " + std::to_string(nLineNumber) + ": " + pszReason;

		return false;
	};

	Manifest_t parsed;
	bool bSawHeader = false;
	size_t nLineNumber = 0;

	while (!svText.empty())
	{
		++nLineNumber;

		const size_t nNewline = svText.find('\n');
		const std::string_view svLine = StripCarriageReturn(svText.substr(0, nNewline));
		svText = nNewline == std::string_view::npos ? std::string_view() : svText.substr(nNewline + 1);

		if (svLine.empty())
			continue;

		if (!bSawHeader)
		{
			if (svLine != MANIFEST_HEADER)
				return fail(nLineNumber, "missing or unsupported header");

			bSawHeader = true;
			continue;
		}

		// "<S|N> <64 hex> <path>"
		constexpr size_t KIND_LEN = 1;
		constexpr size_t HASH_AT = KIND_LEN + 1;
		constexpr size_t PATH_AT = HASH_AT + SHA256_HEX_LENGTH + 1;

		if (svLine.size() < PATH_AT + 1 || svLine[KIND_LEN] != ' ' || svLine[HASH_AT + SHA256_HEX_LENGTH] != ' ')
			return fail(nLineNumber, "malformed entry");

		const char nKind = svLine[0];
		const std::string_view svHash = svLine.substr(HASH_AT, SHA256_HEX_LENGTH);
		const std::string_view svPath = svLine.substr(PATH_AT);

		if (!IsLowerHexDigest(svHash))
			return fail(nLineNumber, "hash is not 64 lowercase hex digits");
		if (!IsCleanRelativePath(svPath))
			return fail(nLineNumber, "path is not a clean lowercase relative path");

		if (nKind == 'S')
		{
			if (!IsTrackedContentPath(svPath))
				return fail(nLineNumber, "content path outside scripts/vscripts and resource");
			if (!parsed.m_Content.emplace(std::string(svPath), std::string(svHash)).second)
				return fail(nLineNumber, "duplicate content path");
		}
		else if (nKind == 'N')
		{
			if (!IsTrackedModulePath(svPath))
				return fail(nLineNumber, "module path outside bin_delta and bin_tfo");
			if (!parsed.m_Modules.emplace(std::string(svPath), std::string(svHash)).second)
				return fail(nLineNumber, "duplicate module path");
		}
		else
		{
			return fail(nLineNumber, "unknown entry kind");
		}
	}

	if (!bSawHeader)
	{
		if (pszError)
			*pszError = "empty manifest";

		return false;
	}

	if (parsed.m_Content.empty())
	{
		if (pszError)
			*pszError = "manifest has no content entries";

		return false;
	}

	manifest = std::move(parsed);
	return true;
}

//-----------------------------------------------------------------------------
std::string FrameContentPath(const std::string_view svFrameSource)
{
	const std::string svNormalized = NormalizePath(svFrameSource);

	if (svNormalized.empty() || svNormalized.find("..") != std::string::npos
		|| svNormalized.find(':') != std::string::npos || svNormalized.find('.') == std::string::npos)
	{
		return {};
	}

	return std::string(SCRIPTS_PREFIX) + svNormalized;
}

FileState_t CompareContentFile(const Manifest_t& manifest, const std::string_view svNormalizedPath, const std::string_view svSha256)
{
	if (svSha256.empty())
		return FileState_t::MISSING;

	const auto entry = manifest.m_Content.find(std::string(svNormalizedPath));

	if (entry == manifest.m_Content.end())
		return FileState_t::ADDED;

	return entry->second == svSha256 ? FileState_t::STOCK : FileState_t::MODIFIED;
}

FrameVerdict_t ClassifyFrame(const Manifest_t& manifest, const std::string_view svFrameSource, const FrameFacts_t& facts)
{
	FrameVerdict_t verdict;
	const std::string svPath = FrameContentPath(svFrameSource);

	if (svPath.empty())
		return verdict;

	if (facts.m_pfnAddonProvides && facts.m_pfnAddonProvides(svPath))
		verdict.m_nReasons |= REASON_ADDONS;

	std::string svHash;

	if (facts.m_pfnHashCoreFile && facts.m_pfnHashCoreFile(svPath, svHash))
	{
		const FileState_t state = CompareContentFile(manifest, svPath, svHash);

		if (state == FileState_t::MODIFIED || state == FileState_t::ADDED)
			verdict.m_nReasons |= REASON_CORE;
	}

	verdict.m_bModded = verdict.m_nReasons != 0;
	return verdict;
}

//-----------------------------------------------------------------------------
bool IsRetailModuleName(const std::string_view svLowerName)
{
	return StartsWith(svLowerName, RETAIL_MODULE_PREFIX)
		|| std::find(std::begin(RETAIL_MODULES), std::end(RETAIL_MODULES), svLowerName) != std::end(RETAIL_MODULES);
}

ModuleKind_t ClassifyModule(const ModuleInfo_t& module, const ModuleContext_t& context)
{
	const std::string svPath = NormalizePath(module.m_svPath);
	const std::string svName = NormalizePath(module.m_svName);

	if (!context.m_svSystemRoot.empty() && StartsWith(svPath, context.m_svSystemRoot + "/"))
		return ModuleKind_t::SYSTEM;

	const std::string svModPrefix = context.m_svModRoot.empty() ? std::string() : context.m_svModRoot + "/";
	const bool bInModTree = !svModPrefix.empty() && StartsWith(svPath, svModPrefix);

	if (!context.m_pManifest)
		return !bInModTree && IsRetailModuleName(svName) ? ModuleKind_t::RETAIL : ModuleKind_t::UNVERIFIABLE;

	if (bInModTree)
	{
		const std::string svRelative = svPath.substr(svModPrefix.size());
		const auto entry = context.m_pManifest->m_Modules.find(svRelative);

		if (entry != context.m_pManifest->m_Modules.end())
		{
			if (!context.m_pfnHashFile)
				return ModuleKind_t::SHIPPED;

			std::string svHash;

			if (!context.m_pfnHashFile(module.m_svPath, svHash))
				return ModuleKind_t::UNVERIFIABLE;

			return svHash == entry->second ? ModuleKind_t::SHIPPED : ModuleKind_t::MODIFIED;
		}

		return ModuleKind_t::FOREIGN_GAME;
	}

	if (IsRetailModuleName(svName))
		return ModuleKind_t::RETAIL;

	const bool bInGameTree = !context.m_svGameRoot.empty() && StartsWith(svPath, context.m_svGameRoot + "/");
	return bInGameTree ? ModuleKind_t::FOREIGN_GAME : ModuleKind_t::FOREIGN_OTHER;
}

bool IsNativeModdingKind(const ModuleKind_t kind)
{
	return kind == ModuleKind_t::MODIFIED || kind == ModuleKind_t::FOREIGN_GAME;
}
}
