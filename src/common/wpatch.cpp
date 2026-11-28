//=============================================================================//
//
// Purpose: Data-driven byte patches for the game's modules ('.wpatch' files).
//
//=============================================================================//
#include "core/stdafx.h"
#include <algorithm>
#include "launcher/launcher.h"
#include "common/wpatch.h"

// Patch file, relative to the game root.
static const wchar_t* const WPATCH_FILE = L"\\r1delta\\r1delta.wpatch";

// Characters that separate the fields of a patch line.
constexpr char WPATCH_FIELD_SEPARATOR = ',';
constexpr char WPATCH_COMMENT_PREFIX = ';';

// Fields of a patch line: module, section, RVA, original, replacement.
constexpr size_t WPATCH_FIELD_COUNT = 5;

struct WPatchEntry_t
{
	string m_ModuleName;
	string m_SectionName; // As in the section table, with the leading dot.
	uint64 m_nRVA;
	vector<uint8> m_Original;
	vector<uint8> m_Replacement;
	int m_nLine;
};

//-----------------------------------------------------------------------------
// Purpose: removes leading and trailing white space
//-----------------------------------------------------------------------------
static std::string_view WPatch_Trim(std::string_view svText)
{
	while (!svText.empty() && isspace(static_cast<unsigned char>(svText.front())))
		svText.remove_prefix(1);
	while (!svText.empty() && isspace(static_cast<unsigned char>(svText.back())))
		svText.remove_suffix(1);

	return svText;
}

//-----------------------------------------------------------------------------
// Purpose: reads one or two hex digits as a byte
//-----------------------------------------------------------------------------
static bool WPatch_ParseHexByte(const std::string_view svDigits, uint8& nByte)
{
	if (svDigits.empty() || svDigits.size() > 2)
		return false;

	unsigned int nValue = 0;

	for (const char c : svDigits)
	{
		if (!isxdigit(static_cast<unsigned char>(c)))
			return false;

		const unsigned int nDigit = isdigit(static_cast<unsigned char>(c))
			? c - '0'
			: tolower(static_cast<unsigned char>(c)) - 'a' + 10;

		nValue = (nValue << 4) | nDigit;
	}

	nByte = static_cast<uint8>(nValue);
	return true;
}

//-----------------------------------------------------------------------------
// Purpose: reads a byte field: a quoted string with \xNN escapes, or hex
//          bytes separated by spaces
//-----------------------------------------------------------------------------
static bool WPatch_ParseBytes(std::string_view svField, vector<uint8>& vBytes)
{
	svField = WPatch_Trim(svField);

	if (svField.size() >= 2 && svField.front() == '"' && svField.back() == '"')
	{
		svField = svField.substr(1, svField.size() - 2);

		for (size_t i = 0; i < svField.size(); i++)
		{
			if (svField[i] == '\\' && i + 1 < svField.size() && svField[i + 1] == 'x')
			{
				uint8 nByte;

				if (i + 4 > svField.size() || !WPatch_ParseHexByte(svField.substr(i + 2, 2), nByte))
					return false;

				vBytes.push_back(nByte);
				i += 3; // The 'x' and both digits.
			}
			else
			{
				vBytes.push_back(static_cast<uint8>(svField[i]));
			}
		}

		return !vBytes.empty();
	}

	while (!svField.empty())
	{
		const size_t nEnd = svField.find_first_of(" \t");
		uint8 nByte;

		if (!WPatch_ParseHexByte(svField.substr(0, nEnd), nByte))
			return false;

		vBytes.push_back(nByte);
		svField = (nEnd == std::string_view::npos) ? std::string_view() : WPatch_Trim(svField.substr(nEnd));
	}

	return !vBytes.empty();
}

//-----------------------------------------------------------------------------
// Purpose: reads an RVA field (hex, with or without '0x')
//-----------------------------------------------------------------------------
static bool WPatch_ParseRVA(const std::string_view svField, uint64& nRVA)
{
	const string svNumber(WPatch_Trim(svField));

	if (svNumber.empty())
		return false;

	char* pEnd = nullptr;
	nRVA = strtoull(svNumber.c_str(), &pEnd, 16);

	return *pEnd == '\0';
}

//-----------------------------------------------------------------------------
// Purpose: reads one patch line
// Output : false if the line is not a well-formed patch
//-----------------------------------------------------------------------------
static bool WPatch_ParseLine(std::string_view svLine, WPatchEntry_t& entry)
{
	std::string_view svFields[WPATCH_FIELD_COUNT];

	for (size_t i = 0; i < WPATCH_FIELD_COUNT - 1; i++)
	{
		const size_t nSeparator = svLine.find(WPATCH_FIELD_SEPARATOR);

		if (nSeparator == std::string_view::npos)
			return false;

		svFields[i] = WPatch_Trim(svLine.substr(0, nSeparator));
		svLine.remove_prefix(nSeparator + 1);
	}

	svFields[WPATCH_FIELD_COUNT - 1] = svLine;

	if (svFields[0].empty() || svFields[1].empty())
		return false;

	entry.m_ModuleName = svFields[0];
	entry.m_SectionName = ".";
	entry.m_SectionName += svFields[1];

	return WPatch_ParseRVA(svFields[2], entry.m_nRVA)
		&& WPatch_ParseBytes(svFields[3], entry.m_Original)
		&& WPatch_ParseBytes(svFields[4], entry.m_Replacement);
}

//-----------------------------------------------------------------------------
// Purpose: reads the patch file
//-----------------------------------------------------------------------------
static vector<WPatchEntry_t> WPatch_Load()
{
	vector<WPatchEntry_t> vEntries;
	const wstring svPath = Launcher_GetRootDir() + WPATCH_FILE;

	FILE* pFile = nullptr;

	if (_wfopen_s(&pFile, svPath.c_str(), L"rb") != 0 || !pFile)
	{
		Error(eDLL_T::COMMON, SDK_FATAL_EXIT_CODE, "Failed to open patch file \"%ls\"\n", svPath.c_str());
		return vEntries;
	}

	string svContent;
	char szChunk[4096];

	for (size_t nRead; (nRead = fread(szChunk, 1, sizeof(szChunk), pFile)) != 0;)
		svContent.append(szChunk, nRead);

	fclose(pFile);

	std::string_view svRest = svContent;
	int nLine = 0;

	while (!svRest.empty())
	{
		const size_t nEnd = svRest.find('\n');
		const std::string_view svLine = WPatch_Trim(svRest.substr(0, nEnd));

		svRest = (nEnd == std::string_view::npos) ? std::string_view() : svRest.substr(nEnd + 1);
		nLine++;

		if (svLine.empty() || svLine.front() == WPATCH_COMMENT_PREFIX)
			continue;

		WPatchEntry_t entry;
		entry.m_nLine = nLine;

		if (!WPatch_ParseLine(svLine, entry))
		{
			Warning(eDLL_T::COMMON, "%ls(%d): malformed patch line; skipped\n", svPath.c_str(), nLine);
			continue;
		}

		vEntries.push_back(std::move(entry));
	}

	return vEntries;
}

//-----------------------------------------------------------------------------
// Purpose: compares an entry's module name with a loader base name
//-----------------------------------------------------------------------------
static bool WPatch_IsForModule(const WPatchEntry_t& entry, const wchar_t* const pwszBaseName, const size_t nNameLen)
{
	if (entry.m_ModuleName.size() != nNameLen)
		return false;

	for (size_t i = 0; i < nNameLen; i++)
	{
		// Module names in patch files are ASCII.
		if (towlower(pwszBaseName[i]) != static_cast<wint_t>(tolower(static_cast<unsigned char>(entry.m_ModuleName[i]))))
			return false;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: checks that a patch lies inside the section its entry names
//-----------------------------------------------------------------------------
static bool WPatch_IsInsideSection(const WPatchEntry_t& entry, const uint64 pModuleBase)
{
	const IMAGE_NT_HEADERS64* const pNTHeaders = CModule::GetNTHeaders(pModuleBase);
	const IMAGE_SECTION_HEADER* const pSections = IMAGE_FIRST_SECTION(pNTHeaders);
	const uint64 nPatchEnd = entry.m_nRVA + std::max(entry.m_Original.size(), entry.m_Replacement.size());

	if (entry.m_SectionName.size() > IMAGE_SIZEOF_SHORT_NAME)
		return false;

	for (WORD i = 0; i < pNTHeaders->FileHeader.NumberOfSections; i++)
	{
		const IMAGE_SECTION_HEADER& section = pSections[i];

		// Section names are padded with zeros and have no terminator when
		// they fill the field.
		char szName[IMAGE_SIZEOF_SHORT_NAME + 1] = {};
		memcpy(szName, section.Name, IMAGE_SIZEOF_SHORT_NAME);

		if (entry.m_SectionName != szName)
			continue;

		const uint64 nSectionEnd = uint64(section.VirtualAddress) + section.Misc.VirtualSize;
		return entry.m_nRVA >= section.VirtualAddress && nPatchEnd <= nSectionEnd;
	}

	return false;
}

//-----------------------------------------------------------------------------
// Purpose: applies the patch file's entries for a module that just got mapped
// Input  : *pwszBaseName - base file name, not null terminated
//          nNameLen      - length in characters
//          pModuleBase   - address the module is mapped at
//-----------------------------------------------------------------------------
void WPatch_ApplyToModule(const wchar_t* const pwszBaseName, const size_t nNameLen, const uint64 pModuleBase)
{
	static const vector<WPatchEntry_t> s_vEntries = WPatch_Load();
	int nApplied = 0;

	for (const WPatchEntry_t& entry : s_vEntries)
	{
		if (!WPatch_IsForModule(entry, pwszBaseName, nNameLen))
			continue;

		if (!WPatch_IsInsideSection(entry, pModuleBase))
		{
			Warning(eDLL_T::COMMON, "r1delta.wpatch(%d): %s+0x%llX is not inside section '%s'; patch skipped\n",
				entry.m_nLine, entry.m_ModuleName.c_str(), entry.m_nRVA, entry.m_SectionName.c_str());
			continue;
		}

		const CMemory target(pModuleBase + entry.m_nRVA);

		if (memcmp(target.RCast<const void*>(), entry.m_Original.data(), entry.m_Original.size()) != 0)
		{
			Warning(eDLL_T::COMMON, "r1delta.wpatch(%d): original bytes do not match at %s+0x%llX; patch skipped\n",
				entry.m_nLine, entry.m_ModuleName.c_str(), entry.m_nRVA);
			continue;
		}

		target.Patch(entry.m_Replacement);
		nApplied++;
	}

	if (nApplied)
	{
		DevMsg(eDLL_T::COMMON, "Applied %d patch file entries to %.*ls\n", nApplied, static_cast<int>(nNameLen), pwszBaseName);
	}
}
