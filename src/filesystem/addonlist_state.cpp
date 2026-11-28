//===========================================================================//
//
// Purpose: Parser and writer of the addon list file, addon info parser and
//          the rescan generation bookkeeping.
//
//===========================================================================//
#include "core/stdafx.h"
#include "filesystem/addonlist_state.h"

#include <charconv>
#include <fstream>
#include <system_error>

constexpr size_t ADDONLIST_MAX_FILE_SIZE = 1024 * 1024;
constexpr size_t ADDONLIST_MAX_ENTRIES = 4096;
constexpr char ADDONLIST_ROOT_KEY[] = "AddonList";

// Characters Win32 does not allow in a file name.
constexpr char ADDONLIST_FORBIDDEN_NAME_CHARS[] = "<>:\"/\\|?*";

constexpr unsigned char ASCII_FIRST_PRINTABLE = 0x20;
constexpr unsigned char ASCII_DELETE = 0x7F;

// Length of the stem of 'com1'..'com9' and 'lpt1'..'lpt9'.
constexpr size_t DOS_PORT_NAME_LEN = 4;

constexpr unsigned char UTF8_BOM[] = { 0xEF, 0xBB, 0xBF };
constexpr unsigned char UTF16LE_BOM[] = { 0xFF, 0xFE };

enum class KVToken_t
{
	END,
	VALUE,
	OPEN_BRACE,
	CLOSE_BRACE,
	INVALID,
};

struct KVTokenValue_t
{
	KVToken_t m_Type = KVToken_t::INVALID;
	string m_Value;
};

static char AddonList_LowerAscii(const char c)
{
	return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

static string AddonList_LowerName(const std::string_view svName)
{
	string svLower(svName);
	for (char& c : svLower)
		c = AddonList_LowerAscii(c);

	return svLower;
}

static bool AddonList_EqualNames(const std::string_view svLeft, const std::string_view svRight)
{
	if (svLeft.size() != svRight.size())
		return false;

	for (size_t i = 0; i < svLeft.size(); ++i)
	{
		if (AddonList_LowerAscii(svLeft[i]) != AddonList_LowerAscii(svRight[i]))
			return false;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Tokenizer for the KeyValues subset used by addon files: quoted values with
// the escapes \\ \" \n \r \t, bare tokens, '//' line comments and braces.
//-----------------------------------------------------------------------------
class CKVTokenizer
{
public:
	CKVTokenizer(const std::string_view svContents, const bool bMultilineValues)
		: m_Contents(svContents), m_bMultilineValues(bMultilineValues) {}

	KVTokenValue_t Next()
	{
		SkipWhitespaceAndComments();

		if (m_nPosition == m_Contents.size())
			return { KVToken_t::END, {} };

		const char c = m_Contents[m_nPosition++];

		if (c == '{')
			return { KVToken_t::OPEN_BRACE, {} };
		if (c == '}')
			return { KVToken_t::CLOSE_BRACE, {} };
		if (c == '"')
			return ParseQuotedValue();

		string svValue(1, c);

		while (m_nPosition < m_Contents.size())
		{
			const char cNext = m_Contents[m_nPosition];

			if (isspace(static_cast<unsigned char>(cNext)) || cNext == '{' || cNext == '}')
				break;
			if (cNext == '/' && m_nPosition + 1 < m_Contents.size() && m_Contents[m_nPosition + 1] == '/')
				break;

			svValue.push_back(cNext);
			++m_nPosition;
		}

		return { KVToken_t::VALUE, std::move(svValue) };
	}

private:
	void SkipWhitespaceAndComments()
	{
		for (;;)
		{
			while (m_nPosition < m_Contents.size() && isspace(static_cast<unsigned char>(m_Contents[m_nPosition])))
				++m_nPosition;

			if (m_nPosition + 1 >= m_Contents.size() || m_Contents[m_nPosition] != '/' || m_Contents[m_nPosition + 1] != '/')
				return;

			m_nPosition += 2;
			while (m_nPosition < m_Contents.size() && m_Contents[m_nPosition] != '\n')
				++m_nPosition;
		}
	}

	KVTokenValue_t ParseQuotedValue()
	{
		string svValue;

		while (m_nPosition < m_Contents.size())
		{
			const char c = m_Contents[m_nPosition++];

			if (c == '"')
				return { KVToken_t::VALUE, std::move(svValue) };

			if (c == '\0' || (!m_bMultilineValues && (c == '\r' || c == '\n')))
				return { KVToken_t::INVALID, {} };

			if (c != '\\')
			{
				svValue.push_back(c);
				continue;
			}

			if (m_nPosition == m_Contents.size())
				return { KVToken_t::INVALID, {} };

			const char cEscaped = m_Contents[m_nPosition++];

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

		return { KVToken_t::INVALID, {} };
	}

	std::string_view m_Contents;
	size_t m_nPosition = 0;
	bool m_bMultilineValues;
};

static bool AddonList_ParseEnabledValue(const std::string_view svValue, bool& bEnabled)
{
	int nValue = 0;
	const std::from_chars_result result = std::from_chars(svValue.data(), svValue.data() + svValue.size(), nValue);

	if (result.ec != std::errc{} || result.ptr != svValue.data() + svValue.size())
		return false;

	bEnabled = nValue != 0;
	return true;
}

static size_t AddonList_FindEntry(const vector<AddonListEntry_t>& vecEntries, const std::string_view svName)
{
	for (size_t i = 0; i < vecEntries.size(); ++i)
	{
		if (AddonList_EqualNames(vecEntries[i].m_Name, svName))
			return i;
	}

	return SIZE_MAX;
}

//-----------------------------------------------------------------------------
// Purpose: parses the contents of an addon list file
//-----------------------------------------------------------------------------
bool AddonList_Parse(std::string_view svContents, vector<AddonListEntry_t>& vecEntries)
{
	if (svContents.empty() || svContents.size() > ADDONLIST_MAX_FILE_SIZE)
		return false;

	CKVTokenizer tokenizer(svContents, false);

	const KVTokenValue_t root = tokenizer.Next();
	if (root.m_Type != KVToken_t::VALUE || !AddonList_EqualNames(root.m_Value, ADDONLIST_ROOT_KEY)
		|| tokenizer.Next().m_Type != KVToken_t::OPEN_BRACE)
	{
		return false;
	}

	vector<AddonListEntry_t> vecParsed;
	unordered_map<string, size_t> indices;

	for (;;)
	{
		KVTokenValue_t name = tokenizer.Next();

		if (name.m_Type == KVToken_t::CLOSE_BRACE)
			break;

		if (name.m_Type != KVToken_t::VALUE || !AddonList_IsSafeName(name.m_Value))
			return false;

		const KVTokenValue_t value = tokenizer.Next();
		bool bEnabled = false;

		if (value.m_Type != KVToken_t::VALUE || !AddonList_ParseEnabledValue(value.m_Value, bEnabled))
			return false;

		const auto existing = indices.find(AddonList_LowerName(name.m_Value));
		if (existing != indices.end())
		{
			vecParsed[existing->second] = { std::move(name.m_Value), bEnabled };
			continue;
		}

		if (vecParsed.size() == ADDONLIST_MAX_ENTRIES)
			return false;

		indices.emplace(AddonList_LowerName(name.m_Value), vecParsed.size());
		vecParsed.push_back({ std::move(name.m_Value), bEnabled });
	}

	if (tokenizer.Next().m_Type != KVToken_t::END)
		return false;

	vecEntries = std::move(vecParsed);
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: loads an addon list file
//-----------------------------------------------------------------------------
AddonListLoad_t AddonList_Load(const std::filesystem::path& listFile, vector<AddonListEntry_t>& vecEntries)
{
	std::error_code error;
	const std::filesystem::file_status status = std::filesystem::status(listFile, error);

	if (status.type() == std::filesystem::file_type::not_found)
		return AddonListLoad_t::MISSING;

	if (error || status.type() != std::filesystem::file_type::regular)
		return AddonListLoad_t::INVALID;

	const uint64 nFileSize = std::filesystem::file_size(listFile, error);
	if (error || !nFileSize || nFileSize > ADDONLIST_MAX_FILE_SIZE)
		return AddonListLoad_t::INVALID;

	string svContents(static_cast<size_t>(nFileSize), '\0');
	ifstream file(listFile, std::ios::binary);

	if (!file.read(svContents.data(), static_cast<std::streamsize>(svContents.size())))
		return AddonListLoad_t::INVALID;

	return AddonList_Parse(svContents, vecEntries) ? AddonListLoad_t::LOADED : AddonListLoad_t::INVALID;
}

//-----------------------------------------------------------------------------
// Purpose: formats an addon list file
//-----------------------------------------------------------------------------
string AddonList_Serialize(const vector<AddonListEntry_t>& vecEntries)
{
	string svText = "\"";
	svText += ADDONLIST_ROOT_KEY;
	svText += "\"\n{\n";

	for (const AddonListEntry_t& entry : vecEntries)
	{
		svText += "\t\"";
		svText += entry.m_Name;
		svText += "\"\t\t\"";
		svText += entry.m_bEnabled ? '1' : '0';
		svText += "\"\n";
	}

	svText += "}\n";
	return svText;
}

//-----------------------------------------------------------------------------
// Purpose: writes an addon list file, or deletes it when the list is empty
//-----------------------------------------------------------------------------
bool AddonList_Save(const std::filesystem::path& listFile, const vector<AddonListEntry_t>& vecEntries)
{
	std::error_code error;

	if (vecEntries.empty())
	{
		std::filesystem::remove(listFile, error);
		return !error;
	}

	for (const AddonListEntry_t& entry : vecEntries)
	{
		if (!AddonList_IsSafeName(entry.m_Name))
			return false;
	}

	const string svText = AddonList_Serialize(vecEntries);

	// Written to a temporary file first so a reader never sees a partial list.
	std::filesystem::path temporary = listFile;
	temporary += ".tmp";
	{
		ofstream file(temporary, std::ios::binary | std::ios::trunc);
		if (!file)
			return false;

		file.write(svText.data(), static_cast<std::streamsize>(svText.size()));
		file.flush();

		if (!file.good())
		{
			file.close();
			std::filesystem::remove(temporary, error);
			return false;
		}
	}

	if (MoveFileExW(temporary.c_str(), listFile.c_str(), MOVEFILE_REPLACE_EXISTING))
		return true;

	std::filesystem::remove(temporary, error);
	return false;
}

//-----------------------------------------------------------------------------
// Purpose: makes the list match the installed addons
//-----------------------------------------------------------------------------
bool AddonList_Reconcile(vector<AddonListEntry_t>& vecEntries, const vector<string>& vecInstalled)
{
	bool bChanged = false;

	for (const string& svName : vecInstalled)
	{
		if (AddonList_FindEntry(vecEntries, svName) != SIZE_MAX || vecEntries.size() == ADDONLIST_MAX_ENTRIES)
			continue;

		vecEntries.push_back({ svName, true });
		bChanged = true;
	}

	for (size_t i = vecEntries.size(); i-- > 0;)
	{
		bool bInstalled = false;

		for (const string& svName : vecInstalled)
		{
			if (AddonList_EqualNames(vecEntries[i].m_Name, svName))
			{
				bInstalled = true;
				break;
			}
		}

		if (!bInstalled)
		{
			vecEntries.erase(vecEntries.begin() + static_cast<ptrdiff_t>(i));
			bChanged = true;
		}
	}

	return bChanged;
}

bool AddonList_IsEnabled(const vector<AddonListEntry_t>& vecEntries, std::string_view svName)
{
	const size_t nIndex = AddonList_FindEntry(vecEntries, svName);
	return nIndex != SIZE_MAX && vecEntries[nIndex].m_bEnabled;
}

//-----------------------------------------------------------------------------
// Purpose: tells whether a name is one unaliased path component
//-----------------------------------------------------------------------------
bool AddonList_IsSafeName(std::string_view svName)
{
	if (svName.empty() || svName == "." || svName == ".."
		|| svName.back() == '.' || svName.back() == ' '
		|| svName.find_first_of(ADDONLIST_FORBIDDEN_NAME_CHARS) != std::string_view::npos)
	{
		return false;
	}

	for (const unsigned char c : svName)
	{
		if (c < ASCII_FIRST_PRINTABLE || c == ASCII_DELETE)
			return false;
	}

	// Win32 resolves a device name with any extension to the device.
	const string svStem = AddonList_LowerName(svName.substr(0, svName.find('.')));

	if (svStem == "con" || svStem == "prn" || svStem == "aux" || svStem == "nul")
		return false;

	const bool bPortName = svStem.size() == DOS_PORT_NAME_LEN
		&& (svStem.compare(0, DOS_PORT_NAME_LEN - 1, "com") == 0 || svStem.compare(0, DOS_PORT_NAME_LEN - 1, "lpt") == 0)
		&& svStem.back() >= '1' && svStem.back() <= '9';

	return !bPortName;
}

//-----------------------------------------------------------------------------
// Purpose: parses an addon info file into its key/value pairs
//-----------------------------------------------------------------------------
bool AddonInfo_Parse(std::string_view svContents, vector<pair<string, string>>& vecPairs)
{
	if (svContents.empty() || svContents.size() > ADDONLIST_MAX_FILE_SIZE)
		return false;

	string svConverted;

	if (svContents.size() >= sizeof(UTF16LE_BOM) && memcmp(svContents.data(), UTF16LE_BOM, sizeof(UTF16LE_BOM)) == 0)
	{
		const wchar_t* const pwszText = reinterpret_cast<const wchar_t*>(svContents.data() + sizeof(UTF16LE_BOM));
		const int nWideLen = static_cast<int>((svContents.size() - sizeof(UTF16LE_BOM)) / sizeof(wchar_t));

		const int nUtf8Len = WideCharToMultiByte(CP_UTF8, 0, pwszText, nWideLen, nullptr, 0, nullptr, nullptr);
		if (nUtf8Len <= 0)
			return false;

		svConverted.resize(static_cast<size_t>(nUtf8Len));
		WideCharToMultiByte(CP_UTF8, 0, pwszText, nWideLen, svConverted.data(), nUtf8Len, nullptr, nullptr);
		svContents = svConverted;
	}
	else if (svContents.size() >= sizeof(UTF8_BOM) && memcmp(svContents.data(), UTF8_BOM, sizeof(UTF8_BOM)) == 0)
	{
		svContents.remove_prefix(sizeof(UTF8_BOM));
	}

	CKVTokenizer tokenizer(svContents, true);

	if (tokenizer.Next().m_Type != KVToken_t::VALUE || tokenizer.Next().m_Type != KVToken_t::OPEN_BRACE)
		return false;

	vector<pair<string, string>> vecParsed;

	for (;;)
	{
		KVTokenValue_t key = tokenizer.Next();

		if (key.m_Type == KVToken_t::CLOSE_BRACE)
			break;

		if (key.m_Type != KVToken_t::VALUE)
			return false;

		KVTokenValue_t value = tokenizer.Next();

		if (value.m_Type == KVToken_t::VALUE)
		{
			vecParsed.emplace_back(std::move(key.m_Value), std::move(value.m_Value));
			continue;
		}

		if (value.m_Type != KVToken_t::OPEN_BRACE)
			return false;

		// A nested block is not part of the flat info; skip to its end.
		for (size_t nDepth = 1; nDepth > 0;)
		{
			const KVToken_t nested = tokenizer.Next().m_Type;

			if (nested == KVToken_t::OPEN_BRACE)
				++nDepth;
			else if (nested == KVToken_t::CLOSE_BRACE)
				--nDepth;
			else if (nested != KVToken_t::VALUE)
				return false;
		}
	}

	vecPairs = std::move(vecParsed);
	return true;
}

void CAddonRescanState::BeginSearchPathUpdate()
{
	++m_nUpdateDepth;
	RequestRescan();
}

AddonSearchPathUpdateEnd_t CAddonRescanState::EndSearchPathUpdate()
{
	if (!m_nUpdateDepth)
		return AddonSearchPathUpdateEnd_t::UNMATCHED;

	if (--m_nUpdateDepth)
		return AddonSearchPathUpdateEnd_t::NESTED;

	RequestRescan();
	return AddonSearchPathUpdateEnd_t::OUTERMOST;
}
