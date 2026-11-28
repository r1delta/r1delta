// Recovered Coherent GT 1.11.0.4 interface used by TFO (2017).
// This is not a copy of the proprietary SDK or the incompatible current API.
#ifndef COHERENT_UIGT_UISYSTEM_H
#define COHERENT_UIGT_UISYSTEM_H
#pragma once
#include "tier0/platform.h"

namespace renoir { class RendererBackend; }
namespace Coherent::UIGT
{
class View;
class UISystemRenderer;
struct ViewInfo;
struct GamepadState;
enum ViewLoadPolicy : int;

class UISystem
{
public:
	// MSVC reverses this overload group: script-taking overload is native slot 0.
	virtual View* CreateView(const ViewInfo& info, const char* url, ViewLoadPolicy policy) = 0;
	virtual View* CreateView(const ViewInfo& info, const char* url, const char* scriptToExecute, ViewLoadPolicy policy) = 0;
	virtual UISystemRenderer* CreateRenderer(renoir::RendererBackend* backend) = 0;
	virtual void InspectorJSMemoryStatsEnabled(bool enabled) = 0;
	virtual bool AreInspectorJSMemoryStatsEnabled() const = 0;
	virtual void Uninitialize(bool terminateUIThread) = 0;
	virtual void Advance() = 0;
	virtual bool HasLastAdvanceCompleted() = 0;
	virtual void SetInMemoryResourceCacheSize(unsigned bytes) = 0;
	virtual void GetInMemoryResourceCacheUsage(unsigned* usedBytes, unsigned* capacity) const = 0;
	virtual void RequestInMemoryResourceCacheUsage() = 0;
	virtual unsigned Fence() = 0;
	virtual void WaitFor(unsigned fence) = 0;
	virtual void EraseAllCookies() = 0;
	// [INFERENCE] Names of the two removed GC APIs; target slot 14 accepts
	// an XMM1 float and returns bool, slot 15 performs an unconditional GC.
	virtual bool CollectGarbageFor(float timeBudget) = 0;
	virtual void CollectGarbage() = 0;
	virtual void IgnoreSSLCertificateErrors(bool ignore) = 0;
	virtual bool IsIgnoringSSLCertificateErrors() const = 0;
	virtual void RegisterGamepad(unsigned id, const char* info, unsigned axesCount, unsigned buttonsCount) = 0;
	virtual void UnregisterGamepad(unsigned id) = 0;
	virtual void UpdateGamepadState(const GamepadState& state) = 0;
	virtual void ClearFontCache() = 0;
	virtual bool AddFont(const void* fontData, size_t dataSize) = 0;
	virtual bool AddFontsFolder(const char* folder) = 0;

protected:
	// The destructor is LAST (slot 24), not the first virtual in this API.
	virtual ~UISystem() = default;
};
}
#endif // COHERENT_UIGT_UISYSTEM_H
