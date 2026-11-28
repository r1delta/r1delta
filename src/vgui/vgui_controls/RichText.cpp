//=============================================================================//
// Purpose: Native VGUI text stream methods and fading.
//=============================================================================//
#include "core/stdafx.h"
#include "vgui_controls/RichText.h"
#include "vgui/ISystem.h"

static void(*vgui__RichText__InsertChar)(vgui::RichText* thisptr, wchar_t wch);
static void(*vgui__RichText__InsertString)(vgui::RichText* thisptr, const wchar_t* pwszText);
static void(*vgui__RichText__InsertColorChange)(vgui::RichText* thisptr, Color color);
static void(*CUtlMemory_TFormatStream__Grow)(void* pUtlMemory, int64 nCount);
static vgui::ISystem** g_ppVGuiSystem;

ON_DLL_LOAD_CLIENT("client.dll", VGuiRichTextBindings, [](CModule&)
{
	Module_CheckedRVA(g_ClientDll, 0x6B9220, "66 83 FA 0D 0F 84 D3 00 00 00 48 89 74 24 18 57 48 83 EC 20").GetPtr(vgui__RichText__InsertChar);
	Module_CheckedRVA(g_ClientDll, 0x6B9420, "48 89 5C 24 10 56 48 83 EC 20 0F B7 02 48 8B DA 48 8B F1").GetPtr(vgui__RichText__InsertString);
	Module_CheckedRVA(g_ClientDll, 0x6B7240, "40 53 57 48 83 EC 38 8B 81 C8 02 00 00 48 8D 99 B0 02 00 00").GetPtr(vgui__RichText__InsertColorChange);
	Module_CheckedRVA(g_ClientDll, 0x6BA630, "40 53 48 83 EC 20 4C 8B 49 10 48 8B D9 4D 85 C9 0F 88").GetPtr(CUtlMemory_TFormatStream__Grow);
	g_ppVGuiSystem = g_ClientDll.Offset(0xC7D018).RCast<vgui::ISystem**>();
	LogFunAdr("vgui::RichText::InsertChar", vgui__RichText__InsertChar);
	LogFunAdr("vgui::RichText::InsertString", vgui__RichText__InsertString);
	LogFunAdr("vgui::RichText::InsertColorChange", vgui__RichText__InsertColorChange);
	LogFunAdr("CUtlMemory<TFormatStream>::Grow", CUtlMemory_TFormatStream__Grow);
	LogVarAdr("g_ppVGuiSystem", g_ppVGuiSystem);
});
template<> void CUtlMemory<vgui::TFormatStream>::Grow(intp num)
{
	CUtlMemory_TFormatStream__Grow(this, num);
}

void vgui::RichText::InsertChar(wchar_t wch)
{
	vgui__RichText__InsertChar(this, wch);
}

void vgui::RichText::InsertString(const wchar_t* pwszText)
{
	vgui__RichText__InsertString(this, pwszText);
}

void vgui::RichText::InsertColorChange(Color color)
{
	vgui__RichText__InsertColorChange(this, color);
}
//-----------------------------------------------------------------------------
// Purpose: RichText::InsertFade, which the TFO client only kept as a copy for
//          (-1, -1); same body as the 2015 client's: the fade applies to the
//          format stream entry that covers the text inserted last
//-----------------------------------------------------------------------------
void vgui::RichText::InsertFade(const float flSustain, const float flLength)
{
	vgui::RichText* const pRichText = this;
	const float flFadeStart = static_cast<float>((*g_ppVGuiSystem)->GetCurrentTime()) + flSustain;

	const int nCount = pRichText->FormatStreamCount();
	const int nTextCount = pRichText->TextStreamCount();
	vgui::TFormatStream& prevItem = pRichText->FormatStreamMemory()[nCount - 1];

	if (prevItem.textStreamIndex == nTextCount)
	{
		prevItem.flFadeStartTime = flFadeStart;
		prevItem.flFadeLength = flLength;
		prevItem.flFadeSustain = flSustain;
		prevItem.iOriginalAlpha = prevItem.color.a();
		return;
	}

	vgui::TFormatStream streamItem = prevItem;
	streamItem.textStreamIndex = nTextCount;

	prevItem.flFadeStartTime = flFadeStart;
	prevItem.flFadeLength = flLength;
	prevItem.flFadeSustain = flSustain;
	prevItem.iOriginalAlpha = prevItem.color.a();

	const int64 nGrow = int64(nCount) + 1 - pRichText->FormatStreamAllocationCount();

	if (nGrow > 0)
		pRichText->FormatStreamUtlMemory().Grow(nGrow);

	pRichText->FormatStreamMemory()[nCount] = streamItem;
	pRichText->FormatStreamCount() = nCount + 1;
}
