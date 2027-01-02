//=============================================================================//
//
// Purpose: Keep VGUI text-entry language menus and TextImage::SetText from
//          dereferencing a null wide string at client.dll+0x7288B3.
//
// TextEntry::CreateEditMenu (client.dll+0x6C2870) calls the localizer helper
// (client.dll+0x6C2800) for language items AND inlines direct localizer calls
// for ConversionModeMenu and SentenceModeMenu before passing the wide string
// to Menu::AddCheckableMenuItem (0x6E2B30) -> TextImage::SetText (0x728930) ->
// sub_1807288A0 (0x7288B3). Guarding both 0x6C2800 and TextImage::SetText
// closes all missing-localization null-pointer paths.
//
//=============================================================================//
#include "core/stdafx.h"

static const wchar_t* const UI_NULL_LOCALIZED_LABEL_FALLBACK = L"";

DECLARE_HOOK(UIClient_LocalizedMenuLabel, "client.dll + 0x6C2800 : 48 81 EC 28 02 00 00 48 8B D1 48 85 C9 75 0F 48 8D 05 1A 70 1C 00 48 81 C4 28 02 00 00 C3 66 83",
	[](auto& hook, const wchar_t* pszText) -> const wchar_t*
{
	const wchar_t* const pszLabel = hook.Original(pszText);
	if (pszLabel)
		return pszLabel;

	return pszText ? pszText : UI_NULL_LOCALIZED_LABEL_FALLBACK;
});

// vgui::TextImage::SetText(wchar_t const*, int, int, int): guards the direct
// caller of sub_1807288A0 (client.dll+0x7288B3) against null wide strings.
DECLARE_HOOK(UIClient_TextImageSetTextWide,
	"client.dll + 0x728930 : 48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83",
	[](auto& hook, void* pThis, const wchar_t* pwszText, int64 a3, int64 a4, int64 a5) -> void*
{
	if (!pwszText)
		pwszText = UI_NULL_LOCALIZED_LABEL_FALLBACK;

	return hook.Original(pThis, pwszText, a3, a4, a5);
});
