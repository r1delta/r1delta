//=============================================================================//
// Purpose: Native FPS panel painting and watermark text capture.
//=============================================================================//
#include "core/stdafx.h"
#include "game/client/vgui_fpspanel.h"
#include "game/client/overlay_watermark.h"
#include "vguimatsurface/MatSystemSurface.h"

static void(*CFPSPanel__Paint)(CFPSPanel* thisptr);

void CFPSPanel::Paint(CFPSPanel* thisptr)
{
	std::string* const pCapture = Watermark_BeginFpsTextFrame();
	if (!pCapture)
	{
		CFPSPanel__Paint(thisptr);
		return;
	}

	MatSystemSurface_BeginTextCapture(*pCapture);
	CFPSPanel__Paint(thisptr);
	MatSystemSurface_EndTextCapture();
}

DECLARE_HOOK(VWatermark_CFPSPanel__Paint, "client.dll + 0x312290 : 48 8B C4 48 89 48 08 55 53 56 57 41 54 41 55 41 56 41 57", &CFPSPanel__Paint, static_cast<void(*)(CFPSPanel*)>(&CFPSPanel::Paint));
