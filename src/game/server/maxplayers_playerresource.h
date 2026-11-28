//=============================================================================//
//
// Purpose: CPlayerResource ("player_manager", DT_PlayerResource) with its 13
//          per-player arrays sized for MAX_PLAYER_ARRAY_SDK entity indices
//          (docs/re/limits.md 1.5.1, Appendix C; docs/re/limits_impl.md).
//
// The stock arrays are inside the object, so the object grows and new arrays
// are appended at its old end; every instruction that addresses an array, the
// SendTable builder, the object size and the Spawn reset loop are rewritten.
// The builder and the class factory run after the module is mapped (CRT
// initializers, entity creation), so patching at attach covers them.
// The table is networked with fewer array props than the object holds
// (game/shared/maxplayers_playerresource_net.h): 13 x 65 flat props exceed
// the engine's per-class limit of 600.
//
//=============================================================================//
#ifndef SERVER_MAXPLAYERS_PLAYERRESOURCE_H
#define SERVER_MAXPLAYERS_PLAYERRESOURCE_H


#endif // SERVER_MAXPLAYERS_PLAYERRESOURCE_H
