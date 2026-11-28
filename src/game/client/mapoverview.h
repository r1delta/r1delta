// Runtime byte source for native overview and loading-screen filename consumers.
#pragma once

#include "filesystem/filebytes.h"
#include <string_view>

FileBytes_t MapOverview_ReadR2File(std::string_view path);
