//=============================================================================//
// Purpose: Native CFPSPanel entry implemented in game/client/vgui_fpspanel.cpp
//          in Valve Source SDK 2013. Valve's
//          ifpspanel.h exposes IFPSPanel, not this private implementation class.
//          Native-owned Panel inheritance; storage remains accessed by its owner.
//=============================================================================//
#ifndef VGUI_FPSPANEL_H
#define VGUI_FPSPANEL_H

#include "vgui_controls/Panel.h"

class CFPSPanel : public vgui::Panel
{
public:
	void ApplySchemeSettings(vgui::IScheme*) override;
	void Paint() override;
	void OnTick() override;
	virtual void DumpStats(); // 226
	virtual bool ShouldDraw(); // 227
	static void Paint(CFPSPanel* thisptr);
protected:
	CFPSPanel() = delete;
	~CFPSPanel() override;
};

#endif // VGUI_FPSPANEL_H
