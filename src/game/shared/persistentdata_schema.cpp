//=============================================================================//
//
// Purpose: Persistent data schema validator. Engine-free.
//
//=============================================================================//
#include "game/shared/persistentdata_schema.h"
#include "game/shared/persistentdata_store.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <regex>
#include <vector>

// Longest dotted base name ('a.b.c' without indices) a key may resolve to.
constexpr size_t PDATA_SCHEMA_MAX_BASE_LENGTH = 254;

// 'gen' is the player's generation, 0 to 9.
constexpr int PDATA_SCHEMA_MAX_GEN = 9;

//-----------------------------------------------------------------------------
// Purpose: parses the schema script
//-----------------------------------------------------------------------------
CPersistentDataSchema CPersistentDataSchema::Parse(const std::string& svCode)
{
	CPersistentDataSchema schema;

	// AddPersistenceArray("name", "enumName" | N)
	{
		const std::regex pattern(R"foo(AddPersistenceArray\("([^"]+)",\s*(?:"([^"]+)"|(\d+))\))foo");
		std::smatch matches;
		std::string::const_iterator itStart(svCode.cbegin());

		while (std::regex_search(itStart, svCode.cend(), matches, pattern))
		{
			if (matches[2].matched)
				schema.m_Arrays[matches[1].str()] = matches[2].str();
			else
				schema.m_Arrays[matches[1].str()] = std::stoi(matches[3].str());

			itStart = matches.suffix().first;
		}
	}

	// ::Enum <- { a = 0, ["b"] = 1 }
	{
		const std::regex blockPattern(R"foo(::(\w+)\s*<-\s*\{([^}]+)\})foo");
		const std::regex valuePattern(R"foo((?:\["([^"]+)"\]|(\w+))\s*=\s*(\d+))foo");
		std::smatch blockMatches;
		std::string::const_iterator itStart(svCode.cbegin());

		while (std::regex_search(itStart, svCode.cend(), blockMatches, blockPattern))
		{
			const std::string svBody = blockMatches[2].str();
			std::smatch valueMatches;
			std::string::const_iterator itValue(svBody.cbegin());

			EnumValues_t values;
			while (std::regex_search(itValue, svBody.cend(), valueMatches, valuePattern))
			{
				const std::string svName = valueMatches[1].matched ? valueMatches[1].str() : valueMatches[2].str();
				values[svName] = std::stoi(valueMatches[3].str());
				itValue = valueMatches.suffix().first;
			}

			if (!values.empty())
				schema.m_Enums[blockMatches[1].str()] = std::move(values);

			itStart = blockMatches.suffix().first;
		}
	}

	// AddPersistenceEnum("name", Enum)
	{
		const std::regex pattern(R"foo(AddPersistenceEnum\("([^"]+)",\s*(\w+)\))foo");
		std::smatch matches;
		std::string::const_iterator itStart(svCode.cbegin());

		while (std::regex_search(itStart, svCode.cend(), matches, pattern))
		{
			const auto it = schema.m_Enums.find(matches[2].str());
			if (it != schema.m_Enums.end())
			{
				EnumValues_t copy = it->second;
				schema.m_Enums[matches[1].str()] = std::move(copy);
			}

			itStart = matches.suffix().first;
		}
	}

	// AddPersistenceKey("name", "bool|int|float|string|<enum>")
	{
		const std::regex pattern(R"foo(AddPersistenceKey\("([^"]+)",\s*"([^"]+)"\))foo");
		std::smatch matches;
		std::string::const_iterator itStart(svCode.cbegin());

		while (std::regex_search(itStart, svCode.cend(), matches, pattern))
		{
			const std::string svType = matches[2].str();
			SchemaType_t type;

			if (svType == "bool")
				type.m_Type = Type_e::Bool;
			else if (svType == "int")
				type.m_Type = Type_e::Int;
			else if (svType == "float")
				type.m_Type = Type_e::Float;
			else if (svType == "string")
				type.m_Type = Type_e::String;
			else
			{
				type.m_Type = Type_e::Enum;
				type.m_EnumName = svType;
			}

			schema.m_Keys[matches[1].str()] = std::move(type);
			itStart = matches.suffix().first;
		}
	}

	return schema;
}

//-----------------------------------------------------------------------------
// Purpose: splits a key at its dots
//-----------------------------------------------------------------------------
static std::vector<std::string> PData_SplitOnDot(std::string_view svKey)
{
	std::vector<std::string> parts;
	size_t nStart = 0;

	for (;;)
	{
		const size_t nDot = svKey.find('.', nStart);
		if (nDot == std::string_view::npos)
		{
			parts.emplace_back(svKey.substr(nStart));
			break;
		}

		parts.emplace_back(svKey.substr(nStart, nDot - nStart));
		nStart = nDot + 1;
	}

	return parts;
}

//-----------------------------------------------------------------------------
// Purpose: appends a segment's bracket-free names to the base name and checks
//          every '[index]' of the segment against the array it follows
//-----------------------------------------------------------------------------
bool CPersistentDataSchema::ProcessSegmentForArrays(std::string& svCurrentBase, const std::string& svSegment) const
{
	size_t nOffset = 0;

	for (;;)
	{
		const size_t nBracketStart = svSegment.find('[', nOffset);
		if (nBracketStart == std::string::npos)
		{
			const std::string svRemainder = svSegment.substr(nOffset);
			if (!svRemainder.empty())
			{
				if (!svCurrentBase.empty())
					svCurrentBase.push_back('.');
				svCurrentBase.append(svRemainder);
			}
			break;
		}

		const std::string svArrayName = svSegment.substr(nOffset, nBracketStart - nOffset);
		if (!svArrayName.empty())
		{
			if (!svCurrentBase.empty())
				svCurrentBase.push_back('.');
			svCurrentBase.append(svArrayName);
		}

		const size_t nBracketEnd = svSegment.find(']', nBracketStart);
		if (nBracketEnd == std::string::npos)
			return false;

		const std::string svIndex = svSegment.substr(nBracketStart + 1, nBracketEnd - (nBracketStart + 1));
		if (!ValidateArrayAccess(svCurrentBase, svIndex))
			return false;

		nOffset = nBracketEnd + 1;
	}

	return true;
}

//-----------------------------------------------------------------------------
// Purpose: checks every '[index]' of a key against its array definition
//-----------------------------------------------------------------------------
bool CPersistentDataSchema::ValidateArrayIndices(std::string_view svKey, std::string* pBadIndex, std::string* pBadArray) const
{
	if (svKey.find('[') == std::string_view::npos)
		return true;

	std::string svBase;
	const auto appendBase = [&](std::string_view svComponent)
	{
		const size_t nSeparator = svBase.empty() ? 0 : 1;
		if (svBase.size() + nSeparator + svComponent.size() >= PDATA_SCHEMA_MAX_BASE_LENGTH)
			return false;
		if (nSeparator)
			svBase.push_back('.');
		svBase.append(svComponent);
		return true;
	};

	size_t nSegmentStart = 0;
	while (nSegmentStart < svKey.size())
	{
		const size_t nNextDot = svKey.find('.', nSegmentStart);
		const size_t nSegmentEnd = nNextDot == std::string_view::npos ? svKey.size() : nNextDot;
		const size_t nBracket = svKey.find('[', nSegmentStart);
		const bool bHasIndex = nBracket != std::string_view::npos && nBracket < nSegmentEnd;

		if (nSegmentStart == nSegmentEnd)
			return false;

		if (!bHasIndex)
		{
			if (!appendBase(svKey.substr(nSegmentStart, nSegmentEnd - nSegmentStart)))
				return false;
		}
		else
		{
			if (nBracket == nSegmentStart)
				return false;
			if (!appendBase(svKey.substr(nSegmentStart, nBracket - nSegmentStart)))
				return false;

			size_t nCursor = nBracket;
			while (nCursor < nSegmentEnd)
			{
				if (svKey[nCursor] != '[')
					return false;

				const size_t nBracketEnd = svKey.find(']', nCursor);
				if (nBracketEnd == std::string_view::npos || nBracketEnd >= nSegmentEnd)
					return false;

				const std::string_view svIndex = svKey.substr(nCursor + 1, nBracketEnd - nCursor - 1);
				if (!ValidateArrayAccess(svBase, svIndex))
				{
					if (pBadIndex)
						pBadIndex->assign(svIndex);
					if (pBadArray)
						*pBadArray = svBase;
					return false;
				}

				nCursor = nBracketEnd + 1;
			}
		}

		if (nSegmentEnd == svKey.size())
			return true;

		nSegmentStart = nSegmentEnd + 1;
	}

	return false;
}

//-----------------------------------------------------------------------------
// Purpose: validates a key and its value against the schema
//-----------------------------------------------------------------------------
bool CPersistentDataSchema::IsValid(std::string_view svKey, std::string_view svValue) const
{
	if (!ValidateArrayIndices(svKey))
		return false;

	std::string svBaseKey;
	svBaseKey.reserve(svKey.size());

	for (const std::string& svSegment : PData_SplitOnDot(svKey))
	{
		if (!ProcessSegmentForArrays(svBaseKey, svSegment))
			return false;
	}

	const SchemaType_t type = GetKeyType(svBaseKey);
	if (type.m_Type == Type_e::Invalid)
		return false;

	if (svKey == "gen" && type.m_Type == Type_e::Int)
	{
		int nGen = 0;
		const std::from_chars_result res = std::from_chars(svValue.data(), svValue.data() + svValue.size(), nGen);
		if (res.ec == std::errc::invalid_argument || res.ec == std::errc::result_out_of_range)
			return false;
		if (nGen < 0 || nGen > PDATA_SCHEMA_MAX_GEN)
			return false;
	}

	// Weapon rules for loadouts. The former mp_weapon_mega1..4 names are
	// migrated to the real weapon names before they reach this point.
	switch (PersistentDataStore::JudgeLoadoutValue(svKey, svValue))
	{
	case PersistentDataStore::LoadoutVerdict::Accept:
		return true;
	case PersistentDataStore::LoadoutVerdict::Reject:
		return false;
	case PersistentDataStore::LoadoutVerdict::Neutral:
		break;
	}

	switch (type.m_Type)
	{
	case Type_e::Bool:
		return svValue == "0" || svValue == "1" || svValue == "true" || svValue == "false";

	case Type_e::Int:
	{
		if (svValue.empty())
			return false;
		const size_t nStart = svValue[0] == '-' ? 1 : 0;
		if (nStart == svValue.size())
			return false;
		for (size_t i = nStart; i < svValue.size(); i++)
		{
			if (!std::isdigit(static_cast<unsigned char>(svValue[i])))
				return false;
		}
		return true;
	}

	case Type_e::Float:
	{
		float flValue = 0.0f;
		const std::from_chars_result res = std::from_chars(svValue.data(), svValue.data() + svValue.size(), flValue);
		return res.ec != std::errc::invalid_argument && res.ec != std::errc::result_out_of_range;
	}

	case Type_e::String:
		return true;

	case Type_e::Enum:
		return IsValidEnumValue(type.m_EnumName, svValue);

	default:
		return false;
	}
}

//-----------------------------------------------------------------------------
// Purpose: enum member names compare case-insensitively; 'pdata_null' is
//          valid for every enum
//-----------------------------------------------------------------------------
bool CPersistentDataSchema::IsValidEnumValue(std::string_view svEnumName, std::string_view svValue) const
{
	const auto it = m_Enums.find(svEnumName);
	if (it == m_Enums.end())
		return false;

	if (svValue == "pdata_null")
		return true;

	for (const auto& [svMember, nValue] : it->second)
	{
		(void)nValue;
		if (svMember.size() != svValue.size())
			continue;

		bool bEqual = true;
		for (size_t i = 0; i < svValue.size(); ++i)
		{
			if (std::tolower(static_cast<unsigned char>(svValue[i])) != std::tolower(static_cast<unsigned char>(svMember[i])))
			{
				bEqual = false;
				break;
			}
		}

		if (bEqual)
			return true;
	}

	return false;
}

//-----------------------------------------------------------------------------
// Purpose: type of a key with its indices removed
//-----------------------------------------------------------------------------
CPersistentDataSchema::SchemaType_t CPersistentDataSchema::GetKeyType(std::string_view svKey) const
{
	std::string svBaseKey;
	size_t nPos = 0;

	while (nPos < svKey.length())
	{
		const size_t nBracketStart = svKey.find('[', nPos);
		if (nBracketStart == std::string_view::npos)
		{
			svBaseKey += svKey.substr(nPos);
			break;
		}

		svBaseKey += svKey.substr(nPos, nBracketStart - nPos);

		const size_t nBracketEnd = svKey.find(']', nBracketStart);
		if (nBracketEnd == std::string_view::npos)
			return SchemaType_t{};

		nPos = nBracketEnd + 1;

		if (nPos < svKey.length() && svKey[nPos] != '.')
			svBaseKey += '.';
	}

	const auto it = m_Keys.find(svBaseKey);
	return it != m_Keys.end() ? it->second : SchemaType_t{};
}

//-----------------------------------------------------------------------------
// Purpose: checks one index of an array: numeric within the fixed size or
//          the enum's largest value, or an enum member name
//-----------------------------------------------------------------------------
bool CPersistentDataSchema::ValidateArrayAccess(std::string_view svArrayName, std::string_view svIndex) const
{
	const auto it = m_Arrays.find(svArrayName);
	if (it == m_Arrays.end())
		return false;

	const auto isNumeric = [](std::string_view svValue)
	{
		return !svValue.empty() && std::all_of(svValue.begin(), svValue.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
	};

	const auto parseIndex = [](std::string_view svValue, int& nOut)
	{
		const std::from_chars_result res = std::from_chars(svValue.data(), svValue.data() + svValue.size(), nOut);
		return res.ec == std::errc() && res.ptr == svValue.data() + svValue.size();
	};

	if (std::holds_alternative<std::string>(it->second))
	{
		const std::string& svEnumName = std::get<std::string>(it->second);
		const auto itEnum = m_Enums.find(svEnumName);
		if (itEnum == m_Enums.end())
			return false;

		if (isNumeric(svIndex))
		{
			int nIndex = 0;
			if (!parseIndex(svIndex, nIndex))
				return false;

			int nMax = -1;
			for (const auto& [svMember, nValue] : itEnum->second)
			{
				(void)svMember;
				nMax = std::max(nMax, nValue);
			}
			return nIndex >= 0 && nIndex <= nMax;
		}

		return IsValidEnumValue(svEnumName, svIndex);
	}

	const int nSize = std::get<int>(it->second);
	int nIndex = 0;
	if (!parseIndex(svIndex, nIndex))
		return false;
	return nIndex >= 0 && nIndex < nSize;
}
