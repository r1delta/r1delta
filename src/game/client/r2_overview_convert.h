#pragma once

#include <string>
#include <string_view>

namespace r2overview
{
// False means the source lacks a valid pos_x, pos_y or scale transform.
bool ConvertText(std::string_view source, const std::string& map, std::string& output);
std::string HudMaterial(const std::string& map);
std::string FullscreenMaterial(const std::string& map);
std::string LoadscreenMaterial(const std::string& map);
}
