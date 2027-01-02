//=============================================================================//
// Purpose: Depth-of-field post pass running on the render thread inside
//          Engine_Post::Draw against the resolved linear HDR scene color
//          (_rt_FullFrameFB), a pre-viewmodel snapshot of the world depth
//          buffer (captured at HBAO_Render / 0x6CD50 before DrawViewModels
//          clears depth), and the live viewmodel depth buffer (pool slot 23).
//=============================================================================//
#ifndef GAME_CLIENT_R2LOOK_DOF_H
#define GAME_CLIENT_R2LOOK_DOF_H

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11ShaderResourceView;

// Feeds per-frame ADS zoom state from WeaponSwayUpdate (keyed by sway state so
// cockpit/secondary callers passing 0.0f do not clobber the active weapon's zoom).
void R2LookDof_NoteWeaponZoom(uintp pSwayState, bool bZoomed, float flZoomFrac);

// Snapshots the intact world depth buffer (slot 23) on the render thread
// before DrawViewModels clears depth and renders the first-person weapon.
void R2LookDof_CaptureWorldDepth(ID3D11Device* pDevice, ID3D11DeviceContext* pContext);

// Runs the optional depth-of-field pass on the render thread immediately after
// Engine_Post::Draw stages t0..t9, replacing ppStagedPsSrvs[1] (_rt_FullFrameFB)
// with the DOF-blurred linear HDR texture so both stock Engine_Post and
// r2look_hdr_post tonemap, bloom, and composite HUD cleanly on top.
void R2LookDof_ApplyToStagedFramebuffer(
	ID3D11Device* pDevice,
	ID3D11DeviceContext* pContext,
	ID3D11ShaderResourceView** ppStagedPsSrvs,
	uint32 nStagedCount);

#endif // GAME_CLIENT_R2LOOK_DOF_H
