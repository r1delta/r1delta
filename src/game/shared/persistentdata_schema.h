//=============================================================================//
//
// Purpose: Persistent data schema ('scripts/vscripts/_pdef.nut') validator.
//          The schema script is scanned with regular expressions, not run.
//          Engine-free; compiled into the game library and the tests.
//
//=============================================================================//
#ifndef PERSISTENTDATA_SCHEMA_H
#define PERSISTENTDATA_SCHEMA_H

#include "tier0/platform.h"
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>

class CPersistentDataSchema
{
public:
	// Reads AddPersistenceArray, '::Enum <- { ... }', AddPersistenceEnum and
	// AddPersistenceKey declarations out of the schema script text.
	static CPersistentDataSchema Parse(const std::string& svSchemaCode);

	// Key grammar, array bounds, value type and the hard-coded rules for
	// 'gen', 'titanLoadouts' and 'pilotLoadouts'.
	bool IsValid(std::string_view svKey, std::string_view svValue) const;

	// Only the '[index]' parts of a key. On an out-of-range index the index
	// and its array are written to the out parameters when given.
	bool ValidateArrayIndices(std::string_view svKey, std::string* pBadIndex = nullptr, std::string* pBadArray = nullptr) const;

	size_t KeyCount() const { return m_Keys.size(); }

private:
	struct HashStrings_t
	{
		using is_transparent = void;
		size_t operator()(std::string_view svText) const { return std::hash<std::string_view>{}(svText); }
	};

	enum class Type_e
	{
		Bool,
		Int,
		Float,
		String,
		Enum,
		Invalid,
	};

	struct SchemaType_t
	{
		Type_e m_Type = Type_e::Invalid;
		std::string m_EnumName; // Type_e::Enum only
	};

	using EnumValues_t = std::map<std::string, int, std::less<>>;

	bool IsValidEnumValue(std::string_view svEnumName, std::string_view svValue) const;
	SchemaType_t GetKeyType(std::string_view svKey) const;
	bool ValidateArrayAccess(std::string_view svArrayName, std::string_view svIndex) const;
	bool ProcessSegmentForArrays(std::string& svCurrentBase, const std::string& svSegment) const;

	std::unordered_map<std::string, SchemaType_t, HashStrings_t, std::equal_to<>> m_Keys;
	std::unordered_map<std::string, std::variant<int, std::string>, HashStrings_t, std::equal_to<>> m_Arrays;
	std::unordered_map<std::string, EnumValues_t, HashStrings_t, std::equal_to<>> m_Enums;
};

#endif // PERSISTENTDATA_SCHEMA_H
