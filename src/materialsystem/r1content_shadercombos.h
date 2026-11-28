#ifndef R1CONTENT_SHADERCOMBOS_H
#define R1CONTENT_SHADERCOMBOS_H

/* ==== R1 SHADER COMBO LAYOUT ========================================================================================================================================== */
// docs/re/foliage_sky.md. The game loads the Titanfall 1 (2015) compiled
// shaders of the content (shaders\fxc\*.vcs), but the static combo indices are
// computed by the TFO 2017 shader classes, whose vertexlit_and_unlit_generic
// pixel shader has three combos more than R1's. These hooks translate the
// pixel shader combo index of the two shader classes that use that file.

// Called by the VertexLitGeneric hook after the pixel shader index at
// pComboOut + 72 was rewritten in the R1 layout (bTranslated false: the index
// uses a TFO-only combo and was left in the TFO layout). pParams is the
// selector's second argument. Used by the Titanfall 2 look shader override
// (r2look_shaderoverride.cpp), which must see R1-layout indices.
typedef void (*R1ContentComboCallback_t)(void* pParams, void* pComboOut, bool bTranslated);
void R1Content_SetVertexLitGenericCallback(const R1ContentComboCallback_t pCallback);


#endif // R1CONTENT_SHADERCOMBOS_H
