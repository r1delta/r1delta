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

	Token_t Next()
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

		std::string svValue(1, c);

		while (m_Pos < m_svText.size())
		{
			const char cNext = m_svText[m_Pos];

			if (std::isspace(static_cast<unsigned char>(cNext)) || cNext == '{' || cNext == '}')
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

	// Reads a '#base' / '#include' line starting at the current position.
	// 'svLine' receives the line without its line break.
	bool ReadDirective(std::string& svLine)
	{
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
	Token_t ParseQuoted()
	{
		std::string svValue;

		while (m_Pos < m_svText.size())
		{
			const char c = m_svText[m_Pos++];

			if (c == '"')
				return { TokenType_t::VALUE, std::move(svValue) };
			if (c != '\\')
			{
				svValue.push_back(c);
				continue;
			}
			if (m_Pos >= m_svText.size())
				return { TokenType_t::INVALID, {} };

			const char cEscaped = m_svText[m_Pos++];
			switch (cEscaped)
			{
			case '\\': svValue.push_back('\\'); break;
			case '"': svValue.push_back('"'); break;
			case 'n': svValue.push_back('\n'); break;
			case 'r': svValue.push_back('\r'); break;
			case 't': svValue.push_back('\t'); break;
			default:
				svValue.push_back('\\');
				svValue.push_back(cEscaped);
				break;
			}
		}

		return { TokenType_t::INVALID, {} };
	}

	std::string_view m_svText;
};

struct Document_t
{
	std::vector<std::string> m_Directives;
	Node_t m_Root;
	bool m_bHasRoot = false;
};

std::string EscapeValue(const std::string& svValue)
{
	std::string svOut;
	svOut.reserve(svValue.size());

	for (const char c : svValue)
	{
		switch (c)
		{
		case '"': svOut += "\\\""; break;
		case '\\': svOut += "\\\\"; break;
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
			Node_t child;
			child.m_Name = svKey;
			child.m_Value = std::move(value.m_Value);
			block.m_Children.push_back(std::move(child));
			continue;
		}

		if (value.m_Type == TokenType_t::OPEN)
		{
			Node_t child;
			child.m_Name = svKey;
			child.m_bBlock = true;

			if (!ParseBlockBody(in, child, svError))
				return false;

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

Node_t* FindChild(Node_t& parent, const std::string_view svName)
{
	for (Node_t& child : parent.m_Children)
	{
		if (SameName(child.m_Name, svName))
			return &child;
	}

	return nullptr;
}

void MergeNode(Node_t& dst, const Node_t& src)
{
	for (const Node_t& source : src.m_Children)
	{
		Node_t* const existing = FindChild(dst, source.m_Name);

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
	svOut += node.m_Name;
	svOut += "\"";

	if (!node.m_bBlock)
	{
		svOut += "\t\t\"";
		svOut += EscapeValue(node.m_Value);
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

	if (StartsWith(svNormalizedPath, "scripts\\weapons\\"))
	{
		const std::string_view svRest = svNormalizedPath.substr(sizeof("scripts\\weapons\\") - 1);
		return svRest.find('\\') == std::string_view::npos
			&& (HasNameBeforeExtension(svNormalizedPath, ".txt") || HasNameBeforeExtension(svNormalizedPath, ".ctx"));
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
