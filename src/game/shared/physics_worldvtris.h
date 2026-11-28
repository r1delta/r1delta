//=============================================================================//
//
// Purpose: virtual tricoll registration limit of the world physics in the
//          game DLLs (server_local.dll and client.dll)
//
// A map's world physics (lump 0x1D, model 0) lists "vtric { index contents }"
// records, one per tricoll header (lump 0x45) whose triangles take part in
// physics. engine.dll builds one virtual mesh collide per tricoll header at
// map load (+0x16A2C0, a growable array with no fixed size) and hands them out
// through IVModelInfo slot 42 (+0x1A05A0, NULL past the header count). The
// world physics setup of each game DLL (server +0x4C7550, client +0x246340)
// then walks indices 0..8191 only ('cmp edi, 2000h'), creates a static
// physics object "vtris_%04d" for each collide it gets and applies the
// contents of the matching vtric record. Headers from 8192 on get no physics
// object, so props, grenades and ragdolls fall through that part of the
// world (Kings Canyon has 18,414 headers).
//
// The loop bound of both DLLs becomes PHYSICS_WORLD_MAX_VTRIS, the count the
// engine itself can hold: the header table of lump 0x46 has a 16 bit count.
// Nothing else on that path is sized by the old bound. Converted content
// must keep vtric indices below the same bound. docs/re/vphysics_world.md.
//
//=============================================================================//
#ifndef GAME_SHARED_PHYSICS_WORLDVTRIS_H
#define GAME_SHARED_PHYSICS_WORLDVTRIS_H

// Virtual tricoll collides the game DLLs register: every header a BSP can
// hold (lump 0x46 counts them in 16 bits).
constexpr int PHYSICS_WORLD_MAX_VTRIS = 0x10000;


#endif // GAME_SHARED_PHYSICS_WORLDVTRIS_H
