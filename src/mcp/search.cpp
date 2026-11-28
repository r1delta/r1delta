//=============================================================================//
//
// Purpose: The search_script_functions tool of the MCP server.
//
// The VM's root table and its 'Documentation.functions' table are read on the
// VM's thread; the scan of the loose script files (signatures of closures the
// documentation lacks, plain text matches) runs on the calling HTTP thread so
// the engine does not wait for the disk.
//
//=============================================================================//
#include "core/stdafx.h"
#include "mcp/nutscan.h"
#include "mcp/tools.h"
#include "mcp/vmtask.h"
#include <algorithm>

namespace MCPServer
{
	constexpr int MCP_SEARCH_DEFAULT_LIMIT = 50;
	constexpr int MCP_SEARCH_MAX_LIMIT = 500;
	constexpr int MCP_SOURCE_DEFAULT_LIMIT = 25;
	constexpr int MCP_SOURCE_MAX_LIMIT = 200;

	// Stack index of the table below the one on top.
	constexpr SQInteger MCP_SQ_SECOND = -2;
	constexpr SQInteger MCP_SQ_TOP = -1;

	// Entry of 'Documentation.functions': {signature, description, ...}.
	constexpr SQInteger MCP_DOC_ENTRY_MIN_SIZE = 2;

	static json MakeErrorResult(const string& svText)
	{
		return MakeTextResult("Error: " + svText, true);
	}

	//-----------------------------------------------------------------------------
	// Purpose: pushes 'Documentation.functions' of the root table
	// Output : null on success; else the name of the table that does not exist
	//          (stack restored). The engine's VM script only creates the
	//          documentation while 'developer' is set.
	//-----------------------------------------------------------------------------
	static const char* PushDocumentationFunctions(HSQUIRRELVM v, const SQInteger nSavedTop)
	{
		sq_pushroottable(v);
		sq_pushstring(v, "Documentation", -1);

		if (SQ_FAILED(sq_get_noerr(v, MCP_SQ_SECOND)) || sq_gettype(v, MCP_SQ_TOP) != OT_TABLE)
		{
			sq_settop(v, nSavedTop);
			return "Documentation";
		}

		sq_pushstring(v, "functions", -1);

		if (SQ_FAILED(sq_get_noerr(v, MCP_SQ_SECOND)) || sq_gettype(v, MCP_SQ_TOP) != OT_TABLE)
		{
			sq_settop(v, nSavedTop);
			return "Documentation.functions";
		}

		return nullptr;
	}

	//-----------------------------------------------------------------------------
	// Purpose: reads the functions of a VM that match a query
	// Output : {error} when the documentation table does not exist, else
	//          {results: [{name, signature, description}], missing: [lowercase
	//          names of script closures without a signature]}
	//-----------------------------------------------------------------------------
	static json CollectFunctions(const SQCONTEXT context, const string& svQueryLower, const string& svContextName)
	{
		CSquirrelVM* const pVM = Script_GetScriptHandle(context);

		if (!pVM)
			return { { "error", "VM not available for context: " + svContextName } };

		if (!Script_IsOnVMThread(context))
			return { { "error", "the " + svContextName + " VM does not run on the engine thread" } };

		HSQUIRRELVM v = pVM->GetVM();
		const SQInteger nSavedTop = sq_gettop(v);

		const char* const pszMissingTable = PushDocumentationFunctions(v, nSavedTop);

		if (pszMissingTable)
			return { { "error", "'" + string(pszMissingTable) + "' table not found in " + svContextName + " VM." } };

		json results = json::array();
		std::unordered_map<string, json> docAll;
		std::unordered_set<string> seen;

		// Documented functions: the table is on the stack.
		{
			sq_pushnull(v);

			while (SQ_SUCCEEDED(sq_next(v, MCP_SQ_SECOND)))
			{
				const SQChar* pszName = nullptr;

				if (sq_gettype(v, MCP_SQ_SECOND) == OT_STRING)
					sq_getstring(v, MCP_SQ_SECOND, &pszName);

				if (pszName && sq_gettype(v, MCP_SQ_TOP) == OT_ARRAY && sq_getsize(v, MCP_SQ_TOP) >= MCP_DOC_ENTRY_MIN_SIZE)
				{
					const SQChar* pszSignature = nullptr;
					const SQChar* pszDescription = nullptr;

					sq_pushinteger(v, 0);
					sq_get_noerr(v, MCP_SQ_SECOND);

					if (sq_gettype(v, MCP_SQ_TOP) == OT_STRING)
						sq_getstring(v, MCP_SQ_TOP, &pszSignature);

					sq_pop(v, 1);

					sq_pushinteger(v, 1);
					sq_get_noerr(v, MCP_SQ_SECOND);

					if (sq_gettype(v, MCP_SQ_TOP) == OT_STRING)
						sq_getstring(v, MCP_SQ_TOP, &pszDescription);

					sq_pop(v, 1);

					const string svName = pszName;
					const string svNameLower = ToLowerAscii(svName);
					const string svSignature = pszSignature ? pszSignature : "";
					const string svDescription = pszDescription ? pszDescription : "";

					docAll[svNameLower] = { { "name", svName }, { "signature", svSignature }, { "description", svDescription } };

					const string svDescriptionLower = ToLowerAscii(svDescription);

					if (svNameLower.find(svQueryLower) != string::npos
						|| (!svDescriptionLower.empty() && svDescriptionLower.find(svQueryLower) != string::npos))
					{
						results.push_back(docAll[svNameLower]);
						seen.insert(svNameLower);
					}
				}

				sq_pop(v, 2);
			}

			sq_settop(v, nSavedTop);
		}

		// Closures of the root table that the documentation does not list.
		json missing = json::array();
		sq_pushroottable(v);
		sq_pushnull(v);

		while (SQ_SUCCEEDED(sq_next(v, MCP_SQ_SECOND)))
		{
			const SQChar* pszName = nullptr;

			if (sq_gettype(v, MCP_SQ_SECOND) == OT_STRING)
				sq_getstring(v, MCP_SQ_SECOND, &pszName);

			if (pszName)
			{
				const SQObjectType type = sq_gettype(v, MCP_SQ_TOP);

				if (type == OT_CLOSURE || type == OT_NATIVECLOSURE)
				{
					const string svName = pszName;
					const string svNameLower = ToLowerAscii(svName);

					if (svNameLower.find(svQueryLower) != string::npos && !seen.count(svNameLower))
					{
						const auto it = docAll.find(svNameLower);

						if (it != docAll.end())
						{
							results.push_back(it->second);

							if (it->second.value("signature", string()).empty() && type == OT_CLOSURE)
								missing.push_back(svNameLower);
						}
						else
						{
							results.push_back({ { "name", svName }, { "signature", "" }, { "description", "" } });

							if (type == OT_CLOSURE)
								missing.push_back(svNameLower);
						}

						seen.insert(svNameLower);
					}
				}
			}

			sq_pop(v, 2);
		}

		sq_settop(v, nSavedTop);

		return { { "results", results }, { "missing", missing } };
	}

	//-----------------------------------------------------------------------------
	// Purpose: reads an optional integer argument
	//-----------------------------------------------------------------------------
	static bool GetIntArgument(const json& args, const char* const pszName, int& nValue)
	{
		if (!args.contains(pszName) || !args[pszName].is_number())
			return false;

		nValue = args[pszName].get<int>();
		return true;
	}

	//-----------------------------------------------------------------------------
	// Purpose: tool 'search_script_functions'
	//-----------------------------------------------------------------------------
	json Tool_SearchScriptFunctions(const json& args)
	{
		if (!args.contains("query"))
		{
			Warning(eDLL_T::COMMON, "search_script_functions: Missing required argument: query\n");
			return MakeErrorResult("Missing required argument: query");
		}

		const string svQuery = args["query"];
		const string svContext = args.value("context", "server");

		// The schema says false; the original's code, and so this one, defaults
		// to true.
		bool bIncludeSourceMatches = true;

		if (args.contains("include_source_matches") && args["include_source_matches"].is_boolean())
			bIncludeSourceMatches = args["include_source_matches"].get<bool>();

		bool bSourceCaseSensitive = false;

		if (args.contains("source_case_sensitive") && args["source_case_sensitive"].is_boolean())
			bSourceCaseSensitive = args["source_case_sensitive"].get<bool>();

		int nSourceLimit = MCP_SOURCE_DEFAULT_LIMIT;

		if (GetIntArgument(args, "source_match_limit", nSourceLimit))
			nSourceLimit = std::clamp(nSourceLimit, 1, MCP_SOURCE_MAX_LIMIT);

		SQCONTEXT context;

		if (!ParseScriptContext(svContext, context))
		{
			Warning(eDLL_T::COMMON, "search_script_functions: Invalid context '%s'. Must be 'server', 'client', or 'ui'\n", svContext.c_str());
			return MakeErrorResult("Invalid context. Must be 'server', 'client', or 'ui'");
		}

		if (!Script_GetScriptHandle(context))
		{
			Warning(eDLL_T::COMMON, "search_script_functions: VM not available for context: %s\n", svContext.c_str());
			return MakeErrorResult("VM not available for context: " + svContext);
		}

		const string svQueryLower = ToLowerAscii(svQuery);

		json collected = RunOnVMThreadAndWait([context, svQueryLower, svContext]() -> json
			{
				return CollectFunctions(context, svQueryLower, svContext);
			});

		if (collected.contains("error"))
			return MakeErrorResult(collected["error"].get<string>());

		json results = collected["results"];
		std::unordered_set<string> namesMissingSignature;

		for (const json& name : collected["missing"])
			namesMissingSignature.insert(name.get<string>());

		const std::filesystem::path scriptsRoot = GetScriptsRoot();

		// Fill missing signatures from the script files.
		if (!namesMissingSignature.empty())
		{
			const std::unordered_map<string, NutSignatureRecord_t> sigIndex = BuildNutSignatureIndex(scriptsRoot, namesMissingSignature);

			for (json& item : results)
			{
				const auto it = sigIndex.find(ToLowerAscii(item.value("name", string())));

				if (it == sigIndex.end())
					continue;

				const NutSignatureRecord_t& record = it->second;

				if (item.value("signature", string()).empty())
					item["signature"] = record.m_Signature;

				if (item.value("description", string()).empty())
					item["description"] = "<non-native script func defined at " + record.m_SourcePath + " line no " + std::to_string(record.m_nLine) + ">";

				item["definition"] = { { "path", record.m_SourcePath }, { "line", record.m_nLine } };
			}
		}

		SourceSearchResult_t sourceSearch{ json::array(), false };

		if (bIncludeSourceMatches)
			sourceSearch = SearchNutSourcesForText(scriptsRoot, svQuery, static_cast<size_t>(nSourceLimit), bSourceCaseSensitive);

		// Pagination.
		int nLimit = MCP_SEARCH_DEFAULT_LIMIT;
		int nOffset = 0;

		if (GetIntArgument(args, "limit", nLimit))
			nLimit = std::clamp(nLimit, 1, MCP_SEARCH_MAX_LIMIT);

		if (args.contains("cursor") && args["cursor"].is_string())
		{
			try { nOffset = std::stoi(args["cursor"].get<string>()); }
			catch (...) { nOffset = 0; }
		}
		else if (GetIntArgument(args, "offset", nOffset))
		{
			nOffset = std::max(0, nOffset);
		}

		const int nTotal = static_cast<int>(results.size());
		const int nStart = std::min(nOffset, nTotal);
		const int nEnd = std::min(nStart + nLimit, nTotal);

		json pageResults = json::array();

		for (int i = nStart; i < nEnd; i++)
			pageResults.push_back(results[static_cast<size_t>(i)]);

		const bool bHasMore = nEnd < nTotal;
		const string svNextCursor = bHasMore ? std::to_string(nEnd) : string();

		json structured =
		{
			{ "results", pageResults },
			{ "count", static_cast<int>(pageResults.size()) },
			{ "total", nTotal },
			{ "context", svContext },
			{ "query", svQuery },
			{ "page", { { "offset", nStart }, { "limit", nLimit }, { "nextCursor", svNextCursor }, { "hasMore", bHasMore } } }
		};

		if (bIncludeSourceMatches)
		{
			structured["sourceSearch"] =
			{
				{ "matches", sourceSearch.m_Matches },
				{ "returned", static_cast<int>(sourceSearch.m_Matches.size()) },
				{ "limit", nSourceLimit },
				{ "hasMore", sourceSearch.m_bHasMore },
				{ "caseSensitive", bSourceCaseSensitive }
			};
		}

		json content = json::array();
		content.push_back({ { "type", "text" }, { "text", structured.dump() } });
		content.push_back({ { "type", "text" }, { "text", "Found " + std::to_string(nTotal) + " functions; showing " + std::to_string(nStart + 1)
			+ "-" + std::to_string(nEnd) + " (limit=" + std::to_string(nLimit) + ")." } });

		if (bIncludeSourceMatches)
		{
			string svSourceSummary = "Source scan returned " + std::to_string(sourceSearch.m_Matches.size());

			if (sourceSearch.m_bHasMore)
				svSourceSummary += " (truncated at limit " + std::to_string(nSourceLimit) + ")";

			svSourceSummary += " matches.";

			if (bSourceCaseSensitive)
				svSourceSummary += " (case-sensitive)";

			content.push_back({ { "type", "text" }, { "text", svSourceSummary } });
		}

		return { { "content", content }, { "structuredContent", structured }, { "isError", false } };
	}
}
