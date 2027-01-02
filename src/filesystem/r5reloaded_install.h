//===========================================================================//
//
// Purpose: R5Reloaded / Apex Legends install discovery and map enumeration.
//
// Search order:
//   1. env R1DELTA_R5_PATH
//   2. HKCU\Software\R1Delta "R5ReloadedPath"
//   3. Well-known folders on fixed drives (R5Reloaded, Apex, etc.)
//
// A valid install has at least one map directory VPK under vpk\, a common
// RPak under paks\Win64\, and no r1\gameinfo.txt.
//
//===========================================================================//
#ifndef R5RELOADED_INSTALL_H
#define R5RELOADED_INSTALL_H

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// Decided and logged once on first use; empty when no usable install exists.
const std::filesystem::path& R5Install_GetRoot();

// Sorted lowercase map names discovered under <root>\vpk\ that also have a
// matching complete (patch 0) map RPak under <root>\paks\Win64\.
const std::vector<std::string>& R5Install_GetMaps();

// True if svMapName (with or without maps/ and .bsp) is a discovered R5 map.
bool R5Install_IsMapInstalled(std::string_view svMapName);

// On failure, svProblem describes the missing prerequisite.
bool R5Install_GetStatus(std::string& svRoot, std::string& svProblem);

// Pure stateless helpers for install validation and map enumeration (also exercised by offline unit tests).
std::string R5Install_NormalizeMapName(std::string_view svMapName);
bool R5Install_IsCompleteRpakFile(const std::filesystem::path& path);
bool R5Install_IsValidRoot(const std::filesystem::path& root);
std::vector<std::string> R5Install_DiscoverMapsInRoot(const std::filesystem::path& root);

#endif // R5RELOADED_INSTALL_H
