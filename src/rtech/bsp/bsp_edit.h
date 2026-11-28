// Respawn 128-lump BSP byte editing and store-only embedded ZIP indexing.
#pragma once

#include "tier0/platform.h"
#include "rtech/bsp/bspfile.h"

#include <array>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rtech::bsp {

using LumpReplacements = std::array<const std::vector<uint8>*, 128>;

// Null replacement keeps a lump; a non-null empty vector replaces it with an
// empty payload. Rebuilds in lump order, 4-byte aligned, and rebases absolute
// game-lump offsets. Versions and fourCC values are preserved.
bool ReplaceLumps(const std::vector<uint8>& input, const LumpReplacements& replacements, std::vector<uint8>& output);

// Offsets refer to the complete BSP input, whose lifetime the caller owns.
using PakfileIndex = std::unordered_map<std::string, std::pair<size_t, size_t>>;
using NormalizePakfilePath = bool (*)(std::string_view path, std::string& normalized);

// Empty pakfile succeeds. Only stored members are supported. Normalization is
// caller policy: rejected names are omitted, preserving archive entry order.
bool IndexPakfile(const std::vector<uint8>& bsp, PakfileIndex& index, NormalizePakfilePath normalizePath);

} // namespace rtech::bsp
