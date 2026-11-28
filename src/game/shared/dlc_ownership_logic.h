//=============================================================================//
//
// Purpose: DLC map ownership, the part that needs no engine: which map
//          belongs to which DLC group, how a machine proves it owns a group,
//          which groups a server may rotate and the texts players see. Kept
//          free of engine headers so it can be compiled on its own.
//
// Groups (bit n of a mask is group n; bit 0 is the base game, always owned):
//   1-3  the Titanfall DLC map packs (stock engine groups, docs/re/dlc.md)
//   4    Titanfall Online maps (mp_box, mp_mia, mp_nest2), shipped inside
//        the delta_common pack
//   5    the 20 converted Titanfall 2 maps, served from the player's own
//        Titanfall 2 install
//
// Origin: R1Delta shared/dlc_ownership_logic.h (final state, 1f6b01c, dd67699).
//
//=============================================================================//
#ifndef DLC_OWNERSHIP_LOGIC_H
#define DLC_OWNERSHIP_LOGIC_H

#include <cctype>
#include "tier0/platform.h"
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <string_view>

constexpr int DLC_GROUP_COUNT = 5;
constexpr int DLC_GROUP_TITANFALL2 = 5;
constexpr uint32 DLC_BASE_BIT = 1u;

// The stock engine groups (one table row of four names per group in engine.dll,
// groups 1 to 3), and the Titanfall Online maps as group 4.
constexpr int DLC_STOCK_GROUP_COUNT = 3;
constexpr int DLC_PACK_GROUP_COUNT = 4;

struct DlcMapGroup_t
{
	const char* m_pszMap;
	int m_nGroup;
};

inline constexpr DlcMapGroup_t DLC_MAP_GROUPS[] =
{
	{ "mp_wargames", 1 }, { "mp_swampland", 1 }, { "mp_runoff", 1 },
	{ "mp_haven", 2 }, { "mp_switchback", 2 }, { "mp_harmony_mines", 2 },
	{ "mp_backwater", 3 }, { "mp_sandtrap", 3 }, { "mp_zone_18", 3 },
	{ "mp_box", 4 }, { "mp_mia", 4 }, { "mp_nest2", 4 },
};

inline constexpr uint32 DlcLogic_GroupBit(const int nGroup)
{
	return nGroup >= 1 && nGroup <= DLC_GROUP_COUNT ? (1u << nGroup) : 0u;
}

inline bool DlcLogic_EqualsNoCase(const std::string_view svA, const std::string_view svB)
{
	if (svA.size() != svB.size())
		return false;

	for (size_t i = 0; i < svA.size(); i++)
	{
		if (tolower(static_cast<unsigned char>(svA[i])) != tolower(static_cast<unsigned char>(svB[i])))
			return false;
	}

	return true;
}

// "maps/mp_box.bsp" and "mp_box" name the same map.
inline std::string_view DlcLogic_NormalizeMapName(std::string_view svName)
{
	constexpr std::string_view MAPS_PREFIX = "maps/";
	constexpr std::string_view BSP_SUFFIX = ".bsp";

	if (svName.size() > MAPS_PREFIX.size() && DlcLogic_EqualsNoCase(svName.substr(0, MAPS_PREFIX.size()), MAPS_PREFIX))
		svName.remove_prefix(MAPS_PREFIX.size());

	if (svName.size() > BSP_SUFFIX.size() && DlcLogic_EqualsNoCase(svName.substr(svName.size() - BSP_SUFFIX.size()), BSP_SUFFIX))
		svName.remove_suffix(BSP_SUFFIX.size());

	return svName;
}

// 0 for a map that needs no DLC. 'pfnIsGroup5Map' answers for the Titanfall 2
// allowlist (the argument is NUL terminated).
inline int DlcLogic_GroupForMap(const std::string_view svMap, bool (*pfnIsGroup5Map)(const char* pszMap))
{
	const std::string_view svName = DlcLogic_NormalizeMapName(svMap);

	if (svName.empty())
		return 0;

	for (const DlcMapGroup_t& entry : DLC_MAP_GROUPS)
	{
		if (DlcLogic_EqualsNoCase(svName, entry.m_pszMap))
			return entry.m_nGroup;
	}

	if (pfnIsGroup5Map && pfnIsGroup5Map(std::string(svName).c_str()))
		return DLC_GROUP_TITANFALL2;

	return 0;
}

//-----------------------------------------------------------------------------
// Presence on this machine
//-----------------------------------------------------------------------------

// Size in bytes of a file relative to the game root, or -1 when it does not exist.
using DlcSizeProbe_t = std::function<int64(const std::string& svRelativePath)>;

inline const char* DlcLogic_PackPrefix(const bool bServer)
{
	return bServer ? "server_" : "client_";
}

// The launcher leaves zero-byte placeholders where a pack is missing, so existence is not enough.
inline bool DlcLogic_NonEmpty(const DlcSizeProbe_t& probe, const std::string& svPath)
{
	return probe(svPath) > 0;
}

// The shared content pack every Delta map directory VPK indexes.
inline bool DlcLogic_DeltaCommonPresent(const DlcSizeProbe_t& probe, const bool bServer)
{
	if (DlcLogic_NonEmpty(probe, std::string("vpk/") + DlcLogic_PackPrefix(bServer) + "mp_delta_common.bsp.pak000_000.vpk"))
		return true;

	// A dedicated server without its own pack reads the client one.
	return bServer && DlcLogic_NonEmpty(probe, "vpk/client_mp_delta_common.bsp.pak000_000.vpk");
}

// 'server_' packs first on a dedicated server, then the client ones.
inline int DlcLogic_PrefixCount(const bool bServer)
{
	return bServer ? 2 : 1;
}

// A map's own pack: its content chunk and its directory VPK, both non-empty.
inline bool DlcLogic_MapDirectoryPresent(const DlcSizeProbe_t& probe, const bool bServer, const char* pszMap)
{
	const char* const prefixes[2] = { DlcLogic_PackPrefix(bServer), "client_" };

	for (int i = 0; i < DlcLogic_PrefixCount(bServer); i++)
	{
		if (DlcLogic_NonEmpty(probe, std::string("vpk/english") + prefixes[i] + pszMap + ".bsp.pak000_dir.vpk")
			|| DlcLogic_NonEmpty(probe, std::string("vpk/") + prefixes[i] + pszMap + ".bsp.pak000_dir.vpk"))
		{
			return true;
		}
	}

	return false;
}

inline bool DlcLogic_MapPackPresent(const DlcSizeProbe_t& probe, const bool bServer, const char* pszMap)
{
	const char* const prefixes[2] = { DlcLogic_PackPrefix(bServer), "client_" };
	bool bContent = false;

	for (int i = 0; i < DlcLogic_PrefixCount(bServer) && !bContent; i++)
		bContent = DlcLogic_NonEmpty(probe, std::string("vpk/") + prefixes[i] + pszMap + ".bsp.pak000_000.vpk");

	return bContent && DlcLogic_MapDirectoryPresent(probe, bServer, pszMap);
}

struct DlcPresence_t
{
	bool m_bHave[DLC_GROUP_COUNT + 1] = {}; // index = group, [0] unused

	uint32 Mask() const
	{
		uint32 nMask = DLC_BASE_BIT;

		for (int nGroup = 1; nGroup <= DLC_GROUP_COUNT; nGroup++)
		{
			if (m_bHave[nGroup])
				nMask |= DlcLogic_GroupBit(nGroup);
		}

		return nMask;
	}
};

// Groups 1-4 from the VPKs of this machine. 'bGroup5Complete' is the already
// evaluated Titanfall 2 install check (it reads another directory tree).
inline DlcPresence_t DlcLogic_DetectPresence(const DlcSizeProbe_t& vpk, const bool bServer, const bool bGroup5Complete)
{
	DlcPresence_t presence;
	const bool bCommon = DlcLogic_DeltaCommonPresent(vpk, bServer);

	for (int nGroup = 1; nGroup <= DLC_PACK_GROUP_COUNT; nGroup++)
	{
		bool bAny = false;
		bool bAll = true;

		for (const DlcMapGroup_t& entry : DLC_MAP_GROUPS)
		{
			if (entry.m_nGroup != nGroup)
				continue;

			bAny = true;

			// DLC 1-3 may also ship as their own content pack; DLC 4 only exists inside delta_common.
			const bool bOwnPack = nGroup <= DLC_STOCK_GROUP_COUNT && DlcLogic_MapPackPresent(vpk, bServer, entry.m_pszMap);
			const bool bViaCommon = bCommon && DlcLogic_MapDirectoryPresent(vpk, bServer, entry.m_pszMap);

			if (!bOwnPack && !bViaCommon)
				bAll = false;
		}

		presence.m_bHave[nGroup] = bAny && bAll;
	}

	presence.m_bHave[DLC_GROUP_TITANFALL2] = bGroup5Complete;
	return presence;
}

//-----------------------------------------------------------------------------
// Rotation
//-----------------------------------------------------------------------------

// The groups a server may put into rotation: the host owns the group, and
// every human player owns it or the host's override pretends they do.
// 'pnPlayerMasks' holds one ownership mask per connected human.
inline uint32 DlcLogic_RotationMask(const uint32 nHostMask, const uint32 nOverrideMask, const uint32* pnPlayerMasks, const int nPlayerCount)
{
	uint32 nResult = DLC_BASE_BIT;

	for (int nGroup = 1; nGroup <= DLC_GROUP_COUNT; nGroup++)
	{
		const uint32 nBit = DlcLogic_GroupBit(nGroup);

		if ((nHostMask & nBit) == 0)
			continue;

		bool bEveryone = true;

		for (int i = 0; i < nPlayerCount; i++)
		{
			if ((pnPlayerMasks[i] & nBit) == 0)
			{
				bEveryone = false;
				break;
			}
		}

		if (bEveryone || (nOverrideMask & nBit) != 0)
			nResult |= nBit;
	}

	return nResult;
}

inline bool DlcLogic_LacksGroup(const uint32 nPlayerMask, const int nGroup)
{
	const uint32 nBit = DlcLogic_GroupBit(nGroup);
	return nBit != 0 && (nPlayerMask & nBit) == 0;
}

//-----------------------------------------------------------------------------
// Userinfo
//-----------------------------------------------------------------------------

inline const char* DlcLogic_EnabledConVarName(const int nGroup)
{
	static const char* const s_pszNames[DLC_GROUP_COUNT + 1] =
	{
		"", "dlc1_enabled", "dlc2_enabled", "dlc3_enabled", "dlc4_enabled", "dlc5_enabled",
	};

	return nGroup >= 1 && nGroup <= DLC_GROUP_COUNT ? s_pszNames[nGroup] : "";
}

inline const char* DlcLogic_OverrideConVarName(const int nGroup)
{
	static const char* const s_pszNames[DLC_GROUP_COUNT + 1] =
	{
		"", "dlc1_override", "dlc2_override", "dlc3_override", "dlc4_override", "dlc5_override",
	};

	return nGroup >= 1 && nGroup <= DLC_GROUP_COUNT ? s_pszNames[nGroup] : "";
}

// Ownership mask from a source of userinfo values (nullptr or "" = not sent = not owned).
inline uint32 DlcLogic_MaskFromUserInfo(const std::function<const char*(const char* pszName)>& get)
{
	uint32 nMask = DLC_BASE_BIT;

	for (int nGroup = 1; nGroup <= DLC_GROUP_COUNT; nGroup++)
	{
		const char* const pszValue = get(DlcLogic_EnabledConVarName(nGroup));

		if (pszValue && atoi(pszValue) > 0)
			nMask |= DlcLogic_GroupBit(nGroup);
	}

	return nMask;
}

// The groups named in a list such as "3" or "3, 5" (any non-digit separates).
inline uint32 DlcLogic_MaskFromGroupList(const char* pszList)
{
	uint32 nMask = 0;

	for (const char* p = pszList ? pszList : ""; *p; p++)
	{
		if (*p >= '0' && *p <= '9')
			nMask |= DlcLogic_GroupBit(*p - '0');
	}

	return nMask;
}

//-----------------------------------------------------------------------------
// Messages
//-----------------------------------------------------------------------------

inline const char* DlcLogic_GroupTitle(const int nGroup)
{
	switch (nGroup)
	{
	case 1: return "DLC 1 (Expedition)";
	case 2: return "DLC 2 (Frontier's Edge)";
	case 3: return "DLC 3 (IMC Rising)";
	case 4: return "DLC 4 (Titanfall Online maps: Box, MIA, Nest 2)";
	case 5: return "DLC 5 (Titanfall 2 maps)";
	default: return "this map";
	}
}

// The text a player without the group sees (connect reject, kick, or the client's own disconnect).
inline std::string DlcLogic_MissingGroupMessage(const int nGroup)
{
	std::string svText = "You are missing ";
	svText += DlcLogic_GroupTitle(nGroup);

	if (nGroup == DLC_GROUP_TITANFALL2)
		svText += ". These maps need a Titanfall 2 install on your PC: install Titanfall 2 (Steam or the EA app) or verify its files, then restart the game.";
	else
		svText += ". Redownload the game from the Delta launcher.";

	return svText;
}

#endif // DLC_OWNERSHIP_LOGIC_H
