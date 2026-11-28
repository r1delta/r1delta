//=============================================================================//
//
// Purpose: The lobby's out-of-game world.
//
//=============================================================================//
#include "core/stdafx.h"

//-----------------------------------------------------------------------------
// Purpose: the lobby states preload the out-of-game world, the map
//          'mp_lobby_02', which ships only in the TFO .pkg fileset; loading
//          it during a server spawn ends in
//          Host_Error("CMapLoadHelper::Init, unable to open"). The game has
//          no out-of-game world, so the preload returns the way it does
//          under '-tools'.
//-----------------------------------------------------------------------------
DECLARE_HOOK(LoadOutGameWorld, "client.dll + 0x211480 : 48 8B C4 48 89 48 08 55 57 41 54 41 56 41 57 48 8D 6C 24 90",
	[](auto&, void* /*thisptr*/) -> unsigned char
{
	return false;
});
