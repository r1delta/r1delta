//=============================================================================//
// Purpose: Depth-of-field post pass over the engine post-processed frame.
//=============================================================================//
#ifndef GAME_CLIENT_R2LOOK_DOF_H
#define GAME_CLIENT_R2LOOK_DOF_H

// Applies the optional depth-aware blur to the current render target. Call
// after DoEnginePostProcessing returns; pView is the view rectangle
// { x, y, width, height } in render-target pixels.
void R2LookDof_ApplyNativePostPass(const int* pView);

#endif // GAME_CLIENT_R2LOOK_DOF_H
