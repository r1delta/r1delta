// Converted R2 studio-model companions and map-local ownership claims.
#pragma once

#include "filesystem/filebytes.h"
#include <string_view>

FileBytes_t MDLCache_ReadR2File(std::string_view svPath);
// Claims cover the complete coherent bundle only after R2 conversion succeeds.
bool MDLCache_IsR2FileClaimed(std::string_view svPath);
void MDLCache_ClaimR2Map(std::string_view svMapName, const FileBytes_t& pBsp);
void MDLCache_PrefetchR2Map(std::string_view svMapName, const FileBytes_t& pBsp);
void MDLCache_LogR2Stats();
