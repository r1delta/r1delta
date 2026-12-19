//=============================================================================//
//
// Purpose: Initialize the full 4x4 cockpit screen dynamic mask texture.
//
// The CockpitScreen material proxy (CCockpitScreenMaterialProxy) allocates a
// 0x50-byte CockpitScreenRegenerator object and Stores a 4x4 RGBA mask at
// +0xC (16 dwords). Each frame it only writes the five panel texels (top,
// bottom, left, right, mid); the remaining 11 dwords were left uninitialized
// heap memory, so any shader lookup outside those five texels could sample
// arbitrary colours (visible as flickering random colours on the Ogre cockpit
// screen at ultrawide).
//
// Hook both proxy creation paths (0x18046DC50 and 0x18046DD10) and zero the
// whole mask data block after the regenerator is constructed. The proxy's
// existing five-texel update code still runs unchanged after this.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"

namespace
{
// The regenerator object is 0x50 bytes: vtable at +0x0, refcount at +0x8,
// 16-dword (4x4) mask data at +0xC, then 4 trailing bytes.
constexpr ptrdiff_t REGENERATOR_MASK_OFFSET = 0xC;
constexpr size_t REGENERATOR_SIZE = 0x50;

// Proxy layout: +0x18 holds the CockpitScreenRegenerator* (set by both
// CCockpitScreenMaterialProxy::Init and the proxy factory).
constexpr ptrdiff_t PROXY_REGENERATOR_OFFSET = 0x18;

void CockpitScreen_ZeroInitialMask(void* pProxy)
{
	if (!pProxy)
		return;

	uint8* const pRegenerator = *reinterpret_cast<uint8**>(
		static_cast<uint8*>(pProxy) + PROXY_REGENERATOR_OFFSET);
	if (!pRegenerator)
		return;

	// Zero all 16 mask dwords (and the 4 trailing bytes of the object).
	std::memset(pRegenerator + REGENERATOR_MASK_OFFSET, 0,
		REGENERATOR_SIZE - REGENERATOR_MASK_OFFSET);
}
}

// sub_18046DC50: allocates and returns a new CCockpitScreenMaterialProxy
// (with its CockpitScreenRegenerator at proxy+0x18).
DECLARE_HOOK(CockpitScreen_ProxyCreate,
	"client.dll + 0x46DC50 : 48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8B F9 48 8B DA B9 20 00 00 00 E8 89 3F 2E 00 48",
	[](auto& hook, void* pThis, void* pArg) -> void*
{
	void* const pProxy = hook.Original(pThis, pArg);
	CockpitScreen_ZeroInitialMask(pProxy);
	return pProxy;
});

// sub_18046DD10: initializes an existing CCockpitScreenMaterialProxy and
// attaches its CockpitScreenRegenerator (at proxy+0x18).
DECLARE_HOOK(CockpitScreen_ProxyInit,
	"client.dll + 0x46DD10 : 48 89 5C 24 10 57 48 83 EC 20 48 8B D9 48 8B FA 48 8B 0D F9 F2 80 00 48 8D 15 E2 A9 4B 00 41 B0",
	[](auto& hook, void* pProxy, void* pArg2, void* pArg3) -> char
{
	const char result = hook.Original(pProxy, pArg2, pArg3);
	CockpitScreen_ZeroInitialMask(pProxy);
	return result;
});
