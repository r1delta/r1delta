//=============================================================================//
//
// Purpose: Scans the loose script files of the mod directory.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier0/crash_report_context.h"
#include "mcp/nutscan.h"
#include <algorithm>
#include <fstream>

namespace MCPServer
{
	// Longest source line the text search returns, with its "..." marker.
	constexpr size_t MCP_MAX_SNIPPET = 240;
	constexpr size_t MCP_SNIPPET_ELLIPSIS = 3;

	// Script files that are scanned.
	static const char* const MCP_SCRIPT_EXTENSION = ".nut";

	//-----------------------------------------------------------------------------
	// Purpose: the directory of the game executable
	//-----------------------------------------------------------------------------
	static std::filesystem::path GetExecutableDir()
	{
		char szPath[MAX_PATH] = {};
		const DWORD nLen = GetModuleFileNameA(nullptr, szPath, MAX_PATH);

		if (nLen == 0 || nLen == MAX_PATH)
			return std::filesystem::current_path();

		return std::filesystem::path(szPath).parent_path();
	}

	std::filesystem::path GetScriptsRoot()
	{
		return GetExecutableDir() / SDK_MOD_DIR / "scripts";
	}

	string ToLowerAscii(const std::string_view svText)
	{
		string svResult(svText);

		for (char& c : svResult)
		{
			if (c >= 'A' && c <= 'Z')
				c = static_cast<char>(c - 'A' + 'a');
		}

		return svResult;
	}

	static bool IsIdentStart(const char c)
	{
		return c == '_' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
	}

	static bool IsIdent(const char c)
	{
		return IsIdentStart(c) || (c >= '0' && c <= '9');
	}

	static void SkipSpace(const string& svText, size_t& i)
	{
		while (i < svText.size())
		{
			const char c = svText[i];

			if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
				break;

			++i;
		}
	}

	//-----------------------------------------------------------------------------
	// Purpose: finds every 'function name(args) {' definition in a script text
	// Input  : &svText - 
	//          emit - called with the name, the arguments and the line number
	//-----------------------------------------------------------------------------
	template <class Fn>
	static void ForEachSignature(const string& svText, Fn&& emit)
	{
		const string svNeedle = "function";
		const size_t nSize = svText.size();
		size_t nPos = 0;

		while (true)
		{
			nPos = svText.find(svNeedle, nPos);

			if (nPos == string::npos)
				break;

			size_t i = nPos + svNeedle.size();

			if (nPos > 0 && IsIdent(svText[nPos - 1]))
			{
				++nPos;
				continue;
			}

			if (i < nSize && IsIdent(svText[i]))
			{
				++nPos;
				continue;
			}

			SkipSpace(svText, i);

			if (i >= nSize || !IsIdentStart(svText[i]))
			{
				++nPos;
				continue;
			}

			const size_t nNameBeg = i;

			while (i < nSize)
			{
				if (IsIdent(svText[i]))
				{
					++i;
					continue;
				}

				if (i + 1 < nSize && svText[i] == ':' && svText[i + 1] == ':')
				{
					i += 2;
					continue;
				}

				if (svText[i] == '.')
				{
					++i;
					continue;
				}

				break;
			}

			if (i == nNameBeg)
			{
				++nPos;
				continue;
			}

			const std::string_view svName(&svText[nNameBeg], i - nNameBeg);

			SkipSpace(svText, i);

			if (i >= nSize || svText[i] != '(')
			{
				++nPos;
				continue;
			}

			const size_t nArgsBeg = ++i;
			const size_t nArgsEnd = svText.find(')', i);

			if (nArgsEnd == string::npos)
				break;

			size_t j = nArgsEnd + 1;
			SkipSpace(svText, j);

			if (j >= nSize || svText[j] != '{')
			{
				nPos = j;
				continue;
			}

			const std::string_view svArgs(&svText[nArgsBeg], nArgsEnd - nArgsBeg);
			const size_t nLine = 1 + static_cast<size_t>(std::count(svText.begin(), svText.begin() + static_cast<ptrdiff_t>(nNameBeg), '\n'));
			emit(svName, svArgs, nLine);

			nPos = j + 1;
		}
	}

	static bool ReadWholeFile(const std::filesystem::path& path, string& svOut)
	{
		std::ifstream in(path, std::ios::in | std::ios::binary);

		if (!in)
			return false;

		in.seekg(0, std::ios::end);
		const std::streamsize nSize = in.tellg();

		if (nSize < 0)
			return false;

		svOut.resize(static_cast<size_t>(nSize));
		in.seekg(0, std::ios::beg);

		if (nSize)
			in.read(svOut.data(), nSize);

		return true;
	}

	//-----------------------------------------------------------------------------
	// Purpose: the path of a file relative to the scripts root, with forward
	//          slashes; the full path when it is not below it
	//-----------------------------------------------------------------------------
	static string RelativeScriptPath(const std::filesystem::path& file, const std::filesystem::path& root)
	{
		std::error_code ec;
		const std::filesystem::path rel = std::filesystem::relative(file, root, ec);
		string svRel = ec ? file.generic_string() : rel.generic_string();

		if (svRel.empty())
			svRel = file.generic_string();

		return svRel;
	}

	std::unordered_map<string, NutSignatureRecord_t> BuildNutSignatureIndex(const std::filesystem::path& root,
		const std::unordered_set<string>& neededNames)
	{
		std::unordered_map<string, NutSignatureRecord_t> out;

		if (!std::filesystem::exists(root))
			return out;

		const bool bFilter = !neededNames.empty();

		vector<std::filesystem::path> files;
		files.reserve(1024);

		std::error_code ec;
		using std::filesystem::recursive_directory_iterator;

		for (recursive_directory_iterator it(root, std::filesystem::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec))
		{
			if (ec)
			{
				ec.clear();
				continue;
			}

			std::error_code fec;

			if (!it->is_regular_file(fec) || fec)
				continue;

			if (it->path().extension() == MCP_SCRIPT_EXTENSION)
				files.push_back(it->path());
		}

		if (files.empty())
			return out;

		const unsigned nThreads = std::max(1u, std::thread::hardware_concurrency());
		std::atomic<size_t> nNext{ 0 };
		std::mutex outMutex;

		auto worker = [&]()
		{
			RegisterR1DeltaThread("McpScriptWorker");

			string svText;
			std::unordered_map<string, NutSignatureRecord_t> local;

			while (true)
			{
				const size_t nIndex = nNext.fetch_add(1, std::memory_order_relaxed);

				if (nIndex >= files.size())
					break;

				if (!ReadWholeFile(files[nIndex], svText))
					continue;

				const string svRel = RelativeScriptPath(files[nIndex], root);

				ForEachSignature(svText, [&](const std::string_view svName, const std::string_view svArgs, const size_t nLine)
					{
						string svNameLow = ToLowerAscii(svName);

						if (bFilter && !neededNames.count(svNameLow))
							return;

						if (local.count(svNameLow))
							return;

						string svSignature = "function ";
						svSignature.append(svName).push_back('(');
						svSignature.append(svArgs).push_back(')');
						local.emplace(std::move(svNameLow), NutSignatureRecord_t{ std::move(svSignature), svRel, nLine });
					});

				if (bFilter && local.size() >= neededNames.size())
					break;
			}

			if (!local.empty())
			{
				std::lock_guard<std::mutex> lock(outMutex);

				for (auto& entry : local)
					out.emplace(std::move(entry));
			}
		};

		vector<std::thread> pool;
		pool.reserve(nThreads);

		for (unsigned i = 0; i < nThreads; i++)
			pool.emplace_back(worker);

		for (std::thread& thread : pool)
			thread.join();

		return out;
	}

	SourceSearchResult_t SearchNutSourcesForText(const std::filesystem::path& root, const string& svNeedle,
		const size_t nLimit, const bool bCaseSensitive)
	{
		SourceSearchResult_t result{ json::array(), false };

		if (svNeedle.empty() || nLimit == 0 || !std::filesystem::exists(root))
			return result;

		const string svPrepared = bCaseSensitive ? svNeedle : ToLowerAscii(svNeedle);

		std::error_code ec;
		using std::filesystem::recursive_directory_iterator;

		for (recursive_directory_iterator it(root, std::filesystem::directory_options::skip_permission_denied, ec), end;
			it != end && !result.m_bHasMore; it.increment(ec))
		{
			if (ec)
			{
				ec.clear();
				continue;
			}

			std::error_code fec;

			if (!it->is_regular_file(fec) || fec)
				continue;

			if (it->path().extension() != MCP_SCRIPT_EXTENSION)
				continue;

			std::ifstream file(it->path());

			if (!file)
				continue;

			const string svRel = RelativeScriptPath(it->path(), root);
			string svLine;
			size_t nLineNumber = 0;

			while (std::getline(file, svLine))
			{
				++nLineNumber;
				const string svHaystack = bCaseSensitive ? svLine : ToLowerAscii(svLine);

				if (svHaystack.find(svPrepared) == string::npos)
					continue;

				if (result.m_Matches.size() >= nLimit)
				{
					result.m_bHasMore = true;
					break;
				}

				string svSnippet = svLine;

				if (svSnippet.size() > MCP_MAX_SNIPPET)
				{
					svSnippet.resize(MCP_MAX_SNIPPET - MCP_SNIPPET_ELLIPSIS);
					svSnippet.append("...");
				}

				result.m_Matches.push_back({ { "path", svRel }, { "line", static_cast<int>(nLineNumber) }, { "snippet", svSnippet } });
			}
		}

		return result;
	}
}
