#ifndef MATERIALSYSTEM_SHADERAPIDX11_SHADERMANAGER_H
#define MATERIALSYSTEM_SHADERAPIDX11_SHADERMANAGER_H

#include "tier0/platform.h"

struct ID3D10Blob;
struct ID3D11InputLayout;
struct ID3D11DeviceContext;

/* ==== INPUT LAYOUT CACHE ============================================================================================================================================== */
// docs/re/security.md, REND-25 and REND-29.

constexpr size_t INPUT_LAYOUT_SIGNATURE_COUNT = 256;
constexpr size_t INPUT_LAYOUT_SIGNATURE_HASH_SIZE = 1024;
constexpr size_t INPUT_LAYOUT_CACHE_CAPACITY = 1024;
constexpr unsigned short INPUT_LAYOUT_INVALID_INDEX = 0xFFFF;

//-----------------------------------------------------------------------------
// The shader manager's vertex shader input signatures and the input layouts
// created for them (materialsystem_dx11.dll+0x29C440). Layouts are chained
// per signature from m_nBucketHeads through m_nNext and keyed by vertex
// format. Insertion appends at the count without a capacity check.
//-----------------------------------------------------------------------------
struct InputLayoutCache_t
{
	uint64   m_nSignatureFormats[INPUT_LAYOUT_SIGNATURE_COUNT];     // Vertex format each signature consumes.
	ID3D10Blob*        m_pSignatures[INPUT_LAYOUT_SIGNATURE_COUNT];           // D3DGetInputSignatureBlob output.
	unsigned char      m_nSignatureHash[INPUT_LAYOUT_SIGNATURE_HASH_SIZE];    // Signature index by format hash, 0xFF = empty.
	unsigned short     m_nBucketHeads[INPUT_LAYOUT_SIGNATURE_COUNT];          // First layout per signature.
	unsigned short     m_nNext[INPUT_LAYOUT_CACHE_CAPACITY];                  // Next layout of the same signature.
	uint64   m_nVertexFormats[INPUT_LAYOUT_CACHE_CAPACITY];         // Layout key.
	ID3D11InputLayout* m_pLayouts[INPUT_LAYOUT_CACHE_CAPACITY];
};
static_assert(offsetof(InputLayoutCache_t, m_pSignatures) == 0x800);
static_assert(offsetof(InputLayoutCache_t, m_nSignatureHash) == 0x1000);
static_assert(offsetof(InputLayoutCache_t, m_nBucketHeads) == 0x1400);
static_assert(offsetof(InputLayoutCache_t, m_nNext) == 0x1600);
static_assert(offsetof(InputLayoutCache_t, m_nVertexFormats) == 0x1E00);
static_assert(offsetof(InputLayoutCache_t, m_pLayouts) == 0x3E00);
static_assert(sizeof(InputLayoutCache_t) == 0x5E00);

inline InputLayoutCache_t* g_pInputLayoutCache;
inline unsigned int* g_pnInputLayoutCount;          // Layouts in use.
inline uint64* g_pnCurrentVertexFormat;   // Last bound vertex format, -1 = none.
inline ID3D11InputLayout** g_ppCurrentInputLayout;  // Last bound layout.
inline ID3D11DeviceContext** g_ppImmediateContext;

// Catalog capabilities may grow after stock shaders have already been cached.
// The requested reset/purge runs only inside native render snapshot teardown.
// Prepared capabilities survive opt-out/opt-in until the device is destroyed.
void ShaderManager_RequestShaderPackCapabilities(bool sso, bool bicubic);
void ShaderManager_PrintShaderPackStatus();
#endif // MATERIALSYSTEM_SHADERAPIDX11_SHADERMANAGER_H
