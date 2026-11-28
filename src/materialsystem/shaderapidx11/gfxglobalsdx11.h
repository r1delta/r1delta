#ifndef MATERIALSYSTEM_SHADERAPIDX11_GFXGLOBALSDX11_H
#define MATERIALSYSTEM_SHADERAPIDX11_GFXGLOBALSDX11_H

#include "tier0/platform.h"

struct ID3D11ShaderResourceView;

// TFO pending view and sampler arrays are adjacent at +0x1C3F80 and +0x1C3F00.
constexpr size_t PENDING_SHADER_RESOURCE_SLOTS = 16;

inline ID3D11ShaderResourceView** g_ppPendingShaderResources;

// Retain a pending view until the native context binds it; reject destroyed views.
void ShaderResourceHold_Pending(int nSlot);

#endif // MATERIALSYSTEM_SHADERAPIDX11_GFXGLOBALSDX11_H
