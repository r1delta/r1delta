// Static-prop model names from converted Respawn BSP game lumps.
#pragma once

#include "tier0/platform.h"
#include <span>
#include <string>
#include <vector>

namespace rtech::bsp {
// Appends names from the first uncompressed sprp sub-lump. Input is a converted
// BSP with absolute sub-lump offsets and a 128-byte model-name dictionary.
void StaticPropModelNames(std::span<const uint8> bsp, std::vector<std::string>& names);
} // namespace rtech::bsp
