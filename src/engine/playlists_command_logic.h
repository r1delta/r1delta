//=============================================================================//
//
// Purpose: Engine-free validation and completion rules of the
//          playlist_setVar console command (engine/playlists.cpp).
//
//          KEEP IN SYNC with security/message_policy.h: the native
//          SVC_PlaylistOverrides writer and reader accept at most 64 records,
//          names shorter than 128 bytes and values shorter than 64 bytes.
//          playlists.cpp static_asserts those constants.
//
//=============================================================================//
#ifndef PLAYLISTS_COMMAND_LOGIC_H
#define PLAYLISTS_COMMAND_LOGIC_H

#include <cctype>
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace PlaylistCmd
{
inline constexpr size_t MAX_OVERRIDES = 64;
inline constexpr size_t NAME_LIMIT = 128;   // exclusive
inline constexpr size_t VALUE_LIMIT = 64;   // exclusive
inline constexpr size_t ITEM_LENGTH = 128;  // COMMAND_COMPLETION_ITEM_LENGTH
inline constexpr const char* COMMAND_NAME = "playlist_setVar";

inline bool IsSpace(const char c)
{
	return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

inline char ToLowerAscii(const char c)
{
	return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

inline bool EqualsNoCase(const char* a, const char* b)
{
	if (!a || !b)
		return a == b;

	while (*a && *b)
	{
		if (ToLowerAscii(*a) != ToLowerAscii(*b))
			return false;
		++a;
		++b;
	}

	return *a == *b;
}

inline bool StartsWithNoCase(const char* text, const char* prefix)
{
	if (!text || !prefix)
		return false;

	while (*prefix)
	{
		if (!*text || ToLowerAscii(*text) != ToLowerAscii(*prefix))
			return false;
		++text;
		++prefix;
	}

	return true;
}

// Deterministic completion order: case-insensitive name, then exact bytes.
inline bool KeyLess(const char* a, const char* b)
{
	const char* pa = a;
	const char* pb = b;

	while (*pa && *pb)
	{
		const char ca = ToLowerAscii(*pa);
		const char cb = ToLowerAscii(*pb);

		if (ca != cb)
			return ca < cb;
		++pa;
		++pb;
	}

	if (*pa != *pb)
		return *pa < *pb;

	return std::strcmp(a, b) < 0;
}

//-----------------------------------------------------------------------------
// Purpose: playlist variables the engine or the base scripts read directly
//          from the active playlist or cache at map spawn, so the override
//          table cannot change them in a running match.
//-----------------------------------------------------------------------------
inline const char* MapInitOnlyReason(const char* const name)
{
	if (!name)
		return nullptr;

	struct Entry_t
	{
		const char* m_pszName;
		const char* m_pszReason;
	};

	static const Entry_t s_Entries[] =
	{
		{ "cmdlineMapLoad", "playlist map selection happens at startup" },
		{ "max players", "server client slots and team sizes are sized at map load (Playlist_GetMaxPlayers reads the active playlist directly)" },
		{ "max_players", "server client slots and team sizes are sized at map load (Playlist_GetMaxPlayers reads the active playlist directly)" },
		{ "max teams", "the engine team picker reads the active playlist directly and existing teams are not resized" },
		{ "maxteams", "the engine team picker reads the active playlist directly and existing teams are not resized" },
		{ "survival_team_size", "survival teams are allocated at map start" },
		{ "script_leak", "the script leak detector is started at map spawn" },
		{ "damage_crawl", "the client mapspawn script picks the damage readout modes at map start" },
		{ "mfd_ping_delay", "the MFD Pro game mode caches this into level.nv at map start" },
		{ "riff_spawn_as_titan", "the Riff settings are cached into level.nv at map start" },
		{ "riff_titan_availability", "the Riff settings are cached into level.nv at map start" },
		{ "riff_allow_npcs", "the Riff settings are cached into level.nv at map start" },
		{ "riff_ai_lethality", "the Riff settings are cached into level.nv at map start" },
		{ "riff_minimap_state", "the Riff settings are cached into level.nv at map start" },
		{ "riff_osp", "the Riff settings are cached into level.nv at map start" },
		{ "riff_ammo_limit", "the Riff settings are cached into level.nv at map start" },
		{ "riff_elimination", "the Riff settings are cached into level.nv at map start" },
		{ "riff_floorislava", "the Riff settings and the client mapspawn script read this at map start" },
		{ "riff_titan_exit_enabled", "the Riff settings are cached into level.nv at map start" },
	};

	for (const Entry_t& entry : s_Entries)
	{
		if (EqualsNoCase(name, entry.m_pszName))
			return entry.m_pszReason;
	}

	return nullptr;
}

inline bool ValidateName(const char* const name, const char** const ppszError)
{
	if (!name || !*name)
	{
		if (ppszError)
			*ppszError = "variable name cannot be empty";
		return false;
	}

	const size_t nLength = std::strlen(name);

	if (nLength >= NAME_LIMIT)
	{
		if (ppszError)
			*ppszError = "variable name must be shorter than 128 bytes";
		return false;
	}

	for (const char* p = name; *p; ++p)
	{
		const unsigned char c = static_cast<unsigned char>(*p);

		if (c < 0x20 || c == 0x7F)
		{
			if (ppszError)
				*ppszError = "variable name contains control characters";
			return false;
		}
	}

	return true;
}

inline bool ValidateValue(const char* const value, const char** const ppszError)
{
	if (!value)
		return true;

	const size_t nLength = std::strlen(value);

	if (nLength >= VALUE_LIMIT)
	{
		if (ppszError)
			*ppszError = "value must be shorter than 64 bytes";
		return false;
	}

	for (const char* p = value; *p; ++p)
	{
		const unsigned char c = static_cast<unsigned char>(*p);

		if (c < 0x20 || c == 0x7F)
		{
			if (ppszError)
				*ppszError = "value contains control characters";
			return false;
		}
	}

	return true;
}

inline bool MatchesPrefix(const char* const key, const char* const prefix)
{
	if (!key || !prefix)
		return false;

	return StartsWithNoCase(key, prefix);
}

//-----------------------------------------------------------------------------
// Purpose: formats one completion item as a full command line; keys with
//          whitespace are quoted so the command tokenizer keeps them whole
//-----------------------------------------------------------------------------
inline bool FormatCompletion(const char* const key, char* const pszOut, const size_t nOutSize)
{
	if (!key || !*key || !pszOut || nOutSize == 0)
		return false;

	bool bQuote = false;

	for (const char* p = key; *p; ++p)
	{
		if (*p == '"' || static_cast<unsigned char>(*p) < 0x20 || static_cast<unsigned char>(*p) == 0x7F)
			return false;

		if (IsSpace(*p))
			bQuote = true;
	}

	const int nWritten = std::snprintf(pszOut, nOutSize, "%s %s%s%s",
		COMMAND_NAME, bQuote ? "\"" : "", key, bQuote ? "\"" : "");

	return nWritten > 0 && static_cast<size_t>(nWritten) < nOutSize;
}
}

#endif // PLAYLISTS_COMMAND_LOGIC_H
