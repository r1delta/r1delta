//=============================================================================//
//
// Purpose: Runtime patching of Ogre cockpit stock assets for ultrawide fix (#15).
//
//=============================================================================//
#pragma once

#include <string_view>
#include <vector>

bool CockpitScreen_IsPatchedStockAsset(std::string_view svRelative);
bool CockpitScreen_PatchStockAsset(std::string_view svRelative, std::vector<uint8>& vecBytes);
