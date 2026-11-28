//===========================================================================//
//
// Purpose: Titanfall 2 install discovery and shared archive mounts. Discovery
//          order and client/dedicated requirements are filesystem policy.
//
//===========================================================================//
#ifndef TITANFALL2_INSTALL_H
#define TITANFALL2_INSTALL_H

#include "vpklib/packedstore.h"

// Decided and logged once, on first use; empty when no usable install exists.
const std::filesystem::path& R2Install_GetRoot();

// Directory VPKs below the discovered install; empty when missing.
std::filesystem::path R2Install_GetMapVpk(std::string_view svMapName);
std::filesystem::path R2Install_GetCommonVpk(const char* pszPackName);

// Opened once per path, including failed opens. Null when unreadable.
std::shared_ptr<const CPackedStore> R2Install_OpenVpk(const std::filesystem::path& dirFile);

// On failure, svProblem describes the missing prerequisite to the player.
bool R2Install_GetStatus(std::string& svRoot, std::string& svProblem);

// BSP directory/chunk for every host; a client additionally needs one map
// RPak. Dedicated servers do not require or open RPaks.
bool R2Install_IsMapInstalled(std::string_view svMapName, std::string& svMissing);

#endif // TITANFALL2_INSTALL_H
