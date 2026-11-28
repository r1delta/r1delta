//=============================================================================//
//
// Purpose: The damage indicator panel releases its HUD slot when destroyed.
//
// -----------------------------------------------------------------------------
// The panel registers itself in g_pDamageIndicator[slot]. The retail
// destructor (client.dll+0x48ED90) clears that entry only while
// engine->IsLocalPlayerResolvable() is true, and it indexes the table with the
// active split screen slot instead of the panel's own. At level shutdown the
// screen is destroyed while the local player is not resolvable, so the entry
// keeps the freed panel until the next map's Player_AddClient builds a new one
// (after the first snapshot has created entities): script natives that append
// to "the" damage indicator (AddGrenadeIndicator, AddDamageIndicator) write
// through the freed panel in that window. The destructor here releases the
// entry that names the panel, whatever the player state is.
//
//=============================================================================//
#include "core/stdafx.h"

static void** g_pDamageIndicator;
constexpr size_t CHUD_DAMAGE_INDICATOR_SLOT_OFFSET = 0x2F0;

//-----------------------------------------------------------------------------
// Purpose: clears the slot the panel registered in, unless a newer panel owns it
//-----------------------------------------------------------------------------
DECLARE_HOOK(HudDamageIndicatorDestructor,
	"client.dll + 0x48ED90 : 40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 40",
	[](auto& hook, void* const thisptr) -> void
{
	const int nSlot = *reinterpret_cast<const int*>(static_cast<const uint8*>(thisptr) + CHUD_DAMAGE_INDICATOR_SLOT_OFFSET);

	hook.Original(thisptr);

	if (nSlot >= 0 && g_pDamageIndicator[nSlot] == thisptr)
	{
		DevMsg(eDLL_T::CLIENT, "Released the damage indicator HUD slot %d held by a destroyed panel\n", nSlot);
		g_pDamageIndicator[nSlot] = nullptr;
	}
});

ON_DLL_LOAD_CLIENT("client.dll", HudDamageIndicatorSlots, [](CModule& module)
{
	g_pDamageIndicator = module.Offset(0x17BC148).RCast<void**>();
});
