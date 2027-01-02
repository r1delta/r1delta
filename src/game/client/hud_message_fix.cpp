//=============================================================================//
// Purpose: CHudMessage::Paint draws its text centered against the full screen
//          width (ISurface::GetScreenSize), but VGUI clips the paint to the
//          HudMessage panel. hudlayout.res gives that panel a 640x480 box,
//          which is scaled from the screen height: on 16:9 and wider displays
//          the panel is narrower than the screen, so the right side of long
//          center messages ("Your Titan's loadout will change for its next
//          Titanfall.") is cut off.
//
//          Crucially, CMatSystemSurface::DrawUnicodeChar buffers glyphs until
//          DrawFlushText() (which normally runs later inside PopMakeCurrent(),
//          where sub_18000A570 re-clips every buffered glyph against the active
//          clip rect!). Therefore we MUST flush buffered text both before
//          widening the clip and BEFORE restoring the panel clip afterwards.
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"

namespace
{
typedef void (*DrawFlushText_t)(void*);
typedef void (*GetScreenSize_t)(void*, int*, int*);
typedef void (*GetClipRect_t)(void*, int*, int*, int*, int*);
typedef void (*SetClipRect_t)(void*, int, int, int, int);

void (*s_pChudMessagePaint)(void*);

// CMatSystemSurface (VGUI_Surface031) vtable slots verified in vguimatsurface.dll:
//   0x108 DrawFlushText (0x18000E180)
//   0x198 GetScreenSize (0x18000F140)
//   0x4D0 GetClipRect   (0x180012960)
//   0x4D8 SetClipRect   (0x1800129A0)
constexpr size_t ISURFACE_DRAW_FLUSH_TEXT = 0x108 / sizeof(void*);
constexpr size_t ISURFACE_GET_SCREEN_SIZE = 0x198 / sizeof(void*);
constexpr size_t ISURFACE_GET_CLIP_RECT = 0x4D0 / sizeof(void*);
constexpr size_t ISURFACE_SET_CLIP_RECT = 0x4D8 / sizeof(void*);

void* HudMessage_Surface()
{
	void** const ppSurface = *g_ClientDll.Offset(0xC7CF00).RCast<void***>();
	return reinterpret_cast<void*>(ppSurface);
}

bool HudMessage_ExpandClip(void* surface, int (&saved)[4], int& width, int& height)
{
	if (!surface)
		return false;
	void** const pVTable = *reinterpret_cast<void***>(surface);
	if (!pVTable)
		return false;

	reinterpret_cast<GetScreenSize_t>(pVTable[ISURFACE_GET_SCREEN_SIZE])(surface, &width, &height);
	reinterpret_cast<GetClipRect_t>(pVTable[ISURFACE_GET_CLIP_RECT])(surface, &saved[0], &saved[1], &saved[2], &saved[3]);
	if (width <= 0 || height <= 0)
		return false;

	// Flush any pending text batched under the previous panel clip before widening.
	reinterpret_cast<DrawFlushText_t>(pVTable[ISURFACE_DRAW_FLUSH_TEXT])(surface);
	reinterpret_cast<SetClipRect_t>(pVTable[ISURFACE_SET_CLIP_RECT])(surface, 0, 0, width, height);
	return true;
}

void HudMessage_RestoreClip(void* surface, const int (&saved)[4])
{
	void** const pVTable = *reinterpret_cast<void***>(surface);
	// Flush all CHudMessage text while the full-screen clip rect is still active;
	// otherwise PopMakeCurrent() will flush and clip every glyph against `saved`.
	reinterpret_cast<DrawFlushText_t>(pVTable[ISURFACE_DRAW_FLUSH_TEXT])(surface);
	reinterpret_cast<SetClipRect_t>(pVTable[ISURFACE_SET_CLIP_RECT])(surface, saved[0], saved[1], saved[2], saved[3]);
}

void HudMessage_Paint(void* panel)
{
	void* const surface = HudMessage_Surface();
	int saved[4] = { 0, 0, 0, 0 };
	int width = 0, height = 0;
	bool expanded = false;
	__try
	{
		expanded = HudMessage_ExpandClip(surface, saved, width, height);
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		expanded = false;
	}
	s_pChudMessagePaint(panel);
	if (expanded)
	{
		__try
		{
			HudMessage_RestoreClip(surface, saved);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}
}
}

DECLARE_HOOK(HudMessagePaint, "client.dll + 0x208C80 : 48 8B C4 41 56 48 81 EC 80 00 00 00 F3 0F 10 81 40 04 00 00",
	&s_pChudMessagePaint, &HudMessage_Paint, [] { return !IsDedicated(); });
