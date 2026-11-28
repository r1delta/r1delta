//=============================================================================//
//
// Purpose: Scans the loose script files of the mod directory for the MCP tool
//          'search_script_functions': function signatures of script closures
//          and plain text matches.
//
//=============================================================================//
#ifndef MCP_NUTSCAN_H
#define MCP_NUTSCAN_H

#include "tier0/platform.h"
#include <filesystem>
#include <unordered_set>
#include "mcp/json.h"

namespace MCPServer
{
	// Where a script function is defined.
	struct NutSignatureRecord_t
	{
		string m_Signature; // "function name(args)"
		string m_SourcePath; // relative to the scripts root
		size_t m_nLine;
	};

	struct SourceSearchResult_t
	{
		json m_Matches;
		bool m_bHasMore;
	};

	// '<game root>\r1delta\scripts': loose files only; scripts inside VPKs or
	// addons are not scanned.
	std::filesystem::path GetScriptsRoot();

	// Lowercase function name to its first definition found under 'root'.
	// With a non-empty 'neededNames' (lowercase) only those names are indexed
	// and the scan stops once all were found. Runs one worker per hardware
	// thread; blocks until they finish.
	std::unordered_map<string, NutSignatureRecord_t> BuildNutSignatureIndex(const std::filesystem::path& root,
		const std::unordered_set<string>& neededNames);

	// Lines of '.nut' files under 'root' that contain 'needle'. 'nLimit'
	// matches are returned; a further match sets m_bHasMore.
	SourceSearchResult_t SearchNutSourcesForText(const std::filesystem::path& root, const string& svNeedle,
		const size_t nLimit, const bool bCaseSensitive);

	string ToLowerAscii(const std::string_view svText);
}

#endif // MCP_NUTSCAN_H
