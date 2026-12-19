//=============================================================================//
//
// Purpose: Keep the VGUI text-entry language menu from constructing a menu
//          item with a null label.
//
// The menu builder (client.dll+0x6C2870) passes each language string through
// the localizer (client.dll+0x6C2800) and hands the result to the menu item
// constructor (client.dll+0x6E2B30). A missing localization token returned
// null, the label's string formatter then walked the null wide string and
// crashed at client.dll+0x7288B3. Fall back to the untranslated text.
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
