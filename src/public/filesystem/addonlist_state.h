//===========================================================================//
//
// Purpose: The addon list file ('addonlist.txt') and the bookkeeping that
//          orders rescans of addon content against search path updates.
//          Independent of the game.
//
// File format (KeyValues): "AddonList" { "<name>" "<int>" ... }. A name is a
// directory under 'addons' or the file name of an addon archive; nonzero
// means enabled. Entries keep their file order, which is the load order.
//
//===========================================================================//
#ifndef ADDONLIST_STATE_H
#define ADDONLIST_STATE_H

#include "tier0/platform.h"
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct AddonListEntry_t
{
	std::string m_Name;
	bool m_bEnabled = false;
};

enum class AddonListLoad_t
{
	LOADED,
	// No file: it is deleted when no addons are installed.
	MISSING,
	INVALID,
};

// Parses the contents of an addon list file. 'vecEntries' is untouched on
// failure. A later duplicate of a name (ASCII case-insensitive) replaces the
// earlier entry in place.
bool AddonList_Parse(std::string_view svContents, std::vector<AddonListEntry_t>& vecEntries);

AddonListLoad_t AddonList_Load(const std::filesystem::path& listFile, std::vector<AddonListEntry_t>& vecEntries);

// Text of an addon list file with these entries.
std::string AddonList_Serialize(const std::vector<AddonListEntry_t>& vecEntries);

// Writes the file, or deletes it when there are no entries.
bool AddonList_Save(const std::filesystem::path& listFile, const std::vector<AddonListEntry_t>& vecEntries);

// Makes the list match what is installed: installed names missing from the
// list are appended enabled, in the order given; entries that are not
// installed are removed. Names compare ASCII case-insensitively. Returns true
// when the list changed.
bool AddonList_Reconcile(std::vector<AddonListEntry_t>& vecEntries, const std::vector<std::string>& vecInstalled);

bool AddonList_IsEnabled(const std::vector<AddonListEntry_t>& vecEntries, std::string_view svName);

// True when the name is a single path component that Win32 does not alias to
// another name (no separators, drive syntax, trailing dot or space, control
// characters or reserved device names).
bool AddonList_IsSafeName(std::string_view svName);

// Parses a flat KeyValues block ("AddonInfo" { "key" "value" ... }) into its
// key/value pairs; nested blocks are skipped. UTF-8, with or without a byte
// order mark, and UTF-16 LE with one are accepted.
bool AddonInfo_Parse(std::string_view svContents, std::vector<std::pair<std::string, std::string>>& vecPairs);

enum class AddonSearchPathUpdateEnd_t
{
	UNMATCHED,
	NESTED,
	OUTERMOST,
};

//-----------------------------------------------------------------------------
// Generation counter for scans of addon content. A scan may publish its
// result only when no search path update is in progress and no rescan was
// requested since the scan started.
//-----------------------------------------------------------------------------
class CAddonRescanState
{
public:
	inline uint64 Generation() const { return m_nGeneration; }
	inline bool IsSuspended() const { return m_nUpdateDepth != 0; }
	inline bool CanPublish(const uint64 nGeneration) const { return !IsSuspended() && nGeneration == m_nGeneration; }

	inline void RequestRescan() { ++m_nGeneration; }
	void BeginSearchPathUpdate();
	AddonSearchPathUpdateEnd_t EndSearchPathUpdate();

private:
	uint64 m_nGeneration = 0;
	uint32 m_nUpdateDepth = 0;
};

#endif // ADDONLIST_STATE_H
