//=============================================================================//
//
// Purpose: Sanitisation of script error reports.
//
// A report leaves the machine only as ASCII without personal data: the error
// message has quoted values, absolute paths, identifiers and IP addresses
// replaced, and a call stack frame keeps only the function name, the script
// path relative to 'scripts/vscripts/' and the line number. Locals and
// diagnostic prints are never part of a report.
//
//=============================================================================//
#include "core/stdafx.h"
#include "networksystem/scripterror_report.h"

#include <algorithm>
#include <charconv>

constexpr size_t SCRIPT_ERROR_MAX_ERROR_LEN = 1024;
constexpr size_t SCRIPT_ERROR_MAX_FUNCTION_LEN = 128;
constexpr size_t SCRIPT_ERROR_MAX_SOURCE_LEN = 192;

// Hex digits after "0x" from which a number counts as an identifier.
constexpr size_t SCRIPT_ERROR_MIN_HEX_ID_DIGITS = 8;

// Decimal digits in a row from which a number counts as an identifier.
constexpr size_t SCRIPT_ERROR_MIN_DECIMAL_ID_DIGITS = 7;

// Digits of one IPv4 octet.
constexpr size_t SCRIPT_ERROR_MAX_OCTET_DIGITS = 3;
constexpr int SCRIPT_ERROR_MAX_OCTET_VALUE = 255;

//-----------------------------------------------------------------------------
std::string_view ScriptError_Trim(std::string_view svText)
{
	while (!svText.empty() && (svText.front() == ' ' || svText.front() == '\t' || svText.front() == '\r'))
		svText.remove_prefix(1);
	while (!svText.empty() && (svText.back() == ' ' || svText.back() == '\t' || svText.back() == '\r'))
		svText.remove_suffix(1);

	return svText;
}

bool ScriptError_StartsWith(const std::string_view svText, const std::string_view svPrefix)
{
	return svText.size() >= svPrefix.size() && svText.substr(0, svPrefix.size()) == svPrefix;
}

static bool IsAlphaNumeric(const char ch)
{
	return std::isalnum(static_cast<unsigned char>(ch)) != 0;
}

static bool IsDigit(const char ch)
{
	return std::isdigit(static_cast<unsigned char>(ch)) != 0;
}

static bool IsHexDigit(const char ch)
{
	return std::isxdigit(static_cast<unsigned char>(ch)) != 0;
}

static bool IsTokenBoundary(const char ch)
{
	return !IsAlphaNumeric(ch) && ch != '_';
}

static string ToLower(string svText)
{
	std::transform(svText.begin(), svText.end(), svText.begin(), [](const unsigned char ch) {
		return static_cast<char>(std::tolower(ch));
	});

	return svText;
}

//-----------------------------------------------------------------------------
// Purpose: whether an absolute path ("C:\", "\\server", "/dir") starts here
//-----------------------------------------------------------------------------
static bool IsAbsolutePathAt(const std::string_view svText, const size_t nPos)
{
	if (nPos + 2 < svText.size() && std::isalpha(static_cast<unsigned char>(svText[nPos]))
		&& svText[nPos + 1] == ':' && (svText[nPos + 2] == '/' || svText[nPos + 2] == '\\'))
	{
		return nPos == 0 || IsTokenBoundary(svText[nPos - 1]);
	}

	if (nPos + 1 < svText.size() && svText[nPos] == '\\' && svText[nPos + 1] == '\\')
		return nPos == 0 || IsTokenBoundary(svText[nPos - 1]);

	if (nPos + 1 < svText.size() && svText[nPos] == '/'
		&& (IsAlphaNumeric(svText[nPos + 1]) || svText[nPos + 1] == '_' || svText[nPos + 1] == '.'))
	{
		if (nPos == 0)
			return true;

		const char chPrev = svText[nPos - 1];
		return chPrev == ' ' || chPrev == '\t' || chPrev == '(' || chPrev == '[' || chPrev == '"' || chPrev == '\'';
	}

	return false;
}

//-----------------------------------------------------------------------------
// Purpose: returns the end of the path that starts at 'nPos'
//-----------------------------------------------------------------------------
static size_t ConsumePath(const std::string_view svText, const size_t nPos)
{
	size_t nEnd = nPos;

	while (nEnd < svText.size())
	{
		const char ch = svText[nEnd];

		if (ch == '\r' || ch == '\n' || ch == '\t' || ch == '"' || ch == '\''
			|| ch == '<' || ch == '>' || ch == '|' || ch == ',' || ch == ';')
		{
			break;
		}

		++nEnd;
	}

	return nEnd;
}

//-----------------------------------------------------------------------------
// Purpose: whether a dotted IPv4 address starts here
//-----------------------------------------------------------------------------
static bool IsIPv4At(const std::string_view svText, const size_t nPos, size_t& nEnd)
{
	if (nPos >= svText.size() || !IsDigit(svText[nPos]))
		return false;
	if (nPos > 0 && (IsAlphaNumeric(svText[nPos - 1]) || svText[nPos - 1] == '.'))
		return false;

	size_t nCursor = nPos;

	for (int nOctet = 0; nOctet < 4; ++nOctet)
	{
		const size_t nStart = nCursor;
		int nValue = 0;

		while (nCursor < svText.size() && IsDigit(svText[nCursor]) && nCursor - nStart < SCRIPT_ERROR_MAX_OCTET_DIGITS)
		{
			nValue = nValue * 10 + (svText[nCursor] - '0');
			++nCursor;
		}

		if (nCursor == nStart || nValue > SCRIPT_ERROR_MAX_OCTET_VALUE)
			return false;
		if (nCursor < svText.size() && IsDigit(svText[nCursor]))
			return false;

		if (nOctet != 3)
		{
			if (nCursor >= svText.size() || svText[nCursor] != '.')
				return false;

			++nCursor;
		}
	}

	if (nCursor < svText.size() && (IsAlphaNumeric(svText[nCursor]) || svText[nCursor] == '.'))
		return false;

	nEnd = nCursor;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: whether an IPv6 address (optionally in brackets) starts here
//-----------------------------------------------------------------------------
static bool IsColonAddressAt(const std::string_view svText, const size_t nPos, size_t& nEnd)
{
	if (nPos >= svText.size())
		return false;

	const bool bBracketed = svText[nPos] == '[';
	size_t nCursor = nPos + (bBracketed ? 1 : 0);

	if (nCursor >= svText.size() || (!IsHexDigit(svText[nCursor]) && svText[nCursor] != ':'))
		return false;
	if (!bBracketed && nPos > 0 && (IsHexDigit(svText[nPos - 1]) || svText[nPos - 1] == ':'))
		return false;

	int nColons = 0;
	int nHexDigits = 0;

	while (nCursor < svText.size())
	{
		const char ch = svText[nCursor];

		if (IsHexDigit(ch))
			++nHexDigits;
		else if (ch == ':')
			++nColons;
		else if (ch != '.')
			break;

		++nCursor;
	}

	if (nColons < 2 || nHexDigits == 0)
		return false;

	if (bBracketed)
	{
		if (nCursor >= svText.size() || svText[nCursor] != ']')
			return false;

		++nCursor;
	}
	else if (nCursor < svText.size() && (IsHexDigit(svText[nCursor]) || svText[nCursor] == ':'))
	{
		return false;
	}

	nEnd = nCursor;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: whether a UUID (8-4-4-4-12 hex digits) starts here
//-----------------------------------------------------------------------------
static bool IsUuidAt(const std::string_view svText, const size_t nPos, size_t& nEnd)
{
	static constexpr int s_GroupLengths[] = { 8, 4, 4, 4, 12 };
	size_t nCursor = nPos;

	for (size_t nGroup = 0; nGroup < std::size(s_GroupLengths); ++nGroup)
	{
		for (int nDigit = 0; nDigit < s_GroupLengths[nGroup]; ++nDigit)
		{
			if (nCursor >= svText.size() || !IsHexDigit(svText[nCursor]))
				return false;

			++nCursor;
		}

		if (nGroup + 1 != std::size(s_GroupLengths))
		{
			if (nCursor >= svText.size() || svText[nCursor] != '-')
				return false;

			++nCursor;
		}
	}

	if (nPos > 0 && IsHexDigit(svText[nPos - 1]))
		return false;
	if (nCursor < svText.size() && IsHexDigit(svText[nCursor]))
		return false;

	nEnd = nCursor;
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: printable ASCII with whitespace runs collapsed to one space,
//          trimmed, at most 'nMaxLen' characters
//-----------------------------------------------------------------------------
static string NormalizeAscii(const std::string_view svText, const size_t nMaxLen)
{
	string svResult;
	svResult.reserve(std::min(svText.size(), nMaxLen));

	bool bPrevSpace = false;

	for (const unsigned char value : svText)
	{
		// Tabs and line breaks are control characters and become spaces here.
		const char ch = (value >= 0x20 && value <= 0x7E) ? static_cast<char>(value) : ' ';

		if (ch == ' ')
		{
			if (bPrevSpace)
				continue;

			bPrevSpace = true;
		}
		else
		{
			bPrevSpace = false;
		}

		if (svResult.size() == nMaxLen)
			break;

		svResult.push_back(ch);
	}

	while (!svResult.empty() && svResult.front() == ' ')
		svResult.erase(svResult.begin());
	while (!svResult.empty() && svResult.back() == ' ')
		svResult.pop_back();

	return svResult;
}

//-----------------------------------------------------------------------------
// Purpose: replaces the contents of quoted values with <redacted>
//-----------------------------------------------------------------------------
static void RedactQuotedValues(string& svText)
{
	static constexpr std::string_view REDACTED_VALUE = "<redacted>";

	for (const char chQuote : { '\'', '"' })
	{
		size_t nSearchPos = 0;

		while (nSearchPos < svText.size())
		{
			const size_t nValueStart = svText.find(chQuote, nSearchPos);

			if (nValueStart == string::npos)
				break;

			// An apostrophe inside a word does not open a quote.
			if (nValueStart > 0 && IsAlphaNumeric(svText[nValueStart - 1]))
			{
				nSearchPos = nValueStart + 1;
				continue;
			}

			const size_t nValueEnd = svText.find(chQuote, nValueStart + 1);

			if (nValueEnd == string::npos)
				break;

			if (nValueEnd + 1 < svText.size() && IsAlphaNumeric(svText[nValueEnd + 1]))
			{
				nSearchPos = nValueEnd + 1;
				continue;
			}

			svText.replace(nValueStart + 1, nValueEnd - nValueStart - 1, REDACTED_VALUE);
			nSearchPos = nValueStart + REDACTED_VALUE.size() + 2; // Past both quotes.
		}
	}
}

//-----------------------------------------------------------------------------
// Purpose: cuts the message at a section that lists locals or diagnostics
//-----------------------------------------------------------------------------
static void DropDetailSections(string& svText)
{
	static constexpr std::string_view s_DetailMarkers[] = {
		"locals:", "local variables:", "diagprints:",
		"diagnostic prints:", "registers:", "stack slots:"
	};

	const string svLower = ToLower(svText);
	size_t nDetailPos = string::npos;

	for (const std::string_view svMarker : s_DetailMarkers)
	{
		const size_t nPos = svLower.find(svMarker);

		if (nPos != string::npos && (nPos == 0 || std::isspace(static_cast<unsigned char>(svLower[nPos - 1]))))
			nDetailPos = std::min(nDetailPos, nPos);
	}

	if (nDetailPos != string::npos)
	{
		svText.resize(nDetailPos);
		svText.append("<details redacted>");
	}
}

//-----------------------------------------------------------------------------
string ScriptError_SanitizeError(const std::string_view svText)
{
	// Twice the limit: the replacements below may make the text shorter.
	string svAscii = NormalizeAscii(ScriptError_Trim(svText), SCRIPT_ERROR_MAX_ERROR_LEN * 2);

	DropDetailSections(svAscii);
	RedactQuotedValues(svAscii);

	string svResult;
	svResult.reserve(std::min(svAscii.size(), SCRIPT_ERROR_MAX_ERROR_LEN));

	for (size_t nCursor = 0; nCursor < svAscii.size() && svResult.size() < SCRIPT_ERROR_MAX_ERROR_LEN;)
	{
		if (IsAbsolutePathAt(svAscii, nCursor))
		{
			svResult.append("<path>");
			nCursor = ConsumePath(svAscii, nCursor);
			continue;
		}

		size_t nEnd = nCursor;

		if (IsUuidAt(svAscii, nCursor, nEnd))
		{
			svResult.append("<id>");
			nCursor = nEnd;
			continue;
		}

		if (IsIPv4At(svAscii, nCursor, nEnd) || IsColonAddressAt(svAscii, nCursor, nEnd))
		{
			svResult.append("<ip>");
			nCursor = nEnd;
			continue;
		}

		if (nCursor + 2 < svAscii.size() && svAscii[nCursor] == '0'
			&& (svAscii[nCursor + 1] == 'x' || svAscii[nCursor + 1] == 'X'))
		{
			nEnd = nCursor + 2;

			while (nEnd < svAscii.size() && IsHexDigit(svAscii[nEnd]))
				++nEnd;

			if (nEnd - (nCursor + 2) >= SCRIPT_ERROR_MIN_HEX_ID_DIGITS)
			{
				svResult.append("<id>");
				nCursor = nEnd;
				continue;
			}
		}

		if (IsDigit(svAscii[nCursor]))
		{
			nEnd = nCursor;

			while (nEnd < svAscii.size() && IsDigit(svAscii[nEnd]))
				++nEnd;

			if (nEnd - nCursor >= SCRIPT_ERROR_MIN_DECIMAL_ID_DIGITS)
			{
				svResult.append("<id>");
				nCursor = nEnd;
				continue;
			}
		}

		svResult.push_back(svAscii[nCursor++]);
	}

	if (svResult.size() > SCRIPT_ERROR_MAX_ERROR_LEN)
		svResult.resize(SCRIPT_ERROR_MAX_ERROR_LEN);

	return svResult.empty() ? string("unknown script error") : svResult;
}

//-----------------------------------------------------------------------------
// Purpose: function name of a call stack frame
//-----------------------------------------------------------------------------
static string SanitizeFunction(const std::string_view svText)
{
	string svFunction = NormalizeAscii(ScriptError_Trim(svText), SCRIPT_ERROR_MAX_FUNCTION_LEN);

	for (char& ch : svFunction)
	{
		if (ch == '"' || ch == '\\')
			ch = '_';
	}

	return svFunction.empty() ? string("<unknown>") : svFunction;
}

//-----------------------------------------------------------------------------
// Purpose: script path of a call stack frame, relative to 'scripts/vscripts/';
//          other absolute or parent relative paths keep only the file name
//-----------------------------------------------------------------------------
static string SanitizeSource(const std::string_view svText)
{
	static constexpr std::string_view SCRIPTS_DIR = "scripts/vscripts/";

	string svSource = NormalizeAscii(ScriptError_Trim(svText), SCRIPT_ERROR_MAX_SOURCE_LEN * 2);
	std::replace(svSource.begin(), svSource.end(), '\\', '/');

	const size_t nScriptsPos = ToLower(svSource).find(SCRIPTS_DIR);

	if (nScriptsPos != string::npos)
	{
		svSource.erase(0, nScriptsPos + SCRIPTS_DIR.size());
	}
	else
	{
		const bool bAbsolute = (svSource.size() >= 3 && std::isalpha(static_cast<unsigned char>(svSource[0]))
			&& svSource[1] == ':' && svSource[2] == '/') || ScriptError_StartsWith(svSource, "/");

		if (bAbsolute || svSource.find("../") != string::npos)
		{
			const size_t nSlash = svSource.find_last_of('/');

			if (nSlash != string::npos)
				svSource.erase(0, nSlash + 1);
		}
	}

	while (ScriptError_StartsWith(svSource, "./"))
		svSource.erase(0, 2);

	for (char& ch : svSource)
	{
		if (!(IsAlphaNumeric(ch) || ch == '_' || ch == '-' || ch == '.' || ch == '/' || ch == '@'))
			ch = '_';
	}

	if (svSource.size() > SCRIPT_ERROR_MAX_SOURCE_LEN)
		svSource.resize(SCRIPT_ERROR_MAX_SOURCE_LEN);

	return svSource.empty() ? string("<unknown>") : svSource;
}

//-----------------------------------------------------------------------------
bool ScriptError_ParseFrame(std::string_view svLine, ScriptErrorFrame_t& frame)
{
	static constexpr std::string_view FRAME_PREFIX = "*FUNCTION [";
	static constexpr std::string_view LINE_MARKER = " line [";

	svLine = ScriptError_Trim(svLine);

	if (!ScriptError_StartsWith(svLine, FRAME_PREFIX))
		return false;

	const size_t nFunctionEnd = svLine.find(']', FRAME_PREFIX.size());

	if (nFunctionEnd == std::string_view::npos)
		return false;

	const size_t nLineMarkerPos = svLine.rfind(LINE_MARKER);

	if (nLineMarkerPos == std::string_view::npos || nLineMarkerPos <= nFunctionEnd)
		return false;

	const size_t nLineStart = nLineMarkerPos + LINE_MARKER.size();
	const size_t nLineEnd = svLine.find(']', nLineStart);

	if (nLineEnd == std::string_view::npos || nLineEnd + 1 != svLine.size())
		return false;

	int nLine = 0;
	const char* const pBegin = svLine.data() + nLineStart;
	const char* const pEnd = svLine.data() + nLineEnd;
	const std::from_chars_result parsed = std::from_chars(pBegin, pEnd, nLine);

	if (parsed.ec != std::errc() || parsed.ptr != pEnd)
		return false;

	frame.m_svFunction = SanitizeFunction(svLine.substr(FRAME_PREFIX.size(), nFunctionEnd - FRAME_PREFIX.size()));
	frame.m_svSource = SanitizeSource(svLine.substr(nFunctionEnd + 1, nLineMarkerPos - nFunctionEnd - 1));
	frame.m_nLine = nLine;

	return true;
}
