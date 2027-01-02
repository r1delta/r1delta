//=============================================================================//
//
// Purpose: Formatted text draws of the VGUI surface, with text capture.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "vguimatsurface/MatSystemSurface.h"
#include <atomic>

static void(*CMatSystemSurface__DrawColoredText)(IMatSystemSurface* thisptr, vgui::HFont font, int x, int y, int r, int g, int b, int a, const char* pszFormat, ...);
static void(*CMatSystemSurface__DrawColoredTextV)(IMatSystemSurface* thisptr, vgui::HFont font, int x, int y, int r, int g, int b, int a, const char* pszFormat, va_list args);

// Size of the game's own format buffer in DrawColoredText.
constexpr size_t DRAW_COLORED_TEXT_MAX_CHARS = 1024;

static thread_local std::string* s_pTextCapture = nullptr;

void MatSystemSurface_BeginTextCapture(std::string& svCapture)
{
	s_pTextCapture = &svCapture;
}

void MatSystemSurface_EndTextCapture()
{
	s_pTextCapture = nullptr;
}

void CMatSystemSurface::DrawColoredTextV(IMatSystemSurface* surface, vgui::HFont font, int x, int y, int r, int g, int b, int a, const char* pszFormat, va_list args)
{
	CMatSystemSurface__DrawColoredTextV(surface, font, x, y, r, g, b, a, pszFormat, args);
}

//-----------------------------------------------------------------------------
// Purpose: draws formatted text, or appends it to the active capture
//-----------------------------------------------------------------------------
void CMatSystemSurface::DrawColoredText(IMatSystemSurface* thisptr, vgui::HFont font, int x, int y, int r, int g, int b, int a, const char* pszFormat, ...)
{
	va_list args;
	va_start(args, pszFormat);

	if (!s_pTextCapture)
	{
		DrawColoredTextV(thisptr, font, x, y, r, g, b, a, pszFormat, args);
		va_end(args);
		return;
	}

	char szText[DRAW_COLORED_TEXT_MAX_CHARS];
	const int nLen = vsnprintf(szText, sizeof(szText), pszFormat, args);
	va_end(args);

	if (nLen > 0)
	{
		s_pTextCapture->append(szText);
		s_pTextCapture->push_back('\n');
	}
}

ON_DLL_LOAD("vguimatsurface.dll", VMatSystemSurfaceBindings, [](CModule&)
{
	// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
	Module_CheckedRVA(g_VGuiMatSurfaceDll, 0x109E0, "48 8B C4 57 48 81 EC 40 0C 00 00 48 C7 44 24 30 FE FF FF FF").GetPtr(CMatSystemSurface__DrawColoredTextV);
	LogFunAdr("CMatSystemSurface::DrawColoredTextV", CMatSystemSurface__DrawColoredTextV);
});

DECLARE_HOOK(VMatSystemSurface_CMatSystemSurface__DrawColoredText_Hook, "vguimatsurface.dll + 0x10B50 : 4C 8B DC 48 83 EC 58 49 8D 43 50 49 89 43 F0 49 8B 43 48 49", &CMatSystemSurface__DrawColoredText, static_cast<void (*)(IMatSystemSurface*, vgui::HFont, int, int, int, int, int, int, const char*, ...)>(&CMatSystemSurface::DrawColoredText), [] { return !IsDedicated(); });

namespace
{
constexpr size_t kMatSystemTextureMaterialOffset = 0x18;
constexpr unsigned kMaxCleanUpMaterialWarnings = 32;

static std::atomic<unsigned> s_nSkippedFreedMaterials{ 0 };

bool IsAddressInMaterialSystem(uintptr_t nAddress) noexcept
{
	HMODULE hMatSys = GetModuleHandleA("materialsystem_dx11.dll");
	if (!hMatSys)
		return false;

	const auto nBase = reinterpret_cast<uintptr_t>(hMatSys);
	const auto* pDos = reinterpret_cast<const IMAGE_DOS_HEADER*>(nBase);
	if (pDos->e_magic != IMAGE_DOS_SIGNATURE)
		return false;

	const auto* pNt = reinterpret_cast<const IMAGE_NT_HEADERS*>(nBase + static_cast<uintptr_t>(pDos->e_lfanew));
	if (pNt->Signature != IMAGE_NT_SIGNATURE)
		return false;

	const uintptr_t nEnd = nBase + static_cast<uintptr_t>(pNt->OptionalHeader.SizeOfImage);
	return nAddress >= nBase && nAddress < nEnd;
}
}

// Guard CMatSystemTexture::CleanUpMaterial against UAF during shutdown when two
// texture entries share the same uninitialized CMaterial* with refcount 1.
DECLARE_HOOK(VMatSystemSurface_CMatSystemTexture__CleanUpMaterial_Hook,
	"vguimatsurface.dll + 0xB04E0 : 48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B D9 33 F6 48 8B 49 18",
	[](auto& hook, void* pThis) -> void
{
	if (!pThis)
		return;

	auto** ppMaterial = reinterpret_cast<void**>(reinterpret_cast<uint8*>(pThis) + kMatSystemTextureMaterialOffset);
	void* const pMaterial = *ppMaterial;
	if (pMaterial)
	{
		const uintptr_t nVtable = *reinterpret_cast<const uintptr_t*>(pMaterial);
		if (!IsAddressInMaterialSystem(nVtable))
		{
			*ppMaterial = nullptr;
			if (s_nSkippedFreedMaterials.fetch_add(1, std::memory_order_relaxed) < kMaxCleanUpMaterialWarnings)
			{
				DevWarning(eDLL_T::UI,
					"R1Delta: CMatSystemTexture::CleanUpMaterial skipped freed/invalid CMaterial %p (vtable=0x%llx)\n",
					pMaterial, static_cast<unsigned long long>(nVtable));
			}
			return;
		}
	}

	hook.Original(pThis);
}, [] { return !IsDedicated(); });
