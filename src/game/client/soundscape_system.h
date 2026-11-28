// Runtime soundscape byte sources; native scripts remain filename-loaded.
#pragma once

#include "filesystem/filebytes.h"
#include <string>
#include <string_view>

FileBytes_t Soundscape_ReadR2File(std::string_view path);
FileBytes_t Soundscape_RewriteR2Entities(const std::string& map, const FileBytes_t& entities);
void Soundscape_LogR2Stats();
