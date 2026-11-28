// Respawn BSP texture-data material names; independent of RPak/VMT conversion.
#pragma once
#include "tier0/platform.h"
#include <filesystem>
#include <string>
#include <vector>

namespace rtech::bsp {
// The optional R2 .stbsp is mip-usage prioritization, not a full manifest; it is not merged.
bool ListMapMaterials(const std::filesystem::path& bspPath, std::vector<std::string>& names,
                      std::string* error = nullptr);
// Parses an existing BSP buffer without copying the BSP bytes.
bool ListMapMaterials(const byte* bspBytes, size_t size, std::vector<std::string>& names,
                      std::string* error = nullptr);
} // namespace rtech::bsp
