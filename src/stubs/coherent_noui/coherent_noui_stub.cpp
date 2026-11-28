// CoherentUIGT.dll stand-in for the TFO modules: no UI system, so views and bindings are never created.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "Coherent/UIGT/UISystem.h"
#include <cstdlib>

namespace Coherent::LoggingGT { enum Severity : int; class ILogHandler; }
namespace Coherent::UIGT { struct SystemSettings; class UISystemListener; }

// Imported by the TFO client.dll. Its view listeners and binders derive from
// these classes; with no UI system no view, binding, or event ever reaches them.
extern "C" void* __fastcall CoherentViewListenerCtor(void* self)
{
    return self;
}

extern "C" void __fastcall CoherentViewListenerDtor(void*)
{
}

// Every ViewListener notification and Binder call returns nothing.
extern "C" void __fastcall CoherentNoOp()
{
}

// Binder::RegisterType returns a TypeDescription through the hidden result pointer.
extern "C" void* __fastcall CoherentBinderRegisterType(void*, void* result, const char*, const void*)
{
    return result;
}

extern "C" void __fastcall CoherentTypeDescriptionDtor(void*)
{
}

// The class-level operator new/delete of IEventHandler and Property.
extern "C" void* __fastcall CoherentAllocate(size_t size)
{
    return std::malloc(size);
}

extern "C" void __fastcall CoherentFree(void* memory)
{
    std::free(memory);
}

extern "C" void* __fastcall CoherentILogHandlerCtor(void* self)
{
    return self;
}

extern "C" void __fastcall CoherentILogHandlerDtor(void*)
{
}

extern "C" void* __fastcall CoherentResourceHandlerCtor(void* self)
{
    return self;
}

extern "C" void __fastcall CoherentResourceHandlerDtor(void*)
{
}

extern "C" void __fastcall CoherentResourceHandlerOnModifyHeaders(void*, void*)
{
}

extern "C" void __fastcall CoherentResourceHandlerOnShouldLoadResourceRequest(void*, const void*, void*)
{
}

extern "C" bool __fastcall CoherentURLParse(const char*, void*, void*, void*)
{
    return false;
}

extern "C" const char* __fastcall CoherentGetHeaderField(int)
{
    return nullptr;
}

extern "C" void __fastcall CoherentDecodeURLString(const char*, char* output, unsigned int* outputLength)
{
    if (!outputLength)
        return;

    if (output && *outputLength)
        output[0] = '\0';
    *outputLength = 0;
}

// The deliberate no-UI provider implements the actual 25-slot 2017 contract.
// It preserves the old shim's null/false/zero results and leaves output
// arguments untouched. It owns no vendor views, renderers, threads or resources.
class HeadlessUISystem final : public Coherent::UIGT::UISystem
{
public:
    Coherent::UIGT::View* CreateView(const Coherent::UIGT::ViewInfo&, const char*, Coherent::UIGT::ViewLoadPolicy) override { return nullptr; }
    Coherent::UIGT::View* CreateView(const Coherent::UIGT::ViewInfo&, const char*, const char*, Coherent::UIGT::ViewLoadPolicy) override { return nullptr; }
    Coherent::UIGT::UISystemRenderer* CreateRenderer(renoir::RendererBackend*) override { return nullptr; }
    void InspectorJSMemoryStatsEnabled(bool) override {}
    bool AreInspectorJSMemoryStatsEnabled() const override { return false; }
    void Uninitialize(bool) override {}
    void Advance() override {}
    bool HasLastAdvanceCompleted() override { return false; }
    void SetInMemoryResourceCacheSize(unsigned) override {}
    void GetInMemoryResourceCacheUsage(unsigned*, unsigned*) const override {}
    void RequestInMemoryResourceCacheUsage() override {}
    unsigned Fence() override { return 0; }
    void WaitFor(unsigned) override {}
    void EraseAllCookies() override {}
    bool CollectGarbageFor(float) override { return false; }
    void CollectGarbage() override {}
    void IgnoreSSLCertificateErrors(bool) override {}
    bool IsIgnoringSSLCertificateErrors() const override { return false; }
    void RegisterGamepad(unsigned, const char*, unsigned, unsigned) override {}
    void UnregisterGamepad(unsigned) override {}
    void UpdateGamepadState(const Coherent::UIGT::GamepadState&) override {}
    void ClearFontCache() override {}
    bool AddFont(const void*, size_t) override { return false; }
    bool AddFontsFolder(const char*) override { return false; }
    ~HeadlessUISystem() override = default;
};

extern "C" Coherent::UIGT::UISystem* __cdecl CoherentInitializeUIGTSystem(
    const char*, const Coherent::UIGT::SystemSettings&, Coherent::LoggingGT::Severity,
    Coherent::LoggingGT::ILogHandler*, Coherent::UIGT::UISystemListener*)
{
    static HeadlessUISystem system;
    return &system;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
        DisableThreadLibraryCalls(instance);
    return TRUE;
}
