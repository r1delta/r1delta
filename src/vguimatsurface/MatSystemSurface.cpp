//=============================================================================//
//
// Purpose: Formatted text draws of the VGUI surface, with text capture.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "materialsystem/cmaterialsystem.h"
#include "vguimatsurface/MatSystemSurface.h"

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

//-----------------------------------------------------------------------------
// Purpose: while in scope, what this thread draws takes its vertices from the
//          reserved geometry pool. The scene draws first and may leave nothing
//          in the default pool, which made the HUD lose text and images for
//          whole frames.
//-----------------------------------------------------------------------------
class CReservedGeoPoolScope
{
public:
	CReservedGeoPoolScope() : m_pRenderContext(g_pMaterialSystem->GetRenderContext())
	{
		if (m_pRenderContext)
			m_pRenderContext->PushDynamicGeoPool(DYN_GEO_POOL_RESERVED);
	}
	~CReservedGeoPoolScope()
	{
		if (!m_pRenderContext)
			return;

		m_pRenderContext->PopDynamicGeoPool();
		m_pRenderContext->Release();
	}
	CReservedGeoPoolScope(const CReservedGeoPoolScope&) = delete;
	CReservedGeoPoolScope& operator=(const CReservedGeoPoolScope&) = delete;

private:
	IMatRenderContext* const m_pRenderContext;
};

//-----------------------------------------------------------------------------
// Purpose: paints a panel tree on the screen
//-----------------------------------------------------------------------------
DECLARE_HOOK(VMatSystemSurface_CMatSystemSurface__PaintTraverseEx_Hook, "vguimatsurface.dll + 0x10050 : 48 8B C4 57 41 54 41 55 41 56 41 57 48 83 EC 70 48 C7 40 88 FE FF FF FF",
	[](auto& hook, CMatSystemSurface* thisptr, VPANEL panel, bool bPaintPopups) -> void
{
	const CReservedGeoPoolScope poolScope;
	hook.Original(thisptr, panel, bPaintPopups);
}, [] { return !IsDedicated(); });

//-----------------------------------------------------------------------------
// Purpose: paints a panel in the world; the cockpit HUD is made of these
//-----------------------------------------------------------------------------
DECLARE_HOOK(VMatSystemSurface_CMatSystemSurface__DrawPanelIn3DSpace_Hook, "vguimatsurface.dll + 0x7430 : 40 56 57 41 56 48 83 EC 40 48 C7 44 24 30 FE FF FF FF 48 89 5C 24 68 48 89 6C 24 70 41 8B F9",
	[](auto& hook, CMatSystemSurface* thisptr, VPANEL panel, const VMatrix* pPanelCenterToWorld, int nPixelWidth, int nPixelHeight, float flWorldWidth, float flWorldHeight) -> void
{
	const CReservedGeoPoolScope poolScope;
	hook.Original(thisptr, panel, pPanelCenterToWorld, nPixelWidth, nPixelHeight, flWorldWidth, flWorldHeight);
}, [] { return !IsDedicated(); });

ON_DLL_LOAD("vguimatsurface.dll", VMatSystemSurfaceBindings, [](CModule&)
{
	// INVENTED NAME: no Source or binary evidence (docs/NAMES.md)
	Module_CheckedRVA(g_VGuiMatSurfaceDll, 0x109E0, "48 8B C4 57 48 81 EC 40 0C 00 00 48 C7 44 24 30 FE FF FF FF").GetPtr(CMatSystemSurface__DrawColoredTextV);
	LogFunAdr("CMatSystemSurface::DrawColoredTextV", CMatSystemSurface__DrawColoredTextV);
});

DECLARE_HOOK(VMatSystemSurface_CMatSystemSurface__DrawColoredText_Hook, "vguimatsurface.dll + 0x10B50 : 4C 8B DC 48 83 EC 58 49 8D 43 50 49 89 43 F0 49 8B 43 48 49", &CMatSystemSurface__DrawColoredText, static_cast<void (*)(IMatSystemSurface*, vgui::HFont, int, int, int, int, int, int, const char*, ...)>(&CMatSystemSurface::DrawColoredText), [] { return !IsDedicated(); });
