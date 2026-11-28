//=============================================================================//
// Purpose: Native DX11 texture creation capabilities and wide light pages.
//=============================================================================//
#pragma once
#include "tier0/platform.h"
#include <initializer_list>

// Replaces only the native 54-byte sRGB switch, not the following pointer load.
inline constexpr std::initializer_list<uint8> SHADERAPI_BC7_SRGB_SWITCH_PATCH = {
	0x41, 0x83, 0xF8, 0x1C, 0x74, 0x18, 0x41, 0x83, 0xF8, 0x47, 0x74, 0x12,
	0x41, 0x83, 0xF8, 0x4A, 0x74, 0x0C, 0x41, 0x83, 0xF8, 0x4D, 0x74, 0x06,
	0x41, 0x83, 0xF8, 0x62, 0x75, 0x18, 0x41, 0xFF, 0xC0,
	0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
	0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90
};
static_assert(SHADERAPI_BC7_SRGB_SWITCH_PATCH.size() == 54);

constexpr size_t RTL_WIDE_BYTES_PER_TEXEL = 8;
constexpr size_t RTL_STOCK_BYTES_PER_TEXEL = 4;
constexpr uint16 RTL_LIST_END = 0xFF;
constexpr uint16 RTL_MAX_LIGHT_VALUE = 4096 - 32 - 1;

bool ShaderAPI_IsBc7SrgbPatched();
bool ShaderAPI_IsBc7SrgbUsable(const char** ppszReason);
// The engine retains this buffer until the next call; null selects stock pages.
void ShaderAPI_SetWideLightLevelData(const void* pData, size_t nBytes);
