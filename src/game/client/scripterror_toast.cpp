//=============================================================================//
//
// Purpose: Script error toast.
//
// When the server, client or UI script VM reports an error (runtime or
// compile), a light grey toast "Internal <Server|Client|UI> script error"
// shows in the top left corner for 10 seconds, flashing yellow for the first
// half second, with the icon 'ui/menu/r1delta/error'. One slot per VM. Once
// the anonymous report of the error is uploaded, its code follows:
// "(#<code>)", or "(#<code>!)" when the service had not seen it before.
//
//=============================================================================//
#include "core/stdafx.h"
#include "tier1/cvar.h"
#include "vscript/vscript.h"
#include "vgui/vgui_paint.h"
#include "networksystem/scripterror_telemetry.h"

#include <chrono>

static ConVar delta_script_errors_notification("delta_script_errors_notification", "1", FCVAR_GAMEDLL | FCVAR_ARCHIVE_PLAYERPROFILE,
	"Show a notification whenever a script error occurs");

constexpr int SCRIPT_ERROR_CONTEXTS = static_cast<int>(SQCONTEXT::COUNT);

constexpr double TOAST_DURATION = 10.0;
constexpr double TOAST_FLASH_DURATION = 0.5;
constexpr int TOAST_FLASH_ALPHA_RATE = 510; // Alpha per second of the fading flash.

constexpr int TOAST_X = 32;
constexpr int TOAST_FIRST_Y = 32;
constexpr int TOAST_SLOT_PITCH = 40;
constexpr int TOAST_TALL = 30;
constexpr int TOAST_TEXT_PADDING = 48; // Toast width beyond the text.
constexpr int TOAST_TEXT_X = 34;
constexpr int TOAST_TEXT_Y = 8;
constexpr int TOAST_SHADOW_OFFSET = 2;
constexpr int TOAST_ICON_OFFSET = 6;
constexpr int TOAST_ICON_SIZE = 16;
constexpr double TOAST_ICON_PULSE_RATE = 30.0;

constexpr int TOAST_FONT_TALL = 13;
constexpr int TOAST_FONT_WEIGHT = 800;

// Errors reported per VM; written on the VM's thread, read by the paint.
static std::atomic<uint32> s_nErrorCount[SCRIPT_ERROR_CONTEXTS];

// Telemetry report of the latest error per VM, 0 when that error started no
// report (compile errors); written before the count.
static std::atomic<uint64> s_nErrorReportSequence[SCRIPT_ERROR_CONTEXTS];

// Telemetry report sequence seen at the previous error, per VM; only touched
// on the VM's thread.
static uint64 s_nPrevReportSequence[SCRIPT_ERROR_CONTEXTS];

struct DisplayedScriptError_t
{
	uint32 m_nErrorCount;
	uint64 m_nReportSequence; // Telemetry report of the shown error; 0 for none.
	double m_flReceivedAt;      // 0 while no toast shows.
};

static DisplayedScriptError_t s_DisplayedErrors[SCRIPT_ERROR_CONTEXTS];

static vgui::HFont s_hToastFont = 0;
static int s_nToastFontScreenWide = 0;
static int s_nToastFontScreenTall = 0;
static vgui::HTextureID s_nIconTexture = -1;

//-----------------------------------------------------------------------------
// Purpose: counts the error and remembers its telemetry report. The telemetry
//          subscribes when engine.dll maps, before this one (client.dll), so
//          it has captured this error already: a sequence that moved since
//          the previous error is the report of this error.
//-----------------------------------------------------------------------------
static void ScriptErrorToast_OnError(const ScriptErrorInfo_t& info)
{
	const int nContext = static_cast<int>(info.m_Context);

	ScriptErrorReportStatus_t status;
	const uint64 nSequence = ScriptErrorTelemetry_GetStatus(info.m_Context, status) ? status.m_nSequence : 0;
	const bool bNewReport = nSequence != s_nPrevReportSequence[nContext];
	s_nPrevReportSequence[nContext] = nSequence;

	s_nErrorReportSequence[nContext].store(bNewReport ? nSequence : 0, std::memory_order_relaxed);
	s_nErrorCount[nContext].fetch_add(1, std::memory_order_release);
}

static double ScriptErrorToast_Now()
{
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

//-----------------------------------------------------------------------------
// Purpose: draws the toasts of the VMs that reported an error recently
//-----------------------------------------------------------------------------
static void ScriptErrorToast_Paint(vgui::ISurface* const pSurface)
{
	if (!delta_script_errors_notification.GetBool())
		return;

	static const wchar_t* const s_ContextNames[SCRIPT_ERROR_CONTEXTS] = { L"Server", L"Client", L"UI" };

	const double flNow = ScriptErrorToast_Now();
	int y = TOAST_FIRST_Y;

	for (int i = 0; i < SCRIPT_ERROR_CONTEXTS; i++)
	{
		DisplayedScriptError_t& displayed = s_DisplayedErrors[i];
		const uint32 nErrorCount = s_nErrorCount[i].load(std::memory_order_acquire);

		if (nErrorCount != displayed.m_nErrorCount)
		{
			displayed.m_nErrorCount = nErrorCount;
			displayed.m_nReportSequence = s_nErrorReportSequence[i].load(std::memory_order_relaxed);
			displayed.m_flReceivedAt = flNow;
		}

		if (displayed.m_flReceivedAt == 0.0)
			continue;

		if (displayed.m_flReceivedAt < flNow - TOAST_DURATION)
		{
			displayed.m_flReceivedAt = 0.0;
			continue;
		}

		// The code once the report of the shown error is uploaded.
		ScriptErrorReportStatus_t status;
		const bool bHasCode = displayed.m_nReportSequence != 0
			&& ScriptErrorTelemetry_GetStatus(static_cast<SQCONTEXT>(i), status)
			&& status.m_nSequence == displayed.m_nReportSequence && status.m_bHasCode;

		int nScreenWide = 0, nScreenTall = 0;
		pSurface->GetScreenSize(nScreenWide, nScreenTall);

		// A video mode change drops the surface's fonts; create it again.
		if (!s_hToastFont || nScreenWide != s_nToastFontScreenWide || nScreenTall != s_nToastFontScreenTall)
		{
			s_hToastFont = pSurface->CreateFont();
			pSurface->SetFontGlyphSet(s_hToastFont, "Tahoma", TOAST_FONT_TALL, TOAST_FONT_WEIGHT, 0, 0, vgui::ISurface::FONTFLAG_ANTIALIAS);
			s_nToastFontScreenWide = nScreenWide;
			s_nToastFontScreenTall = nScreenTall;
		}

		if (s_nIconTexture < 0)
		{
			s_nIconTexture = pSurface->CreateNewTextureID(false);
			pSurface->DrawSetTextureFile(s_nIconTexture, "ui/menu/r1delta/error", 0, false);
		}

		wchar_t wszText[128];

		if (bHasCode)
		{
			wchar_t wszCode[SCRIPT_ERROR_MAX_CODE_LEN + 1] = {};

			// The code is ASCII.
			for (size_t j = 0; j < SCRIPT_ERROR_MAX_CODE_LEN && status.m_szCode[j]; j++)
				wszCode[j] = static_cast<unsigned char>(status.m_szCode[j]);

			swprintf_s(wszText, L"Internal %ls script error (#%ls%ls)", s_ContextNames[i], wszCode, status.m_bIsNew ? L"!" : L"");
		}
		else
		{
			swprintf_s(wszText, L"Internal %ls script error", s_ContextNames[i]);
		}

		int nTextWide = 0, nTextTall = 0;
		pSurface->GetTextSize(s_hToastFont, wszText, nTextWide, nTextTall);

		const int x = TOAST_X;
		const int nWide = nTextWide + TOAST_TEXT_PADDING;

		pSurface->DrawSetColor(40, 40, 40, 255);
		pSurface->DrawFilledRect(x + TOAST_SHADOW_OFFSET, y + TOAST_SHADOW_OFFSET,
			x + TOAST_SHADOW_OFFSET + nWide, y + TOAST_SHADOW_OFFSET + TOAST_TALL);
		pSurface->DrawSetColor(240, 240, 240, 255);
		pSurface->DrawFilledRect(x, y, x + nWide, y + TOAST_TALL);

		const double flFlashLeft = displayed.m_flReceivedAt - (flNow - TOAST_FLASH_DURATION);

		if (flFlashLeft > 0.0)
		{
			pSurface->DrawSetColor(255, 200, 0, static_cast<int>(flFlashLeft * TOAST_FLASH_ALPHA_RATE));
			pSurface->DrawFilledRect(x, y, x + nWide, y + TOAST_TALL);
		}

		pSurface->DrawSetTextFont(s_hToastFont);
		pSurface->DrawSetTextColor(90, 90, 90, 255);
		pSurface->DrawSetTextPos(x + TOAST_TEXT_X, y + TOAST_TEXT_Y);
		pSurface->DrawPrintText(wszText, static_cast<int>(wcslen(wszText)));

		// Pulsing icon.
		pSurface->DrawSetColor(255, 255, 255, static_cast<int>(150.0 + std::sin(y + flNow * TOAST_ICON_PULSE_RATE) * 100.0));
		pSurface->DrawSetTexture(s_nIconTexture);
		pSurface->DrawTexturedRect(x + TOAST_ICON_OFFSET, y + TOAST_ICON_OFFSET,
			x + TOAST_ICON_OFFSET + TOAST_ICON_SIZE, y + TOAST_ICON_OFFSET + TOAST_ICON_SIZE);

		y += TOAST_SLOT_PITCH;
	}
}

ON_DLL_LOAD_CLIENT("client.dll", VScriptErrorToastPatches, [](CModule&)
{
	SQVM_AddErrorCallback(&ScriptErrorToast_OnError);

	// The game UI panel paints its popups after the root panel, so the
	// toasts are drawn on top of both (as the original).
	VGui_AddPaintCallback(EVGuiPaintPanel::TOP, &ScriptErrorToast_Paint);
	VGui_AddPaintCallback(EVGuiPaintPanel::BASE_MOD, &ScriptErrorToast_Paint);
});
