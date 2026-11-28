//=============================================================================//
//
// Purpose: Overlay drawing on the game's VGUI panels.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "vpc/interfaces.h"
#include "vgui/vgui_paint.h"

// Names the panels give themselves (vgui::Panel constructor argument).
static const char* const s_PaintPanelNames[static_cast<int>(EVGuiPaintPanel::COUNT)] =
{
	"MatSystemTopPanel", // vguimatsurface CMatSystemSurface::Init
	"CBaseModPanel"      // client BaseModUI::CBaseModPanel constructor
};

static vgui::VPANEL s_PaintPanels[static_cast<int>(EVGuiPaintPanel::COUNT)];

static std::vector<VGuiPaintCallback_t>& VGui_GetPaintCallbacks(const EVGuiPaintPanel ePanel)
{
	static std::vector<VGuiPaintCallback_t> s_Callbacks[static_cast<int>(EVGuiPaintPanel::COUNT)];
	return s_Callbacks[static_cast<int>(ePanel)];
}

//-----------------------------------------------------------------------------
// Purpose: registers a callback that paints on top of a panel
//-----------------------------------------------------------------------------
void VGui_AddPaintCallback(const EVGuiPaintPanel ePanel, const VGuiPaintCallback_t pfnCallback)
{
	Assert(pfnCallback);
	VGui_GetPaintCallbacks(ePanel).push_back(pfnCallback);
}

//-----------------------------------------------------------------------------
// Purpose: fetches the surface interface the first time a panel paints; by
//          then vguimatsurface.dll created it
//-----------------------------------------------------------------------------
static void VGui_InitInterfaces(vgui::IPanel* const pPanel)
{
	g_pVGuiPanel = pPanel;

	const CreateInterfaceFn pfnFactory = g_VGuiMatSurfaceDll.GetExportedSymbol("CreateInterface").RCast<CreateInterfaceFn>();

	if (pfnFactory)
		g_pVGuiSurface = reinterpret_cast<vgui::ISurface*>(pfnFactory("VGUI_Surface031", nullptr));

	if (!g_pVGuiSurface)
		Error(eDLL_T::CLIENT, SDK_FATAL_EXIT_CODE, "vguimatsurface.dll does not provide VGUI_Surface031\n");
}

//-----------------------------------------------------------------------------
// Purpose: paints a panel and its children, then the SDK's callbacks for it
//-----------------------------------------------------------------------------
DECLARE_HOOK(VPanelWrapper_PaintTraverse, "vgui2.dll + 0x25860 : 48 8B 4A 40 45 0F B6 D0 45 0F B6 C1 41 0F B6 D2 48 8B 01",
	[](auto& hook, vgui::IPanel* thisptr, vgui::VPANEL vguiPanel, bool bForceRepaint, bool bAllowForce) -> void
{
	hook.Original(thisptr, vguiPanel, bForceRepaint, bAllowForce);

	if (!g_pVGuiSurface)
		VGui_InitInterfaces(thisptr);

	for (int i = 0; i < static_cast<int>(EVGuiPaintPanel::COUNT); i++)
	{
		if (!s_PaintPanels[i])
		{
			const char* const pszName = thisptr->GetName(vguiPanel);

			if (pszName && !strcmp(pszName, s_PaintPanelNames[i]))
				s_PaintPanels[i] = vguiPanel;
		}

		if (s_PaintPanels[i] != vguiPanel)
			continue;

		for (const VGuiPaintCallback_t pfnCallback : VGui_GetPaintCallbacks(static_cast<EVGuiPaintPanel>(i)))
			pfnCallback(g_pVGuiSurface);
	}
}, [] { return !IsDedicated(); });

