//=============================================================================//
// Purpose: Enabled-addon Miles configuration and immutable bank catalog.
//=============================================================================//
#ifndef GAME_CLIENT_R1_SOUND_EVENTTABLE_H
#define GAME_CLIENT_R1_SOUND_EVENTTABLE_H

#include "miles/miles_bank.h"
#include <string>
#include <unordered_map>
#include <vector>

struct MilesBankPatchConfig_t
{
	std::string m_Stream;
	std::string m_LocalStream;
};

struct MilesBankConfig_t
{
	std::string m_Path; // bank stem; .mbnk/.mstr names follow native naming
	uint32 m_nPatches = 0;
	std::string m_Stream;
	std::string m_LocalStream;
	std::vector<MilesBankPatchConfig_t> m_Patches;
};

struct MilesControllerConfig_t
{
	std::string m_Name;
	float m_flValue;
};

struct MilesProjectConfig_t
{
	std::string m_Path;
	std::string m_Language;
	std::vector<MilesBankConfig_t> m_Banks;
	std::vector<MilesControllerConfig_t> m_Controllers;
};

struct MilesCatalogEvent_t : MilesDigestEvent_t
{
	size_t m_nProject;
};

struct MilesCatalog_t
{
	std::string m_Runtime;
	std::string m_Codec;
	std::vector<MilesProjectConfig_t> m_Projects;
	std::unordered_map<SoundId_t, MilesCatalogEvent_t> m_Events;
	size_t m_nBanks = 0;
};

// Called only between native audio shutdown/startup. Empty configuration does
// not load a DLL; dedicated servers consume only this catalog and the digests.
MilesCatalog_t MilesCatalog_Load();
void MilesCatalog_Publish(const MilesCatalog_t* pCatalog);

#endif // GAME_CLIENT_R1_SOUND_EVENTTABLE_H
