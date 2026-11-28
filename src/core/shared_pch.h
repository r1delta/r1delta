//===========================================================================//
//
// Purpose: Shared precompiled header file.
//
//===========================================================================//
#ifndef SHARED_PCH_H
#define SHARED_PCH_H

// System includes.
#define WIN32_LEAN_AND_MEAN // Prevent winsock2 redefinition.
#define NOMINMAX
#include <windows.h>
#include <WinSock2.h>
#include <Ws2tcpip.h>
#include <shellapi.h>
#include <bcrypt.h>
#include <Psapi.h>
#include <intrin.h>
#include <emmintrin.h>
#include <smmintrin.h>
#include "tier0/platform.h"
#include <cmath>
#include <cctype>
#include <inttypes.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cassert>
#include <mutex>
#include <thread>
#include <atomic>
#include <vector>
#include <string>
#include <string_view>
#include <array>
#include <functional>
#include <unordered_map>

// Standard headers that many source files use. Every file reuses this PCH, so
// they are parsed once per build rather than once per file.
#include <algorithm>
#include <charconv>
#include <chrono>
#include <climits>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <tuple>
#include <unordered_set>
#include <utility>

// Core includes.
#include "core/assert.h"

// Common includes.
#include "common/x86defs.h"
#include "common/sdkdefs.h"

// File names of the SDK's own binaries, relative to the game root.
#define SDK_BIN_DIR         "r1delta\\bin_delta"
#define SDK_BIN_DIR_W       L"r1delta\\bin_delta"
#define MAIN_WORKER_DLL     "r1delta.dll"
#define MAIN_WORKER_DLL_W   L"r1delta.dll"

// The game (mod) directory, relative to the game root.
#define SDK_MOD_DIR         "r1delta"
#define SDK_MOD_DIR_W       L"r1delta"

// The game's launcher module, which exports 'LauncherMain'.
#define MAIN_LAUNCHER_DLL   "launcher.dll"
#define MAIN_LAUNCHER_DLL_W L"launcher.dll"


#endif // SHARED_PCH_H
