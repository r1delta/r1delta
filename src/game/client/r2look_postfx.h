//=============================================================================//
//
// Purpose: Optional shader-pack screenspace post effects.
//
// The selected pack supplies the program and authored curve/sharpen settings.
// Scoped tuning cvars use -1 for authored settings. No selected pack means no
// extra pass. Generated per-pack material names prevent source/owner collisions.
//
//=============================================================================//
#ifndef GAME_CLIENT_R2LOOK_POSTFX_H
#define GAME_CLIENT_R2LOOK_POSTFX_H

// Feature policy invoked around the native DoEnginePostProcessing call.
void R2LookPostFx_PrepareNativePostPass();
void R2LookPostFx_ApplyNativePostPass(const int* pView);


#endif // GAME_CLIENT_R2LOOK_POSTFX_H
