//=============================================================================//
//
// Purpose: KeyValues override parser, per-key merge and writer (see
//          kv_merge.h).
//
//=============================================================================//
#include "filesystem/kv_merge.h"

#include <cctype>

namespace {

struct Node_t
{
	std::string m_Name;
	bool m_bBlock = false;
	std::string m_Value;
	std::vector<Node_t> m_Children;
};

enum class TokenType_t
{
	END,
	VALUE,
	OPEN,
	CLOSE,
	CONDITIONAL,
	INVALID,
};

struct Token_t
{
	TokenType_t m_Type = TokenType_t::INVALID;
	std::string m_Value;
};

class CTokenizer
{
public:
	explicit CTokenizer(std::string_view svText) : m_svText(svText) {}

	Token_t Peek()
	{
		if (!m_bHasPeek)
		{
			m_Peek = ReadNext();
			m_bHasPeek = true;
		}
		return m_Peek;
	}

	Token_t Next()
	{
		if (m_bHasPeek)
		{
			m_bHasPeek = false;
			return std::move(m_Peek);
		}
		return ReadNext();
	}

	// Reads a '#base' / '#include' line starting at the current position.
	// 'svLine' receives the line without its line break.
	bool ReadDirective(std::string& svLine)
	{
		m_bHasPeek = false;
		if (m_Pos >= m_svText.size() || m_svText[m_Pos] != '#')
			return false;

		const size_t nStart = m_Pos;
		while (m_Pos < m_svText.size() && m_svText[m_Pos] != '\n')
			++m_Pos;

		svLine.assign(m_svText.data() + nStart, m_Pos - nStart);
		if (m_Pos < m_svText.size())
			++m_Pos;

		while (!svLine.empty() && svLine.back() == '\r')
			svLine.pop_back();

		return true;
	}

	// Skips whitespace, '//' comments and returns with the position at the
	// next token or at a '#' directive line. False on an unterminated block
	// comment.
	bool SkipSpaceAndComments(size_t& nPos) const
	{
		for (;;)
		{
			while (nPos < m_svText.size() && std::isspace(static_cast<unsigned char>(m_svText[nPos])))
				++nPos;

			if (nPos + 1 >= m_svText.size() || m_svText[nPos] != '/')
				return true;

			if (m_svText[nPos + 1] == '/')
			{
				nPos += 2;
				while (nPos < m_svText.size() && m_svText[nPos] != '\n')
					++nPos;
				continue;
			}

			if (m_svText[nPos + 1] != '*')
				return true;

			// C-style block comment, as the weapon KeyValues use.
			const size_t nEnd = m_svText.find("*/", nPos + 2);
			if (nEnd == std::string_view::npos)
				return false;

			nPos = nEnd + 2;
		}
	}

	size_t m_Pos = 0;

private:
	Token_t ReadNext()
	{
		if (!SkipSpaceAndComments(m_Pos))
			return { TokenType_t::INVALID, {} };

		if (m_Pos >= m_svText.size())
			return { TokenType_t::END, {} };

		const char c = m_svText[m_Pos++];

		if (c == '{')
			return { TokenType_t::OPEN, {} };
		if (c == '}')
			return { TokenType_t::CLOSE, {} };
		if (c == '"')
			return ParseQuoted();
		if (c == '[')
			return ParseConditional();

		std::string svValue(1, c);

		while (m_Pos < m_svText.size())
		{
			const char cNext = m_svText[m_Pos];

			if (std::isspace(static_cast<unsigned char>(cNext)) || cNext == '{' || cNext == '}' || cNext == '[')
				break;
			if (cNext == '/' && m_Pos + 1 < m_svText.size()
				&& (m_svText[m_Pos + 1] == '/' || m_svText[m_Pos + 1] == '*'))
			{
				break;
			}

			svValue.push_back(cNext);
			++m_Pos;
		}

		return { TokenType_t::VALUE, std::move(svValue) };
	}

	Token_t ParseConditional()
	{
		const size_t nStart = m_Pos;
		while (m_Pos < m_svText.size() && m_svText[m_Pos] != ']' && m_svText[m_Pos] != '\n')
			++m_Pos;

		if (m_Pos >= m_svText.size() || m_svText[m_Pos] != ']')
			return { TokenType_t::INVALID, {} };

		std::string svExpr(m_svText.data() + nStart, m_Pos - nStart);
		++m_Pos; // consume ']'
		return { TokenType_t::CONDITIONAL, std::move(svExpr) };
	}

	// Preserve raw backslash sequences matching Source KeyValues' default
	// m_bHasEscapeSequences = false (so Windows paths like models\weapons\x.mdl
	// are never doubled), while respecting \" and \\ before a closing quote.
	Token_t ParseQuoted()
	{
		std::string svValue;

		while (m_Pos < m_svText.size())
		{
			const char c = m_svText[m_Pos++];

			if (c == '"')
				return { TokenType_t::VALUE, std::move(svValue) };

			if (c == '\\' && m_Pos < m_svText.size())
			{
				const char cNext = m_svText[m_Pos];
				if (cNext == '"' || cNext == '\\')
				{
					svValue.push_back(c);
					svValue.push_back(cNext);
					++m_Pos;
					continue;
				}
			}

			svValue.push_back(c);
		}

		return { TokenType_t::INVALID, {} };
	}

	std::string_view m_svText;
	bool m_bHasPeek = false;
	Token_t m_Peek;
};

struct Document_t
{
	std::vector<std::string> m_Directives;
	Node_t m_Root;
	bool m_bHasRoot = false;
};

// Source KeyValues conditional evaluator for PC Win32/Win64.
bool EvalConditionalSymbol(const std::string_view svSym)
{
	auto eq = [](const std::string_view a, const std::string_view b)
	{
		if (a.size() != b.size())
			return false;
		for (size_t i = 0; i < a.size(); ++i)
		{
			if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
				return false;
		}
		return true;
	};

	return eq(svSym, "$WIN32") || eq(svSym, "$WINDOWS") || eq(svSym, "$PC") || eq(svSym, "$WIN64");
}

bool EvalConditionalExpr(const std::string_view svExpr, size_t& nPos);

bool EvalConditionalPrimary(const std::string_view svExpr, size_t& nPos)
{
	while (nPos < svExpr.size() && std::isspace(static_cast<unsigned char>(svExpr[nPos])))
		++nPos;
	if (nPos >= svExpr.size())
		return false;

	if (svExpr[nPos] == '!')
	{
		++nPos;
		return !EvalConditionalPrimary(svExpr, nPos);
	}
	if (svExpr[nPos] == '(')
	{
		++nPos;
		const bool bVal = EvalConditionalExpr(svExpr, nPos);
		while (nPos < svExpr.size() && std::isspace(static_cast<unsigned char>(svExpr[nPos])))
			++nPos;
		if (nPos < svExpr.size() && svExpr[nPos] == ')')
			++nPos;
		return bVal;
	}

	const size_t nStart = nPos;
	while (nPos < svExpr.size())
	{
		const unsigned char c = static_cast<unsigned char>(svExpr[nPos]);
		if (std::isspace(c) || c == '&' || c == '|' || c == ')' || c == '!')
			break;
		++nPos;
	}
	return EvalConditionalSymbol(svExpr.substr(nStart, nPos - nStart));
}

bool EvalConditionalAnd(const std::string_view svExpr, size_t& nPos)
{
	bool bVal = EvalConditionalPrimary(svExpr, nPos);
	for (;;)
	{
		while (nPos < svExpr.size() && std::isspace(static_cast<unsigned char>(svExpr[nPos])))
			++nPos;
		if (nPos + 1 < svExpr.size() && svExpr[nPos] == '&' && svExpr[nPos + 1] == '&')
		{
			nPos += 2;
			const bool bRhs = EvalConditionalPrimary(svExpr, nPos);
			bVal = bVal && bRhs;
		}
		else
		{
			break;
		}
	}
	return bVal;
}

bool EvalConditionalExpr(const std::string_view svExpr, size_t& nPos)
{
	bool bVal = EvalConditionalAnd(svExpr, nPos);
	for (;;)
	{
		while (nPos < svExpr.size() && std::isspace(static_cast<unsigned char>(svExpr[nPos])))
			++nPos;
		if (nPos + 1 < svExpr.size() && svExpr[nPos] == '|' && svExpr[nPos + 1] == '|')
		{
			nPos += 2;
			const bool bRhs = EvalConditionalAnd(svExpr, nPos);
			bVal = bVal || bRhs;
		}
		else
		{
			break;
		}
	}
	return bVal;
}

bool EvalConditional(const std::string_view svExpr)
{
	size_t nPos = 0;
	return EvalConditionalExpr(svExpr, nPos);
}

// Writes a quoted KV token without doubling literal backslashes (matching
// Source KeyValues' m_bHasEscapeSequences = false), while escaping raw
// control chars and unescaped quotes so output always parses back cleanly.
std::string EscapeToken(const std::string& svValue)
{
	std::string svOut;
	svOut.reserve(svValue.size());

	for (size_t i = 0; i < svValue.size(); ++i)
	{
		const char c = svValue[i];
		if (c == '\\' && i + 1 < svValue.size() && (svValue[i + 1] == '"' || svValue[i + 1] == '\\'))
		{
			svOut.push_back(c);
			svOut.push_back(svValue[++i]);
			continue;
		}
		switch (c)
		{
		case '"': svOut += "\\\""; break;
		case '\n': svOut += "\\n"; break;
		case '\r': svOut += "\\r"; break;
		case '\t': svOut += "\\t"; break;
		default: svOut.push_back(c); break;
		}
	}

	return svOut;
}

bool SameName(const std::string_view svLeft, const std::string_view svRight)
{
	if (svLeft.size() != svRight.size())
		return false;

	for (size_t i = 0; i < svLeft.size(); ++i)
	{
		const unsigned char a = static_cast<unsigned char>(svLeft[i]);
		const unsigned char b = static_cast<unsigned char>(svRight[i]);

		if (std::tolower(a) != std::tolower(b))
			return false;
	}

	return true;
}

bool ParseBlockBody(CTokenizer& in, Node_t& block, std::string& svError)
{
	for (;;)
	{
		Token_t tok = in.Next();

		if (tok.m_Type == TokenType_t::CLOSE)
			return true;

		if (tok.m_Type != TokenType_t::VALUE)
		{
			svError = tok.m_Type == TokenType_t::INVALID ? "unterminated quoted value" : "expected key or '}'";
			return false;
		}

		const std::string svKey = std::move(tok.m_Value);
		Token_t value = in.Next();

		if (value.m_Type == TokenType_t::VALUE)
		{
			bool bKeep = true;
			if (in.Peek().m_Type == TokenType_t::CONDITIONAL)
			{
				const Token_t cond = in.Next();
				bKeep = EvalConditional(cond.m_Value);
			}
			if (bKeep)
			{
				Node_t child;
				child.m_Name = svKey;
				child.m_Value = std::move(value.m_Value);
				block.m_Children.push_back(std::move(child));
			}
			continue;
		}

		bool bKeepBlock = true;
		if (value.m_Type == TokenType_t::CONDITIONAL)
		{
			bKeepBlock = EvalConditional(value.m_Value);
			value = in.Next();
		}

		if (value.m_Type == TokenType_t::OPEN)
		{
			Node_t child;
			child.m_Name = svKey;
			child.m_bBlock = true;

			if (!ParseBlockBody(in, child, svError))
				return false;

			if (bKeepBlock)
				block.m_Children.push_back(std::move(child));
			continue;
		}

		svError = value.m_Type == TokenType_t::INVALID ? "unterminated quoted value" : "expected value or '{'";
		return false;
	}
}

bool ParseBlock(CTokenizer& in, Node_t& block, std::string& svError)
{
	Token_t tok = in.Next();

	if (tok.m_Type == TokenType_t::INVALID)
	{
		svError = "unterminated quoted value";
		return false;
	}

	if (tok.m_Type != TokenType_t::VALUE)
	{
		svError = "expected block name";
		return false;
	}

	block.m_Name = std::move(tok.m_Value);
	block.m_bBlock = true;
	block.m_Value.clear();

	tok = in.Next();
	if (tok.m_Type != TokenType_t::OPEN)
	{
		svError = "expected '{' after block name '" + block.m_Name + "'";
		return false;
	}

	return ParseBlockBody(in, block, svError);
}

bool ParseDocument(std::string_view svText, Document_t& doc, bool bKeepDirectives, std::string& svError)
{
	if (svText.size() >= 3 && static_cast<unsigned char>(svText[0]) == 0xEF
		&& static_cast<unsigned char>(svText[1]) == 0xBB && static_cast<unsigned char>(svText[2]) == 0xBF)
	{
		svText.remove_prefix(3);
	}

	CTokenizer in(svText);

	for (;;)
	{
		if (!in.SkipSpaceAndComments(in.m_Pos))
		{
			svError = "invalid comment";
			return false;
		}

		if (in.m_Pos >= svText.size())
		{
			doc.m_bHasRoot = false;
			return true;
		}

		if (svText[in.m_Pos] == '#')
		{
			std::string svLine;
			in.ReadDirective(svLine);
			if (bKeepDirectives)
				doc.m_Directives.push_back(std::move(svLine));
			continue;
		}

		break;
	}

	if (!ParseBlock(in, doc.m_Root, svError))
		return false;

	doc.m_bHasRoot = true;

	// Only whitespace, comments and directives may follow the root block.
	for (;;)
	{
		if (!in.SkipSpaceAndComments(in.m_Pos))
		{
			svError = "invalid comment";
			return false;
		}

		if (in.m_Pos >= svText.size())
			return true;

		if (svText[in.m_Pos] == '#')
		{
			std::string svLine;
			in.ReadDirective(svLine);
			if (bKeepDirectives)
				doc.m_Directives.push_back(std::move(svLine));
			continue;
		}

		svError = "trailing data after the root block";
		return false;
	}
}

Node_t* FindChildNth(Node_t& parent, const std::string_view svName, const size_t nOccurrence)
{
	size_t nSeen = 0;
	for (Node_t& child : parent.m_Children)
	{
		if (SameName(child.m_Name, svName))
		{
			if (nSeen == nOccurrence)
				return &child;
			++nSeen;
		}
	}

	return nullptr;
}

void MergeNode(Node_t& dst, const Node_t& src)
{
	for (size_t i = 0; i < src.m_Children.size(); ++i)
	{
		const Node_t& source = src.m_Children[i];
		size_t nOccurrence = 0;
		for (size_t j = 0; j < i; ++j)
		{
			if (SameName(src.m_Children[j].m_Name, source.m_Name))
				++nOccurrence;
		}

		Node_t* const existing = FindChildNth(dst, source.m_Name, nOccurrence);

		if (!existing)
		{
			dst.m_Children.push_back(source);
			continue;
		}

		if (source.m_bBlock && existing->m_bBlock)
		{
			MergeNode(*existing, source);
			continue;
		}

		if (!source.m_bBlock && !existing->m_bBlock)
		{
			// Keep the base key's spelling; only its value changes.
			existing->m_Value = source.m_Value;
			continue;
		}

		*existing = source;
	}
}

void WriteIndent(std::string& svOut, size_t nDepth)
{
	svOut.append(nDepth, '\t');
}

void WriteNode(std::string& svOut, const Node_t& node, size_t nDepth)
{
	WriteIndent(svOut, nDepth);
	svOut += '"';
	svOut += EscapeToken(node.m_Name);
	svOut += "\"";

	if (!node.m_bBlock)
	{
		svOut += "\t\t\"";
		svOut += EscapeToken(node.m_Value);
		svOut += "\"\n";
		return;
	}

	svOut += "\n";
	WriteIndent(svOut, nDepth);
	svOut += "{\n";

	for (const Node_t& child : node.m_Children)
		WriteNode(svOut, child, nDepth + 1);

	WriteIndent(svOut, nDepth);
	svOut += "}\n";
}

std::string Serialize(const Document_t& doc)
{
	std::string svOut;

	for (const std::string& svDirective : doc.m_Directives)
	{
		svOut += svDirective;
		svOut += '\n';
	}

	if (doc.m_bHasRoot)
		WriteNode(svOut, doc.m_Root, 0);

	return svOut;
}

bool StartsWith(std::string_view svText, std::string_view svPrefix)
{
	return svText.size() >= svPrefix.size() && svText.substr(0, svPrefix.size()) == svPrefix;
}

bool EndsWithCaseInsensitive(std::string_view svText, std::string_view svSuffix)
{
	if (svText.size() < svSuffix.size())
		return false;

	const size_t nOffset = svText.size() - svSuffix.size();

	for (size_t i = 0; i < svSuffix.size(); ++i)
	{
		const unsigned char a = static_cast<unsigned char>(svText[nOffset + i]);
		const unsigned char b = static_cast<unsigned char>(svSuffix[i]);

		if (std::tolower(a) != std::tolower(b))
			return false;
	}

	return true;
}

bool HasNameBeforeExtension(const std::string_view svPath, const std::string_view svExtension)
{
	if (!EndsWithCaseInsensitive(svPath, svExtension) || svPath.size() <= svExtension.size())
		return false;

	const size_t nSeparator = svPath.find_last_of('\\');
	const size_t nStart = nSeparator == std::string_view::npos ? 0 : nSeparator + 1;
	return svPath.size() - svExtension.size() > nStart;
}

} // namespace

namespace KvMerge {

bool IsOverrideTarget(const std::string_view svNormalizedPath)
{
	if (svNormalizedPath == "playlists.txt")
		return true;

	// Plaintext weapon KeyValues (.txt only; .ctx files are ICE-encrypted binary).
	if (StartsWith(svNormalizedPath, "scripts\\weapons\\"))
	{
		const std::string_view svRest = svNormalizedPath.substr(sizeof("scripts\\weapons\\") - 1);
		return svRest.find('\\') == std::string_view::npos
			&& HasNameBeforeExtension(svNormalizedPath, ".txt");
	}

	// Engine fallback weapon KV path: scripts/<weapon>.txt (excluding weapon_manifest.txt).
	if (StartsWith(svNormalizedPath, "scripts\\"))
	{
		const std::string_view svRest = svNormalizedPath.substr(sizeof("scripts\\") - 1);
		if (svRest.find('\\') == std::string_view::npos
			&& svNormalizedPath != "scripts\\weapon_manifest.txt"
			&& HasNameBeforeExtension(svNormalizedPath, ".txt"))
		{
			return true;
		}
	}

	if (StartsWith(svNormalizedPath, "scripts\\players\\"))
		return HasNameBeforeExtension(svNormalizedPath, ".set");

	return false;
}

bool CanonicalTarget(const std::string_view svNormalizedPath, std::string& svCanonical)
{
	if (svNormalizedPath == "tfoplaylists.txt")
	{
		svCanonical = "playlists.txt";
		return true;
	}

	if (!IsOverrideTarget(svNormalizedPath))
		return false;

	svCanonical.assign(svNormalizedPath);
	return true;
}

bool Apply(const std::string_view svBase, const std::vector<std::string>& vecPatches,
	std::string& svMerged, std::string& svError)
{
	svError.clear();

	Document_t base;
	if (!ParseDocument(svBase, base, true, svError))
	{
		svError = "base: " + svError;
		return false;
	}

	for (size_t i = 0; i < vecPatches.size(); ++i)
	{
		Document_t patch;
		std::string svPatchError;

		if (!ParseDocument(vecPatches[i], patch, false, svPatchError))
		{
			svError = "patch " + std::to_string(i + 1) + ": " + svPatchError;
			return false;
		}

		if (!patch.m_bHasRoot)
		{
			svError = "patch " + std::to_string(i + 1) + " is empty";
			return false;
		}

		if (!base.m_bHasRoot)
		{
			base.m_Root = std::move(patch.m_Root);
			base.m_bHasRoot = true;
			continue;
		}

		if (!SameName(base.m_Root.m_Name, patch.m_Root.m_Name))
		{
			svError = "patch " + std::to_string(i + 1) + " root '" + patch.m_Root.m_Name
				+ "' does not match base root '" + base.m_Root.m_Name + "'";
			return false;
		}

		MergeNode(base.m_Root, patch.m_Root);
	}

	svMerged = Serialize(base);
	return true;
}

} // namespace KvMerge
