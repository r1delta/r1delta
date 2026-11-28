//=============================================================================//
//
// Purpose: Server driven HUD menu: tells the server when a menu timed out,
//          and the 'slot1' to 'slot10' commands that select menu items.
//
//=============================================================================//
#include "core/stdafx.h"
#include "core/init.h"
#include "engine/cmd.h"
#include "tier1/convar.h"
#include "engine/host.h"
#include "game/client/menu.h"
#include "game/client/hud.h"
#include "game/client/iclientmode.h"
#include "vgui_controls/AnimationController.h"

static void(*CHudMenu__OnThink)(void* thisptr);
static void(*CHudMenu__HideMenu)(CHudMenu* thisptr);
static uint8* g_pHudArray;
static IClientMode** g_ppClientModeArray;


void CHudMenu::HideMenu()
{
	CHudMenu__HideMenu(this);
}


// Menu items that 'slotN' commands select.
constexpr int MENU_SLOT_COUNT = 10;

// Bytes of a "menuselect N" command.
constexpr size_t MENUSELECT_COMMAND_SIZE = 32;

//-----------------------------------------------------------------------------
// Purpose: the CHudMenu of the first split screen slot, or null
//-----------------------------------------------------------------------------
static CHudMenu* HudMenu_Find()
{
	return static_cast<CHudMenu*>(reinterpret_cast<CHud*>(g_pHudArray)->FindElement("CHudMenu"));
}

//-----------------------------------------------------------------------------
// Purpose: starts a HUD animation sequence of the first split screen slot
//-----------------------------------------------------------------------------
static void HudMenu_StartAnimationSequence(const char* const pszSequenceName)
{
	IClientMode* const pClientMode = g_ppClientModeArray[0];

	if (!pClientMode)
		return;

	vgui::AnimationController* const pController = pClientMode->GetViewportAnimationController();

	if (!pController)
		return;

	vgui::Panel* const pParent = pController->GetParent();
	pController->StartAnimationSequence(pParent, pszSequenceName);
}

//-----------------------------------------------------------------------------
// Purpose: CHudMenu::SelectMenuItem, which the TFO client does not contain:
//          sends "menuselect N" for a selectable item and closes the menu
//-----------------------------------------------------------------------------
void CHudMenu::SelectMenuItem(const int nItem)
{
	if (nItem <= 0 || !(ValidSlots() & (1 << (nItem - 1))))
		return;

	char szCommand[MENUSELECT_COMMAND_SIZE];
	snprintf(szCommand, sizeof(szCommand), "menuselect %d\n", nItem);
	Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, szCommand);

	SelectedItem() = nItem;
	HudMenu_StartAnimationSequence("MenuPulse");
	HideMenu();
}

//-----------------------------------------------------------------------------
// Purpose: 'slotN': selects item N of the active menu
//-----------------------------------------------------------------------------
template <int N>
static void HudMenu_Slot_f(const CCommand& /*args*/)
{
	CHudMenu* const pMenu = HudMenu_Find();

	if (pMenu && pMenu->Active())
		pMenu->SelectMenuItem(N);
}

//-----------------------------------------------------------------------------
// Purpose: registers 'slot1' to 'slot10'; client only, once the cvar system
//          and the client are up
//-----------------------------------------------------------------------------
static void HudMenu_OnHostInit()
{
	static const FnCommandCallback_t s_SlotCallbacks[MENU_SLOT_COUNT] =
	{
		&HudMenu_Slot_f<1>, &HudMenu_Slot_f<2>, &HudMenu_Slot_f<3>, &HudMenu_Slot_f<4>, &HudMenu_Slot_f<5>,
		&HudMenu_Slot_f<6>, &HudMenu_Slot_f<7>, &HudMenu_Slot_f<8>, &HudMenu_Slot_f<9>, &HudMenu_Slot_f<10>,
	};

	static const char* const s_pszSlotNames[MENU_SLOT_COUNT] =
	{
		"slot1", "slot2", "slot3", "slot4", "slot5", "slot6", "slot7", "slot8", "slot9", "slot10",
	};

	static const char* const s_pszSlotHelp[MENU_SLOT_COUNT] =
	{
		"Select menu slot 1", "Select menu slot 2", "Select menu slot 3", "Select menu slot 4", "Select menu slot 5",
		"Select menu slot 6", "Select menu slot 7", "Select menu slot 8", "Select menu slot 9", "Select menu slot 10",
	};

	if (IsDedicated())
		return;

	// Registered for the rest of the process, like the game's own commands.
	for (int i = 0; i < MENU_SLOT_COUNT; i++)
		new ConCommand(s_pszSlotNames[i], s_SlotCallbacks[i], s_pszSlotHelp[i], FCVAR_NONE);
}

//-----------------------------------------------------------------------------
// Purpose: a menu that times out closes on the client only; tell the server
//          so it can clean up the menu
//-----------------------------------------------------------------------------
void CHudMenu::OnThink(void* thisptr)
{
	const bool& bMenuDisplayed = *reinterpret_cast<const bool*>(
		reinterpret_cast<uintp>(thisptr) + CHUDMENU_PANEL_MENU_DISPLAYED_OFFSET);

	const bool bWasDisplayed = bMenuDisplayed;
	CHudMenu__OnThink(thisptr);

	if (bWasDisplayed && !bMenuDisplayed)
		Cbuf_AddText(ECommandTarget_t::CBUF_FIRST_PLAYER, "menuselect -1\n");
}

ON_DLL_LOAD_CLIENT("client.dll", VHudMenuBindings, [](CModule&)
{
	Module_CheckedRVA(g_ClientDll, 0x206AC0, "40 53 48 83 EC 20 F3 0F 10 81 00 03 00 00 48 8B 05 ?? ?? ?? ??").GetPtr(CHudMenu__HideMenu);
	g_pHudArray = g_ClientDll.Offset(0xE61220).RCast<uint8*>();
	g_ppClientModeArray = g_ClientDll.Offset(0x17B8BF8).RCast<IClientMode**>();
	LogFunAdr("CHudMenu::HideMenu", CHudMenu__HideMenu);
	LogVarAdr("g_pHudArray", g_pHudArray);
	LogVarAdr("g_ppClientModeArray", g_ppClientModeArray);
});

DECLARE_HOOK(VHudMenu_CHudMenu__OnThink, "client.dll + 0x2062E0 : 80 B9 88 02 00 00 00 74 24 48 8B 05 ?? ?? ?? ?? F3 0F 10 40 10", &CHudMenu__OnThink, &CHudMenu::OnThink);

ON_DLL_LOAD_CLIENT("client.dll", VHudMenuPatches, [](CModule&)
{
	Host_AddInitCallback(&HudMenu_OnHostInit);
});
